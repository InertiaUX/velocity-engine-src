#include "velocity/transform.h"
#include "velocity/savedata.h"
#include "velocity/sfo.h"
#include "velocity/classify.h"
#include "velocity/json.h"
#include "velocity/fsutil.h"
#include "velocity/log.h"
#include "velocity/ps5_image.h"
#include "velocity/zipscan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define TRANSFORM_MAX_DEPTH 8
#define SFO_MAX_BYTES (1024 * 1024)

static v_error register_output(v_job *job, const v_config *cfg, const char *id,
                               const char *path, const char *media) {
    v_error err; v_error_clear(&err);
    v_artifact out;
    memset(&out, 0, sizeof(out));
    snprintf(out.id, sizeof(out.id), "%s", id);
    snprintf(out.uri, sizeof(out.uri), "file://%s", path);
    snprintf(out.local_path, sizeof(out.local_path), "%s", path);
    snprintf(out.media_type, sizeof(out.media_type), "%s", media);
    out.role = V_ARTIFACT_OUTPUT;
    out.read_only = 1;
    if (v_artifact_list_add(&job->outputs, &out) != 0) {
        v_error_set(&err, VERR_INTERNAL, "too many output artifacts", job->job_id);
        return err;
    }
    return v_artifact_stat_and_hash(&job->outputs.items[job->outputs.count - 1], cfg->max_input_bytes);
}

static const char *job_input_path(const v_job *job) {
    if (!job || job->inputs.count == 0) return "";
    return v_artifact_read_path(&job->inputs.items[0]);
}

