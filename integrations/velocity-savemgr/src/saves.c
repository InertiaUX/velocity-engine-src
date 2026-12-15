#include "velocity_savemgr/saves.h"
#include "velocity_savemgr/jobs.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/path.h"

#include "velocity/fsutil.h"
#include "velocity/savedata.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SAVES_MAX_DEPTH 8
#define SAVES_MAX_FILES 200

static const vsm_save *find_save(vsm_app *app, const char *save_id) {
    return app && app->adapter ? vsm_catalog_find_save(&app->adapter->catalog, save_id) : NULL;
}

int vsm_saves_is_image(const vsm_detect *info) {
    return info && (strcmp(info->container_kind, "ps4_image") == 0 ||
                    strcmp(info->container_kind, "ps5_image") == 0);
}

int vsm_saves_stage_root(vsm_app *app, const char *save_id, char *out, size_t out_sz) {
    if (!app || !save_id || !out || !vsm_id_ok(save_id)) {
        return -1;
    }
    return snprintf(out, out_sz, "%s/staged/%s", app->adapter->save_files_root, save_id) < (int)out_sz ? 0
                                                                                                     : -1;
}

int vsm_saves_source_path(vsm_app *app, const char *save_id, char *out, size_t out_sz) {
    const vsm_save *save;
    const vsm_upload *upload;
    if (!app || !save_id || !out) {
        return -1;
    }
    save = find_save(app, save_id);
    if (save) {
        return vsm_adapter_save_path(app->adapter, save, out, out_sz);
    }
    upload = vsm_uploads_find(&app->uploads, save_id);
    if (!upload) {
        return -1;
    }
    snprintf(out, out_sz, "%s", upload->path);
    return 0;
}

int vsm_saves_tree_path(vsm_app *app, const char *save_id, char *out, size_t out_sz) {
    char stage[512];
    char tree[512];
    const vsm_upload *upload;
    const vsm_save *save;
    char source[512];
    if (!app || !save_id || !out) {
        return -1;
    }
    upload = vsm_uploads_find(&app->uploads, save_id);
    if (upload && upload->tree_path[0] && vsm_path_is_dir(upload->tree_path)) {
        snprintf(out, out_sz, "%s", upload->tree_path);
        return 0;
    }
    if (vsm_saves_stage_root(app, save_id, stage, sizeof(stage)) != 0) {
        return -1;
    }
    if (snprintf(tree, sizeof(tree), "%s/save", stage) >= (int)sizeof(tree)) {
        return -1;
    }
    if (vsm_path_is_dir(tree)) {
        snprintf(out, out_sz, "%s", tree);
        return 0;
    }
    save = find_save(app, save_id);
    if (save && vsm_adapter_save_path(app->adapter, save, source, sizeof(source)) == 0 &&
        vsm_path_is_dir(source)) {
        snprintf(out, out_sz, "%s", source);
        return 0;
    }
    if (upload && vsm_path_is_dir(upload->path)) {
        snprintf(out, out_sz, "%s", upload->path);
        return 0;
    }
    return -1;
}

int vsm_saves_find_bin(vsm_app *app, const char *save_id, char *out, size_t out_sz) {
    char source[512];
    const vsm_upload *upload;
    if (!app || !out) {
        return -1;
    }
    upload = vsm_uploads_find(&app->uploads, save_id);
    if (upload && upload->bin_path[0] && vsm_path_is_reg(upload->bin_path)) {
        snprintf(out, out_sz, "%s", upload->bin_path);
        return 0;
    }
    if (vsm_saves_source_path(app, save_id, source, sizeof(source)) != 0) {
        source[0] = '\0';
    }
    return vsm_find_companion_bin(source, app->last_bin_path, out, out_sz);
}

int vsm_saves_load_key(const char *bin_path, unsigned char key[32]) {
    FILE *f;
    long size;
    unsigned char buf[96];
    size_t n;
    if (!key) {
        return -1;
    }
    memset(key, 0, 32);
    if (!bin_path || !bin_path[0]) {
        return -1;
    }
    size = vsm_path_size(bin_path);
    if (size != 32 && size != 96) {
        return -1;
    }
    f = fopen(bin_path, "rb");
    if (!f) {
        return -1;
    }
    n = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (n != (size_t)size) {
        return -1;
    }
    memcpy(key, buf, 32);
    return 0;
}

