#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/jobs.h"
#include "velocity_savemgr/path.h"
#include "velocity_savemgr/session.h"

#include "velocity/classify.h"
#include "velocity/sfo.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define DETECT_MAX_DEPTH 6
#define IMAGE_SFO_SCAN_BYTES 65536
#define SFO_MAX_BYTES (1024 * 1024)

static int ensure_dir(const char *path) {
    if (!path || !path[0]) {
        return -1;
    }
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int path_is_dir(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int path_is_reg(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int read_prefix(const char *path, uint8_t *buf, size_t cap, size_t *out_len, uint64_t *size_out) {
    FILE *f;
    struct stat st;
    size_t n;
    if (!path || !buf || !out_len) {
        return -1;
    }
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        return -1;
    }
    if (size_out) {
        *size_out = (uint64_t)st.st_size;
    }
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    n = fread(buf, 1, cap, f);
    fclose(f);
    *out_len = n;
    return 0;
}

static void hex_prefix(const uint8_t *bytes, size_t len, char *out, size_t out_sz) {
    size_t i;
    size_t n = len < 8 ? len : 8;
    if (!out || out_sz < n * 2 + 1) {
        return;
    }
    for (i = 0; i < n; i++) {
        snprintf(out + (i * 2), 3, "%02x", bytes[i]);
    }
    out[n * 2] = '\0';
}

static void copy_sfo_field(const v_sfo_document *doc, const char *key, char *out, size_t out_sz) {
    const v_sfo_entry *entry;
    if (!out || out_sz == 0) {
        return;
    }
    entry = v_sfo_get(doc, key);
    if (!entry || !entry->value[0]) {
        return;
    }
    snprintf(out, out_sz, "%s", entry->value);
}

static int parse_sfo_file(const char *path, v_sfo_document *doc) {
    uint8_t *buf;
    size_t n = 0;
    uint64_t size = 0;
    int ok;
    if (!path_is_reg(path) || !doc) {
        return -1;
    }
    buf = (uint8_t *)malloc(SFO_MAX_BYTES);
    if (!buf) {
        return -1;
    }
    if (read_prefix(path, buf, SFO_MAX_BYTES, &n, &size) != 0 || size == 0 || size > SFO_MAX_BYTES) {
        free(buf);
        return -1;
    }
    ok = v_sfo_parse(buf, n, doc);
    free(buf);
    return ok;
}

static int parse_embedded_sfo(const char *path, uint64_t size, v_sfo_document *doc) {
    uint8_t *buf;
    size_t cap = size < IMAGE_SFO_SCAN_BYTES ? (size_t)size : IMAGE_SFO_SCAN_BYTES;
    size_t n = 0;
    int ok;
    if (!doc || cap < 20) {
        return -1;
    }
    buf = (uint8_t *)malloc(cap);
    if (!buf) {
        return -1;
    }
    if (read_prefix(path, buf, cap, &n, NULL) != 0) {
        free(buf);
        return -1;
    }
    ok = v_sfo_parse_embedded(buf, n, doc);
    free(buf);
    return ok;
}

static int find_sfo(const char *root, char *out, size_t out_sz, int depth) {
    DIR *dir;
    struct dirent *de;
    char preferred[512];
    if (!root || !out || depth > DETECT_MAX_DEPTH) {
        return -1;
    }
    if (path_is_reg(root)) {
        const char *base = strrchr(root, '/');
        base = base ? base + 1 : root;
        if (strcasecmp(base, "PARAM.SFO") == 0) {
            snprintf(out, out_sz, "%s", root);
            return 0;
        }
        return -1;
    }
    dir = opendir(root);
    if (!dir) {
        return -1;
    }
    preferred[0] = '\0';
    while ((de = readdir(dir)) != NULL) {
        char child[512];
        struct stat st;
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", root, de->d_name) >= (int)sizeof(child)) {
            continue;
        }
        if (lstat(child, &st) != 0 || S_ISLNK(st.st_mode)) {
            continue;
        }
        if (S_ISREG(st.st_mode) && strcasecmp(de->d_name, "PARAM.SFO") == 0) {
            if (strstr(root, "sce_sys") != NULL) {
                snprintf(out, out_sz, "%s", child);
                closedir(dir);
                return 0;
            }
            if (!preferred[0]) {
                snprintf(preferred, sizeof(preferred), "%s", child);
            }
        } else if (S_ISDIR(st.st_mode)) {
            if (find_sfo(child, out, out_sz, depth + 1) == 0) {
                closedir(dir);
                return 0;
            }
        }
    }
    closedir(dir);
    if (preferred[0]) {
        snprintf(out, out_sz, "%s", preferred);
        return 0;
    }
    return -1;
}

static void apply_sfo(vsm_detect *out, const v_sfo_document *doc, int from_image) {
    out->sfo_detected = 1;
    out->sfo_from_image = from_image;
    copy_sfo_field(doc, "TITLE_ID", out->title_id, sizeof(out->title_id));
    copy_sfo_field(doc, "TITLE", out->title_name, sizeof(out->title_name));
    copy_sfo_field(doc, "ACCOUNT_ID", out->account_id, sizeof(out->account_id));
    copy_sfo_field(doc, "SAVEDATA_DIRECTORY", out->save_name, sizeof(out->save_name));
    if (!out->save_name[0]) {
        copy_sfo_field(doc, "SAVEDATA_LIST_PARAM", out->save_name, sizeof(out->save_name));
    }
}

int vsm_detect_path(const char *path, vsm_detect *out) {
    uint8_t head[64];
    size_t n = 0;
    uint64_t size = 0;
    v_container_kind kind;
    v_sfo_document doc;
    char sfo_path[512];
    if (!path || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    snprintf(out->container_kind, sizeof(out->container_kind), "unknown");
    snprintf(out->platform, sizeof(out->platform), "unknown");
    if (path_is_dir(path)) {
        snprintf(out->container_kind, sizeof(out->container_kind), "save_tree");
        if (find_sfo(path, sfo_path, sizeof(sfo_path), 0) == 0 && parse_sfo_file(sfo_path, &doc) == 0) {
            apply_sfo(out, &doc, 0);
            if (read_prefix(sfo_path, head, sizeof(head), &n, &size) == 0) {
                hex_prefix(head, n, out->header_hex, sizeof(out->header_hex));
            }
        }
        if (strncmp(out->title_id, "PPSA", 4) == 0) {
            snprintf(out->platform, sizeof(out->platform), "ps5");
        } else if (strncmp(out->title_id, "CUSA", 4) == 0) {
            snprintf(out->platform, sizeof(out->platform), "ps4");
        }
        return 0;
    }
    if (read_prefix(path, head, sizeof(head), &n, &size) != 0) {
        return -1;
    }
    hex_prefix(head, n, out->header_hex, sizeof(out->header_hex));
    kind = v_classify_file_header(path, head, n, size);
    snprintf(out->container_kind, sizeof(out->container_kind), "%s", v_container_kind_name(kind));
    snprintf(out->platform, sizeof(out->platform), "%s", v_container_platform_hint(kind));
    if (kind == V_CONTAINER_SFO && parse_sfo_file(path, &doc) == 0) {
        apply_sfo(out, &doc, 0);
    } else if ((kind == V_CONTAINER_PS4_IMAGE || kind == V_CONTAINER_PS5_IMAGE) &&
               parse_embedded_sfo(path, size, &doc) == 0 && doc.count) {
        apply_sfo(out, &doc, 1);
    } else if (kind == V_CONTAINER_UNKNOWN && parse_embedded_sfo(path, size, &doc) == 0 && doc.count) {
        apply_sfo(out, &doc, 1);
    }
    if (strcmp(out->platform, "unknown") == 0) {
        if (strncmp(out->title_id, "PPSA", 4) == 0) {
            snprintf(out->platform, sizeof(out->platform), "ps5");
        } else if (strncmp(out->title_id, "CUSA", 4) == 0) {
            snprintf(out->platform, sizeof(out->platform), "ps4");
        }
    }
    return 0;
}

int vsm_catalog_enrich(vsm_adapter *adapter) {
    size_t i;
    if (!adapter) {
        return -1;
    }
    for (i = 0; i < adapter->catalog.save_count; i++) {
        vsm_save *save = &adapter->catalog.saves[i];
        char path[512];
        vsm_detect info;
        if (vsm_adapter_save_path(adapter, save, path, sizeof(path)) != 0) {
            continue;
        }
        if (vsm_detect_path(path, &info) != 0) {
            continue;
        }
        if (info.title_id[0]) {
            snprintf(save->title_id, sizeof(save->title_id), "%s", info.title_id);
        }
        if (info.title_name[0]) {
            snprintf(save->title_name, sizeof(save->title_name), "%s", info.title_name);
        }
        if (info.account_id[0]) {
            snprintf(save->account_id, sizeof(save->account_id), "%s", info.account_id);
        }
        if (info.platform[0] && strcmp(info.platform, "unknown") != 0) {
            snprintf(save->platform, sizeof(save->platform), "%s", info.platform);
        }
        snprintf(save->container_kind, sizeof(save->container_kind), "%s", info.container_kind);
        snprintf(save->header_hex, sizeof(save->header_hex), "%s", info.header_hex);
    }
    for (i = 0; i < adapter->catalog.user_count; i++) {
        vsm_user *user = &adapter->catalog.users[i];
        size_t j;
        if (user->account_id[0]) {
            if (!user->account_source[0]) {
                snprintf(user->account_source, sizeof(user->account_source), "save");
            }
            continue;
        }
        for (j = 0; j < adapter->catalog.save_count; j++) {
            const vsm_save *save = &adapter->catalog.saves[j];
            if (strcmp(save->uid, user->uid) == 0 && save->account_id[0]) {
                snprintf(user->account_id, sizeof(user->account_id), "%s", save->account_id);
                snprintf(user->account_source, sizeof(user->account_source), "save");
                break;
            }
        }
    }
    return 0;
}

int vsm_account_id_ok(const char *value) {
    size_t i;
    size_t n;
    if (!value) {
        return 0;
    }
    n = strlen(value);
    if (n != 16) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (!isxdigit((unsigned char)value[i])) {
            return 0;
        }
    }
    return 1;
}

int vsm_username_ok(const char *value) {
    size_t i;
    size_t n;
    if (!value || !value[0]) {
        return 0;
    }
    n = strlen(value);
    if (n > 32) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)value[i];
        if (!isalnum(ch) && ch != '_' && ch != '-') {
            return 0;
        }
    }
    return 1;
}