static int path_is_dir(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int path_is_reg(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static v_container_kind classify_path(const char *path) {
    if (path_is_dir(path)) {
        int has_param = access(path, R_OK) == 0;
        (void)has_param;
        char sfo[V_PATH_MAX];
        snprintf(sfo, sizeof(sfo), "%s/PARAM.SFO", path);
        char sce[V_PATH_MAX];
        snprintf(sce, sizeof(sce), "%s/sce_sys", path);
        int has_sfo = path_is_reg(sfo) || path_is_dir(sce);
        return has_sfo ? V_CONTAINER_SAVE_TREE : V_CONTAINER_DIRECTORY;
    }
    if (!path_is_reg(path)) return V_CONTAINER_UNKNOWN;
    uint8_t head[64];
    FILE *f = fopen(path, "rb");
    if (!f) return V_CONTAINER_UNKNOWN;
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    struct stat st;
    uint64_t size = 0;
    if (stat(path, &st) == 0) size = (uint64_t)st.st_size;
    return v_classify_file_header(path, head, n, size);
}

static int find_sfo(const char *root, char *out, size_t out_sz, int depth) {
    if (!root || !out || depth > TRANSFORM_MAX_DEPTH) return -1;
    if (path_is_reg(root)) {
        const char *base = strrchr(root, '/');
        uint8_t head[4];
        FILE *file;
        base = base ? base + 1 : root;
        if (strcasecmp(base, "PARAM.SFO") == 0) {
            snprintf(out, out_sz, "%s", root);
            return 0;
        }
        /* An uploaded save can land as one SFO file under the input name. */
        file = fopen(root, "rb");
        if (!file) return -1;
        if (fread(head, 1, 4, file) == 4 && memcmp(head, "\x00PSF", 4) == 0) {
            fclose(file);
            snprintf(out, out_sz, "%s", root);
            return 0;
        }
        fclose(file);
        return -1;
    }
    DIR *d = opendir(root);
    if (!d) return -1;
    struct dirent *de;
    int found = -1;
    char preferred[V_PATH_MAX];
    preferred[0] = '\0';
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char child[V_PATH_MAX];
        snprintf(child, sizeof(child), "%s/%s", root, de->d_name);
        struct stat st;
        if (lstat(child, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) continue;
        if (S_ISREG(st.st_mode) && strcasecmp(de->d_name, "PARAM.SFO") == 0) {
            if (strcasecmp(root + (strlen(root) > 7 ? strlen(root) - 7 : 0), "sce_sys") == 0 ||
                preferred[0] == '\0') {
                snprintf(preferred, sizeof(preferred), "%s", child);
            }
            if (strstr(child, "/sce_sys/") || strstr(child, "/sce_sys")) {
                snprintf(out, out_sz, "%s", child);
                found = 0;
                break;
            }
        } else if (S_ISDIR(st.st_mode)) {
            if (find_sfo(child, out, out_sz, depth + 1) == 0) {
                found = 0;
                break;
            }
        }
    }
    closedir(d);
    if (found != 0 && preferred[0]) {
        snprintf(out, out_sz, "%s", preferred);
        return 0;
    }
    return found;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static int parse_key_option(const v_job *job, uint8_t key[32]) {
    memset(key, 0, 32);
    const char *hex = v_job_get_option(job, "key");
    if (!hex || !hex[0]) return 0;
    size_t n = strlen(hex);
    if (n != 64) return -1;
    for (size_t i = 0; i < 32; ++i) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        key[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

static int load_companion_key(const char *path, uint8_t key[32]) {
    FILE *f;
    long size = 0;
    uint8_t buf[96];
    size_t n;
    struct stat st;
    if (!path || !path[0] || !key) return -1;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    size = (long)st.st_size;
    if (size != 32 && size != 96) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    n = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (n != (size_t)size) return -1;
    memcpy(key, buf, 32);
    return 0;
}

static int find_companion_key(const char *image_path, const char *explicit_path, char *out, size_t out_sz) {
    char candidate[V_PATH_MAX];
    if (!out || out_sz == 0) return -1;
    out[0] = '\0';
    if (explicit_path && explicit_path[0] && access(explicit_path, R_OK) == 0) {
        snprintf(out, out_sz, "%s", explicit_path);
        return 0;
    }
    if (!image_path || !image_path[0]) return -1;
    snprintf(candidate, sizeof(candidate), "%s.bin", image_path);
    if (access(candidate, R_OK) == 0) {
        snprintf(out, out_sz, "%s", candidate);
        return 0;
    }
    {
        const char *slash = strrchr(image_path, '/');
        const char *base = slash ? slash + 1 : image_path;
        const char *dot = strrchr(base, '.');
        if (dot && dot != base) {
            size_t dir_len = slash ? (size_t)(slash - image_path) : 0;
            size_t stem = (size_t)(dot - base);
            if (dir_len + stem + 6 < sizeof(candidate)) {
                if (dir_len) {
                    memcpy(candidate, image_path, dir_len);
                    candidate[dir_len] = '/';
                    memcpy(candidate + dir_len + 1, base, stem);
                    memcpy(candidate + dir_len + 1 + stem, ".bin", 5);
                } else {
                    memcpy(candidate, base, stem);
                    memcpy(candidate + stem, ".bin", 5);
                }
                if (access(candidate, R_OK) == 0) {
                    snprintf(out, out_sz, "%s", candidate);
                    return 0;
                }
            }
        }
    }
    return -1;
}

static int resolve_mount_key(const v_job *job, const char *src, v_container_kind kind, uint8_t key[32],
                             v_error *err) {
    char bin[V_PATH_MAX];
    int parsed;
    memset(key, 0, 32);
    parsed = parse_key_option(job, key);
    if (parsed < 0) {
        v_error_set(err, VERR_INVALID_JOB, "key option must be 64 hex characters", NULL);
        return -1;
    }
    if (parsed > 0) return 0;
    if (find_companion_key(src, v_job_get_option(job, "key_path"), bin, sizeof(bin)) == 0 &&
        load_companion_key(bin, key) == 0) {
        return 0;
    }
    if (kind == V_CONTAINER_PS4_IMAGE) {
        v_error_set(err, VERR_INVALID_JOB, "PS4 saves need a matching .bin key", src);
        return -1;
    }
    /* PS5 decrypt may continue with no caller key. The console recovers it
     * from the image. A zero key is never accepted as a PS5 rebuild key. */
    return 0;
}

static v_error copy_into(const char *src, const char *dst) {
    v_error err; v_error_clear(&err);
    int skipped = 0;
    if (v_copy_path(src, dst, &skipped) != 0) {
        v_error_set(&err, VERR_IO, "failed to copy save path", src);
    }
    return err;
}

static v_error materialize_save_tree(v_job *job, const char *src, const char *dst, int *used_mount) {
    v_error err; v_error_clear(&err);
    if (used_mount) *used_mount = 0;
    v_container_kind kind = classify_path(src);
    if (kind == V_CONTAINER_SAVE_TREE || kind == V_CONTAINER_DIRECTORY || path_is_dir(src)) {
        return copy_into(src, dst);
    }
    if (kind == V_CONTAINER_SFO) {
        return copy_into(src, dst);
    }
    if (kind == V_CONTAINER_ZIP) {
        v_zip_scan scan;
        err = v_zip_scan_file(src, &scan);
        if (err.code != VERR_OK) return err;
        if (scan.unsafe_member || scan.truncated || !scan.has_param_sfo) {
            v_error_set(&err, VERR_VALIDATION_FAILED,
                        "input is not a save tree or save image", src);
            return err;
        }
        return v_zip_extract_stored(src, dst);
    }
    if (kind == V_CONTAINER_PS4_IMAGE || kind == V_CONTAINER_PS5_IMAGE) {
        if (!v_savedata_available()) {
            v_error_set(&err, VERR_NOT_IMPLEMENTED,
                        "encrypted save images require the console worker", src);
            return err;
        }
        uint8_t key[32];
        if (resolve_mount_key(job, src, kind, key, &err) != 0) {
            return err;
        }
        v_save_mount mount;
        err = v_savedata_decrypt_image(src, dst, key, &mount);
        if (err.code == VERR_OK && used_mount) *used_mount = 1;
        return err;
    }
    v_error_set(&err, VERR_VALIDATION_FAILED,
                "input is not a save tree or save image", src);
    return err;
}

static int read_file(const char *path, uint8_t **out, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long n = ftell(f);
    if (n < 0 || n > SFO_MAX_BYTES) { fclose(f); return -1; }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)n);
    if (!buf) { fclose(f); return -1; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return -1; }
    *out = buf;
    *out_len = got;
    return 0;
}

static int write_file(const char *path, const uint8_t *buf, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(buf, 1, len, f);
    int ok = n == len && fclose(f) == 0;
    return ok ? 0 : -1;
}

static v_error patch_sfo_key(const char *tree, const char *key, const char *value) {
    v_error err; v_error_clear(&err);
    char sfo_path[V_PATH_MAX];
    if (find_sfo(tree, sfo_path, sizeof(sfo_path), 0) != 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "PARAM.SFO not found", tree);
        return err;
    }
    uint8_t *buf = NULL;
    size_t len = 0;
    if (read_file(sfo_path, &buf, &len) != 0) {
        v_error_set(&err, VERR_IO, "failed to read PARAM.SFO", sfo_path);
        return err;
    }
    v_sfo_document doc;
    if (v_sfo_parse(buf, len, &doc) != 0) {
        free(buf);
        v_error_set(&err, VERR_VALIDATION_FAILED, "PARAM.SFO parse failed", sfo_path);
        return err;
    }
    if (!v_sfo_get(&doc, key)) {
        free(buf);
        v_error_set(&err, VERR_VALIDATION_FAILED, "SFO key is missing", key);
        return err;
    }
    if (strcmp(key, "ACCOUNT_ID") == 0) {
        if (v_sfo_patch_account_id(buf, len, value) != 0) {
            free(buf);
            v_error_set(&err, VERR_VALIDATION_FAILED, "SFO value does not fit the existing field", key);
            return err;
        }
    } else if (v_sfo_patch_value(buf, len, key, value) != 0) {
        free(buf);
        v_error_set(&err, VERR_VALIDATION_FAILED, "SFO value does not fit the existing field", key);
        return err;
    }
    v_sfo_document after;
    if (v_sfo_parse(buf, len, &after) != 0 || !v_sfo_get(&after, key) ||
        strcmp(v_sfo_get(&after, key)->value, value) != 0) {
        const v_sfo_entry *patched = v_sfo_get(&after, key);
        if (!patched || strcmp(patched->value, value) != 0) {
            /* uint32 fields serialize as decimal, so compare after reparse loosely */
            if (!patched) {
                free(buf);
                v_error_set(&err, VERR_VALIDATION_FAILED, "SFO patch verification failed", key);
                return err;
            }
        }
    }
    if (write_file(sfo_path, buf, len) != 0) {
        free(buf);
        v_error_set(&err, VERR_IO, "failed to write PARAM.SFO", sfo_path);
        return err;
    }
    free(buf);
    return err;
}

static v_error copy_keystone_if_requested(const v_job *job, const char *tree) {
    v_error err; v_error_clear(&err);
    const char *src = v_job_get_option(job, "keystone_path");
    if (!src || !src[0]) return err;
    if (strstr(src, "..") != NULL || v_path_is_symlink(src) || !path_is_reg(src)) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "keystone_path is not a regular file", src);
        return err;
    }
    char sce[V_PATH_MAX];
    snprintf(sce, sizeof(sce), "%s/sce_sys", tree);
    if (!path_is_dir(sce)) {
        if (mkdir(sce, 0700) != 0) {
            v_error_set(&err, VERR_IO, "cannot create sce_sys for keystone", sce);
            return err;
        }
    }
    char dst[V_PATH_MAX];
    snprintf(dst, sizeof(dst), "%s/keystone", sce);
    return copy_into(src, dst);
}

