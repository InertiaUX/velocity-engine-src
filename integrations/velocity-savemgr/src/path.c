#include "velocity_savemgr/path.h"

#include <stdio.h>
#include <string.h>

static int is_id_char(char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
           (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
}

int vsm_id_ok(const char *id) {
    size_t i;
    size_t n;
    if (!id || !id[0]) {
        return 0;
    }
    n = strlen(id);
    if (n > 64) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (!is_id_char(id[i])) {
            return 0;
        }
    }
    return 1;
}

int vsm_query_value_ok(const char *value) {
    size_t i;
    size_t n;
    if (!value) {
        return 0;
    }
    n = strlen(value);
    if (n > 64) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)value[i];
        if (ch < 0x20 || ch == '/' || ch == '\\' || ch == '.' || ch == '%' || ch == '?' ||
            ch == '#' || ch == '&' || ch == '=') {
            return 0;
        }
    }
    return 1;
}

int vsm_static_rel_ok(const char *rel) {
    size_t i;
    if (!rel || !rel[0] || rel[0] == '/' || strstr(rel, "..") || strchr(rel, '\\')) {
        return 0;
    }
    for (i = 0; rel[i]; i++) {
        unsigned char ch = (unsigned char)rel[i];
        if (ch < 0x20 || ch == '%') {
            return 0;
        }
    }
    return 1;
}

int vsm_join_under(const char *root, const char *rel, char *out, size_t out_sz) {
    int n;
    if (!root || !rel || !out || out_sz == 0) {
        return -1;
    }
    if (!vsm_static_rel_ok(rel)) {
        return -1;
    }
    n = snprintf(out, out_sz, "%s/%s", root, rel);
    if (n < 0 || (size_t)n >= out_sz) {
        return -1;
    }
    return 0;
}
