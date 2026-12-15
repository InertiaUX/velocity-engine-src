#include "velocity/inspect.h"
#include "velocity/json.h"
#include "velocity/sfo.h"
#include "velocity/log.h"
#include "velocity/artifact.h"
#include "velocity/classify.h"
#include "velocity/zipscan.h"
#include "velocity/fsutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_INSPECT_DEPTH 8
#define MAX_INSPECT_FILES 256
#define IMAGE_SFO_SCAN_BYTES 65536

typedef struct {
    char rel_path[V_PATH_MAX];
    uint64_t size;
    char sha256[V_SHA256_HEX_LEN];
    const char *media_type;
    v_container_kind kind;
} file_record;

typedef struct {
    file_record files[MAX_INSPECT_FILES];
    size_t count;
    uint64_t total_bytes;
    int sfo_found;
    int sfo_from_image;
    v_sfo_document sfo;
    v_container_kind container;
    v_zip_scan zip;
    int zip_scanned;
    char warnings[16][160];
    size_t warning_count;
    int has_param_sfo;
    int has_sce_sys;
    int has_sdimg;
    int possible_sealed_key;
} inspect_ctx;

static void add_warning(inspect_ctx *ctx, const char *msg) {
    if (ctx->warning_count >= 16) return;
    snprintf(ctx->warnings[ctx->warning_count++], 160, "%s", msg);
}

