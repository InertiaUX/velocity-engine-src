#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/identity.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/path.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int sanitize_id(const char *in, char *out, size_t out_sz) {
    size_t n = 0;
    size_t i;
    if (!in || !out || out_sz < 2) {
        return -1;
    }
    for (i = 0; in[i] && n + 1 < out_sz && n < 64; i++) {
        char ch = in[i];
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
            ch == '_' || ch == '-') {
            out[n++] = ch;
        } else {
            out[n++] = '_';
        }
    }
    out[n] = '\0';
    return n ? 0 : -1;
}

static int add_user(vsm_catalog *catalog, const char *uid) {
    size_t i;
    char username[33];
    char path[512];
    if (!vsm_id_ok(uid)) {
        return 0;
    }
    for (i = 0; i < catalog->user_count; i++) {
        if (strcmp(catalog->users[i].uid, uid) == 0) {
            return 0;
        }
    }
    if (catalog->user_count >= VSM_MAX_USERS) {
        return 0;
    }
    snprintf(username, sizeof(username), "%s", uid);
    if (snprintf(path, sizeof(path), "/user/home/%s/username.dat", uid) < (int)sizeof(path)) {
        char named[33];
        if (vsm_username_read(path, named, sizeof(named)) == 0) {
            snprintf(username, sizeof(username), "%s", named);
        }
    }
    snprintf(catalog->users[catalog->user_count].uid, sizeof(catalog->users[0].uid), "%s", uid);
    snprintf(catalog->users[catalog->user_count].username, sizeof(catalog->users[0].username), "%s",
             username);
    catalog->users[catalog->user_count].account_id[0] = '\0';
    catalog->users[catalog->user_count].account_source[0] = '\0';
    catalog->user_count++;
    return 0;
}

static void add_save(vsm_catalog *catalog, const char *uid, const char *platform, const char *title_id,
                     const char *save_name, const char *path) {
    vsm_save *save;
    char id[65];
    char title_name[65];
    struct stat st;
    if (catalog->save_count >= VSM_MAX_SAVES) {
        return;
    }
    snprintf(id, sizeof(id), "%s_%s_%s", uid, title_id, save_name);
    if (sanitize_id(id, id, sizeof(id)) != 0 || !vsm_id_ok(id)) {
        return;
    }
    save = &catalog->saves[catalog->save_count];
    memset(save, 0, sizeof(*save));
    snprintf(save->id, sizeof(save->id), "%s", id);
    snprintf(save->uid, sizeof(save->uid), "%s", uid);
    snprintf(save->platform, sizeof(save->platform), "%s", platform);
    snprintf(save->title_id, sizeof(save->title_id), "%s", title_id);
    snprintf(title_name, sizeof(title_name), "%s", title_id);
    if (vsm_title_name_read("/user/appmeta", title_id, title_name, sizeof(title_name)) != 0) {
        snprintf(title_name, sizeof(title_name), "%s", title_id);
    }
    snprintf(save->title_name, sizeof(save->title_name), "%s", title_name);
    snprintf(save->save_name, sizeof(save->save_name), "%s", save_name);
    if (stat(path, &st) == 0) {
        save->size_bytes = (long)st.st_size;
        vsm_format_mtime((long)st.st_mtime, save->modified_at, sizeof(save->modified_at));
    } else {
        save->size_bytes = 0;
        snprintf(save->modified_at, sizeof(save->modified_at), "unknown");
    }
    snprintf(save->path, sizeof(save->path), "%s", path);
    catalog->save_count++;
}

static void scan_title_dir(vsm_catalog *catalog, const char *uid, const char *platform,
                           const char *title_path, const char *title_id) {
    DIR *dir = opendir(title_path);
    struct dirent *de;
    if (!dir) {
        return;
    }
    while ((de = readdir(dir)) != NULL) {
        char save_path[512];
        struct stat st;
        if (de->d_name[0] == '.') {
            continue;
        }
        if (snprintf(save_path, sizeof(save_path), "%s/%s", title_path, de->d_name) >= (int)sizeof(save_path)) {
            continue;
        }
        if (stat(save_path, &st) != 0) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            add_save(catalog, uid, platform, title_id, de->d_name, save_path);
            continue;
        }
        if (S_ISREG(st.st_mode)) {
            vsm_detect info;
            const char *dot = strrchr(de->d_name, '.');
            if (dot && strcasecmp(dot, ".bin") == 0) {
                continue;
            }
            if (vsm_detect_path(save_path, &info) != 0) {
                continue;
            }
            if (strcmp(info.container_kind, "ps4_image") != 0 && strcmp(info.container_kind, "ps5_image") != 0) {
                continue;
            }
            add_save(catalog, uid, info.platform[0] && strcmp(info.platform, "unknown") != 0 ? info.platform : platform,
                     title_id, de->d_name, save_path);
        }
    }
    closedir(dir);
}

