#include "velocity/savedata.h"
#include "velocity/fsutil.h"
#include "velocity/ps5_image.h"
#include "velocity/ps5_priv.h"
#include "velocity/sfo.h"
#include "velocity/classify.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>

#ifdef VELOCITY_PLATFORM_PS5_BUILD

/*
 * Console save mount wrappers. Declarations match the public payload SDK
 * exports and publicly described call shapes. This file is Velocity-owned
 * and does not include upstream save-tool sources.
 */
/* The console sceFsInitMountSaveDataOpt writes a flag at offset 0 and a
 * budget id pointer at offset 8. The padding keeps that pointer aligned. */
typedef struct {
    uint8_t reserved;
    uint8_t pad[7];
    char *budgetid;
} v_mount_opt;

typedef struct {
    uint8_t dummy;
} v_umount_opt;

typedef struct {
    int block_size;
    uint8_t flags[2];
} v_create_opt;

int sceFsInitMountSaveDataOpt(v_mount_opt *opt);
int sceFsMountSaveData(v_mount_opt *opt, const char *path, const char *mount, uint8_t *key);
int sceFsInitUmountSaveDataOpt(v_umount_opt *opt);
int sceFsUmountSaveData(v_umount_opt *opt, const char *mount, int handle, int ignore);
int sceFsInitCreatePfsSaveDataOpt(v_create_opt *opt);
int sceFsInitCreatePprPfsSaveDataOpt(v_create_opt *opt);
int sceFsCreatePfsSaveDataImage(v_create_opt *opt, const char *path, int x, uint64_t size, uint8_t *key);
int sceFsCreatePprPfsSaveDataImage(v_create_opt *opt, const char *path, int x, uint64_t size, uint8_t *key);

int v_savedata_available(void) { return 1; }