static const char *guess_media_type(const char *path, v_container_kind kind) {
    switch (kind) {
        case V_CONTAINER_SFO: return "application/x-playstation-sfo";
        case V_CONTAINER_ZIP: return "application/zip";
        case V_CONTAINER_GZIP: return "application/gzip";
        case V_CONTAINER_PS4_IMAGE:
        case V_CONTAINER_PS5_IMAGE: return "application/x-playstation-save-image";
        default: break;
    }
    const char *dot = strrchr(path, '.');
    if (dot) {
        if (strcasecmp(dot, ".sfo") == 0) return "application/x-playstation-sfo";
        if (strcasecmp(dot, ".zip") == 0) return "application/zip";
        if (strcasecmp(dot, ".bin") == 0) return "application/octet-stream";
        if (strcasecmp(dot, ".dat") == 0) return "application/octet-stream";
    }
    return "application/octet-stream";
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

static const char *basename_of(const char *path) {
    const char *base = strrchr(path, '/');
    return base ? base + 1 : path;
}

static int try_parse_sfo_file(inspect_ctx *ctx, const char *full, uint64_t size, int prefer) {
    if (size == 0 || size > 1024 * 1024) {
        add_warning(ctx, "SFO too large to parse safely; metadata omitted");
        return 0;
    }
    if (ctx->sfo.count && !prefer) return 0;
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    size_t n = 0;
    int ok = 0;
    if (buf && read_bytes(full, buf, (size_t)size, &n) == 0 && n == (size_t)size) {
        v_sfo_document parsed;
        if (v_sfo_parse(buf, n, &parsed) == 0) {
            ctx->sfo = parsed;
            ctx->sfo_found = 1;
            ctx->sfo_from_image = 0;
            ok = 1;
        } else {
            add_warning(ctx, "SFO parse failed; metadata omitted");
        }
    }
    free(buf);
    return ok;
}

static void try_parse_embedded_image_sfo(inspect_ctx *ctx, const char *full, uint64_t size) {
    if (ctx->sfo.count) return;
    size_t cap = size < IMAGE_SFO_SCAN_BYTES ? (size_t)size : IMAGE_SFO_SCAN_BYTES;
    uint8_t *buf = (uint8_t *)malloc(cap ? cap : 1);
    size_t n = 0;
    if (buf && read_bytes(full, buf, cap, &n) == 0) {
        v_sfo_document parsed;
        if (v_sfo_parse_embedded(buf, n, &parsed) == 0 && parsed.count) {
            ctx->sfo = parsed;
            ctx->sfo_found = 1;
            ctx->sfo_from_image = 1;
            add_warning(ctx, "SFO was read from an image header blob; contents were not mounted");
        } else {
            add_warning(ctx, "encrypted save image: inner files were not inspected");
        }
    }
    free(buf);
}

static v_error add_file_record(inspect_ctx *ctx, const char *rel, const char *full,
                               const v_config *cfg) {
    v_error err; v_error_clear(&err);
    if (ctx->count >= MAX_INSPECT_FILES) {
        add_warning(ctx, "file count limit reached; report is truncated");
        return err;
    }
    struct stat st;
    if (lstat(full, &st) != 0) {
        v_error_set(&err, VERR_IO, "stat failed during inspection", full);
        return err;
    }
    if (!S_ISREG(st.st_mode)) return err;
    if ((uint64_t)st.st_size > (uint64_t)cfg->max_input_bytes) {
        char w[160];
        snprintf(w, sizeof(w), "file exceeds max_input_bytes, hash skipped: %s", rel);
        add_warning(ctx, w);
        return err;
    }
    file_record *rec = &ctx->files[ctx->count];
    snprintf(rec->rel_path, sizeof(rec->rel_path), "%s", rel);
    rec->size = (uint64_t)st.st_size;
    rec->sha256[0] = '\0';

    char hex[65]; uint64_t sz = 0;
    extern int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);
    if (v_sha256_file_hex(full, hex, &sz) == 0) {
        snprintf(rec->sha256, sizeof(rec->sha256), "%s", hex);
        rec->size = sz;
    } else {
        char w[160];
        snprintf(w, sizeof(w), "checksum failed: %s", rel);
        add_warning(ctx, w);
    }

    uint8_t head[64]; size_t hlen = 0;
    rec->kind = V_CONTAINER_UNKNOWN;
    if (read_bytes(full, head, sizeof(head), &hlen) == 0) {
        rec->kind = v_classify_file_header(rel, head, hlen, rec->size);
        rec->media_type = guess_media_type(rel, rec->kind);
        if (rec->kind == V_CONTAINER_SFO) {
            int prefer = strcasecmp(basename_of(rel), "PARAM.SFO") == 0;
            try_parse_sfo_file(ctx, full, rec->size, prefer);
            if (prefer) ctx->has_param_sfo = 1;
        } else if (rec->kind == V_CONTAINER_ZIP && !ctx->zip_scanned) {
            v_error zerr = v_zip_scan_file(full, &ctx->zip);
            ctx->zip_scanned = 1;
            if (zerr.code != VERR_OK) {
                add_warning(ctx, zerr.message);
            } else {
                if (ctx->zip.warning[0]) add_warning(ctx, ctx->zip.warning);
                if (ctx->zip.unsafe_member) add_warning(ctx, "ZIP contains an unsafe member path");
                if (ctx->zip.has_param_sfo) {
                    add_warning(ctx, "ZIP lists PARAM.SFO; members were not extracted");
                    ctx->has_param_sfo = 1;
                }
            }
        } else if (rec->kind == V_CONTAINER_PS4_IMAGE || rec->kind == V_CONTAINER_PS5_IMAGE) {
            try_parse_embedded_image_sfo(ctx, full, rec->size);
            if (strncasecmp(basename_of(rel), "sdimg_", 6) == 0) ctx->has_sdimg = 1;
        }
        if (strcasecmp(basename_of(rel), "sce_sys") == 0) ctx->has_sce_sys = 1;
        if (rec->size == 96) {
            const char *dot = strrchr(rel, '.');
            if (dot && strcasecmp(dot, ".bin") == 0) ctx->possible_sealed_key = 1;
        }
    } else {
        rec->media_type = "application/octet-stream";
    }

    if (ctx->container == V_CONTAINER_UNKNOWN) ctx->container = rec->kind;
    else if (ctx->container != rec->kind && rec->kind != V_CONTAINER_UNKNOWN) {
        /* keep first non-unknown kind unless we later classify the directory */
    }

    ctx->count++;
    ctx->total_bytes += rec->size;
    return err;
}

static v_error walk_dir(inspect_ctx *ctx, const char *root, const char *rel_prefix,
                        int depth, const v_config *cfg) {
    v_error err; v_error_clear(&err);
    if (depth > MAX_INSPECT_DEPTH) {
        add_warning(ctx, "directory depth limit reached; report is truncated");
        return err;
    }
    DIR *d = opendir(root);
    if (!d) { v_error_set(&err, VERR_IO, "opendir failed", root); return err; }
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[V_PATH_MAX];
        char rel[V_PATH_MAX];
        snprintf(full, sizeof(full), "%s/%s", root, de->d_name);
        if (rel_prefix[0]) snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, de->d_name);
        else snprintf(rel, sizeof(rel), "%s", de->d_name);
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            add_warning(ctx, "symlink encountered and skipped");
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (strcasecmp(de->d_name, "sce_sys") == 0) ctx->has_sce_sys = 1;
            err = walk_dir(ctx, full, rel, depth + 1, cfg);
            if (err.code != VERR_OK) { closedir(d); return err; }
        } else if (S_ISREG(st.st_mode)) {
            if (strncasecmp(de->d_name, "sdimg_", 6) == 0) ctx->has_sdimg = 1;
            err = add_file_record(ctx, rel, full, cfg);
            if (err.code != VERR_OK) { closedir(d); return err; }
        }
    }
    closedir(d);
    return err;
}