int vsm_filename_ok(const char *name) {
    size_t i;
    size_t n;
    if (!name || !name[0] || strstr(name, "..") || strchr(name, '/') || strchr(name, '\\')) {
        return 0;
    }
    n = strlen(name);
    if (n >= VSM_MAX_FILENAME) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)name[i];
        if (ch < 0x20 || ch == '%') {
            return 0;
        }
    }
    return 1;
}

int vsm_resolve_account(const vsm_adapter *adapter, const char *username, char *account_id,
                        size_t account_sz, char *uid, size_t uid_sz, char *source, size_t source_sz) {
    size_t i;
    if (!adapter || !username || !account_id || account_sz == 0) {
        return -1;
    }
    account_id[0] = '\0';
    if (uid && uid_sz) {
        uid[0] = '\0';
    }
    if (source && source_sz) {
        source[0] = '\0';
    }
    if (vsm_account_id_ok(username)) {
        snprintf(account_id, account_sz, "%s", username);
        if (source && source_sz) {
            snprintf(source, source_sz, "account-id");
        }
        return 0;
    }
    if (!vsm_username_ok(username)) {
        return -1;
    }
    for (i = 0; i < adapter->catalog.user_count; i++) {
        const vsm_user *user = &adapter->catalog.users[i];
        if (strcasecmp(user->username, username) == 0 || strcasecmp(user->uid, username) == 0) {
            if (uid && uid_sz) {
                snprintf(uid, uid_sz, "%s", user->uid);
            }
            if (user->account_id[0]) {
                snprintf(account_id, account_sz, "%s", user->account_id);
                if (source && source_sz) {
                    snprintf(source, source_sz, "local-user");
                }
                return 0;
            }
            return -1;
        }
    }
    return -1;
}