static int path_is_reg(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int image_kind(const char *path) {
    uint8_t head[64];
    FILE *f;
    size_t n;
    struct stat st;
    if (!path_is_reg(path)) return V_CONTAINER_UNKNOWN;
    f = fopen(path, "rb");
    if (!f) return V_CONTAINER_UNKNOWN;
    n = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (stat(path, &st) != 0) return V_CONTAINER_UNKNOWN;
    return v_classify_file_header(path, head, n, (uint64_t)st.st_size);
}

static int ensure_mount_dirs(v_error *err) {
    if (mkdir("/data/velocity", 0700) != 0 && errno != EEXIST) {
        v_error_set(err, VERR_IO, "cannot create /data/velocity", NULL);
        return -1;
    }
    if (mkdir("/data/save_files", 0700) != 0 && errno != EEXIST) {
        v_error_set(err, VERR_IO, "cannot create /data/save_files", NULL);
        return -1;
    }
    if (mkdir("/data/mount_sd", 0700) != 0 && errno != EEXIST) {
        v_error_set(err, VERR_IO, "cannot create save mount point", "/data/mount_sd");
        return -1;
    }
    return 0;
}

static int image_base_ok(const char *path, char *base, size_t base_sz) {
    const char *slash;
    if (!path || !base || base_sz < 2) return -1;
    slash = strrchr(path, '/');
    slash = slash ? slash + 1 : path;
    if (!slash[0] || strchr(slash, '/') || strstr(slash, "..") != NULL) return -1;
    if (strlen(slash) + 1 > base_sz) return -1;
    snprintf(base, base_sz, "%s", slash);
    return 0;
}

/* The mount call accepts images under /data. Decrypt always mounts a copy so
 * the catalog file stays untouched. Encrypt mounts in place when the image is
 * already under /data, and otherwise copies it there and writes it back. */
static int prepare_mount_source(const char *image_path, int writeback, v_save_mount *mount,
                                const char **mount_src, v_error *err) {
    char base[160];
    int skipped = 0;
    int need_copy;
    *mount_src = image_path;
    need_copy = !writeback || strncmp(image_path, "/data/", 6) != 0;
    if (!need_copy) return 0;
    if (image_base_ok(image_path, base, sizeof(base)) != 0 ||
        snprintf(mount->stage_copy, sizeof(mount->stage_copy), "/data/save_files/velocity-%s", base) >=
            (int)sizeof(mount->stage_copy)) {
        v_error_set(err, VERR_IO, "save image name cannot be staged under /data", image_path);
        return -1;
    }
    if (strcmp(image_path, mount->stage_copy) == 0) {
        mount->stage_copy[0] = '\0';
        return 0;
    }
    if (v_copy_path(image_path, mount->stage_copy, &skipped) != 0) {
        mount->stage_copy[0] = '\0';
        v_error_set(err, VERR_IO, "failed to copy save image under /data/save_files", image_path);
        return -1;
    }
    chmod(mount->stage_copy, 0755);
    *mount_src = mount->stage_copy;
    if (writeback) {
        snprintf(mount->restore_to, sizeof(mount->restore_to), "%s", image_path);
    }
    return 0;
}

static void discard_stage(v_save_mount *mount) {
    if (!mount) return;
    if (mount->stage_copy[0]) unlink(mount->stage_copy);
    mount->stage_copy[0] = '\0';
    mount->restore_to[0] = '\0';
}

/* Unmount the PFS and leave the staged image in place so a header write can
 * still target the /data copy. */
static v_error unmount_pfs(v_save_mount *mount) {
    v_error err;
    v_umount_opt opt;
    int rc;
    v_ps5_priv_state priv;
    int elevated;
    v_error_clear(&err);
    if (!mount || !mount->mounted) return err;
    elevated = v_ps5_priv_begin(&priv, NULL, 0) == 0;
    memset(&opt, 0, sizeof(opt));
    sceFsInitUmountSaveDataOpt(&opt);
    rc = sceFsUmountSaveData(&opt, mount->mount_point, 0, 0);
    if (elevated) v_ps5_priv_end(&priv);
    mount->mounted = 0;
    if (rc < 0) {
        char detail[96];
        snprintf(detail, sizeof(detail), "unmount rc=%d", rc);
        v_error_set(&err, VERR_IO, "sceFsUmountSaveData failed", detail);
    }
    return err;
}

/* Copy a staged image back when encrypt asked for writeback, then remove it.
 * Decrypt leaves restore_to empty, so this only deletes the copy. */
static v_error publish_stage(v_save_mount *mount) {
    v_error err;
    v_error_clear(&err);
    if (!mount) return err;
    if (mount->stage_copy[0] && mount->restore_to[0]) {
        int skipped = 0;
        if (v_copy_path(mount->stage_copy, mount->restore_to, &skipped) != 0) {
            v_error_set(&err, VERR_IO, "failed to copy the mounted image back", mount->restore_to);
            return err;
        }
    }
    if (mount->stage_copy[0]) unlink(mount->stage_copy);
    mount->stage_copy[0] = '\0';
    mount->restore_to[0] = '\0';
    return err;
}

static v_error mount_prepared(const char *mount_src, uint8_t *key, v_save_mount *mount) {
    v_error err;
    v_mount_opt opt;
    int rc;
    v_ps5_priv_state priv;
    char priv_why[96];
    void (*prev_pipe)(int);
    v_error_clear(&err);
    priv_why[0] = '\0';
    if (v_ps5_priv_begin(&priv, priv_why, sizeof(priv_why)) != 0) {
        discard_stage(mount);
        v_error_set(&err, VERR_IO, "privilege elevation failed before save mount",
                    priv_why[0] ? priv_why : NULL);
        return err;
    }
    memset(&opt, 0, sizeof(opt));
    rc = sceFsInitMountSaveDataOpt(&opt);
    if (rc != 0) {
        char detail[96];
        snprintf(detail, sizeof(detail), "init rc=%d", rc);
        v_ps5_priv_end(&priv);
        discard_stage(mount);
        v_error_set(&err, VERR_IO, "sceFsInitMountSaveDataOpt failed", detail);
        return err;
    }
    opt.budgetid = "system";
    /* A mount whose source is still outside /data can raise SIGPIPE. */
    prev_pipe = signal(SIGPIPE, SIG_DFL);
    rc = sceFsMountSaveData(&opt, mount_src, mount->mount_point, key);
    signal(SIGPIPE, prev_pipe);
    v_ps5_priv_end(&priv);
    /* The return is a mount handle. Zero and positive values are mounted. */
    if (rc < 0) {
        char detail[96];
        snprintf(detail, sizeof(detail), "mount rc=%d", rc);
        discard_stage(mount);
        v_error_set(&err, VERR_IO, "sceFsMountSaveData failed", detail);
        return err;
    }
    mount->handle = rc;
    mount->mounted = 1;
    return err;
}

static v_error mount_image(const char *image_path, uint8_t *key, v_save_mount *mount, int writeback) {
    v_error err;
    const char *mount_src;
    v_error_clear(&err);
    memset(mount, 0, sizeof(*mount));
    snprintf(mount->mount_point, sizeof(mount->mount_point), "/data/mount_sd");
    if (ensure_mount_dirs(&err) != 0) return err;
    if (prepare_mount_source(image_path, writeback, mount, &mount_src, &err) != 0) return err;
    return mount_prepared(mount_src, key, mount);
}

static int recover_ps5_key(const char *image_path, const uint8_t *caller_key, uint8_t key[32], v_error *err) {
    uint8_t sealed[V_PS5_SEALED_KEY_BYTES];
    memset(key, 0, 32);
    if (caller_key && !v_ps5_key_is_zero(caller_key)) {
        memcpy(key, caller_key, 32);
        return 0;
    }
    if (v_ps5_read_sealed_key(image_path, sealed) != 0) {
        v_error_set(err, VERR_IO, "PS5 sealed save key was not found in the image", image_path);
        return -1;
    }
    {
        char why[160];
        why[0] = '\0';
        if (v_ps5_unwrap_sealed_key_reason(sealed, key, why, sizeof(why)) != 0) {
            v_error_set(err, VERR_IO, "PS5 sealed save key unwrap failed", why[0] ? why : image_path);
            return -1;
        }
    }
    return 0;
}

static int write_real_sfo(const char *out_dir, const uint8_t *sfo, size_t sfo_len) {
    char sce[1024];
    char path[1024];
    snprintf(sce, sizeof(sce), "%s/sce_sys", out_dir);
    if (mkdir(sce, 0700) != 0 && errno != EEXIST) return -1;
    snprintf(path, sizeof(path), "%s/sce_sys/param.sfo", out_dir);
    if (v_ps5_write_bytes(path, sfo, sfo_len) != 0) return -1;
    snprintf(path, sizeof(path), "%s/PARAM.SFO", out_dir);
    return v_ps5_write_bytes(path, sfo, sfo_len);
}

static int write_sidecars(const char *image_path, const char *out_dir, const uint8_t key[32],
                          const uint8_t *sfo, size_t sfo_len, const v_ps5_geometry *ownership_src) {
    char path[1024];
    v_ps5_geometry geometry;
    struct stat st;
    int skipped = 0;
    char size_text[32];
    if (stat(image_path, &st) != 0) return -1;
    snprintf(path, sizeof(path), "%s/PS5IMAGE", out_dir);
    if (v_copy_path(image_path, path, &skipped) != 0) return -1;
    snprintf(path, sizeof(path), "%s/PS5KEY", out_dir);
    if (v_ps5_write_bytes(path, key, 32) != 0) return -1;
    snprintf(size_text, sizeof(size_text), "%zu\n", sfo_len);
    snprintf(path, sizeof(path), "%s/PS5PARAM_SIZE", out_dir);
    if (v_ps5_write_bytes(path, (const uint8_t *)size_text, strlen(size_text)) != 0) return -1;
    if (v_ps5_geometry_from_image(image_path, &geometry) != 0) {
        memset(&geometry, 0, sizeof(geometry));
        geometry.schema_version = 1;
        snprintf(geometry.platform, sizeof(geometry.platform), "PS5");
        geometry.pfs_version = 2;
        geometry.block_size_bytes = 65536;
        geometry.original_image_size_bytes = (uint64_t)st.st_size;
        if (geometry.original_image_size_bytes % 65536ull == 0) {
            geometry.block_count = geometry.original_image_size_bytes / 65536ull;
        }
        geometry.mode_raw = 13;
        geometry.backup_header_count = 1;
        geometry.has_fs_ext = 1;
    }
    /* Keep PFS fields from the image header. SFO only supplies metadata and
     * the nested sfo block counts; do not overwrite logical block_count. */
    (void)v_ps5_geometry_fill_sfo_meta(sfo, sfo_len, &geometry);
    {
        const char *base = strrchr(image_path, '/');
        base = base ? base + 1 : image_path;
        if (base[0] && !strchr(base, '/') && strstr(base, "..") == NULL &&
            strlen(base) < sizeof(geometry.encrypted_name)) {
            snprintf(geometry.encrypted_name, sizeof(geometry.encrypted_name), "%s", base);
            snprintf(geometry.original_image_name, sizeof(geometry.original_image_name), "%s", base);
        }
    }
    if (!geometry.has_fs_ext) geometry.has_fs_ext = 1;
    if (ownership_src && ownership_src->ownership_count) {
        geometry.ownership_count = ownership_src->ownership_count;
        memcpy(geometry.ownership, ownership_src->ownership,
               (size_t)ownership_src->ownership_count * sizeof(geometry.ownership[0]));
    } else {
        (void)v_ps5_geometry_collect_ownership(out_dir, &geometry);
    }
    snprintf(path, sizeof(path), "%s/chives.json", out_dir);
    return v_ps5_geometry_write(path, &geometry);
}

static int copy_tree_into_mount(const char *src_dir, const char *mount_point) {
    DIR *d = opendir(src_dir);
    struct dirent *de;
    int skipped = 0;
    if (!d) return -1;
    while ((de = readdir(d)) != NULL) {
        char src[1024];
        char dst[1024];
        struct stat st;
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (v_ps5_sidecar_name(de->d_name)) continue;
        snprintf(src, sizeof(src), "%s/%s", src_dir, de->d_name);
        snprintf(dst, sizeof(dst), "%s/%s", mount_point, de->d_name);
        if (lstat(src, &st) != 0 || S_ISLNK(st.st_mode)) continue;
        if (v_copy_path(src, dst, &skipped) != 0) {
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return 0;
}

static int sfo_bytes_real(const uint8_t *sfo, size_t len) {
    return sfo && len >= 20 && memcmp(sfo, "\x00PSF", 4) == 0;
}

static void param_fail_detail(char *dst, size_t dst_sz, const char *why, const char *path) {
    const char *region = (path && v_ps5_param_region_starts_blank(path)) ? "blank" : "nonzero";
    snprintf(dst, dst_sz, "%s; header region starts %s",
             (why && why[0]) ? why : (path ? path : "param read failed"), region);
}

static int param_read_paths(const char *staged, const char *original, uint8_t *sfo, size_t cap,
                            size_t *len, char *why, size_t why_sz, int *unsupported) {
    int unsup = 0;
    int unsup2 = 0;
    char why2[240];
    if (unsupported) *unsupported = 0;
    if (why && why_sz) why[0] = '\0';
    if (v_ps5_param_read_sfo_status(staged, sfo, cap, len, why, why_sz, &unsup) == 0 &&
        sfo_bytes_real(sfo, *len)) {
        return 0;
    }
    if (original && staged && strcmp(original, staged) != 0) {
        why2[0] = '\0';
        if (v_ps5_param_read_sfo_status(original, sfo, cap, len, why2, sizeof(why2), &unsup2) == 0 &&
            sfo_bytes_real(sfo, *len)) {
            if (why && why_sz) why[0] = '\0';
            return 0;
        }
        if (unsup2) unsup = 1;
        if (why && why_sz && why2[0]) {
            size_t used = why[0] ? strlen(why) : 0;
            if (used == 0) {
                snprintf(why, why_sz, "%s", why2);
            } else if (used + 12 < why_sz) {
                snprintf(why + used, why_sz - used, "; original %s", why2);
            }
        }
    }
    if (unsupported) *unsupported = unsup;
    return -1;
}

static int mounted_sfo_path(const char *mount_point, char *path, size_t path_sz) {
    if (!mount_point || !path || path_sz < 16) return -1;
    snprintf(path, path_sz, "%s/sce_sys/param.sfo", mount_point);
    if (path_is_reg(path)) return 0;
    snprintf(path, path_sz, "%s/PARAM.SFO", mount_point);
    return path_is_reg(path) ? 0 : -1;
}

static int read_mounted_real_sfo(const char *mount_point, uint8_t *sfo, size_t cap, size_t *len) {
    char path[1024];
    uint8_t *buf = NULL;
    size_t n = 0;
    if (mounted_sfo_path(mount_point, path, sizeof(path)) != 0) return -1;
    if (v_ps5_read_bytes(path, &buf, &n, cap) != 0) return -1;
    if (!sfo_bytes_real(buf, n)) {
        free(buf);
        return -1;
    }
    memcpy(sfo, buf, n);
    *len = n;
    free(buf);
    return 0;
}

static int patch_mounted_sfo(const char *path, const char *key, const char *value) {
    uint8_t *buf = NULL;
    size_t len = 0;
    int rc;
    if (v_ps5_read_bytes(path, &buf, &len, V_PS5_PARAM_BYTES) != 0) return -1;
    if (!sfo_bytes_real(buf, len)) {
        free(buf);
        return -1;
    }
    if (strcmp(key, "ACCOUNT_ID") == 0) rc = v_sfo_patch_account_id(buf, len, value);
    else rc = v_sfo_patch_value(buf, len, key, value);
    if (rc != 0 || v_ps5_write_bytes(path, buf, len) != 0) {
        free(buf);
        return -1;
    }
    free(buf);
    return 0;
}

static void abort_encrypt_output(v_save_mount *mount, const char *image_path, const char *original) {
    if (mount && mount->mounted) unmount_pfs(mount);
    discard_stage(mount);
    if (image_path && original && strcmp(image_path, original) != 0) unlink(image_path);
}

v_error v_savedata_decrypt_image(const char *image_path, const char *out_dir,
                                 const uint8_t *key, v_save_mount *mount) {
    v_error err;
    uint8_t mount_key[32];
    uint8_t sfo[V_PS5_PARAM_BYTES];
    size_t sfo_len = 0;
    int skipped = 0;
    int ps5;
    const char *mount_src = image_path;
    v_error_clear(&err);
    if (!image_path || !out_dir || !mount) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "decrypt mount args are null", NULL);
        return err;
    }
    memset(mount, 0, sizeof(*mount));
    snprintf(mount->mount_point, sizeof(mount->mount_point), "/data/mount_sd");
    if (ensure_mount_dirs(&err) != 0) return err;
    if (prepare_mount_source(image_path, 0, mount, &mount_src, &err) != 0) return err;
    ps5 = image_kind(mount_src) == V_CONTAINER_PS5_IMAGE;
    int header_block = 0;
    char why[240];
    char detail[256];
    int unsupported = 0;
    why[0] = '\0';
    if (ps5) {
        if (recover_ps5_key(mount_src, key, mount_key, &err) != 0) {
            discard_stage(mount);
            return err;
        }
        /* Prefer the protected header on the /data copy, then the original
         * path. Errno 45 means this image has no protected param block. */
        if (param_read_paths(mount_src, image_path, sfo, sizeof(sfo), &sfo_len, why, sizeof(why),
                             &unsupported) == 0) {
            header_block = 1;
        } else if (!unsupported) {
            discard_stage(mount);
            param_fail_detail(detail, sizeof(detail), why, mount_src);
            v_error_set(&err, VERR_IO, "real PS5 param.sfo could not be read from the staged image",
                        detail);
            return err;
        }
    } else {
        memset(mount_key, 0, sizeof(mount_key));
        if (key) memcpy(mount_key, key, 32);
        if (v_ps5_key_is_zero(mount_key)) {
            discard_stage(mount);
            v_error_set(&err, VERR_INVALID_JOB, "PS4 saves need a matching .bin key", image_path);
            return err;
        }
    }
    err = mount_prepared(mount_src, mount_key, mount);
    if (err.code != VERR_OK) return err;
    if (ps5 && !header_block) {
        if (read_mounted_real_sfo(mount->mount_point, sfo, sizeof(sfo), &sfo_len) != 0) {
            v_savedata_unmount(mount);
            param_fail_detail(detail, sizeof(detail), why[0] ? why : "mounted param.sfo is not a real SFO",
                              mount_src);
            v_error_set(&err, VERR_IO, "real PS5 param.sfo could not be read from the staged image",
                        detail);
            return err;
        }
    }
    if (mkdir(out_dir, 0700) != 0 && errno != EEXIST) {
        v_savedata_unmount(mount);
        v_error_set(&err, VERR_IO, "cannot create decrypt output", out_dir);
        return err;
    }
    {
        v_ps5_geometry ownership = {0};
        if (ps5) {
            /* Capture mount ownership before unmount so chives.json matches
             * the live save modes recorded from the same mount. */
            (void)v_ps5_geometry_collect_ownership(mount->mount_point, &ownership);
        }
        if (v_copy_path(mount->mount_point, out_dir, &skipped) != 0) {
            v_savedata_unmount(mount);
            v_error_set(&err, VERR_IO, "failed to copy mounted save", out_dir);
            return err;
        }
        err = v_savedata_unmount(mount);
        if (err.code != VERR_OK) return err;
        if (ps5) {
            if (write_real_sfo(out_dir, sfo, sfo_len) != 0 ||
                write_sidecars(image_path, out_dir, mount_key, sfo, sfo_len, &ownership) != 0) {
                v_error_set(&err, VERR_IO, "failed to write decrypted PS5 sidecars", out_dir);
                return err;
            }
        }
    }
    return err;
}

static v_error encrypt_ps5_roundtrip(const char *src_dir, const char *image_path, const uint8_t *key) {
    v_error err;
    v_ps5_encrypt_plan plan;
    uint8_t mount_key[32];
    uint8_t *sfo = NULL;
    size_t sfo_len = 0;
    char sfo_path[1024];
    char account[32];
    v_save_mount mount;
    struct stat st;
    int skipped = 0;
    err = v_ps5_plan_encrypt(src_dir, NULL, &plan);
    if (err.code != VERR_OK) return err;
    memset(mount_key, 0, sizeof(mount_key));
    if (key && !v_ps5_key_is_zero(key)) {
        memcpy(mount_key, key, 32);
    } else if (v_ps5_load_rebuild_key(src_dir, plan.original_image, NULL, mount_key, &err) != 0) {
        return err;
    }
    if (v_ps5_key_is_zero(mount_key)) {
        v_error_set(&err, VERR_INVALID_JOB, "PS5 rebuild refused a zero key", src_dir);
        return err;
    }
    if (v_copy_path(plan.original_image, image_path, &skipped) != 0) {
        v_error_set(&err, VERR_IO, "failed to copy the original PS5 image", plan.original_image);
        return err;
    }
    err = mount_image(image_path, mount_key, &mount, 1);
    if (err.code != VERR_OK) {
        if (strcmp(image_path, plan.original_image) != 0) unlink(image_path);
        return err;
    }
    if (copy_tree_into_mount(src_dir, mount.mount_point) != 0) {
        abort_encrypt_output(&mount, image_path, plan.original_image);
        v_error_set(&err, VERR_IO, "failed to write files into the original save image", src_dir);
        return err;
    }
    err = unmount_pfs(&mount);
    if (err.code != VERR_OK) {
        abort_encrypt_output(&mount, image_path, plan.original_image);
        return err;
    }
    snprintf(sfo_path, sizeof(sfo_path), "%s/sce_sys/param.sfo", src_dir);
    if (!path_is_reg(sfo_path)) {
        snprintf(sfo_path, sizeof(sfo_path), "%s/PARAM.SFO", src_dir);
    }
    if (v_ps5_read_bytes(sfo_path, &sfo, &sfo_len, V_PS5_PARAM_BYTES) != 0 ||
        !sfo_bytes_real(sfo, sfo_len)) {
        free(sfo);
        abort_encrypt_output(&mount, image_path, plan.original_image);
        v_error_set(&err, VERR_IO, "real PARAM.SFO is missing from the open tree", sfo_path);
        return err;
    }
    {
        const char *header_path = mount.stage_copy[0] ? mount.stage_copy : image_path;
        int unsupported = 0;
        if (v_ps5_param_write_sfo_status(header_path, sfo, sfo_len, &unsupported) != 0) {
            if (unsupported && sfo_bytes_real(sfo, sfo_len)) {
                /* This image keeps param.sfo as a file. The tree copy already
                 * wrote that file before unmount. */
            } else {
                free(sfo);
                abort_encrypt_output(&mount, image_path, plan.original_image);
                v_error_set(&err, VERR_IO, "failed to write real PS5 param metadata", header_path);
                return err;
            }
        } else if (v_ps5_sfo_account_id(sfo, sfo_len, account, sizeof(account)) == 0) {
            uint8_t check[V_PS5_PARAM_BYTES];
            size_t check_len = 0;
            char got[32];
            if (v_ps5_param_read_sfo(header_path, check, sizeof(check), &check_len) != 0 ||
                v_ps5_sfo_account_id(check, check_len, got, sizeof(got)) != 0 ||
                strcmp(account, got) != 0) {
                free(sfo);
                abort_encrypt_output(&mount, image_path, plan.original_image);
                v_error_set(&err, VERR_VALIDATION_FAILED, "ACCOUNT_ID in the rebuilt image did not match",
                            account);
                return err;
            }
        }
    }
    free(sfo);
    err = publish_stage(&mount);
    if (err.code != VERR_OK) {
        if (strcmp(image_path, plan.original_image) != 0) unlink(image_path);
        return err;
    }
    if (stat(image_path, &st) != 0 || (uint64_t)st.st_size != plan.output_size_bytes) {
        if (strcmp(image_path, plan.original_image) != 0) unlink(image_path);
        v_error_set(&err, VERR_IO, "rebuilt image size does not match the original image", image_path);
        return err;
    }
    return err;
}

v_error v_savedata_encrypt_dir(const char *src_dir, const char *image_path,
                               const uint8_t *key, int ps5_image) {
    v_error err;
    v_error_clear(&err);
    if (!src_dir || !image_path) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "encrypt args are null", NULL);
        return err;
    }
    if (ps5_image) {
        return encrypt_ps5_roundtrip(src_dir, image_path, key);
    }
    if (!key || v_ps5_key_is_zero(key)) {
        v_error_set(&err, VERR_INVALID_JOB, "PS4 encrypt needs a matching .bin key", src_dir);
        return err;
    }
    {
        uint64_t size = 32ull * 1024ull * 1024ull;
        v_create_opt opt;
        v_save_mount mount;
        int skipped = 0;
        v_ps5_priv_state priv;
        char priv_why[96];
        int create_rc;
        memset(&opt, 0, sizeof(opt));
        priv_why[0] = '\0';
        if (v_ps5_priv_begin(&priv, priv_why, sizeof(priv_why)) != 0) {
            v_error_set(&err, VERR_IO, "privilege elevation failed before save image create",
                        priv_why[0] ? priv_why : NULL);
            return err;
        }
        if (sceFsInitCreatePfsSaveDataOpt(&opt) != 0) {
            v_ps5_priv_end(&priv);
            v_error_set(&err, VERR_IO, "save image option init failed", image_path);
            return err;
        }
        create_rc = sceFsCreatePfsSaveDataImage(&opt, image_path, 1, size, (uint8_t *)key);
        v_ps5_priv_end(&priv);
        if (create_rc != 0) {
            v_error_set(&err, VERR_IO, "save image create failed", image_path);
            return err;
        }
        err = mount_image(image_path, (uint8_t *)key, &mount, 1);
        if (err.code != VERR_OK) return err;
        if (v_copy_path(src_dir, mount.mount_point, &skipped) != 0) {
            v_savedata_unmount(&mount);
            v_error_set(&err, VERR_IO, "failed to write files into save image", src_dir);
            return err;
        }
        return v_savedata_unmount(&mount);
    }
}