static void write_sfo_object(FILE *out, const v_sfo_document *sfo) {
    fprintf(out, "  \"sfo\": {");
    if (sfo->count) {
        fprintf(out, "\n");
        for (size_t i = 0; i < sfo->count; ++i) {
            const v_sfo_entry *e = &sfo->items[i];
            fprintf(out, "    ");
            vjson_write_string(out, e->key);
            fprintf(out, ": ");
            vjson_write_string(out, e->value);
            fprintf(out, "%s\n", i + 1 < sfo->count ? "," : "");
        }
        fprintf(out, "  ");
    }
    fprintf(out, "},\n");
}

static void write_report(FILE *out, const v_job *job, const inspect_ctx *ctx) {
    const v_sfo_entry *title = v_sfo_get(&ctx->sfo, "TITLE");
    const v_sfo_entry *title_id = v_sfo_get(&ctx->sfo, "TITLE_ID");

    fprintf(out, "{\n");
    fprintf(out, "  \"report_type\": \"velocity.inspect.v2\",\n");
    fprintf(out, "  \"job_id\": "); vjson_write_string(out, job->job_id); fprintf(out, ",\n");
    fprintf(out, "  \"contract_version\": "); vjson_write_string(out, job->contract_version); fprintf(out, ",\n");
    fprintf(out, "  \"platform\": "); vjson_write_string(out, job->platform); fprintf(out, ",\n");
    fprintf(out, "  \"requested_operation\": "); vjson_write_string(out, job->operation); fprintf(out, ",\n");
    fprintf(out, "  \"host_side_inspection\": true,\n");
    fprintf(out, "  \"console_processing_performed\": false,\n");
    fprintf(out, "  \"playable_claim\": false,\n");
    fprintf(out, "  \"container_kind\": "); vjson_write_string(out, v_container_kind_name(ctx->container)); fprintf(out, ",\n");
    fprintf(out, "  \"platform_hint\": "); vjson_write_string(out, v_container_platform_hint(ctx->container)); fprintf(out, ",\n");
    fprintf(out, "  \"file_count\": %zu,\n", ctx->count);
    fprintf(out, "  \"total_bytes\": %llu,\n", (unsigned long long)ctx->total_bytes);
    fprintf(out, "  \"sfo_detected\": %s,\n", ctx->sfo_found ? "true" : "false");
    fprintf(out, "  \"sfo_from_image_header\": %s,\n", ctx->sfo_from_image ? "true" : "false");
    fprintf(out, "  \"title_hint\": "); vjson_write_string(out, title ? title->value : NULL); fprintf(out, ",\n");
    fprintf(out, "  \"title_id_hint\": "); vjson_write_string(out, title_id ? title_id->value : NULL); fprintf(out, ",\n");
    fprintf(out, "  \"possible_sealed_key_companion\": %s,\n", ctx->possible_sealed_key ? "true" : "false");

    fprintf(out, "  \"files\": [");
    for (size_t i = 0; i < ctx->count; ++i) {
        const file_record *r = &ctx->files[i];
        fprintf(out, "%s\n    {\"path\": ", i ? "," : "");
        vjson_write_string(out, r->rel_path);
        fprintf(out, ", \"size\": %llu, \"sha256\": ", (unsigned long long)r->size);
        vjson_write_string(out, r->sha256[0] ? r->sha256 : NULL);
        fprintf(out, ", \"media_type\": ");
        vjson_write_string(out, r->media_type);
        fprintf(out, ", \"container_kind\": ");
        vjson_write_string(out, v_container_kind_name(r->kind));
        fprintf(out, "}");
    }
    fprintf(out, "%s],\n", ctx->count ? "\n  " : "");

    write_sfo_object(out, &ctx->sfo);

    fprintf(out, "  \"sfo_entries\": [");
    for (size_t i = 0; i < ctx->sfo.count; ++i) {
        const v_sfo_entry *e = &ctx->sfo.items[i];
        fprintf(out, "%s\n    {\"key\": ", i ? "," : "");
        vjson_write_string(out, e->key);
        fprintf(out, ", \"type\": ");
        vjson_write_string(out, v_sfo_type_name(e->type));
        fprintf(out, ", \"value\": ");
        vjson_write_string(out, e->value);
        fprintf(out, "}");
    }
    fprintf(out, "%s],\n", ctx->sfo.count ? "\n  " : "");

    fprintf(out, "  \"zip_members\": [");
    if (ctx->zip_scanned) {
        for (size_t i = 0; i < ctx->zip.count; ++i) {
            fprintf(out, "%s\n    {\"name\": ", i ? "," : "");
            vjson_write_string(out, ctx->zip.members[i].name);
            fprintf(out, ", \"unsafe\": %s}", ctx->zip.members[i].unsafe ? "true" : "false");
        }
    }
    fprintf(out, "%s],\n", (ctx->zip_scanned && ctx->zip.count) ? "\n  " : "");

    fprintf(out, "  \"warnings\": [");
    for (size_t i = 0; i < ctx->warning_count; ++i) {
        fprintf(out, "%s", i ? ", " : "");
        vjson_write_string(out, ctx->warnings[i]);
    }
    fprintf(out, "]\n");
    fprintf(out, "}\n");
}