static int stage_tree(vsm_app *app, const char *save_id, char *tree, size_t tree_sz) {
    char stage[512];
    char source[512];
    int skipped = 0;
    if (vsm_saves_stage_root(app, save_id, stage, sizeof(stage)) != 0 || vsm_ensure_dir(stage) != 0 ||
        snprintf(tree, tree_sz, "%s/save", stage) >= (int)tree_sz) {
        return -1;
    }
    if (vsm_path_is_dir(tree)) {
        return 0;
    }
    if (vsm_saves_tree_path(app, save_id, source, sizeof(source)) == 0 && vsm_path_is_dir(source)) {
        return v_copy_path(source, tree, &skipped);
    }
    return vsm_ensure_dir(tree);
}

int vsm_saves_prepare_job_tree(vsm_app *app, const char *save_id, char *out, size_t out_sz,
                               char *detail, size_t detail_sz) {
    char stage[512];
    char tree[512];
    if (!app || !save_id || !out || !detail) {
        return -1;
    }
    detail[0] = '\0';
    if (vsm_saves_stage_root(app, save_id, stage, sizeof(stage)) != 0 ||
        snprintf(tree, sizeof(tree), "%s/save", stage) >= (int)sizeof(tree)) {
        snprintf(detail, detail_sz, "Staged save path could not be created.");
        return -1;
    }
    if (!vsm_path_is_dir(tree)) {
        if (vsm_saves_decrypt(app, save_id, detail, detail_sz) != 0) {
            return -1;
        }
    }
    if (!vsm_path_is_dir(tree)) {
        snprintf(detail, detail_sz, "Decrypt this save before encrypt, resign, or reregion.");
        return -1;
    }
    snprintf(out, out_sz, "%s", tree);
    return 0;
}

int vsm_saves_adopt_job_tree(vsm_app *app, const char *save_id, const char *src_tree) {
    char stage[512];
    char dest[512];
    char next[512];
    int skipped = 0;
    vsm_upload *upload;
    if (!app || !save_id || !src_tree || !vsm_path_is_dir(src_tree)) {
        return -1;
    }
    if (vsm_saves_stage_root(app, save_id, stage, sizeof(stage)) != 0 || vsm_ensure_dir(stage) != 0 ||
        snprintf(dest, sizeof(dest), "%s/save", stage) >= (int)sizeof(dest) ||
        snprintf(next, sizeof(next), "%s/save.next", stage) >= (int)sizeof(next)) {
        return -1;
    }
    if (strcmp(src_tree, dest) == 0) {
        return 0;
    }
    if (vsm_path_is_dir(next) && v_cleanup_workspace(next) != 0) {
        return -1;
    }
    if (v_copy_path(src_tree, next, &skipped) != 0) {
        (void)v_cleanup_workspace(next);
        return -1;
    }
    if (vsm_path_is_dir(dest) && v_cleanup_workspace(dest) != 0) {
        (void)v_cleanup_workspace(next);
        return -1;
    }
    if (rename(next, dest) != 0) {
        (void)v_cleanup_workspace(next);
        return -1;
    }
    upload = vsm_uploads_find_mut(&app->uploads, save_id);
    if (upload) {
        snprintf(upload->tree_path, sizeof(upload->tree_path), "%s", dest);
        upload->decrypted = 1;
    }
    return 0;
}

