#include "velocity/zipscan.h"
#include "velocity/artifact.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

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
        m->compressed_size = rd32(hdr + 20);
        m->uncompressed_size = rd32(hdr + 24);
        m->unsafe = name_is_unsafe(name);
        if (m->unsafe) out->unsafe_member = 1;
        if (basename_is_sfo(name)) out->has_param_sfo = 1;
    }
    fclose(f);
    return err;
}