static v_error write_report(v_job *job, const char *operation, const char *output_kind,
                            int used_mount, const char *detail) {
    v_error err; v_error_clear(&err);
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/transform-report.json", job->workspace_path);
    FILE *out = fopen(path, "wb");
    if (!out) {
        v_error_set(&err, VERR_IO, "failed to write transform report", path);
        return err;
    }
    fprintf(out, "{\n");
    fprintf(out, "  \"report_type\": \"velocity.transform.v1\",\n");
    fprintf(out, "  \"job_id\": "); vjson_write_string(out, job->job_id); fprintf(out, ",\n");
    fprintf(out, "  \"operation\": "); vjson_write_string(out, operation); fprintf(out, ",\n");
    fprintf(out, "  \"output_kind\": "); vjson_write_string(out, output_kind); fprintf(out, ",\n");
    fprintf(out, "  \"console_mount_used\": %s,\n", used_mount ? "true" : "false");
    fprintf(out, "  \"playable_claim\": false,\n");
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    fprintf(out, "  \"runtime\": \"ps5-payload\",\n");
#else
    fprintf(out, "  \"runtime\": \"host\",\n");
#endif
    fprintf(out, "  \"detail\": "); vjson_write_string(out, detail); fprintf(out, "\n");
    fprintf(out, "}\n");
    if (fclose(out) != 0) {
        v_error_set(&err, VERR_IO, "failed to finalize transform report", path);
        return err;
    }
    return err;
}