int vsm_saves_decrypt(vsm_app *app, const char *save_id, char *detail, size_t detail_sz) {
    char source[512];
    char stage[512];
    char tree[512];
    char bin[512];
    unsigned char key[32];
    vsm_upload *upload;
    const vsm_save *save;
    v_save_mount mount;
    v_error err;
    int skipped = 0;
    if (!app || !save_id || !detail) {
        return -1;
    }
    detail[0] = '\0';
    if (vsm_saves_source_path(app, save_id, source, sizeof(source)) != 0) {
        snprintf(detail, detail_sz, "Save was not found.");
        return -1;
    }
    if (vsm_saves_stage_root(app, save_id, stage, sizeof(stage)) != 0 || vsm_ensure_dir(stage) != 0 ||
        snprintf(tree, sizeof(tree), "%s/save", stage) >= (int)sizeof(tree)) {
        snprintf(detail, detail_sz, "Staged save path could not be created.");
        return -1;
    }
    upload = vsm_uploads_find_mut(&app->uploads, save_id);
    save = find_save(app, save_id);
    memset(key, 0, sizeof(key));
    if (vsm_path_is_dir(source)) {
        if (v_copy_path(source, tree, &skipped) != 0) {
            snprintf(detail, detail_sz, "Save tree could not be staged.");
            return -1;
        }
        snprintf(detail, detail_sz, "Already-open save files were copied. Encrypted image decrypt was not used.");
        if (upload) {
            snprintf(upload->tree_path, sizeof(upload->tree_path), "%s", tree);
            upload->decrypted = 1;
        }
        return 0;
    }
    if (!vsm_process_is_console() || !v_savedata_available()) {
        snprintf(detail, detail_sz, "Encrypted image decrypt is console-only.");
        return -2;
    }
    if ((save && strcmp(save->platform, "ps4") == 0) ||
        (upload && strcmp(upload->info.platform, "ps4") == 0)) {
        if (vsm_saves_find_bin(app, save_id, bin, sizeof(bin)) != 0 || vsm_saves_load_key(bin, key) != 0) {
            snprintf(detail, detail_sz, "PS4 saves need a matching .bin key.");
            return -3;
        }
        if (upload) {
            snprintf(upload->bin_path, sizeof(upload->bin_path), "%s", bin);
        }
    } else if (vsm_saves_find_bin(app, save_id, bin, sizeof(bin)) == 0) {
        (void)vsm_saves_load_key(bin, key);
    }
    err = v_savedata_decrypt_image(source, tree, key, &mount);
    if (err.code != VERR_OK) {
        if (err.message[0] && err.detail[0]) {
            snprintf(detail, detail_sz, "%s: %s", err.message, err.detail);
        } else if (err.message[0]) {
            snprintf(detail, detail_sz, "%s", err.message);
        } else {
            snprintf(detail, detail_sz, "Console save open failed.");
        }
        return -1;
    }
    snprintf(detail, detail_sz, "Console save mount copied decrypted files. Playability is not claimed.");
    if (upload) {
        snprintf(upload->tree_path, sizeof(upload->tree_path), "%s", tree);
        upload->decrypted = 1;
        upload->needs_bin_key = 0;
    }
    snprintf(app->mounted_id, sizeof(app->mounted_id), "%s", save_id);
    snprintf(app->mounted_image, sizeof(app->mounted_image), "%s", source);
    app->mount_active = 1;
    return 0;
}

static int list_walk(char *out, size_t out_sz, size_t *n, const char *root, const char *rel, int depth,
                     size_t *count, int *first) {
    DIR *dir;
    struct dirent *de;
    char child[512];
    if (depth > SAVES_MAX_DEPTH || *count >= SAVES_MAX_FILES) {
        return 0;
    }
    dir = opendir(root);
    if (!dir) {
        return -1;
    }
    while ((de = readdir(dir)) != NULL) {
        struct stat st;
        char next_rel[256];
        if (de->d_name[0] == '.') {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", root, de->d_name) >= (int)sizeof(child) ||
            lstat(child, &st) != 0 || S_ISLNK(st.st_mode)) {
            continue;
        }
        if (rel && rel[0]) {
            if (snprintf(next_rel, sizeof(next_rel), "%s/%s", rel, de->d_name) >= (int)sizeof(next_rel)) {
                continue;
            }
        } else if (snprintf(next_rel, sizeof(next_rel), "%s", de->d_name) >= (int)sizeof(next_rel)) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (list_walk(out, out_sz, n, child, next_rel, depth + 1, count, first) != 0) {
                closedir(dir);
                return -1;
            }
            continue;
        }
        if (!S_ISREG(st.st_mode)) {
            continue;
        }
        {
            char path_esc[300];
            vsm_json_escape(next_rel, path_esc, sizeof(path_esc));
            *n += (size_t)snprintf(out + *n, out_sz - *n, "%s{\"path\":\"%s\",\"size_bytes\":%ld}",
                                   *first ? "" : ",", path_esc, (long)st.st_size);
            *first = 0;
            (*count)++;
            if (*n >= out_sz) {
                closedir(dir);
                return -1;
            }
        }
        if (*count >= SAVES_MAX_FILES) {
            break;
        }
    }
    closedir(dir);
    return 0;
}

