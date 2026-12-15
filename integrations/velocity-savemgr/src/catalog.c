#include "velocity_savemgr/catalog.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/path.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int copy_field(char *dst, size_t dst_sz, const char *src) {
    if (!src || strlen(src) >= dst_sz) {
        return -1;
    }
    snprintf(dst, dst_sz, "%s", src);
    return 0;
}

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long n;
    char *buf;
    size_t got;
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    n = ftell(f);
    if (n < 0 || n > 64 * 1024) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    buf = malloc((size_t)n + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = '\0';
    *out_len = got;
    return buf;
}

static int load_users(vsm_json *arr, vsm_catalog *catalog, char *err, size_t err_sz) {
    size_t i;
    if (!arr || arr->type != VSM_JSON_ARRAY) {
        snprintf(err, err_sz, "users must be an array");
        return -1;
    }
    if (arr->as.array.count > VSM_MAX_USERS) {
        snprintf(err, err_sz, "too many users");
        return -1;
    }
    for (i = 0; i < arr->as.array.count; i++) {
        vsm_json *obj = arr->as.array.items[i];
        const char *uid = vsm_json_string(vsm_json_get(obj, "uid"));
        const char *username = vsm_json_string(vsm_json_get(obj, "username"));
        const char *account_id = vsm_json_string(vsm_json_get(obj, "account_id"));
        if (!uid || !username || !vsm_id_ok(uid)) {
            snprintf(err, err_sz, "invalid user record");
            return -1;
        }
        if (copy_field(catalog->users[i].uid, sizeof(catalog->users[i].uid), uid) != 0 ||
            copy_field(catalog->users[i].username, sizeof(catalog->users[i].username), username) != 0) {
            snprintf(err, err_sz, "user field too long");
            return -1;
        }
        catalog->users[i].account_id[0] = '\0';
        catalog->users[i].account_source[0] = '\0';
        if (account_id && account_id[0] &&
            copy_field(catalog->users[i].account_id, sizeof(catalog->users[i].account_id), account_id) != 0) {
            snprintf(err, err_sz, "user account id too long");
            return -1;
        }
    }
    catalog->user_count = arr->as.array.count;
    return 0;
}

static int load_saves(vsm_json *arr, vsm_catalog *catalog, char *err, size_t err_sz) {
    size_t i;
    if (!arr || arr->type != VSM_JSON_ARRAY) {
        snprintf(err, err_sz, "saves must be an array");
        return -1;
    }
    if (arr->as.array.count > VSM_MAX_SAVES) {
        snprintf(err, err_sz, "too many saves");
        return -1;
    }
    for (i = 0; i < arr->as.array.count; i++) {
        vsm_json *obj = arr->as.array.items[i];
        vsm_save *save = &catalog->saves[i];
        const char *id = vsm_json_string(vsm_json_get(obj, "id"));
        const char *uid = vsm_json_string(vsm_json_get(obj, "uid"));
        const char *platform = vsm_json_string(vsm_json_get(obj, "platform"));
        const char *title_id = vsm_json_string(vsm_json_get(obj, "title_id"));
        const char *title_name = vsm_json_string(vsm_json_get(obj, "title_name"));
        const char *save_name = vsm_json_string(vsm_json_get(obj, "save_name"));
        const char *modified_at = vsm_json_string(vsm_json_get(obj, "modified_at"));
        const char *path_field = vsm_json_string(vsm_json_get(obj, "path"));
        const char *account_id = vsm_json_string(vsm_json_get(obj, "account_id"));
        long size_bytes = vsm_json_number(vsm_json_get(obj, "size_bytes"), -1);
        if (!id || !uid || !platform || !title_id || !title_name || !save_name || !modified_at ||
            size_bytes < 0 || !vsm_id_ok(id) || !vsm_id_ok(uid)) {
            snprintf(err, err_sz, "invalid save record");
            return -1;
        }
        if (strcmp(platform, "ps5") != 0 && strcmp(platform, "ps4") != 0) {
            snprintf(err, err_sz, "unsupported platform");
            return -1;
        }
        if (copy_field(save->id, sizeof(save->id), id) != 0 ||
            copy_field(save->uid, sizeof(save->uid), uid) != 0 ||
            copy_field(save->platform, sizeof(save->platform), platform) != 0 ||
            copy_field(save->title_id, sizeof(save->title_id), title_id) != 0 ||
            copy_field(save->title_name, sizeof(save->title_name), title_name) != 0 ||
            copy_field(save->save_name, sizeof(save->save_name), save_name) != 0 ||
            copy_field(save->modified_at, sizeof(save->modified_at), modified_at) != 0) {
            snprintf(err, err_sz, "save field too long");
            return -1;
        }
        save->size_bytes = size_bytes;
        save->path[0] = '\0';
        save->account_id[0] = '\0';
        save->container_kind[0] = '\0';
        save->header_hex[0] = '\0';
        if (account_id && account_id[0] &&
            copy_field(save->account_id, sizeof(save->account_id), account_id) != 0) {
            snprintf(err, err_sz, "save account id too long");
            return -1;
        }
        if (path_field && path_field[0]) {
            if (copy_field(save->path, sizeof(save->path), path_field) != 0) {
                snprintf(err, err_sz, "save path too long");
                return -1;
            }
        }
    }
    catalog->save_count = arr->as.array.count;
    return 0;
}