int vsm_uploads_init(vsm_uploads *uploads) {
    if (!uploads) {
        return -1;
    }
    memset(uploads, 0, sizeof(*uploads));
    return 0;
}

int vsm_filename_is_bin(const char *name) {
    size_t n;
    if (!name) {
        return 0;
    }
    n = strlen(name);
    return n > 4 && strcasecmp(name + (n - 4), ".bin") == 0;
}

int vsm_find_companion_bin(const char *image_path, const char *fallback, char *out, size_t out_sz) {
    char candidate[512];
    char dir[512];
    const char *slash;
    const char *dot;
    size_t dir_len;
    if (!out || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    if (image_path && image_path[0]) {
        if (snprintf(candidate, sizeof(candidate), "%s.bin", image_path) < (int)sizeof(candidate) &&
            path_is_reg(candidate)) {
            snprintf(out, out_sz, "%s", candidate);
            return 0;
        }
        slash = strrchr(image_path, '/');
        dir_len = slash ? (size_t)(slash - image_path) : 0;
        if (dir_len > 0 && dir_len < sizeof(dir)) {
            memcpy(dir, image_path, dir_len);
            dir[dir_len] = '\0';
            if (snprintf(candidate, sizeof(candidate), "%s.bin", slash ? slash + 1 : image_path) <
                    (int)sizeof(candidate) &&
                snprintf(candidate, sizeof(candidate), "%s/%s.bin", dir, slash ? slash + 1 : image_path) <
                    (int)sizeof(candidate) &&
                path_is_reg(candidate)) {
                snprintf(out, out_sz, "%s", candidate);
                return 0;
            }
            dot = strrchr(slash ? slash + 1 : image_path, '.');
            if (dot && dot != (slash ? slash + 1 : image_path)) {
                size_t stem = (size_t)(dot - (slash ? slash + 1 : image_path));
                if (stem + dir_len + 6 < sizeof(candidate)) {
                    memcpy(candidate, dir, dir_len);
                    candidate[dir_len] = '/';
                    memcpy(candidate + dir_len + 1, slash ? slash + 1 : image_path, stem);
                    memcpy(candidate + dir_len + 1 + stem, ".bin", 5);
                    if (path_is_reg(candidate)) {
                        snprintf(out, out_sz, "%s", candidate);
                        return 0;
                    }
                }
            }
        }
    }
    if (fallback && fallback[0] && path_is_reg(fallback)) {
        snprintf(out, out_sz, "%s", fallback);
        return 0;
    }
    return -1;
}

static int copy_path_bytes(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    FILE *out;
    unsigned char buf[8192];
    size_t n;
    if (!in) {
        return -1;
    }
    out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            fclose(out);
            unlink(dst);
            return -1;
        }
    }
    fclose(in);
    if (fclose(out) != 0) {
        unlink(dst);
        return -1;
    }
    return 0;
}