int vsm_saves_list_files_json(vsm_app *app, const char *save_id, char *out, size_t out_sz) {
    char tree[512];
    size_t n = 0;
    size_t count = 0;
    int first = 1;
    if (!out || out_sz < 16) {
        return -1;
    }
    if (vsm_saves_tree_path(app, save_id, tree, sizeof(tree)) != 0) {
        snprintf(out, out_sz, "{\"files\":[],\"needs_decrypt\":true}");
        return 0;
    }
    n += (size_t)snprintf(out + n, out_sz - n, "{\"files\":[");
    if (list_walk(out, out_sz, &n, tree, "", 0, &count, &first) != 0) {
        return -1;
    }
    snprintf(out + n, out_sz - n, "],\"needs_decrypt\":false}");
    return 0;
}

int vsm_saves_file_path(vsm_app *app, const char *save_id, const char *rel, char *out, size_t out_sz) {
    char tree[512];
    if (!rel || !vsm_static_rel_ok(rel)) {
        return -1;
    }
    if (vsm_saves_tree_path(app, save_id, tree, sizeof(tree)) != 0) {
        return -1;
    }
    return vsm_join_under(tree, rel, out, out_sz);
}

int vsm_saves_write_file(vsm_app *app, const char *save_id, const char *rel, const char *src_path) {
    char tree[512];
    char dest[512];
    char parent[512];
    const char *slash;
    if (!rel || !src_path || !vsm_static_rel_ok(rel)) {
        return -1;
    }
    if (stage_tree(app, save_id, tree, sizeof(tree)) != 0) {
        return -1;
    }
    if (vsm_join_under(tree, rel, dest, sizeof(dest)) != 0) {
        return -1;
    }
    slash = strrchr(dest, '/');
    if (slash && slash != dest) {
        size_t n = (size_t)(slash - dest);
        if (n >= sizeof(parent)) {
            return -1;
        }
        memcpy(parent, dest, n);
        parent[n] = '\0';
        if (vsm_ensure_dir(parent) != 0) {
            return -1;
        }
    }
    if (vsm_copy_file(src_path, dest) != 0) {
        return -1;
    }
    {
        vsm_upload *upload = vsm_uploads_find_mut(&app->uploads, save_id);
        if (upload) {
            snprintf(upload->tree_path, sizeof(upload->tree_path), "%s", tree);
        }
    }
    return 0;
}

int vsm_saves_mount(vsm_app *app, const char *save_id, char *detail, size_t detail_sz) {
    if (!vsm_process_is_console()) {
        snprintf(detail, detail_sz, "Mount is not available in this host preview.");
        return -2;
    }
    return vsm_saves_decrypt(app, save_id, detail, detail_sz);
}

int vsm_saves_unmount(vsm_app *app, char *detail, size_t detail_sz) {
    if (!vsm_process_is_console()) {
        snprintf(detail, detail_sz, "Mount is not available in this host preview.");
        return -2;
    }
    app->mount_active = 0;
    app->mounted_id[0] = '\0';
    app->mounted_image[0] = '\0';
    snprintf(detail, detail_sz, "Save mount was released.");
    return 0;
}

static int save_identity(vsm_app *app, const char *save_id, char *platform, size_t platform_sz, char *title_id,
                         size_t title_sz, char *save_name, size_t name_sz) {
    const vsm_save *save = find_save(app, save_id);
    const vsm_upload *upload = vsm_uploads_find(&app->uploads, save_id);
    if (save) {
        snprintf(platform, platform_sz, "%s", save->platform);
        snprintf(title_id, title_sz, "%s", save->title_id);
        snprintf(save_name, name_sz, "%s", save->save_name);
        return 0;
    }
    if (upload) {
        snprintf(platform, platform_sz, "%s", upload->info.platform[0] ? upload->info.platform : "ps5");
        snprintf(title_id, title_sz, "%s", upload->info.title_id[0] ? upload->info.title_id : "UNKNOWN");
        snprintf(save_name, name_sz, "%s",
                 upload->info.save_name[0] ? upload->info.save_name : upload->filename);
        return 0;
    }
    return -1;
}

