#include "velocity_savemgr/identity.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define VSM_USERNAME_DAT_MAX 64
#define VSM_PARAM_MAX (64 * 1024)

static vsm_account_lookup_fn g_account_lookup;

int vsm_username_from_dat(const unsigned char *bytes, size_t len, char *out, size_t out_sz) {
    size_t i;
    size_t n = 0;
    if (!bytes || !out || out_sz < 2 || len == 0 || len > VSM_USERNAME_DAT_MAX) {
        return -1;
    }
    out[0] = '\0';
    for (i = 0; i < len; i++) {
        unsigned char ch = bytes[i];
        if (ch == 0) {
            break;
        }
        if (ch < 0x20 || ch > 0x7e) {
            return -1;
        }
        if (n + 1 >= out_sz) {
            return -1;
        }
        out[n++] = (char)ch;
    }
    out[n] = '\0';
    return n ? 0 : -1;
}

int vsm_username_read(const char *path, char *out, size_t out_sz) {
    FILE *f;
    unsigned char buf[VSM_USERNAME_DAT_MAX + 1];
    size_t got;
    if (!path || !out || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    got = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (got == 0 || got > VSM_USERNAME_DAT_MAX) {
        return -1;
    }
    return vsm_username_from_dat(buf, got, out, out_sz);
}

static const char *skip_ws(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
        p++;
    }
    return p;
}

static const char *find_key(const char *json, size_t len, const char *key) {
    char needle[80];
    const char *p;
    const char *end = json + len;
    int n = snprintf(needle, sizeof(needle), "\"%s\"", key);
    if (n < 0 || (size_t)n >= sizeof(needle)) {
        return NULL;
    }
    p = json;
    while (p < end) {
        const char *hit = strstr(p, needle);
        if (!hit || hit >= end) {
            return NULL;
        }
        p = hit + (size_t)n;
        p = skip_ws(p, end);
        if (p < end && *p == ':') {
            return p + 1;
        }
    }
    return NULL;
}

static int copy_json_string(const char *p, const char *end, char *out, size_t out_sz) {
    size_t n = 0;
    p = skip_ws(p, end);
    if (p >= end || *p != '"') {
        return -1;
    }
    p++;
    while (p < end && *p != '"') {
        unsigned char ch = (unsigned char)*p;
        if (ch < 0x20 || ch == '\\') {
            return -1;
        }
        if (n + 1 >= out_sz) {
            return -1;
        }
        out[n++] = (char)ch;
        p++;
    }
    if (p >= end || *p != '"' || n == 0) {
        return -1;
    }
    out[n] = '\0';
    return 0;
}

static const char *object_slice(const char *start, const char *end, const char **slice_end) {
    int depth = 0;
    int in_string = 0;
    const char *p;
    start = skip_ws(start, end);
    if (start >= end || *start != '{') {
        return NULL;
    }
    for (p = start; p < end; p++) {
        char ch = *p;
        if (in_string) {
            if (ch == '\\' && p + 1 < end) {
                p++;
                continue;
            }
            if (ch == '"') {
                in_string = 0;
            }
            continue;
        }
        if (ch == '"') {
            in_string = 1;
            continue;
        }
        if (ch == '{') {
            depth++;
        } else if (ch == '}') {
            depth--;
            if (depth == 0) {
                *slice_end = p + 1;
                return start;
            }
        }
    }
    return NULL;
}

int vsm_title_name_from_param(const char *json, size_t len, char *out, size_t out_sz) {
    const char *end;
    const char *localized;
    const char *slice_end = NULL;
    const char *slice;
    char language[32];
    char err[80];
    vsm_json *root;
    vsm_json *lang;
    const char *name;
    if (!json || !out || out_sz < 2 || len == 0 || len > VSM_PARAM_MAX) {
        return -1;
    }
    out[0] = '\0';
    end = json + len;
    localized = find_key(json, len, "localizedParameters");
    if (!localized) {
        return -1;
    }
    slice = object_slice(localized, end, &slice_end);
    if (!slice || !slice_end) {
        return -1;
    }
    root = vsm_json_parse(slice, (size_t)(slice_end - slice), err, sizeof(err));
    if (!root) {
        return -1;
    }
    language[0] = '\0';
    if (copy_json_string(find_key(slice, (size_t)(slice_end - slice), "defaultLanguage"), slice_end,
                         language, sizeof(language)) != 0) {
        snprintf(language, sizeof(language), "en-US");
    }
    lang = vsm_json_get(root, language);
    if (!lang) {
        lang = vsm_json_get(root, "en-US");
    }
    name = lang ? vsm_json_string(vsm_json_get(lang, "titleName")) : NULL;
    if (!name || !name[0] || strlen(name) >= out_sz) {
        vsm_json_free(root);
        return -1;
    }
    snprintf(out, out_sz, "%s", name);
    vsm_json_free(root);
    return 0;
}

int vsm_title_name_read(const char *appmeta_root, const char *title_id, char *out, size_t out_sz) {
    char path[512];
    FILE *f;
    char *text;
    long n;
    size_t got;
    int rc;
    if (!appmeta_root || !title_id || !vsm_id_ok(title_id) || !out || out_sz == 0) {
        return -1;
    }
    out[0] = '\0';
    if (snprintf(path, sizeof(path), "%s/%s/param.json", appmeta_root, title_id) >= (int)sizeof(path)) {
        return -1;
    }
    f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    n = ftell(f);
    if (n <= 0 || n > VSM_PARAM_MAX) {
        fclose(f);
        return -1;
    }
    rewind(f);
    text = malloc((size_t)n + 1);
    if (!text) {
        fclose(f);
        return -1;
    }
    got = fread(text, 1, (size_t)n, f);
    fclose(f);
    text[got] = '\0';
    rc = vsm_title_name_from_param(text, got, out, out_sz);
    free(text);
    return rc;
}

void vsm_format_mtime(long unix_seconds, char *out, size_t out_sz) {
    time_t when = (time_t)unix_seconds;
    struct tm tm;
    if (!out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    if (unix_seconds < 0 || !gmtime_r(&when, &tm)) {
        snprintf(out, out_sz, "unknown");
        return;
    }
    if (strftime(out, out_sz, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0) {
        snprintf(out, out_sz, "unknown");
    }
}

void vsm_set_account_lookup(vsm_account_lookup_fn fn) {
    g_account_lookup = fn;
}

int vsm_account_lookup(const char *uid, char *account_id, size_t account_sz) {
    if (!g_account_lookup || !uid || !account_id || account_sz == 0) {
        return -1;
    }
    account_id[0] = '\0';
    return g_account_lookup(uid, account_id, account_sz);
}