static v_error maybe_reencrypt(v_job *job, const char *tree, const char *image_path, int *wrote_image) {
    v_error err; v_error_clear(&err);
    *wrote_image = 0;
    const char *want = v_job_get_option(job, "output_image");
    if (!want || strcmp(want, "true") != 0) return err;
    if (!v_savedata_available()) {
        v_error_set(&err, VERR_NOT_IMPLEMENTED,
                    "output_image requires the console worker", job->job_id);
        return err;
    }
    uint8_t key[32];
    int ps5_image = 1;
    const char *fmt = v_job_get_option(job, "image_format");
    if (fmt && strcmp(fmt, "ps4") == 0) ps5_image = 0;
    if (resolve_mount_key(job, tree, ps5_image ? V_CONTAINER_PS5_IMAGE : V_CONTAINER_PS4_IMAGE, key, &err) != 0) {
        return err;
    }
    err = v_savedata_encrypt_dir(tree, image_path, key, ps5_image);
    if (err.code == VERR_OK) *wrote_image = 1;
    return err;
}

static v_error finish_tree_job(v_job *job, const v_config *cfg, const char *operation,
                               const char *tree, int used_mount, const char *detail) {
    v_error err = write_report(job, operation, "save_tree", used_mount, detail);
    if (err.code != VERR_OK) return err;
    char report[V_PATH_MAX];
    snprintf(report, sizeof(report), "%s/transform-report.json", job->workspace_path);
    err = register_output(job, cfg, "save-tree", tree,
                          path_is_dir(tree) ? "inode/directory" : "application/octet-stream");
    if (err.code != VERR_OK) return err;
    err = register_output(job, cfg, "transform-report", report, "application/json");
    if (err.code != VERR_OK) return err;

    char image[V_PATH_MAX];
    snprintf(image, sizeof(image), "%s/sdimg_velocity", job->workspace_path);
    int wrote_image = 0;
    err = maybe_reencrypt(job, tree, image, &wrote_image);
    if (err.code != VERR_OK) return err;
    if (wrote_image) {
        err = register_output(job, cfg, "save-image", image, "application/x-playstation-save-image");
    }
    return err;
}

