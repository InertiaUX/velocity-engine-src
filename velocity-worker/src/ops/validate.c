#include "velocity/validate.h"
#include "velocity/json.h"
#include "velocity/sfo.h"
#include "velocity/artifact.h"
#include "velocity/classify.h"
#include "velocity/zipscan.h"
#include "velocity/inspect.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#define MAX_VALIDATE_DEPTH 8
#define MAX_VALIDATE_FILES 256

typedef struct {
    char name[64];
    int ok;
    char detail[160];
} check_record;

typedef struct {
    check_record checks[32];
    size_t check_count;
    int valid;
    v_container_kind container;
    int sfo_found;
    int contents_verified;
    v_sfo_document sfo;
    v_zip_scan zip;
    int zip_scanned;
    size_t file_count;
    char warnings[16][160];
    size_t warning_count;
} validate_ctx;

static void add_warning(validate_ctx *ctx, const char *msg) {
    if (ctx->warning_count >= 16) return;
    snprintf(ctx->warnings[ctx->warning_count++], 160, "%s", msg);
}

static void add_check(validate_ctx *ctx, const char *name, int ok, const char *detail) {
    if (ctx->check_count >= 32) return;
    check_record *c = &ctx->checks[ctx->check_count++];
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->ok = ok;
    snprintf(c->detail, sizeof(c->detail), "%s", detail ? detail : "");
    if (!ok) ctx->valid = 0;
}

static int read_bytes(const char *path, uint8_t *buf, size_t cap, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap, f);
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    *out_len = n;
    return 0;
}

static int parse_sfo_file(validate_ctx *ctx, const char *path, uint64_t size) {
    if (size == 0 || size > 1024 * 1024) {
        add_check(ctx, "sfo_parse", 0, "SFO size is outside the safe parse limit");
        return 0;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    size_t n = 0;
    int ok = 0;
    if (buf && read_bytes(path, buf, (size_t)size, &n) == 0 && n == (size_t)size) {
        if (v_sfo_parse(buf, n, &ctx->sfo) == 0) {
            ctx->sfo_found = 1;
            ok = 1;
            add_check(ctx, "sfo_parse", 1, "SFO parsed");
        } else {
            add_check(ctx, "sfo_parse", 0, "SFO parse failed");
        }
    } else {
        add_check(ctx, "sfo_parse", 0, "SFO could not be read");
    }
    free(buf);
    return ok;
}

static v_error inspect_file(validate_ctx *ctx, const char *path, const v_config *cfg) {
    v_error err; v_error_clear(&err);
    if (ctx->file_count >= MAX_VALIDATE_FILES) {
        add_warning(ctx, "file count limit reached; validation is truncated");
        add_check(ctx, "file_count", 0, "file count limit reached");
        return err;
    }
    struct stat st;
    if (lstat(path, &st) != 0) {
        v_error_set(&err, VERR_IO, "stat failed during validation", path);
        return err;
    }
    if (S_ISLNK(st.st_mode)) {
        add_check(ctx, "no_symlinks", 0, "symlink encountered");
        return err;
    }
    if (!S_ISREG(st.st_mode)) return err;
    ctx->file_count++;
    if ((uint64_t)st.st_size > (uint64_t)cfg->max_input_bytes) {
        add_check(ctx, "size_limit", 0, "file exceeds max_input_bytes");
        return err;
    }
    char hex[65]; uint64_t sz = 0;
    extern int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);
    if (v_sha256_file_hex(path, hex, &sz) != 0) {
        add_check(ctx, "checksum", 0, "checksum failed");
    } else {
        add_check(ctx, "checksum", 1, "checksum computed");
    }

    uint8_t head[64]; size_t hlen = 0;
    v_container_kind kind = V_CONTAINER_UNKNOWN;
    if (read_bytes(path, head, sizeof(head), &hlen) == 0) {
        kind = v_classify_file_header(path, head, hlen, (uint64_t)st.st_size);
    }
    if (ctx->container == V_CONTAINER_UNKNOWN) ctx->container = kind;

    if (kind == V_CONTAINER_SFO) {
        parse_sfo_file(ctx, path, (uint64_t)st.st_size);
        ctx->contents_verified = ctx->sfo_found;
    } else if (kind == V_CONTAINER_ZIP) {
        v_error zerr = v_zip_scan_file(path, &ctx->zip);
        ctx->zip_scanned = 1;
        if (zerr.code != VERR_OK) {
            add_check(ctx, "zip_structure", 0, zerr.message);
        } else {
            add_check(ctx, "zip_structure", 1, "ZIP central directory scanned");
            if (ctx->zip.unsafe_member) add_check(ctx, "zip_paths", 0, "ZIP contains an unsafe member path");
            else add_check(ctx, "zip_paths", 1, "ZIP member paths are safe");
            if (ctx->zip.has_param_sfo) add_warning(ctx, "ZIP lists PARAM.SFO; members were not extracted");
            ctx->contents_verified = !ctx->zip.unsafe_member;
        }
    } else if (kind == V_CONTAINER_PS4_IMAGE || kind == V_CONTAINER_PS5_IMAGE) {
        add_check(ctx, "container_recognized", 1, v_container_kind_name(kind));
        add_warning(ctx, "encrypted save image: contents were not decrypted or mounted");
        ctx->contents_verified = 0;
        /* Container-only validation can still succeed when the image header is recognized. */
    } else if (kind == V_CONTAINER_GZIP) {
        add_check(ctx, "container_recognized", 1, "gzip");
        add_warning(ctx, "gzip contents were not decompressed");
        ctx->contents_verified = 0;
    } else {
        add_check(ctx, "readable_file", 1, "file is readable");
        ctx->contents_verified = 1;
    }
    return err;
}

