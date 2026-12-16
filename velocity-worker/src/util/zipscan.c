#include "velocity/zipscan.h"
#include "velocity/artifact.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define V_ZIP_EXTRACT_MAX (512ull * 1024ull * 1024ull)

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int name_is_unsafe(const char *name) {
    if (!name || !name[0]) return 1;
    if (name[0] == '/' || name[0] == '\\') return 1;
    if (strstr(name, "..") != NULL) return 1;
    if (strchr(name, '\\') != NULL) return 1;
    if (!v_path_is_safe_relative(name) && name[strlen(name) - 1] != '/') {
        /* Directories in ZIP often end with '/'; still reject traversal. */
        if (strstr(name, "..") != NULL || name[0] == '/') return 1;
    }
    return 0;
}

static int basename_is_sfo(const char *name) {
    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    return strcasecmp(base, "PARAM.SFO") == 0;
}

static long find_eocd(FILE *f, long file_size) {
    long window = file_size < 65557 ? file_size : 65557;
    if (window < 22) return -1;
    uint8_t *buf = (uint8_t *)malloc((size_t)window);
    if (!buf) return -1;
    if (fseek(f, file_size - window, SEEK_SET) != 0) { free(buf); return -1; }
    size_t n = fread(buf, 1, (size_t)window, f);
    long found = -1;
    if (n >= 22) {
        for (long i = (long)n - 22; i >= 0; --i) {
            if (rd32(buf + i) == 0x06054b50u) {
                found = (file_size - window) + i;
                break;
            }
        }
    }
    free(buf);
    return found;
}

v_error v_zip_scan_file(const char *path, v_zip_scan *out) {
    v_error err; v_error_clear(&err);
    if (!path || !out) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "zip scan requires path and output", NULL);
        return err;
    }
    memset(out, 0, sizeof(*out));
    FILE *f = fopen(path, "rb");
    if (!f) {
        v_error_set(&err, VERR_IO, "failed to open ZIP", path);
        return err;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        v_error_set(&err, VERR_IO, "failed to size ZIP", path);
        return err;
    }
    long file_size = ftell(f);
    if (file_size < 22) {
        fclose(f);
        v_error_set(&err, VERR_VALIDATION_FAILED, "ZIP is too small", path);
        return err;
    }
    long eocd = find_eocd(f, file_size);
    if (eocd < 0) {
        fclose(f);
        v_error_set(&err, VERR_VALIDATION_FAILED, "ZIP end of central directory not found", path);
        return err;
    }
    uint8_t eocd_buf[22];
    if (fseek(f, eocd, SEEK_SET) != 0 || fread(eocd_buf, 1, 22, f) != 22) {
        fclose(f);
        v_error_set(&err, VERR_IO, "failed to read ZIP EOCD", path);
        return err;
    }
    uint16_t entries = rd16(eocd_buf + 10);
    uint32_t cd_size = rd32(eocd_buf + 12);
    uint32_t cd_off = rd32(eocd_buf + 16);
    if (cd_off == 0xffffffffu || cd_size == 0xffffffffu || entries == 0xffffu) {
        fclose(f);
        snprintf(out->warning, sizeof(out->warning), "ZIP64 archives are not scanned");
        v_error_set(&err, VERR_VALIDATION_FAILED, "ZIP64 is unsupported", path);
        return err;
    }
    if ((uint64_t)cd_off + (uint64_t)cd_size > (uint64_t)file_size) {
        fclose(f);
        v_error_set(&err, VERR_VALIDATION_FAILED, "ZIP central directory is out of range", path);
        return err;
    }
    if (fseek(f, (long)cd_off, SEEK_SET) != 0) {
        fclose(f);
        v_error_set(&err, VERR_IO, "failed to seek ZIP central directory", path);
        return err;
    }

    for (uint16_t i = 0; i < entries; ++i) {
        uint8_t hdr[46];
        if (fread(hdr, 1, 46, f) != 46) {
            fclose(f);
            v_error_set(&err, VERR_VALIDATION_FAILED, "truncated ZIP central directory", path);
            return err;
        }
        if (rd32(hdr) != 0x02014b50u) {
            fclose(f);
            v_error_set(&err, VERR_VALIDATION_FAILED, "invalid ZIP central directory signature", path);
            return err;
        }
        uint16_t name_len = rd16(hdr + 28);
        uint16_t extra_len = rd16(hdr + 30);
        uint16_t comment_len = rd16(hdr + 32);
        if (name_len >= V_ZIP_NAME_MAX) {
            fclose(f);
            v_error_set(&err, VERR_VALIDATION_FAILED, "ZIP member name is too long", path);
            return err;
        }
        char name[V_ZIP_NAME_MAX];
        if (name_len > 0 && fread(name, 1, name_len, f) != name_len) {
            fclose(f);
            v_error_set(&err, VERR_VALIDATION_FAILED, "truncated ZIP member name", path);
            return err;
        }
        name[name_len] = '\0';
        if (fseek(f, (long)extra_len + (long)comment_len, SEEK_CUR) != 0) {
            fclose(f);
            v_error_set(&err, VERR_IO, "failed to skip ZIP extra fields", path);
            return err;
        }
        if (out->count >= V_ZIP_MAX_MEMBERS) {
            out->truncated = 1;
            snprintf(out->warning, sizeof(out->warning), "ZIP member list truncated at %d entries", V_ZIP_MAX_MEMBERS);
            break;
        }
        v_zip_member *m = &out->members[out->count++];
        snprintf(m->name, sizeof(m->name), "%s", name);
        m->flags = rd16(hdr + 8);
        m->method = rd16(hdr + 10);
        m->compressed_size = rd32(hdr + 20);
        m->uncompressed_size = rd32(hdr + 24);
        m->local_offset = rd32(hdr + 42);
        m->unsafe = name_is_unsafe(name);
        if (m->unsafe) out->unsafe_member = 1;
        if (basename_is_sfo(name)) out->has_param_sfo = 1;
    }
    fclose(f);
    return err;
}