static int prepare_upload_item(vsm_uploads *uploads, const char *save_files_root, const char *filename,
                               vsm_upload **item_out) {
    vsm_upload *item;
    char dir[512];
    char hex[17];
    const char *safe_name = "upload.bin";
    if (!uploads || !save_files_root || !item_out) {
        return -1;
    }
    if (uploads->count >= VSM_MAX_UPLOADS) {
        memmove(&uploads->items[0], &uploads->items[1], sizeof(uploads->items[0]) * (VSM_MAX_UPLOADS - 1));
        uploads->count = VSM_MAX_UPLOADS - 1;
    }
    if (filename && vsm_filename_ok(filename)) {
        safe_name = filename;
    }
    if (ensure_dir(save_files_root) != 0) {
        return -1;
    }
    if (snprintf(dir, sizeof(dir), "%s/uploads", save_files_root) >= (int)sizeof(dir) || ensure_dir(dir) != 0) {
        return -1;
    }
    if (vsm_random_hex(hex, 8) != 0) {
        return -1;
    }
    item = &uploads->items[uploads->count];
    memset(item, 0, sizeof(*item));
    snprintf(item->id, sizeof(item->id), "upl-%s", hex);
    snprintf(item->filename, sizeof(item->filename), "%s", safe_name);
    if (snprintf(item->dir, sizeof(item->dir), "%s/%s", dir, item->id) >= (int)sizeof(item->dir) ||
        ensure_dir(item->dir) != 0 ||
        snprintf(item->path, sizeof(item->path), "%s/%s", item->dir, safe_name) >= (int)sizeof(item->path)) {
        return -1;
    }
    *item_out = item;
    return 0;
}