static v_error walk_dir(validate_ctx *ctx, const char *root, int depth, const v_config *cfg,
                        int *has_param_sfo, int *has_sce_sys) {
    v_error err; v_error_clear(&err);
    if (depth > MAX_VALIDATE_DEPTH) {
        add_check(ctx, "directory_depth", 0, "directory depth limit reached");
        return err;
    }
    DIR *d = opendir(root);
    if (!d) {
        v_error_set(&err, VERR_IO, "opendir failed", root);
        return err;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[V_PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", root, de->d_name);
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            add_check(ctx, "no_symlinks", 0, "symlink encountered in directory");
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (strcasecmp(de->d_name, "sce_sys") == 0) *has_sce_sys = 1;
            err = walk_dir(ctx, full, depth + 1, cfg, has_param_sfo, has_sce_sys);
            if (err.code != VERR_OK) { closedir(d); return err; }
        } else if (S_ISREG(st.st_mode)) {
            if (strcasecmp(de->d_name, "PARAM.SFO") == 0) *has_param_sfo = 1;
            err = inspect_file(ctx, full, cfg);
            if (err.code != VERR_OK) { closedir(d); return err; }
        }
    }
    closedir(d);
    return err;
}

static void write_report(FILE *out, const v_job *job, const validate_ctx *ctx) {
    fprintf(out, "{\n");
    fprintf(out, "  \"report_type\": \"velocity.validate.v1\",\n");
    fprintf(out, "  \"job_id\": "); vjson_write_string(out, job->job_id); fprintf(out, ",\n");
    fprintf(out, "  \"platform\": "); vjson_write_string(out, job->platform); fprintf(out, ",\n");
    fprintf(out, "  \"host_side_validation\": true,\n");
    fprintf(out, "  \"console_processing_performed\": false,\n");
    fprintf(out, "  \"playable_claim\": false,\n");
    fprintf(out, "  \"valid\": %s,\n", ctx->valid ? "true" : "false");
    fprintf(out, "  \"contents_verified\": %s,\n", ctx->contents_verified ? "true" : "false");
    fprintf(out, "  \"container_kind\": "); vjson_write_string(out, v_container_kind_name(ctx->container)); fprintf(out, ",\n");
    fprintf(out, "  \"sfo_detected\": %s,\n", ctx->sfo_found ? "true" : "false");
    fprintf(out, "  \"file_count\": %zu,\n", ctx->file_count);
    fprintf(out, "  \"checks\": [");
    for (size_t i = 0; i < ctx->check_count; ++i) {
        const check_record *c = &ctx->checks[i];
        fprintf(out, "%s\n    {\"name\": ", i ? "," : "");
        vjson_write_string(out, c->name);
        fprintf(out, ", \"ok\": %s, \"detail\": ", c->ok ? "true" : "false");
        vjson_write_string(out, c->detail);
        fprintf(out, "}");
    }
    fprintf(out, "%s],\n", ctx->check_count ? "\n  " : "");
    fprintf(out, "  \"warnings\": [");
    for (size_t i = 0; i < ctx->warning_count; ++i) {
        fprintf(out, "%s", i ? ", " : "");
        vjson_write_string(out, ctx->warnings[i]);
    }
    fprintf(out, "]\n}\n");
}