static int component_ok(const char *comp, size_t n) {
    if (n == 0 || n > 200) return 0;
    if (n == 1 && comp[0] == '.') return 0;
    if (n == 2 && comp[0] == '.' && comp[1] == '.') return 0;
    return 1;
}

static int append_component(char *path, size_t cap, const char *comp, size_t n) {
    size_t len = strlen(path);
    if (!component_ok(comp, n) || len + 1 + n + 1 > cap) return -1;
    path[len] = '/';
    memcpy(path + len + 1, comp, n);
    path[len + 1 + n] = '\0';
    return 0;
}

static int make_tree_path(const char *root, const char *rel, int as_dir, char *out, size_t out_sz) {
    const char *cursor = rel;
    struct stat st;
    if (!root || !rel || !out || snprintf(out, out_sz, "%s", root) >= (int)out_sz) return -1;
    while (*cursor) {
        const char *slash = strchr(cursor, '/');
        size_t n = slash ? (size_t)(slash - cursor) : strlen(cursor);
        int last = slash == NULL || slash[1] == '\0';
        if (n == 0) {
            cursor = slash ? slash + 1 : cursor + n;
            if (!slash) break;
            continue;
        }
        if (append_component(out, out_sz, cursor, n) != 0) return -1;
        if (lstat(out, &st) == 0) {
            if (S_ISLNK(st.st_mode)) return -1;
            if (last && !as_dir) {
                if (!S_ISREG(st.st_mode)) return -1;
            } else if (!S_ISDIR(st.st_mode)) {
                return -1;
            }
        } else if (!last || as_dir) {
            if (mkdir(out, 0700) != 0) return -1;
        }
        if (!slash) break;
        cursor = slash + 1;
    }
    return 0;
}

static int prepare_dest_dir(const char *dst_dir) {
    struct stat st;
    if (lstat(dst_dir, &st) == 0) {
        if (S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) return 0;
        if (!S_ISREG(st.st_mode) || unlink(dst_dir) != 0) return -1;
    }
    return mkdir(dst_dir, 0700) == 0 || errno == EEXIST ? 0 : -1;
}