static int load_usb(vsm_json *arr, vsm_catalog *catalog, char *err, size_t err_sz) {
    size_t i;
    if (!arr || arr->type != VSM_JSON_ARRAY) {
        snprintf(err, err_sz, "usb must be an array");
        return -1;
    }
    if (arr->as.array.count > VSM_MAX_USB) {
        snprintf(err, err_sz, "too many usb devices");
        return -1;
    }
    for (i = 0; i < arr->as.array.count; i++) {
        vsm_json *obj = arr->as.array.items[i];
        const char *id = vsm_json_string(vsm_json_get(obj, "id"));
        const char *label = vsm_json_string(vsm_json_get(obj, "label"));
        if (!id || !label || !vsm_id_ok(id)) {
            snprintf(err, err_sz, "invalid usb record");
            return -1;
        }
        if (copy_field(catalog->usb[i].id, sizeof(catalog->usb[i].id), id) != 0 ||
            copy_field(catalog->usb[i].label, sizeof(catalog->usb[i].label), label) != 0) {
            snprintf(err, err_sz, "usb field too long");
            return -1;
        }
        catalog->usb[i].present = vsm_json_bool(vsm_json_get(obj, "present"), 0);
    }
    catalog->usb_count = arr->as.array.count;
    return 0;
}

int vsm_catalog_load(const char *path, vsm_catalog *catalog, char *err, size_t err_sz) {
    size_t len = 0;
    char *text;
    vsm_json *root;
    memset(catalog, 0, sizeof(*catalog));
    if (err && err_sz) {
        err[0] = '\0';
    }
    text = read_file(path, &len);
    if (!text) {
        snprintf(err, err_sz, "could not read catalog");
        return -1;
    }
    root = vsm_json_parse(text, len, err, err_sz);
    free(text);
    if (!root) {
        return -1;
    }
    if (load_users(vsm_json_get(root, "users"), catalog, err, err_sz) != 0 ||
        load_saves(vsm_json_get(root, "saves"), catalog, err, err_sz) != 0 ||
        load_usb(vsm_json_get(root, "usb"), catalog, err, err_sz) != 0) {
        vsm_json_free(root);
        return -1;
    }
    vsm_json_free(root);
    return 0;
}

const vsm_save *vsm_catalog_find_save(const vsm_catalog *catalog, const char *id) {
    size_t i;
    if (!catalog || !id) {
        return NULL;
    }
    for (i = 0; i < catalog->save_count; i++) {
        if (strcmp(catalog->saves[i].id, id) == 0) {
            return &catalog->saves[i];
        }
    }
    return NULL;
}