int vsm_saves_import(vsm_app *app, const char *save_id, const char *uid, int overwrite, char *detail,
                     size_t detail_sz) {
    char platform[8];
    char title_id[17];
    char save_name[65];
    char dest_root[512];
    char dest[512];
    char tree[512];
    char source[512];
    int skipped = 0;
    if (!vsm_process_is_console()) {
        snprintf(detail, detail_sz, "Import is not available in this host preview.");
        return -2;
    }
    if (!uid || !vsm_id_ok(uid) || save_identity(app, save_id, platform, sizeof(platform), title_id,
                                                 sizeof(title_id), save_name, sizeof(save_name)) != 0 ||
        !vsm_id_ok(title_id)) {
        snprintf(detail, detail_sz, "Import target is invalid.");
        return -1;
    }
    if (snprintf(dest_root, sizeof(dest_root), "/user/home/%s/%s/%s", uid,
                 strcmp(platform, "ps4") == 0 ? "savedata" : "savedata_prospero", title_id) >=
            (int)sizeof(dest_root) ||
        vsm_ensure_dir("/user/home") != 0) {
        snprintf(detail, detail_sz, "Import path could not be created.");
        return -1;
    }
    {
        char user_dir[512];
        char plat_dir[512];
        snprintf(user_dir, sizeof(user_dir), "/user/home/%s", uid);
        snprintf(plat_dir, sizeof(plat_dir), "%s/%s", user_dir,
                 strcmp(platform, "ps4") == 0 ? "savedata" : "savedata_prospero");
        if (vsm_ensure_dir(user_dir) != 0 || vsm_ensure_dir(plat_dir) != 0 || vsm_ensure_dir(dest_root) != 0) {
            snprintf(detail, detail_sz, "Import path could not be created.");
            return -1;
        }
    }
    if (snprintf(dest, sizeof(dest), "%s/%s", dest_root, save_name) >= (int)sizeof(dest)) {
        snprintf(detail, detail_sz, "Import path is too long.");
        return -1;
    }
    if ((vsm_path_is_dir(dest) || vsm_path_is_reg(dest)) && !overwrite) {
        snprintf(detail, detail_sz, "A save already exists at the import path. Confirm overwrite.");
        return -4;
    }
    if (vsm_saves_tree_path(app, save_id, tree, sizeof(tree)) == 0) {
        if (v_copy_path(tree, dest, &skipped) != 0) {
            snprintf(detail, detail_sz, "Import copy failed.");
            return -1;
        }
    } else if (vsm_saves_source_path(app, save_id, source, sizeof(source)) == 0) {
        if (v_copy_path(source, dest, &skipped) != 0) {
            snprintf(detail, detail_sz, "Import copy failed.");
            return -1;
        }
    } else {
        snprintf(detail, detail_sz, "Nothing staged for import.");
        return -1;
    }
    snprintf(detail, detail_sz, "Import copied the staged save. Hardware success is not claimed.");
    return 0;
}

static const char *usb_mount_for(const char *usb_id) {
    if (!usb_id) {
        return NULL;
    }
    if (strcmp(usb_id, "usb0") == 0) {
        return "/mnt/usb0";
    }
    if (strcmp(usb_id, "usb1") == 0) {
        return "/mnt/usb1";
    }
    return NULL;
}