v_error v_savedata_rewrite_mounted_sfo(const char *image_path, const char *out_image,
                                       const char *out_tree, const char *sfo_key,
                                       const char *sfo_value) {
    v_error err;
    v_save_mount mount;
    const char *mount_src = image_path;
    uint8_t mount_key[32];
    uint8_t *sfo = NULL;
    size_t sfo_len = 0;
    char why[240];
    char detail[256];
    char mounted_sfo[1024];
    int skipped = 0;
    int unsupported = 0;
    int header_block = 0;
    v_error_clear(&err);
    if (!image_path || !out_image || !sfo_key || !sfo_value || !sfo_key[0] || !sfo_value[0]) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "rewrite args are incomplete", NULL);
        return err;
    }
    if (strcmp(image_path, out_image) == 0) {
        v_error_set(&err, VERR_INVALID_JOB, "rewrite output must be a separate image", image_path);
        return err;
    }
    memset(&mount, 0, sizeof(mount));
    snprintf(mount.mount_point, sizeof(mount.mount_point), "/data/mount_sd");
    if (ensure_mount_dirs(&err) != 0) return err;
    if (prepare_mount_source(image_path, 0, &mount, &mount_src, &err) != 0) return err;
    if (recover_ps5_key(mount_src, NULL, mount_key, &err) != 0) {
        discard_stage(&mount);
        return err;
    }
    why[0] = '\0';
    sfo = (uint8_t *)malloc(V_PS5_PARAM_BYTES);
    if (!sfo) {
        discard_stage(&mount);
        v_error_set(&err, VERR_IO, "rewrite buffer alloc failed", NULL);
        return err;
    }
    if (param_read_paths(mount_src, image_path, sfo, V_PS5_PARAM_BYTES, &sfo_len, why, sizeof(why),
                         &unsupported) == 0) {
        header_block = 1;
    } else if (!unsupported) {
        free(sfo);
        discard_stage(&mount);
        param_fail_detail(detail, sizeof(detail), why, mount_src);
        v_error_set(&err, VERR_IO, "real PS5 param.sfo could not be read from the staged image",
                    detail);
        return err;
    }
    err = mount_prepared(mount_src, mount_key, &mount);
    if (err.code != VERR_OK) {
        free(sfo);
        return err;
    }
    if (header_block) {
        snprintf(mounted_sfo, sizeof(mounted_sfo), "%s/sce_sys/param.sfo", mount.mount_point);
        if (v_ps5_write_bytes(mounted_sfo, sfo, sfo_len) != 0) {
            free(sfo);
            v_savedata_unmount(&mount);
            v_error_set(&err, VERR_IO, "failed to install real PS5 param.sfo into the mount", mounted_sfo);
            return err;
        }
    } else if (mounted_sfo_path(mount.mount_point, mounted_sfo, sizeof(mounted_sfo)) != 0 ||
               read_mounted_real_sfo(mount.mount_point, sfo, V_PS5_PARAM_BYTES, &sfo_len) != 0) {
        free(sfo);
        v_savedata_unmount(&mount);
        param_fail_detail(detail, sizeof(detail), why[0] ? why : "mounted param.sfo is not a real SFO",
                          mount_src);
        v_error_set(&err, VERR_IO, "real PS5 param.sfo could not be read from the staged image",
                    detail);
        return err;
    }
    free(sfo);
    sfo = NULL;
    if (patch_mounted_sfo(mounted_sfo, sfo_key, sfo_value) != 0) {
        v_savedata_unmount(&mount);
        v_error_set(&err, VERR_VALIDATION_FAILED, "SFO value does not fit the existing field", sfo_key);
        return err;
    }
    if (out_tree && out_tree[0] && v_copy_path(mount.mount_point, out_tree, &skipped) != 0) {
        v_savedata_unmount(&mount);
        v_error_set(&err, VERR_IO, "failed to copy the rewritten save", out_tree);
        return err;
    }
    if (v_ps5_read_bytes(mounted_sfo, &sfo, &sfo_len, V_PS5_PARAM_BYTES) != 0 ||
        !sfo_bytes_real(sfo, sfo_len)) {
        free(sfo);
        v_savedata_unmount(&mount);
        v_error_set(&err, VERR_IO, "failed to read the patched param.sfo back", mounted_sfo);
        return err;
    }
    err = unmount_pfs(&mount);
    if (err.code != VERR_OK) {
        free(sfo);
        discard_stage(&mount);
        return err;
    }
    if (header_block) {
        unsupported = 0;
        if (v_ps5_param_write_sfo_status(mount_src, sfo, sfo_len, &unsupported) != 0) {
            if (!(unsupported && sfo_bytes_real(sfo, sfo_len))) {
                free(sfo);
                discard_stage(&mount);
                v_error_set(&err, VERR_IO, "failed to write the patched PS5 param.sfo into the image header",
                            mount_src);
                return err;
            }
        }
    }
    free(sfo);
    if (v_copy_path(mount_src, out_image, &skipped) != 0) {
        discard_stage(&mount);
        unlink(out_image);
        v_error_set(&err, VERR_IO, "failed to copy the rewritten image", out_image);
        return err;
    }
    discard_stage(&mount);
    return err;
}