static v_error register_output(v_job *job, const v_config *cfg, const char *id,
                               const char *path, const char *media) {
    v_error err; v_error_clear(&err);
    v_artifact report;
    memset(&report, 0, sizeof(report));
    snprintf(report.id, sizeof(report.id), "%s", id);
    snprintf(report.uri, sizeof(report.uri), "file://%s", path);
    snprintf(report.local_path, sizeof(report.local_path), "%s", path);
    snprintf(report.media_type, sizeof(report.media_type), "%s", media);
    report.role = V_ARTIFACT_OUTPUT;
    report.read_only = 1;
    if (v_artifact_list_add(&job->outputs, &report) != 0) {
        v_error_set(&err, VERR_INTERNAL, "too many output artifacts", job->job_id);
        return err;
    }
    return v_artifact_stat_and_hash(&job->outputs.items[job->outputs.count - 1], cfg->max_input_bytes);
}

v_error v_op_inspect(v_job *job, const v_config *cfg) {
    v_error err; v_error_clear(&err);
    if (!job || !cfg) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "inspect requires job and config", NULL);
        return err;
    }
    if (job->workspace_path[0] == '\0') {
        v_error_set(&err, VERR_INVALID_JOB, "job has no workspace path", job->job_id);
        return err;
    }
    if (job->inputs.count == 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "inspect requires at least one input artifact", job->job_id);
        return err;
    }

    inspect_ctx *ctx = (inspect_ctx *)calloc(1, sizeof(inspect_ctx));
    if (!ctx) {
        v_error_set(&err, VERR_INTERNAL, "out of memory allocating inspect context", job->job_id);
        return err;
    }

    for (size_t i = 0; i < job->inputs.count; ++i) {
        v_artifact *a = &job->inputs.items[i];
        err = v_artifact_stat_and_hash(a, cfg->max_input_bytes);
        if (err.code != VERR_OK) { free(ctx); return err; }
        const char *path = v_artifact_read_path(a);
        struct stat st;
        if (lstat(path, &st) != 0) {
            v_error_set(&err, VERR_IO, "stat failed", path);
            free(ctx); return err;
        }
        if (S_ISDIR(st.st_mode)) {
            err = walk_dir(ctx, path, a->id[0] ? a->id : "input", 0, cfg);
            ctx->container = v_classify_directory(ctx->has_param_sfo, ctx->has_sce_sys, ctx->has_sdimg);
        } else {
            const char *label = a->id[0] ? a->id : basename_of(path);
            err = add_file_record(ctx, label, path, cfg);
            if (ctx->count) ctx->container = ctx->files[ctx->count - 1].kind;
        }
        if (err.code != VERR_OK) { free(ctx); return err; }
        if (v_job_cancelled(job)) {
            v_error_set(&err, VERR_CANCELLED, "job cancelled during inspection", job->job_id);
            free(ctx); return err;
        }
    }

    char report_path[V_PATH_MAX];
    snprintf(report_path, sizeof(report_path), "%s/inspect-report.json", job->workspace_path);
    FILE *out = fopen(report_path, "wb");
    if (!out) {
        v_error_set(&err, VERR_IO, "failed to write inspection report", report_path);
        free(ctx); return err;
    }
    write_report(out, job, ctx);
    if (fclose(out) != 0) {
        v_error_set(&err, VERR_IO, "failed to finalize inspection report", report_path);
        free(ctx); return err;
    }

    err = register_output(job, cfg, "inspect-report", report_path, "application/json");
    if (err.code != VERR_OK) { free(ctx); return err; }

#ifdef VELOCITY_PLATFORM_PS5_BUILD
    v_job_add_diagnostic(job, "payload inspection of readable files completed; save mount and decrypt were not performed");
#else
    v_job_add_diagnostic(job, "host-side inspection completed; no console processing performed");
#endif
    VLOGI("inspect", "completed", job->job_id, "inspection report generated");
    free(ctx);
    return err;
}