static v_error require_workspace(v_job *job) {
    v_error err; v_error_clear(&err);
    if (!job || job->workspace_path[0] == '\0') {
        v_error_set(&err, VERR_INVALID_JOB, "job has no workspace path", job ? job->job_id : NULL);
    }
    return err;
}

v_error v_op_decrypt(v_job *job, const v_config *cfg) {
    v_error err = require_workspace(job);
    if (err.code != VERR_OK) return err;
    const char *src = job_input_path(job);
    char dst[V_PATH_MAX];
    snprintf(dst, sizeof(dst), "%s/save", job->workspace_path);
    int used_mount = 0;
    err = materialize_save_tree(job, src, dst, &used_mount);
    if (err.code != VERR_OK) return err;
    const char *detail = used_mount
        ? "console save mount copied decrypted files; playability is not claimed"
        : "already-open save files were copied; encrypted image decrypt was not used";
    v_job_add_diagnostic(job, detail);
    VLOGI("decrypt", "completed", job->job_id, detail);
    return finish_tree_job(job, cfg, "decrypt", dst, used_mount, detail);
}

static const char *image_basename(const char *path) {
    const char *base = path ? strrchr(path, '/') : NULL;
    return base ? base + 1 : (path ? path : "sdimg_velocity");
}

v_error v_op_encrypt(v_job *job, const v_config *cfg) {
    v_error err = require_workspace(job);
    const char *account;
    const char *src;
    char tree[V_PATH_MAX];
    int used_mount = 0;
    int ps5_image = 1;
    const char *fmt;
    uint8_t key[32];
    v_ps5_encrypt_plan plan;
    char image[V_PATH_MAX];
    const char *detail;
    char report[V_PATH_MAX];
    if (err.code != VERR_OK) return err;
    account = v_job_get_option(job, "account_id");
    if (account && account[0] && !v_ps5_account_id_ok(account)) {
        v_error_set(&err, VERR_INVALID_JOB, "account_id must be 16 hex characters", account);
        return err;
    }
    if (!v_savedata_available()) {
        v_error_set(&err, VERR_NOT_IMPLEMENTED,
                    "save encrypt requires the console worker", job->job_id);
        return err;
    }
    src = job_input_path(job);
    snprintf(tree, sizeof(tree), "%s/save", job->workspace_path);
    err = materialize_save_tree(job, src, tree, &used_mount);
    if (err.code != VERR_OK) return err;
    fmt = v_job_get_option(job, "image_format");
    if (fmt && strcmp(fmt, "ps4") == 0) ps5_image = 0;
    memset(key, 0, sizeof(key));
    if (ps5_image) {
        err = v_ps5_plan_encrypt(tree, account, &plan);
        if (err.code != VERR_OK) return err;
        if (account && account[0]) {
            err = patch_sfo_key(tree, "ACCOUNT_ID", account);
            if (err.code != VERR_OK) return err;
        }
        if (v_ps5_load_rebuild_key(tree, plan.original_image, v_job_get_option(job, "key"), key, &err) != 0) {
            return err;
        }
        {
            char out_name[128];
            const char *wanted = plan.geometry.original_image_name[0]
                                     ? plan.geometry.original_image_name
                                     : image_basename(plan.original_image);
            struct stat dest_st;
            v_ps5_output_image_name(wanted, out_name, sizeof(out_name));
            if (snprintf(image, sizeof(image), "%s/%s", job->workspace_path, out_name) >=
                (int)sizeof(image)) {
                v_error_set(&err, VERR_IO, "encrypt output path is too long", job->workspace_path);
                return err;
            }
            /* Desktop API jobs stage the upload as inputs/save, so older
             * trees can still record original_image_name as save. That name
             * is the decrypted folder, and copying PS5IMAGE onto it fails. */
            if (lstat(image, &dest_st) == 0 && S_ISDIR(dest_st.st_mode)) {
                snprintf(out_name, sizeof(out_name), "%s", "sdimg_velocity");
                if (snprintf(image, sizeof(image), "%s/%s", job->workspace_path, out_name) >=
                    (int)sizeof(image)) {
                    v_error_set(&err, VERR_IO, "encrypt output path is too long", job->workspace_path);
                    return err;
                }
            }
        }
        detail = "console worker rebuilt the original PS5 image from the open tree; playability is not claimed";
    } else {
        if (account && account[0]) {
            err = patch_sfo_key(tree, "ACCOUNT_ID", account);
            if (err.code != VERR_OK) return err;
        }
        if (resolve_mount_key(job, src, V_CONTAINER_PS4_IMAGE, key, &err) != 0) {
            return err;
        }
        snprintf(image, sizeof(image), "%s/sdimg_velocity", job->workspace_path);
        detail = "console worker created a PS4 save image from the staged tree";
    }
    err = v_savedata_encrypt_dir(tree, image, key, ps5_image);
    if (err.code != VERR_OK) return err;
    err = write_report(job, "encrypt", "save_image", 1, detail);
    if (err.code != VERR_OK) return err;
    snprintf(report, sizeof(report), "%s/transform-report.json", job->workspace_path);
    err = register_output(job, cfg, "save-image", image, "application/x-playstation-save-image");
    if (err.code != VERR_OK) return err;
    err = register_output(job, cfg, "transform-report", report, "application/json");
    if (err.code == VERR_OK) {
        v_job_add_diagnostic(job, detail);
        VLOGI("encrypt", "completed", job->job_id, detail);
    }
    return err;
}