v_error v_op_validate(v_job *job, const v_config *cfg) {
    v_error err; v_error_clear(&err);
    if (!job || !cfg) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "validate requires job and config", NULL);
        return err;
    }
    if (job->workspace_path[0] == '\0') {
        v_error_set(&err, VERR_INVALID_JOB, "job has no workspace path", job->job_id);
        return err;
    }
    if (job->inputs.count == 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "validate requires at least one input artifact", job->job_id);
        return err;
    }

    validate_ctx *ctx = (validate_ctx *)calloc(1, sizeof(validate_ctx));
    if (!ctx) {
        v_error_set(&err, VERR_INTERNAL, "out of memory allocating validate context", job->job_id);
        return err;
    }
    ctx->valid = 1;
    ctx->contents_verified = 0;

    for (size_t i = 0; i < job->inputs.count; ++i) {
        v_artifact *a = &job->inputs.items[i];
        err = v_artifact_validate_local_input(a, cfg->max_input_bytes);
        if (err.code != VERR_OK) { free(ctx); return err; }
        add_check(ctx, "input_present", 1, a->id);
        const char *path = v_artifact_read_path(a);
        struct stat st;
        if (lstat(path, &st) != 0) {
            v_error_set(&err, VERR_IO, "stat failed", path);
            free(ctx); return err;
        }
        if (S_ISDIR(st.st_mode)) {
            int has_param_sfo = 0, has_sce_sys = 0;
            err = walk_dir(ctx, path, 0, cfg, &has_param_sfo, &has_sce_sys);
            ctx->container = v_classify_directory(has_param_sfo, has_sce_sys, 0);
            if (has_param_sfo && !ctx->sfo_found) {
                add_check(ctx, "param_sfo", 0, "PARAM.SFO was present but not parsed");
            } else if (has_param_sfo) {
                add_check(ctx, "param_sfo", 1, "PARAM.SFO parsed");
                ctx->contents_verified = ctx->valid;
            } else {
                add_warning(ctx, "directory has no PARAM.SFO; content checks are best-effort");
            }
        } else {
            err = inspect_file(ctx, path, cfg);
        }
        if (err.code != VERR_OK) { free(ctx); return err; }
        if (v_job_cancelled(job)) {
            v_error_set(&err, VERR_CANCELLED, "job cancelled during validation", job->job_id);
            free(ctx); return err;
        }
    }

    char report_path[V_PATH_MAX];
    snprintf(report_path, sizeof(report_path), "%s/validate-report.json", job->workspace_path);
    FILE *out = fopen(report_path, "wb");
    if (!out) {
        v_error_set(&err, VERR_IO, "failed to write validation report", report_path);
        free(ctx); return err;
    }
    write_report(out, job, ctx);
    if (fclose(out) != 0) {
        v_error_set(&err, VERR_IO, "failed to finalize validation report", report_path);
        free(ctx); return err;
    }

    v_artifact report;
    memset(&report, 0, sizeof(report));
    snprintf(report.id, sizeof(report.id), "validate-report");
    snprintf(report.uri, sizeof(report.uri), "file://%s", report_path);
    snprintf(report.local_path, sizeof(report.local_path), "%s", report_path);
    snprintf(report.media_type, sizeof(report.media_type), "application/json");
    report.role = V_ARTIFACT_OUTPUT;
    report.read_only = 1;
    if (v_artifact_list_add(&job->outputs, &report) != 0) {
        v_error_set(&err, VERR_INTERNAL, "too many output artifacts", job->job_id);
        free(ctx); return err;
    }
    err = v_artifact_stat_and_hash(&job->outputs.items[job->outputs.count - 1], cfg->max_input_bytes);
    if (err.code != VERR_OK) { free(ctx); return err; }

    if (ctx->valid) {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
        v_job_add_diagnostic(job, "payload validation of readable files completed; save mount and decrypt were not performed");
#else
        v_job_add_diagnostic(job, "host-side validation completed; no console processing performed");
#endif
    } else {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
        v_job_add_diagnostic(job, "payload validation found integrity problems; see validate-report.json");
#else
        v_job_add_diagnostic(job, "host-side validation found integrity problems; see validate-report.json");
#endif
    }
    free(ctx);
    return err;
}