v_error v_savedata_unmount(v_save_mount *mount) {
    v_error err = unmount_pfs(mount);
    if (err.code != VERR_OK) return err;
    return publish_stage(mount);
}

#else

int v_savedata_available(void) { return 0; }

v_error v_savedata_decrypt_image(const char *image_path, const char *out_dir,
                                 const uint8_t *key, v_save_mount *mount) {
    (void)out_dir; (void)key; (void)mount;
    v_error err; v_error_clear(&err);
    v_error_set(&err, VERR_NOT_IMPLEMENTED,
                "encrypted save decrypt requires the console worker",
                image_path);
    return err;
}

v_error v_savedata_encrypt_dir(const char *src_dir, const char *image_path,
                               const uint8_t *key, int ps5_image) {
    v_error err;
    (void)key;
    v_error_clear(&err);
    if (ps5_image) {
        v_ps5_encrypt_plan plan;
        err = v_ps5_plan_encrypt(src_dir, NULL, &plan);
        if (err.code != VERR_OK) return err;
    }
    v_error_set(&err, VERR_NOT_IMPLEMENTED,
                "save encrypt requires the console worker",
                image_path);
    return err;
}

v_error v_savedata_rewrite_mounted_sfo(const char *image_path, const char *out_image,
                                       const char *out_tree, const char *sfo_key,
                                       const char *sfo_value) {
    v_error err;
    (void)out_image;
    (void)out_tree;
    (void)sfo_key;
    (void)sfo_value;
    v_error_clear(&err);
    v_error_set(&err, VERR_NOT_IMPLEMENTED,
                "encrypted save rewrite requires the console worker",
                image_path);
    return err;
}

v_error v_savedata_unmount(v_save_mount *mount) {
    v_error err; v_error_clear(&err);
    if (mount) mount->mounted = 0;
    return err;
}

#endif