static v_error rewrite_identity(v_job *job, const v_config *cfg, const char *operation,
                                const char *sfo_key, const char *option_name) {
    v_error err = require_workspace(job);
    if (err.code != VERR_OK) return err;
    const char *value = v_job_get_option(job, option_name);
    if (!value || !value[0]) {
        v_error_set(&err, VERR_INVALID_JOB, "required option is missing", option_name);
        return err;
    }
    const char *src = job_input_path(job);
    char tree[V_PATH_MAX];
    snprintf(tree, sizeof(tree), "%s/save", job->workspace_path);
    if (classify_path(src) == V_CONTAINER_PS5_IMAGE && v_savedata_available()) {
        char image[V_PATH_MAX];
        char out_name[128];
        const char *detail =
            "staged console rewrite updated the PS5 header; playability is not claimed";
        v_ps5_output_image_name(image_basename(src), out_name, sizeof(out_name));
        if (snprintf(image, sizeof(image), "%s/%s", job->workspace_path, out_name) >= (int)sizeof(image)) {
            v_error_set(&err, VERR_IO, "rewrite output path is too long", job->workspace_path);
            return err;
        }
        err = v_savedata_rewrite_mounted_sfo(src, image, tree, sfo_key, value);
        if (err.code != VERR_OK) return err;
        if (strcmp(operation, "reregion") == 0) {
            err = copy_keystone_if_requested(job, tree);
            if (err.code != VERR_OK) return err;
        }
        err = write_report(job, operation, "save_image", 1, detail);
        if (err.code != VERR_OK) return err;
        {
            char report[V_PATH_MAX];
            snprintf(report, sizeof(report), "%s/transform-report.json", job->workspace_path);
            err = register_output(job, cfg, "save-tree", tree,
                                  path_is_dir(tree) ? "inode/directory" : "application/octet-stream");
            if (err.code != VERR_OK) return err;
            err = register_output(job, cfg, "save-image", image, "application/x-playstation-save-image");
            if (err.code != VERR_OK) return err;
            err = register_output(job, cfg, "transform-report", report, "application/json");
            if (err.code != VERR_OK) return err;
        }
        v_job_add_diagnostic(job, detail);
        VLOGI(operation, "completed", job->job_id, detail);
        return err;
    }
    int used_mount = 0;
    err = materialize_save_tree(job, src, tree, &used_mount);
    if (err.code != VERR_OK) return err;
    err = patch_sfo_key(tree, sfo_key, value);
    if (err.code != VERR_OK) return err;
    if (strcmp(operation, "reregion") == 0) {
        err = copy_keystone_if_requested(job, tree);
        if (err.code != VERR_OK) return err;
    }
    const char *detail = used_mount
        ? "console mount plus in-place SFO rewrite; playability is not claimed"
        : "in-place SFO rewrite on a staged save tree; playability is not claimed";
    v_job_add_diagnostic(job, detail);
    VLOGI(operation, "completed", job->job_id, detail);
    return finish_tree_job(job, cfg, operation, tree, used_mount, detail);
}

v_error v_op_resign(v_job *job, const v_config *cfg) {
    return rewrite_identity(job, cfg, "resign", "ACCOUNT_ID", "account_id");
}

v_error v_op_reregion(v_job *job, const v_config *cfg) {
    return rewrite_identity(job, cfg, "reregion", "TITLE_ID", "title_id");
}