static void scan_savedata(vsm_catalog *catalog, const char *uid, const char *root, const char *platform) {
    DIR *dir = opendir(root);
    struct dirent *de;
    if (!dir) {
        return;
    }
    while ((de = readdir(dir)) != NULL) {
        char title_path[512];
        struct stat st;
        if (de->d_name[0] == '.') {
            continue;
        }
        if (snprintf(title_path, sizeof(title_path), "%s/%s", root, de->d_name) >= (int)sizeof(title_path)) {
            continue;
        }
        if (stat(title_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            continue;
        }
        scan_title_dir(catalog, uid, platform, title_path, de->d_name);
    }
    closedir(dir);
}

static int ps5_load(vsm_adapter *adapter, const char *fixtures_dir, char *err, size_t err_sz) {
    DIR *homes;
    struct dirent *de;
    (void)fixtures_dir;
    memset(&adapter->catalog, 0, sizeof(adapter->catalog));
    snprintf(adapter->data_root, sizeof(adapter->data_root), "/user/home");
    snprintf(adapter->work_root, sizeof(adapter->work_root), "/data/velocity");
    (void)vsm_layout_prepare(adapter);
    homes = opendir("/user/home");
    if (!homes) {
        snprintf(err, err_sz, "console user directory is not readable yet");
        err[0] = '\0';
        return 0;
    }
    while ((de = readdir(homes)) != NULL) {
        char savedata[512];
        char savedata4[512];
        if (de->d_name[0] == '.') {
            continue;
        }
        add_user(&adapter->catalog, de->d_name);
        snprintf(savedata, sizeof(savedata), "/user/home/%s/savedata_prospero", de->d_name);
        snprintf(savedata4, sizeof(savedata4), "/user/home/%s/savedata", de->d_name);
        scan_savedata(&adapter->catalog, de->d_name, savedata, "ps5");
        scan_savedata(&adapter->catalog, de->d_name, savedata4, "ps4");
    }
    closedir(homes);
    {
        static const char *usb_ids[] = { "usb0", "usb1" };
        static const char *usb_paths[] = { "/mnt/usb0", "/mnt/usb1" };
        size_t i;
        for (i = 0; i < 2 && adapter->catalog.usb_count < VSM_MAX_USB; i++) {
            struct stat st;
            vsm_usb *usb = &adapter->catalog.usb[adapter->catalog.usb_count];
            memset(usb, 0, sizeof(*usb));
            snprintf(usb->id, sizeof(usb->id), "%s", usb_ids[i]);
            snprintf(usb->label, sizeof(usb->label), "USB %s", usb_ids[i]);
            usb->present = stat(usb_paths[i], &st) == 0 && S_ISDIR(st.st_mode);
            adapter->catalog.usb_count++;
        }
    }
    (void)vsm_catalog_enrich(adapter);
    {
        size_t i;
        size_t resolved = 0;
        for (i = 0; i < adapter->catalog.user_count; i++) {
            vsm_user *user = &adapter->catalog.users[i];
            char account[33];
            if (vsm_account_lookup(user->uid, account, sizeof(account)) == 0 && account[0]) {
                snprintf(user->account_id, sizeof(user->account_id), "%s", account);
                snprintf(user->account_source, sizeof(user->account_source), "console");
                resolved++;
            }
        }
        if (adapter->catalog.user_count > 0) {
            char line[96];
            snprintf(line, sizeof(line), "account lookup resolved %zu of %zu users", resolved,
                     adapter->catalog.user_count);
            vsm_manager_log(line);
        }
    }
    err[0] = '\0';
    return 0;
}

vsm_adapter *vsm_ps5_adapter(void) {
    static vsm_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    adapter.name = "ps5";
    adapter.environment = "ps5-unverified";
    adapter.hardware_verified = 0;
    adapter.load = ps5_load;
    return &adapter;
}
