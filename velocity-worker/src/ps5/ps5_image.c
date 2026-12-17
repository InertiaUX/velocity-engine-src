#include "velocity/ps5_image.h"
#include "velocity/ps5_priv.h"
#include "velocity/sfo.h"
#include "velocity/json.h"
#include "velocity/artifact.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef VELOCITY_PLATFORM_PS5_BUILD
#include <fcntl.h>
#include <sys/ioctl.h>
#include <ps5/kernel.h>
#endif

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static int path_is_reg(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int path_is_dir(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int v_ps5_write_bytes(const char *path, const uint8_t *buf, size_t len) {
    FILE *f;
    size_t n;
    if (!path || (!buf && len)) return -1;
    f = fopen(path, "wb");
    if (!f) return -1;
    n = len ? fwrite(buf, 1, len, f) : 0;
    if (fclose(f) != 0) return -1;
    return n == len ? 0 : -1;
}

int v_ps5_read_bytes(const char *path, uint8_t **out, size_t *out_len, size_t max_len) {
    FILE *f;
    long n;
    uint8_t *buf;
    size_t got;
    if (!path || !out || !out_len) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    n = ftell(f);
    if (n < 0 || (size_t)n > max_len) {
        fclose(f);
        return -1;
    }
    rewind(f);
    buf = (uint8_t *)malloc(n ? (size_t)n : 1);
    if (!buf) {
        fclose(f);
        return -1;
    }
    got = n ? fread(buf, 1, (size_t)n, f) : 0;
    fclose(f);
    if (got != (size_t)n) {
        free(buf);
        return -1;
    }
    *out = buf;
    *out_len = got;
    return 0;
}

int v_ps5_account_id_ok(const char *account_id) {
    size_t i;
    if (!account_id || strlen(account_id) != V_PS5_ACCOUNT_HEX_LEN) return 0;
    for (i = 0; i < V_PS5_ACCOUNT_HEX_LEN; ++i) {
        if (hex_nibble(account_id[i]) < 0) return 0;
    }
    return 1;
}

int v_ps5_key_is_zero(const uint8_t key[32]) {
    size_t i;
    if (!key) return 1;
    for (i = 0; i < 32; ++i) {
        if (key[i] != 0) return 0;
    }
    return 1;
}

int v_ps5_sidecar_name(const char *name) {
    if (!name) return 0;
    return strcmp(name, "PS5IMAGE") == 0 || strcmp(name, "PS5KEY") == 0 ||
           strcmp(name, "PS5PARAM_SIZE") == 0 || strcmp(name, "chives.json") == 0;
}

int v_ps5_image_name_ok(const char *name) {
    if (!name || !name[0]) return 0;
    if (strchr(name, '/') || strchr(name, '\\') || strstr(name, "..") != NULL) return 0;
    if (v_ps5_sidecar_name(name)) return 0;
    if (strcmp(name, "save") == 0 || strcmp(name, "inputs") == 0) return 0;
    if (strcmp(name, "transform-report.json") == 0) return 0;
    if (strlen(name) >= 128) return 0;
    return 1;
}

void v_ps5_output_image_name(const char *wanted, char *out, size_t out_sz) {
    if (!out || out_sz < 2) return;
    if (v_ps5_image_name_ok(wanted)) {
        snprintf(out, out_sz, "%s", wanted);
        return;
    }
    snprintf(out, out_sz, "%s", "sdimg_velocity");
}

int v_ps5_param_region_starts_blank(const char *image_path) {
    uint8_t head[32];
    FILE *f;
    size_t i;
    if (!image_path) return 0;
    f = fopen(image_path, "rb");
    if (!f) return 0;
    if (fseek(f, (long)V_PS5_PARAM_OFFSET, SEEK_SET) != 0 ||
        fread(head, 1, sizeof(head), f) != sizeof(head)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    for (i = 0; i < sizeof(head); i++) {
        if (head[i] != 0) return 0;
    }
    return 1;
}

int v_ps5_read_sealed_key(const char *image_path, uint8_t sealed[V_PS5_SEALED_KEY_BYTES]) {
    FILE *f;
    size_t n;
    if (!image_path || !sealed) return -1;
    f = fopen(image_path, "rb");
    if (!f) return -1;
    if (fseek(f, (long)V_PS5_SEALED_KEY_OFFSET, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    n = fread(sealed, 1, V_PS5_SEALED_KEY_BYTES, f);
    fclose(f);
    if (n != V_PS5_SEALED_KEY_BYTES) return -1;
    return memcmp(sealed, "pfsSKKey", 8) == 0 ? 0 : -1;
}

static void geometry_defaults(v_ps5_geometry *out) {
    memset(out, 0, sizeof(*out));
    out->schema_version = 1;
    snprintf(out->platform, sizeof(out->platform), "PS5");
}

int v_ps5_geometry_from_image(const char *image_path, v_ps5_geometry *out) {
    uint8_t hdr[0x370];
    FILE *f;
    struct stat st;
    uint64_t version;
    uint64_t magic;
    uint32_t blocksz;
    uint64_t ndblock;
    size_t got;
    if (!image_path || !out) return -1;
    if (stat(image_path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < (off_t)0x40) {
        return -1;
    }
    f = fopen(image_path, "rb");
    if (!f) return -1;
    got = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (got < 0x40) return -1;
    version = rd64(hdr);
    magic = rd64(hdr + 8);
    if (magic != UINT64_C(20130315)) return -1;
    if (version != 1 && version != 2) return -1;
    blocksz = rd32(hdr + 0x20);
    ndblock = rd64(hdr + 0x38);
    if (blocksz < 4096 || (blocksz & (blocksz - 1)) != 0) return -1;
    if (ndblock == 0 || ndblock >= 0x1000000ull) return -1;
    geometry_defaults(out);
    out->pfs_version = (int64_t)version;
    out->mode_raw = rd16(hdr + 0x1C);
    out->backup_header_count = rd32(hdr + 0x24);
    out->block_size_bytes = blocksz;
    /* Logical PFS block count lives at 0x38. Physical file size can differ. */
    out->block_count = ndblock;
    out->original_image_size_bytes = (uint64_t)st.st_size;
    if (got >= 0x36c) {
        out->fs_ext = rd32(hdr + 0x368);
        out->has_fs_ext = 1;
    }
    return 0;
}

static uint64_t sfo_u32_or_utf8_number(const v_sfo_document *doc, const char *key) {
    const v_sfo_entry *entry = v_sfo_get(doc, key);
    char *end = NULL;
    unsigned long value;
    if (!entry || !entry->value[0]) return 0;
    value = strtoul(entry->value, &end, 10);
    if (!end || end == entry->value || *end != '\0') return 0;
    return (uint64_t)value;
}

static void copy_sfo_text(const v_sfo_document *doc, const char *key, char *out, size_t out_sz) {
    const v_sfo_entry *entry = v_sfo_get(doc, key);
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    if (!entry || !entry->value[0]) return;
    if (strchr(entry->value, '/') || strstr(entry->value, "..") != NULL) return;
    snprintf(out, out_sz, "%s", entry->value);
}

int v_ps5_geometry_fill_sfo_meta(const uint8_t *sfo, size_t sfo_len, v_ps5_geometry *out) {
    v_sfo_document doc;
    if (!sfo || !out || v_sfo_parse(sfo, sfo_len, &doc) != 0) return -1;
    copy_sfo_text(&doc, "TITLE_ID", out->title_id, sizeof(out->title_id));
    copy_sfo_text(&doc, "SAVEDATA_DIRECTORY", out->save_directory, sizeof(out->save_directory));
    copy_sfo_text(&doc, "FORMAT", out->save_format, sizeof(out->save_format));
    if (!out->save_format[0]) snprintf(out->save_format, sizeof(out->save_format), "ppr");
    out->savedata_blocks = sfo_u32_or_utf8_number(&doc, "SAVEDATA_BLOCKS");
    out->system_blocks = sfo_u32_or_utf8_number(&doc, "SYSTEM_BLOCKS");
    out->has_sfo_blocks = (out->savedata_blocks || out->system_blocks) ? 1 : 0;
    return 0;
}

int v_ps5_geometry_from_sfo(const uint8_t *sfo, size_t sfo_len, uint64_t image_size, v_ps5_geometry *out) {
    uint64_t saved_blocks;
    uint64_t system_blocks;
    if (!sfo || !out) return -1;
    geometry_defaults(out);
    if (v_ps5_geometry_fill_sfo_meta(sfo, sfo_len, out) != 0) return -1;
    saved_blocks = out->savedata_blocks;
    system_blocks = out->system_blocks;
    if (!saved_blocks && !system_blocks) return -1;
    out->pfs_version = 2;
    out->block_size_bytes = 65536;
    out->mode_raw = 13;
    out->backup_header_count = 1;
    out->fs_ext = (uint32_t)system_blocks;
    out->has_fs_ext = 1;
    out->block_count = saved_blocks + system_blocks;
    out->original_image_size_bytes = image_size ? image_size : out->block_count * 65536ull;
    if (out->block_count == 0 && image_size && image_size % 65536ull == 0) {
        out->block_count = image_size / 65536ull;
    }
    return out->block_count > 0 ? 0 : -1;
}

static int path_segment_safe(const char *name) {
    if (!name || !name[0] || name[0] == '/' || strchr(name, '\\') || strchr(name, ':')) return 0;
    {
        const char *p = name;
        while (*p) {
            const char *end = strchr(p, '/');
            size_t n = end ? (size_t)(end - p) : strlen(p);
            if (!n || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return 0;
            if (!end) break;
            p = end + 1;
        }
    }
    return 1;
}

static int ownership_skip_name(const char *name) {
    if (!name) return 1;
    if (v_ps5_sidecar_name(name)) return 1;
    if (strcmp(name, "PARAM.SFO") == 0) return 1;
    return 0;
}

static int collect_ownership_rec(const char *base, const char *relative, v_ps5_geometry *out) {
    char directory[V_PATH_MAX];
    DIR *d;
    struct dirent *ent;
    int result = 0;
    if (relative[0]) {
        if (snprintf(directory, sizeof(directory), "%s/%s", base, relative) >= (int)sizeof(directory)) {
            return -1;
        }
    } else {
        snprintf(directory, sizeof(directory), "%s", base);
    }
    d = opendir(directory);
    if (!d) return -1;
    while ((ent = readdir(d)) != NULL) {
        char child[V_PATH_MAX];
        char full[V_PATH_MAX];
        struct stat st;
        v_ps5_ownership *entry;
        if (ent->d_name[0] == '.' &&
            (!ent->d_name[1] || (ent->d_name[1] == '.' && !ent->d_name[2]))) {
            continue;
        }
        if (!relative[0] && ownership_skip_name(ent->d_name)) continue;
        if (relative[0]) {
            if (snprintf(child, sizeof(child), "%s/%s", relative, ent->d_name) >= (int)sizeof(child)) {
                result = -1;
                break;
            }
        } else {
            snprintf(child, sizeof(child), "%s", ent->d_name);
        }
        if (!path_segment_safe(child) ||
            snprintf(full, sizeof(full), "%s/%s", directory, ent->d_name) >= (int)sizeof(full)) {
            result = -1;
            break;
        }
        if (lstat(full, &st) != 0 || out->ownership_count >= V_PS5_MAX_OWNERSHIP) {
            result = -1;
            break;
        }
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) continue;
        entry = &out->ownership[out->ownership_count++];
        snprintf(entry->path, sizeof(entry->path), "%s", child);
        entry->uid = (uint32_t)st.st_uid;
        entry->gid = (uint32_t)st.st_gid;
        entry->mode = (uint16_t)(st.st_mode & 07777);
        if (S_ISDIR(st.st_mode) && collect_ownership_rec(base, child, out) != 0) {
            result = -1;
            break;
        }
    }
    closedir(d);
    return result;
}

int v_ps5_geometry_collect_ownership(const char *tree, v_ps5_geometry *out) {
    uint32_t i;
    uint16_t mode = 511;
    uint32_t uid = 0;
    uint32_t gid = 0;
    if (!tree || !out) return -1;
    out->ownership_count = 0;
    if (collect_ownership_rec(tree, "", out) != 0) return -1;
    for (i = 0; i < out->ownership_count; i++) {
        if (strcmp(out->ownership[i].path, "chives.dat") == 0 ||
            strcmp(out->ownership[i].path, "sce_sys") == 0) {
            uid = out->ownership[i].uid;
            gid = out->ownership[i].gid;
            mode = out->ownership[i].mode;
            break;
        }
    }
    if (out->ownership_count >= V_PS5_MAX_OWNERSHIP) return -1;
    memmove(&out->ownership[1], &out->ownership[0],
            (size_t)out->ownership_count * sizeof(out->ownership[0]));
    snprintf(out->ownership[0].path, sizeof(out->ownership[0].path), "chives.json");
    out->ownership[0].uid = uid;
    out->ownership[0].gid = gid;
    out->ownership[0].mode = mode;
    out->ownership_count++;
    return 0;
}

static const char *geometry_encrypted_name(const v_ps5_geometry *geometry) {
    if (geometry->encrypted_name[0]) return geometry->encrypted_name;
    if (geometry->original_image_name[0]) return geometry->original_image_name;
    return "";
}

int v_ps5_geometry_write(const char *path, const v_ps5_geometry *geometry) {
    FILE *f;
    const char *enc_name;
    uint32_t i;
    if (!path || !geometry) return -1;
    enc_name = geometry_encrypted_name(geometry);
    f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "{\n");
    fprintf(f, "  \"schema_version\": %d,\n", geometry->schema_version ? geometry->schema_version : 1);
    fprintf(f, "  \"platform\": \"%s\",\n", geometry->platform[0] ? geometry->platform : "PS5");
    fprintf(f, "  \"title_id\": \"%s\",\n", geometry->title_id);
    fprintf(f, "  \"save_directory\": \"%s\",\n", geometry->save_directory);
    fprintf(f, "  \"save_format\": \"%s\",\n",
            geometry->save_format[0] ? geometry->save_format : "ppr");
    fprintf(f, "  \"encrypted_name\": \"%s\",\n", enc_name);
    fprintf(f, "  \"original_image_size_bytes\": %llu,\n",
            (unsigned long long)geometry->original_image_size_bytes);
    fprintf(f, "  \"pfs\": {\n");
    fprintf(f, "    \"version\": %lld,\n", (long long)geometry->pfs_version);
    fprintf(f, "    \"block_size_bytes\": %u,\n", geometry->block_size_bytes);
    fprintf(f, "    \"block_count\": %llu,\n", (unsigned long long)geometry->block_count);
    fprintf(f, "    \"mode_raw\": %u,\n", (unsigned)geometry->mode_raw);
    fprintf(f, "    \"backup_header_count\": %u, \"fs_ext\": %u\n",
            geometry->backup_header_count, geometry->fs_ext);
    fprintf(f, "  },\n");
    fprintf(f, "  \"sfo\": {\"savedata_blocks\": %llu, \"system_blocks\": %llu}",
            (unsigned long long)geometry->savedata_blocks,
            (unsigned long long)geometry->system_blocks);
    if (geometry->ownership_count) {
        fprintf(f, ",\n  \"ownership\": [\n");
        for (i = 0; i < geometry->ownership_count; i++) {
            fprintf(f, "    {\"path\":\"%s\",\"uid\":%u,\"gid\":%u,\"mode\":%u}%s\n",
                    geometry->ownership[i].path,
                    geometry->ownership[i].uid,
                    geometry->ownership[i].gid,
                    (unsigned)geometry->ownership[i].mode,
                    i + 1 == geometry->ownership_count ? "" : ",");
        }
        fprintf(f, "  ]\n}\n");
    } else {
        fprintf(f, "\n}\n");
    }
    return fclose(f) == 0 ? 0 : -1;
}

static void read_geometry_pfs_fields(vjson *src, v_ps5_geometry *out) {
    if (!src) return;
    if (vjson_get(src, "version") || vjson_get(src, "pfs_version")) {
        out->pfs_version = vjson_int(vjson_get(src, "version"),
                                     vjson_int(vjson_get(src, "pfs_version"), out->pfs_version));
    }
    if (vjson_get(src, "block_size_bytes")) {
        out->block_size_bytes = (uint32_t)vjson_int(vjson_get(src, "block_size_bytes"), 0);
    }
    if (vjson_get(src, "block_count")) {
        out->block_count = (uint64_t)vjson_int(vjson_get(src, "block_count"), 0);
    }
    if (vjson_get(src, "mode_raw")) {
        out->mode_raw = (uint16_t)vjson_int(vjson_get(src, "mode_raw"), 0);
    }
    if (vjson_get(src, "backup_header_count")) {
        out->backup_header_count = (uint32_t)vjson_int(vjson_get(src, "backup_header_count"), 0);
    }
    if (vjson_get(src, "fs_ext")) {
        out->fs_ext = (uint32_t)vjson_int(vjson_get(src, "fs_ext"), 0);
        out->has_fs_ext = 1;
    }
}

static void read_geometry_ownership(vjson *arr, v_ps5_geometry *out) {
    size_t i;
    size_t n;
    if (!arr || arr->type != VJ_ARRAY) return;
    n = vjson_array_len(arr);
    for (i = 0; i < n && out->ownership_count < V_PS5_MAX_OWNERSHIP; i++) {
        vjson *item = vjson_array_at(arr, i);
        const char *path;
        v_ps5_ownership *entry;
        if (!item || item->type != VJ_OBJECT) continue;
        path = vjson_string(vjson_get(item, "path"));
        if (!path || !path_segment_safe(path) ||
            strlen(path) >= sizeof(out->ownership[0].path)) {
            continue;
        }
        entry = &out->ownership[out->ownership_count];
        snprintf(entry->path, sizeof(entry->path), "%s", path);
        entry->uid = (uint32_t)vjson_int(vjson_get(item, "uid"), 0);
        entry->gid = (uint32_t)vjson_int(vjson_get(item, "gid"), 0);
        entry->mode = (uint16_t)vjson_int(vjson_get(item, "mode"), 0);
        if (entry->mode > 07777) continue;
        out->ownership_count++;
    }
}

int v_ps5_geometry_read(const char *path, v_ps5_geometry *out) {
    uint8_t *buf = NULL;
    size_t len = 0;
    char err[80];
    vjson *root;
    vjson *pfs;
    vjson *sfo;
    if (!path || !out) return -1;
    if (v_ps5_read_bytes(path, &buf, &len, 262144) != 0) return -1;
    root = vjson_parse((const char *)buf, len, err, sizeof(err));
    free(buf);
    if (!root || root->type != VJ_OBJECT) {
        vjson_free(root);
        return -1;
    }
    geometry_defaults(out);
    out->schema_version = (int)vjson_int(vjson_get(root, "schema_version"), 1);
    if (vjson_string(vjson_get(root, "platform"))) {
        snprintf(out->platform, sizeof(out->platform), "%s", vjson_string(vjson_get(root, "platform")));
    }
    if (vjson_string(vjson_get(root, "title_id"))) {
        snprintf(out->title_id, sizeof(out->title_id), "%s", vjson_string(vjson_get(root, "title_id")));
    }
    if (vjson_string(vjson_get(root, "save_directory"))) {
        snprintf(out->save_directory, sizeof(out->save_directory), "%s",
                 vjson_string(vjson_get(root, "save_directory")));
    }
    if (vjson_string(vjson_get(root, "save_format"))) {
        snprintf(out->save_format, sizeof(out->save_format), "%s",
                 vjson_string(vjson_get(root, "save_format")));
    }
    /* Nested pfs object (current) or flat fields (older Velocity chives.json). */
    pfs = vjson_get(root, "pfs");
    if (pfs && pfs->type == VJ_OBJECT) {
        read_geometry_pfs_fields(pfs, out);
    } else {
        read_geometry_pfs_fields(root, out);
        if (out->pfs_version == 0) {
            out->pfs_version = vjson_int(vjson_get(root, "PFS version"), 2);
        }
    }
    out->original_image_size_bytes = (uint64_t)vjson_int(vjson_get(root, "original_image_size_bytes"), 0);
    if (vjson_string(vjson_get(root, "encrypted_name"))) {
        const char *name = vjson_string(vjson_get(root, "encrypted_name"));
        if (name && name[0] && !strchr(name, '/') && strstr(name, "..") == NULL &&
            strlen(name) < sizeof(out->encrypted_name)) {
            snprintf(out->encrypted_name, sizeof(out->encrypted_name), "%s", name);
            snprintf(out->original_image_name, sizeof(out->original_image_name), "%s", name);
        }
    }
    if (vjson_string(vjson_get(root, "original_image_name"))) {
        const char *name = vjson_string(vjson_get(root, "original_image_name"));
        if (name && name[0] && !strchr(name, '/') && strstr(name, "..") == NULL &&
            strlen(name) < sizeof(out->original_image_name)) {
            snprintf(out->original_image_name, sizeof(out->original_image_name), "%s", name);
            if (!out->encrypted_name[0]) {
                snprintf(out->encrypted_name, sizeof(out->encrypted_name), "%s", name);
            }
        }
    }
    sfo = vjson_get(root, "sfo");
    if (sfo && sfo->type == VJ_OBJECT) {
        out->savedata_blocks = (uint64_t)vjson_int(vjson_get(sfo, "savedata_blocks"), 0);
        out->system_blocks = (uint64_t)vjson_int(vjson_get(sfo, "system_blocks"), 0);
        out->has_sfo_blocks = 1;
    }
    read_geometry_ownership(vjson_get(root, "ownership"), out);
    /* Older flat files always had fs_ext at the root. Nested files put it under pfs. */
    if (!out->has_fs_ext && vjson_get(root, "fs_ext")) {
        out->fs_ext = (uint32_t)vjson_int(vjson_get(root, "fs_ext"), 0);
        out->has_fs_ext = 1;
    }
    vjson_free(root);
    if (out->block_size_bytes == 0 || out->block_count == 0 || out->original_image_size_bytes == 0) {
        return -1;
    }
    return 0;
}

static int join_path(char *out, size_t out_sz, const char *dir, const char *name) {
    if (!out || !dir || !name) return -1;
    return snprintf(out, out_sz, "%s/%s", dir, name) < (int)out_sz ? 0 : -1;
}

int v_ps5_find_sidecar(const char *tree, const char *name, char *out, size_t out_sz) {
    char candidate[V_PATH_MAX];
    const char *slash;
    if (!tree || !name || !out) return -1;
    if (join_path(candidate, sizeof(candidate), tree, name) == 0 && path_is_reg(candidate)) {
        snprintf(out, out_sz, "%s", candidate);
        return 0;
    }
    slash = strrchr(tree, '/');
    if (slash && slash != tree) {
        size_t n = (size_t)(slash - tree);
        if (n + 1 + strlen(name) + 1 <= sizeof(candidate)) {
            memcpy(candidate, tree, n);
            candidate[n] = '/';
            memcpy(candidate + n + 1, name, strlen(name) + 1);
            if (path_is_reg(candidate)) {
                snprintf(out, out_sz, "%s", candidate);
                return 0;
            }
        }
    }
    return -1;
}

static int parse_hex_key(const char *hex, uint8_t key[32]) {
    size_t i;
    if (!hex || strlen(hex) != 64) return -1;
    for (i = 0; i < 32; ++i) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        key[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static int load_key_file(const char *path, uint8_t key[32]) {
    FILE *f;
    struct stat st;
    uint8_t buf[96];
    size_t n;
    if (!path_is_reg(path)) return -1;
    if (stat(path, &st) != 0) return -1;
    if (st.st_size != 32 && st.st_size != 96) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    if (n != (size_t)st.st_size) return -1;
    memcpy(key, buf, 32);
    return v_ps5_key_is_zero(key) ? -1 : 0;
}

int v_ps5_load_rebuild_key(const char *tree, const char *original_image, const char *explicit_key_hex,
                           uint8_t key[32], v_error *err) {
    char path[V_PATH_MAX];
    uint8_t sealed[V_PS5_SEALED_KEY_BYTES];
    memset(key, 0, 32);
    if (explicit_key_hex && explicit_key_hex[0]) {
        if (parse_hex_key(explicit_key_hex, key) != 0 || v_ps5_key_is_zero(key)) {
            v_error_set(err, VERR_INVALID_JOB, "PS5 rebuild key must be 64 non-zero hex characters", NULL);
            return -1;
        }
        return 0;
    }
    if (v_ps5_find_sidecar(tree, "PS5KEY", path, sizeof(path)) == 0 && load_key_file(path, key) == 0) {
        return 0;
    }
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    if (original_image && v_ps5_read_sealed_key(original_image, sealed) == 0 &&
        v_ps5_unwrap_sealed_key(sealed, key) == 0 && !v_ps5_key_is_zero(key)) {
        return 0;
    }
#else
    (void)original_image;
    (void)sealed;
#endif
    v_error_set(err, VERR_INVALID_JOB,
                "PS5 rebuild needs a recovered save key; a zero key is not the default",
                tree);
    return -1;
}

int v_ps5_sfo_account_id(const uint8_t *sfo, size_t sfo_len, char *out, size_t out_sz) {
    v_sfo_document doc;
    const v_sfo_entry *acc;
    if (!out || out_sz == 0) return -1;
    out[0] = '\0';
    if (!sfo || v_sfo_parse(sfo, sfo_len, &doc) != 0) return -1;
    acc = v_sfo_get(&doc, "ACCOUNT_ID");
    if (!acc) return -1;
    snprintf(out, out_sz, "%s", acc->value);
    return 0;
}

v_error v_ps5_plan_encrypt(const char *tree, const char *account_id, v_ps5_encrypt_plan *plan) {
    v_error err;
    char image[V_PATH_MAX];
    char geometry_path[V_PATH_MAX];
    char key_path[V_PATH_MAX];
    uint8_t key[32];
    struct stat st;
    v_error_clear(&err);
    if (!tree || !plan) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "encrypt plan args are null", NULL);
        return err;
    }
    memset(plan, 0, sizeof(*plan));
    if (!path_is_dir(tree)) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "encrypt input is not an open save tree", tree);
        return err;
    }
    if (account_id && account_id[0] && !v_ps5_account_id_ok(account_id)) {
        v_error_set(&err, VERR_INVALID_JOB, "account_id must be 16 hex characters", account_id);
        return err;
    }
    if (v_ps5_find_sidecar(tree, "PS5IMAGE", image, sizeof(image)) != 0) {
        v_error_set(&err, VERR_INVALID_JOB, "PS5 encrypt needs the original image", tree);
        return err;
    }
    if (v_ps5_find_sidecar(tree, "chives.json", geometry_path, sizeof(geometry_path)) != 0) {
        v_error_set(&err, VERR_INVALID_JOB, "PS5 encrypt needs saved image geometry", tree);
        return err;
    }
    if (v_ps5_geometry_read(geometry_path, &plan->geometry) != 0) {
        v_error_set(&err, VERR_INVALID_JOB, "saved image geometry is invalid", geometry_path);
        return err;
    }
    if (stat(image, &st) != 0 || !S_ISREG(st.st_mode)) {
        v_error_set(&err, VERR_INVALID_JOB, "original PS5 image is missing", image);
        return err;
    }
    if ((uint64_t)st.st_size != plan->geometry.original_image_size_bytes) {
        v_error_set(&err, VERR_INVALID_JOB, "original image size does not match saved geometry", image);
        return err;
    }
    if (plan->geometry.has_fs_ext == 0) {
        v_error_set(&err, VERR_INVALID_JOB, "saved geometry is missing fs_ext", geometry_path);
        return err;
    }
    if (v_ps5_load_rebuild_key(tree, image, NULL, key, &err) != 0) {
        return err;
    }
    snprintf(plan->original_image, sizeof(plan->original_image), "%s", image);
    snprintf(plan->geometry_path, sizeof(plan->geometry_path), "%s", geometry_path);
    if (v_ps5_find_sidecar(tree, "PS5KEY", key_path, sizeof(key_path)) == 0) {
        snprintf(plan->key_path, sizeof(plan->key_path), "%s", key_path);
    }
    plan->output_size_bytes = plan->geometry.original_image_size_bytes;
    if (account_id && account_id[0]) {
        snprintf(plan->account_id, sizeof(plan->account_id), "%s", account_id);
    }
    return err;
}

#ifdef VELOCITY_PLATFORM_PS5_BUILD

#define V_PS5_KEY_IOCTL 0xc0845302ul
/* 24-byte param command. This firmware returns ENODEV for it. */
#define V_PS5_PARAM_READ 0xC0189111ul
#define V_PS5_PARAM_WRITE 0x80189112ul
/* 32-byte param command. The extra field is the out pointer. */
#define V_PS5_PARAM_READ2 0xC0209116ul
#define V_PS5_PARAM_WRITE2 0x80209118ul

typedef struct {
    const char *path;
    void *buf;
    uint32_t size;
    uint32_t pad;
    uint64_t *out;
} v_ps5_param_arg;

static void set_why(char *why, size_t why_sz, const char *text) {
    if (!why || why_sz == 0) return;
    snprintf(why, why_sz, "%s", text ? text : "");
}

static void summarize_nonzero(const uint8_t *buf, size_t len, char *out, size_t out_sz) {
    size_t i = 0;
    size_t off = 0;
    if (!out || out_sz == 0) return;
    out[0] = '\0';
    while (i < len) {
        size_t start;
        size_t end;
        int n;
        while (i < len && buf[i] == 0) i++;
        if (i >= len) break;
        start = i;
        while (i < len && buf[i] != 0) i++;
        end = i - 1;
        n = snprintf(out + off, out_sz > off ? out_sz - off : 0,
                     "%s0x%02zx-0x%02zx", off ? "," : "", start, end);
        if (n < 0) break;
        if ((size_t)n >= (out_sz > off ? out_sz - off : 0)) {
            /* truncated; mark and stop */
            if (out_sz > 4) snprintf(out + out_sz - 4, 4, "...");
            return;
        }
        off += (size_t)n;
    }
    if (off == 0) snprintf(out, out_sz, "none");
}

int v_ps5_unwrap_sealed_key_reason(const uint8_t sealed[V_PS5_SEALED_KEY_BYTES], uint8_t key[32],
                                   char *why, size_t why_sz) {
    uint8_t *buf;
    int fd;
    int rc;
    v_ps5_priv_state priv;
    char priv_why[96];
    uint64_t authid_after = 0;
    char nz[160];
    size_t key_off = 0x60;
    set_why(why, why_sz, "");
    if (!sealed || !key) {
        set_why(why, why_sz, "unwrap args are null");
        return -1;
    }
    buf = (uint8_t *)malloc(0x100);
    if (!buf) {
        set_why(why, why_sz, "unwrap buffer alloc failed");
        return -1;
    }
    memset(buf, 0, 0x100);
    memcpy(buf, sealed, V_PS5_SEALED_KEY_BYTES);
    priv_why[0] = '\0';
    if (v_ps5_priv_begin(&priv, priv_why, sizeof(priv_why)) != 0) {
        if (why && why_sz) snprintf(why, why_sz, "%s", priv_why[0] ? priv_why : "privilege elevation failed");
        memset(buf, 0, 0x100);
        free(buf);
        return -1;
    }
    authid_after = (uint64_t)kernel_get_ucred_authid(getpid());
    fd = open("/dev/pfsmgr", O_RDWR);
    if (fd < 0) {
        if (why && why_sz) snprintf(why, why_sz, "open /dev/pfsmgr errno=%d euid=%d authid=0x%llx", errno, (int)geteuid(),
                                    (unsigned long long)authid_after);
        v_ps5_priv_end(&priv);
        memset(buf, 0, 0x100);
        free(buf);
        return -1;
    }
    rc = ioctl(fd, V_PS5_KEY_IOCTL, buf);
    if (rc < 0) {
        if (why && why_sz) snprintf(why, why_sz, "pfsmgr unwrap ioctl rc=%d errno=%d euid=%d authid=0x%llx", rc, errno,
                                    (int)geteuid(), (unsigned long long)authid_after);
        close(fd);
        v_ps5_priv_end(&priv);
        memset(buf, 0, 0x100);
        free(buf);
        return -1;
    }
    close(fd);
    /* Diagnostic: locate nonzero bytes in the 0x84-byte ioctl buffer without
     * exposing key bytes. The sealed input occupies 0x00..0x5f; the unwrapped
     * key was expected at 0x60..0x7f. */
    summarize_nonzero(buf, 0x84, nz, sizeof(nz));
    if (v_ps5_key_is_zero(buf + 0x60)) {
        /* If 0x60 is zero but some other 32-byte span after the sealed input is
         * nonzero, read from that span. Do not guess when the output half is all
         * zero. */
        size_t off;
        int output_all_zero = 1;
        for (off = 0x60; off < 0x84; off++) {
            if (buf[off] != 0) { output_all_zero = 0; break; }
        }
        if (!output_all_zero) {
            for (off = V_PS5_SEALED_KEY_BYTES; off + 32 <= 0x84; off++) {
                if (!v_ps5_key_is_zero(buf + off)) {
                    key_off = off;
                    break;
                }
            }
        }
    }
    memcpy(key, buf + key_off, 32);
    if (v_ps5_key_is_zero(key)) {
        /* Report whether elevation actually took effect and where bytes landed
         * so a repeat failure is diagnosable without exposing any key bytes. */
        if (why && why_sz) {
            snprintf(why, why_sz,
                     "pfsmgr unwrap returned a zero key (rc=%d euid=%d priv=%d authid=0x%llx nz=%s read=0x%02zx)",
                     rc, (int)geteuid(), priv.active, (unsigned long long)authid_after, nz, key_off);
        }
        v_ps5_priv_end(&priv);
        memset(buf, 0, 0x100);
        free(buf);
        return -1;
    }
    v_ps5_priv_end(&priv);
    memset(buf, 0, 0x100);
    free(buf);
    return 0;
}

int v_ps5_unwrap_sealed_key(const uint8_t sealed[V_PS5_SEALED_KEY_BYTES], uint8_t key[32]) {
    return v_ps5_unwrap_sealed_key_reason(sealed, key, NULL, 0);
}

static int pfsctl_try(int flags, int *err_out) {
    int fd = open("/dev/pfsctldev", flags);
    if (fd >= 0) {
        if (err_out) *err_out = 0;
        return fd;
    }
    if (err_out) *err_out = errno;
    return -1;
}

static int pfsctl_open_reason(char *why, size_t why_sz) {
    int err_ro = 0;
    int err_rw = 0;
    int fd;

    set_why(why, why_sz, "");
    /* The node is mode 0400, so the read-only open is the one that matches. */
    fd = pfsctl_try(O_RDONLY, &err_ro);
    if (fd >= 0) return fd;
    fd = pfsctl_try(O_RDWR, &err_rw);
    if (fd >= 0) return fd;
    if (why && why_sz) {
        snprintf(why, why_sz, "pfsctldev rdonly errno=%d rdwr errno=%d", err_ro, err_rw);
    }
    return -1;
}

static int pfsctl_open(void) {
    return pfsctl_open_reason(NULL, 0);
}

static int errno_unsupported(int err) {
    return err == EOPNOTSUPP || err == ENOTSUP;
}

static void append_why(char *why, size_t why_sz, const char *text) {
    size_t used;
    if (!why || why_sz == 0 || !text || !text[0]) return;
    used = strlen(why);
    if (used + 1 >= why_sz) return;
    if (used > 0) {
        snprintf(why + used, why_sz - used, "; %s", text);
    } else {
        snprintf(why, why_sz, "%s", text);
    }
}

static int param_blob_sfo(const uint8_t *blob, size_t blob_len, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len) {
    uint64_t magic;
    uint32_t ver;
    uint32_t sz;
    uint32_t off;
    if (!blob || blob_len < 20) return -1;
    memcpy(&magic, blob, 8);
    memcpy(&ver, blob + 8, 4);
    memcpy(&sz, blob + 12, 4);
    memcpy(&off, blob + 16, 4);
    if (magic != 0x4D41524150355350ULL) return -1;
    if (ver != 0 || sz == 0 || off < 20 || (uint64_t)off + sz > blob_len || sz > sfo_cap) return -1;
    if (sz < 4 || memcmp(blob + off, "\x00PSF", 4) != 0) return -1;
    memcpy(sfo, blob + off, sz);
    *sfo_len = sz;
    return 0;
}

int v_ps5_param_read_sfo_status(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len,
                                char *why, size_t why_sz, int *unsupported) {
    uint8_t *blob;
    v_ps5_param_arg arg;
    const char *devs[2];
    int d;
    int opened = 0;
    int saw_unsupported = 0;
    set_why(why, why_sz, "");
    if (unsupported) *unsupported = 0;
    if (!image_path || !sfo || !sfo_len || sfo_cap < 20) {
        set_why(why, why_sz, "param read args are invalid");
        return -1;
    }
    blob = (uint8_t *)calloc(1, V_PS5_PARAM_BYTES);
    if (!blob) {
        set_why(why, why_sz, "param read buffer alloc failed");
        return -1;
    }
    {
        v_ps5_priv_state priv;
        char priv_why[96];
        priv_why[0] = '\0';
        if (v_ps5_priv_begin(&priv, priv_why, sizeof(priv_why)) != 0) {
            if (why && why_sz) snprintf(why, why_sz, "%s", priv_why[0] ? priv_why : "privilege elevation failed");
            free(blob);
            return -1;
        }
        devs[0] = "/dev/pfsctldev";
        devs[1] = "/dev/pfsctl";
        for (d = 0; d < 2; d++) {
            int fd = open(devs[d], O_RDONLY);
            unsigned cmds[2];
            int rcs[2] = {-1, -1};
            int errs[2] = {0, 0};
            int i;
            int got = 0;
            uint64_t out = 0;
            char note[160];
            if (fd < 0) {
                if (errno != ENOENT) {
                    snprintf(note, sizeof(note), "open %s errno=%d", devs[d], errno);
                    append_why(why, why_sz, note);
                }
                continue;
            }
            opened = 1;
            cmds[0] = V_PS5_PARAM_READ;
            cmds[1] = V_PS5_PARAM_READ2;
            for (i = 0; i < 2; i++) {
                memset(blob, 0, V_PS5_PARAM_BYTES);
                memset(&arg, 0, sizeof(arg));
                arg.path = image_path;
                arg.buf = blob;
                arg.size = V_PS5_PARAM_BYTES;
                arg.out = &out;
                errno = 0;
                rcs[i] = ioctl(fd, cmds[i], &arg);
                errs[i] = errno;
                if (errno_unsupported(errs[i])) saw_unsupported = 1;
                if (rcs[i] >= 0 &&
                    param_blob_sfo(blob, V_PS5_PARAM_BYTES, sfo, sfo_cap, sfo_len) == 0) {
                    got = 1;
                    break;
                }
            }
            close(fd);
            if (got) {
                v_ps5_priv_end(&priv);
                free(blob);
                return 0;
            }
            snprintf(note, sizeof(note), "%s read rc=%d errno=%d; read2 rc=%d errno=%d",
                     devs[d] + 5, rcs[0], errs[0], rcs[1], errs[1]);
            append_why(why, why_sz, note);
        }
        if (!opened) {
            DIR *dir = opendir("/dev");
            char names[256];
            size_t off = 0;
            names[0] = '\0';
            if (!dir) {
                append_why(why, why_sz, "param device did not open");
            } else {
                struct dirent *de;
                while ((de = readdir(dir)) != NULL) {
                    const char *n = de->d_name;
                    if (strstr(n, "pfs") == NULL && strstr(n, "sbl") == NULL) continue;
                    if (off > 0 && off + 1 < sizeof(names)) names[off++] = ',';
                    {
                        size_t nlen = strlen(n);
                        size_t space = (off < sizeof(names) - 1) ? (sizeof(names) - 1 - off) : 0;
                        size_t copy = nlen < space ? nlen : space;
                        if (copy > 0) {
                            memcpy(names + off, n, copy);
                            off += copy;
                            names[off] = '\0';
                        }
                    }
                    if (off >= sizeof(names) - 1) break;
                }
                closedir(dir);
                if (names[0] == '\0') snprintf(names, sizeof(names), "none");
                {
                    char note[280];
                    snprintf(note, sizeof(note), "param device did not open; /dev pfs/sbl=[%s]", names);
                    append_why(why, why_sz, note);
                }
            }
        }
        v_ps5_priv_end(&priv);
    }
    if (unsupported) *unsupported = saw_unsupported;
    if (why && why_sz && !why[0]) set_why(why, why_sz, "param read failed");
    free(blob);
    return -1;
}

int v_ps5_param_read_sfo_reason(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len,
                                char *why, size_t why_sz) {
    return v_ps5_param_read_sfo_status(image_path, sfo, sfo_cap, sfo_len, why, why_sz, NULL);
}

int v_ps5_param_read_sfo(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len) {
    return v_ps5_param_read_sfo_reason(image_path, sfo, sfo_cap, sfo_len, NULL, 0);
}

int v_ps5_param_write_sfo_status(const char *image_path, const uint8_t *sfo, size_t sfo_len, int *unsupported) {
    uint8_t *blob;
    v_ps5_param_arg arg;
    uint64_t magic = 0x4D41524150355350ULL;
    uint32_t ver = 0;
    uint32_t off = 20;
    int rc = -1;
    int saw_unsupported = 0;
    uint8_t *check;
    size_t check_len = 0;
    char want[32];
    char got[32];
    const char *devs[2];
    int d;
    if (unsupported) *unsupported = 0;
    if (!image_path || !sfo || sfo_len < 20 || sfo_len > V_PS5_PARAM_BYTES - 20) return -1;
    blob = (uint8_t *)calloc(1, V_PS5_PARAM_BYTES);
    if (!blob) return -1;
    memcpy(blob, &magic, 8);
    memcpy(blob + 8, &ver, 4);
    memcpy(blob + 12, &sfo_len, 4);
    memcpy(blob + 16, &off, 4);
    memcpy(blob + 20, sfo, sfo_len);
    {
        v_ps5_priv_state priv;
        if (v_ps5_priv_begin(&priv, NULL, 0) != 0) {
            free(blob);
            return -1;
        }
        devs[0] = "/dev/pfsctldev";
        devs[1] = "/dev/pfsctl";
        for (d = 0; d < 2 && rc < 0; d++) {
            int fd = open(devs[d], O_RDONLY);
            unsigned cmds[2];
            int i;
            uint64_t out = 0;
            if (fd < 0) continue;
            cmds[0] = V_PS5_PARAM_WRITE;
            cmds[1] = V_PS5_PARAM_WRITE2;
            for (i = 0; i < 2; i++) {
                memset(&arg, 0, sizeof(arg));
                arg.path = image_path;
                arg.buf = blob;
                arg.size = V_PS5_PARAM_BYTES;
                arg.out = &out;
                errno = 0;
                rc = ioctl(fd, cmds[i], &arg);
                if (errno_unsupported(errno)) saw_unsupported = 1;
                if (rc >= 0) break;
            }
            close(fd);
        }
        v_ps5_priv_end(&priv);
    }
    free(blob);
    if (unsupported) *unsupported = saw_unsupported;
    if (rc < 0) return -1;
    check = (uint8_t *)malloc(V_PS5_PARAM_BYTES);
    if (!check) return -1;
    if (v_ps5_param_read_sfo(image_path, check, V_PS5_PARAM_BYTES, &check_len) != 0) {
        free(check);
        return -1;
    }
    if (check_len != sfo_len || memcmp(check, sfo, sfo_len) != 0) {
        if (v_ps5_sfo_account_id(sfo, sfo_len, want, sizeof(want)) == 0 &&
            v_ps5_sfo_account_id(check, check_len, got, sizeof(got)) == 0 &&
            strcmp(want, got) == 0) {
            free(check);
            return 0;
        }
        free(check);
        return -1;
    }
    free(check);
    return 0;
}

int v_ps5_param_write_sfo(const char *image_path, const uint8_t *sfo, size_t sfo_len) {
    return v_ps5_param_write_sfo_status(image_path, sfo, sfo_len, NULL);
}

#endif