static int finish_upload_item(vsm_uploads *uploads, vsm_upload *item, vsm_upload **out) {
    if (vsm_detect_path(item->path, &item->info) != 0) {
        unlink(item->path);
        return -1;
    }
    item->companion_key = vsm_filename_is_bin(item->filename);
    if (item->info.sfo_detected && strcmp(item->info.container_kind, "sfo") == 0) {
        char staged[512];
        if (snprintf(staged, sizeof(staged), "%s/PARAM.SFO", item->dir) >= (int)sizeof(staged)) {
            unlink(item->path);
            return -1;
        }
        if (strcmp(item->path, staged) != 0) {
            if (copy_path_bytes(item->path, staged) != 0) {
                unlink(item->path);
                return -1;
            }
            unlink(item->path);
        }
        snprintf(item->path, sizeof(item->path), "%s", item->dir);
        snprintf(item->tree_path, sizeof(item->tree_path), "%s", item->dir);
    }
    uploads->count++;
    *out = item;
    return 0;
}

int vsm_uploads_store(vsm_uploads *uploads, const char *save_files_root, const char *filename,
                      const unsigned char *bytes, size_t len, vsm_upload **out) {
    vsm_upload *item = NULL;
    FILE *f;
    if (!bytes || !out) {
        return -1;
    }
    if (len == 0 || len > VSM_MAX_UPLOAD) {
        return -1;
    }
    if (prepare_upload_item(uploads, save_files_root, filename, &item) != 0 || !item) {
        return -1;
    }
    f = fopen(item->path, "wb");
    if (!f) {
        return -1;
    }
    if (fwrite(bytes, 1, len, f) != len) {
        fclose(f);
        unlink(item->path);
        return -1;
    }
    if (fclose(f) != 0) {
        unlink(item->path);
        return -1;
    }
    return finish_upload_item(uploads, item, out);
}

int vsm_uploads_store_file(vsm_uploads *uploads, const char *save_files_root, const char *filename,
                           const char *src_path, vsm_upload **out) {
    vsm_upload *item = NULL;
    long size;
    if (!src_path || !out || !path_is_reg(src_path)) {
        return -1;
    }
    {
        struct stat st;
        if (lstat(src_path, &st) != 0 || st.st_size <= 0 || (size_t)st.st_size > VSM_MAX_UPLOAD) {
            return -1;
        }
        size = (long)st.st_size;
        (void)size;
    }
    if (prepare_upload_item(uploads, save_files_root, filename, &item) != 0 || !item) {
        return -1;
    }
    if (copy_path_bytes(src_path, item->path) != 0) {
        return -1;
    }
    return finish_upload_item(uploads, item, out);
}

vsm_upload *vsm_uploads_find_mut(vsm_uploads *uploads, const char *id) {
    size_t i;
    if (!uploads || !id) {
        return NULL;
    }
    for (i = 0; i < uploads->count; i++) {
        if (strcmp(uploads->items[i].id, id) == 0) {
            return &uploads->items[i];
        }
    }
    return NULL;
}

const vsm_upload *vsm_uploads_find(const vsm_uploads *uploads, const char *id) {
    size_t i;
    if (!uploads || !id) {
        return NULL;
    }
    for (i = 0; i < uploads->count; i++) {
        if (strcmp(uploads->items[i].id, id) == 0) {
            return &uploads->items[i];
        }
    }
    return NULL;
}