int vsm_saves_usb_export(vsm_app *app, const char *save_id, const char *usb_id, const char *mode, char *detail,
                         size_t detail_sz) {
    const char *mount;
    char dest_dir[512];
    char dest[512];
    char source[512];
    char tree[512];
    char bin[512];
    int skipped = 0;
    if (!vsm_process_is_console()) {
        snprintf(detail, detail_sz, "USB export is not available in this host preview.");
        return -2;
    }
    mount = usb_mount_for(usb_id && usb_id[0] ? usb_id : "usb0");
    if (!mount || !vsm_path_is_dir(mount)) {
        snprintf(detail, detail_sz, "USB mount is not present.");
        return -1;
    }
    if (snprintf(dest_dir, sizeof(dest_dir), "%s/velocity-saves", mount) >= (int)sizeof(dest_dir) ||
        vsm_ensure_dir(dest_dir) != 0) {
        snprintf(detail, detail_sz, "USB export folder could not be created.");
        return -1;
    }
    if (mode && strcmp(mode, "decrypted") == 0) {
        if (vsm_saves_tree_path(app, save_id, tree, sizeof(tree)) != 0) {
            snprintf(detail, detail_sz, "Decrypt the save before a decrypted USB export.");
            return -1;
        }
        if (snprintf(dest, sizeof(dest), "%s/%s", dest_dir, save_id) >= (int)sizeof(dest) ||
            v_copy_path(tree, dest, &skipped) != 0) {
            snprintf(detail, detail_sz, "USB export copy failed.");
            return -1;
        }
    } else {
        if (vsm_saves_source_path(app, save_id, source, sizeof(source)) != 0) {
            snprintf(detail, detail_sz, "Save was not found.");
            return -1;
        }
        if (snprintf(dest, sizeof(dest), "%s/%s", dest_dir, save_id) >= (int)sizeof(dest) ||
            v_copy_path(source, dest, &skipped) != 0) {
            snprintf(detail, detail_sz, "USB export copy failed.");
            return -1;
        }
        if (vsm_saves_find_bin(app, save_id, bin, sizeof(bin)) == 0) {
            char bin_dest[512];
            if (snprintf(bin_dest, sizeof(bin_dest), "%s.bin", dest) < (int)sizeof(bin_dest)) {
                (void)vsm_copy_file(bin, bin_dest);
            }
        }
    }
    snprintf(detail, detail_sz, "USB export copied the save. Hardware success is not claimed.");
    return 0;
}

int vsm_saves_after_upload(vsm_app *app, vsm_upload *upload, char *detail, size_t detail_sz) {
    char bin[512];
    vsm_upload *image;
    detail[0] = '\0';
    if (!app || !upload) {
        return -1;
    }
    if (upload->companion_key) {
        char stored[512];
        if (snprintf(stored, sizeof(stored), "%s/keys/%s", app->adapter->save_files_root, upload->filename) <
            (int)sizeof(stored)) {
            (void)vsm_copy_file(upload->path, stored);
            snprintf(app->last_bin_path, sizeof(app->last_bin_path), "%s", stored);
        } else {
            snprintf(app->last_bin_path, sizeof(app->last_bin_path), "%s", upload->path);
        }
        image = vsm_uploads_find_mut(&app->uploads, app->last_image_id);
        if (image && vsm_saves_is_image(&image->info)) {
            snprintf(image->bin_path, sizeof(image->bin_path), "%s", app->last_bin_path);
            image->needs_bin_key = 0;
            if (vsm_process_is_console()) {
                (void)vsm_saves_decrypt(app, image->id, detail, detail_sz);
            }
        }
        snprintf(detail, detail_sz, "Companion key stored.");
        return 0;
    }
    if (!vsm_saves_is_image(&upload->info)) {
        if (vsm_path_is_dir(upload->path)) {
            snprintf(upload->tree_path, sizeof(upload->tree_path), "%s", upload->path);
        }
        return 0;
    }
    snprintf(app->last_image_id, sizeof(app->last_image_id), "%s", upload->id);
    if (strcmp(upload->info.platform, "ps4") == 0 || strcmp(upload->info.container_kind, "ps4_image") == 0) {
        if (vsm_find_companion_bin(upload->path, app->last_bin_path, bin, sizeof(bin)) != 0) {
            upload->needs_bin_key = 1;
            snprintf(detail, detail_sz, "PS4 saves need a matching .bin key.");
            return 0;
        }
        snprintf(upload->bin_path, sizeof(upload->bin_path), "%s", bin);
        upload->needs_bin_key = 0;
    } else if (vsm_find_companion_bin(upload->path, app->last_bin_path, bin, sizeof(bin)) == 0) {
        snprintf(upload->bin_path, sizeof(upload->bin_path), "%s", bin);
    }
    if (!vsm_process_is_console()) {
        snprintf(detail, detail_sz, "Encrypted image decrypt is console-only.");
        return 0;
    }
    return vsm_saves_decrypt(app, upload->id, detail, detail_sz);
}