v_error v_zip_extract_stored(const char *zip_path, const char *dst_dir) {
    v_error err;
    v_zip_scan scan;
    FILE *zip;
    long file_size;
    uint64_t total = 0;
    size_t i;
    v_error_clear(&err);
    if (!zip_path || !dst_dir || !dst_dir[0]) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "zip extract requires a zip and a directory", NULL);
        return err;
    }
    err = v_zip_scan_file(zip_path, &scan);
    if (err.code != VERR_OK) return err;
    if (scan.unsafe_member) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "save archive contains an unsafe path", zip_path);
        return err;
    }
    if (scan.truncated || scan.count == 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "save archive could not be listed", zip_path);
        return err;
    }
    for (i = 0; i < scan.count; ++i) {
        total += scan.members[i].uncompressed_size;
    }
    if (total == 0 || total > V_ZIP_EXTRACT_MAX) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "save archive is empty or too large", zip_path);
        return err;
    }
    if (prepare_dest_dir(dst_dir) != 0) {
        v_error_set(&err, VERR_IO, "failed to create save directory", dst_dir);
        return err;
    }
    zip = fopen(zip_path, "rb");
    if (!zip) {
        v_error_set(&err, VERR_IO, "failed to open save archive", zip_path);
        return err;
    }
    if (fseek(zip, 0, SEEK_END) != 0) {
        fclose(zip);
        v_error_set(&err, VERR_IO, "failed to size save archive", zip_path);
        return err;
    }
    file_size = ftell(zip);
    for (i = 0; i < scan.count; ++i) {
        v_zip_member *m = &scan.members[i];
        uint8_t hdr[30];
        uint16_t name_len;
        uint16_t extra_len;
        char dest[V_PATH_MAX];
        int as_dir;
        long data_at;
        uint32_t left;
        FILE *out;
        if (m->method != 0 || (m->flags & 0x1u) || (m->flags & 0x8u) ||
            m->compressed_size != m->uncompressed_size) {
            fclose(zip);
            v_error_set(&err, VERR_VALIDATION_FAILED,
                        "save archive is compressed", zip_path);
            return err;
        }
        as_dir = m->name[0] && m->name[strlen(m->name) - 1] == '/';
        if ((uint64_t)m->local_offset + 30 > (uint64_t)file_size ||
            fseek(zip, (long)m->local_offset, SEEK_SET) != 0 ||
            fread(hdr, 1, 30, zip) != 30 || rd32(hdr) != 0x04034b50u) {
            fclose(zip);
            v_error_set(&err, VERR_VALIDATION_FAILED, "save archive local header is invalid", zip_path);
            return err;
        }
        name_len = rd16(hdr + 26);
        extra_len = rd16(hdr + 28);
        data_at = (long)m->local_offset + 30 + (long)name_len + (long)extra_len;
        if (data_at < 0 || (uint64_t)data_at + (uint64_t)m->compressed_size > (uint64_t)file_size) {
            fclose(zip);
            v_error_set(&err, VERR_VALIDATION_FAILED, "save archive member is out of range", m->name);
            return err;
        }
        if (make_tree_path(dst_dir, m->name, as_dir, dest, sizeof(dest)) != 0) {
            fclose(zip);
            v_error_set(&err, VERR_VALIDATION_FAILED, "save archive path is not safe", m->name);
            return err;
        }
        if (as_dir) continue;
        if (fseek(zip, data_at, SEEK_SET) != 0) {
            fclose(zip);
            v_error_set(&err, VERR_IO, "failed to read save archive member", m->name);
            return err;
        }
        out = fopen(dest, "wb");
        if (!out) {
            fclose(zip);
            v_error_set(&err, VERR_IO, "failed to write save file", dest);
            return err;
        }
        left = m->uncompressed_size;
        while (left > 0) {
            uint8_t buf[8192];
            size_t chunk = left > sizeof(buf) ? sizeof(buf) : (size_t)left;
            if (fread(buf, 1, chunk, zip) != chunk || fwrite(buf, 1, chunk, out) != chunk) {
                fclose(out);
                fclose(zip);
                v_error_set(&err, VERR_IO, "failed to copy save archive member", m->name);
                return err;
            }
            left -= (uint32_t)chunk;
        }
        if (fclose(out) != 0) {
            fclose(zip);
            v_error_set(&err, VERR_IO, "failed to finish save file", dest);
            return err;
        }
    }
    fclose(zip);
    return err;
}
