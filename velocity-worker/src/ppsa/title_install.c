#include "title_install.h"
#include "title_present.h"
#include "title_system_param.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <ps5/kernel.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define NID_APP_INST_INITIALIZE "540lotO7oHE"
#define NID_APP_INST_TITLE_DIR "Wudg3Xe3heE"
#define NID_APP_INST_ALL "+scQA5stvjs"

typedef int (*app_inst_init_fn)(void);
typedef int (*app_inst_title_dir_fn)(const char *title_id, const char *dir, void *reserved);
typedef int (*app_inst_all_fn)(void *reserved);

typedef struct {
    app_inst_init_fn init;
    app_inst_title_dir_fn title_dir;
    app_inst_all_fn install_all;
} app_inst_api;

static void title_log(const char *line);

/* The SDK dlsym skips exports whose symbol size is zero, so a name lookup can
 * miss functions the module does export. The kernel resolver works by NID and
 * is tried first. */
static void *resolve_export(void *lib, uint32_t handle, int have_handle,
                            const char *nid, const char *name, const char **how) {
    void *fn = NULL;
    if (have_handle) {
        fn = (void *)kernel_dynlib_resolve(-1, handle, nid);
        if (fn) {
            *how = "nid";
            return fn;
        }
    }
    fn = dlsym(lib, name);
    *how = fn ? "name" : "missing";
    return fn;
}

/* libSceAppInstUtil depends on libSceIpmi, and the console runtime linker does
 * not load that dependency on its own. Linking AppInstUtil at startup can stop
 * the payload before main, so both libraries are opened here, Ipmi first. */
static int load_app_inst(app_inst_api *api) {
    void *ipmi = dlopen("libSceIpmi.sprx", RTLD_LAZY | RTLD_GLOBAL);
    void *lib;
    uint32_t handle = 0;
    int have_handle;
    const char *how_init;
    const char *how_dir;
    const char *how_all;
    char line[160];

    memset(api, 0, sizeof(*api));
    if (!ipmi) {
        return -1;
    }
    lib = dlopen("libSceAppInstUtil.sprx", RTLD_LAZY);
    if (!lib) {
        return -2;
    }
    have_handle = kernel_dynlib_handle(-1, "libSceAppInstUtil.sprx", &handle) == 0;
    api->init = (app_inst_init_fn)resolve_export(lib, handle, have_handle,
        NID_APP_INST_INITIALIZE, "sceAppInstUtilInitialize", &how_init);
    api->title_dir = (app_inst_title_dir_fn)resolve_export(lib, handle, have_handle,
        NID_APP_INST_TITLE_DIR, "sceAppInstUtilAppInstallTitleDir", &how_dir);
    api->install_all = (app_inst_all_fn)resolve_export(lib, handle, have_handle,
        NID_APP_INST_ALL, "sceAppInstUtilAppInstallAll", &how_all);
    snprintf(line, sizeof(line),
             "title registration exports: handle=%s init=%s title_dir=%s install_all=%s",
             have_handle ? "yes" : "no", how_init, how_dir, how_all);
    title_log(line);
    if (!api->init) {
        return -3;
    }
    if (!api->title_dir && !api->install_all) {
        return -4;
    }
    return 0;
}

/* InstallAll registers every staged folder under /user/app. It is only safe
 * when this title is the one staged folder without an appmeta entry. */
static int only_this_title_unregistered(char *others, size_t others_sz) {
    DIR *d = opendir("/user/app");
    struct dirent *de;
    size_t used = 0;
    int clean = 1;
    if (others && others_sz) {
        others[0] = '\0';
    }
    if (!d) {
        return 0;
    }
    while ((de = readdir(d)) != NULL) {
        char meta[320];
        struct stat st;
        if (de->d_name[0] == '.' || strcmp(de->d_name, VELOCITY_TITLE_ID) == 0) {
            continue;
        }
        snprintf(meta, sizeof(meta), "/user/appmeta/%s", de->d_name);
        if (stat(meta, &st) == 0) {
            continue;
        }
        clean = 0;
        if (others && others_sz > used + 1) {
            int n = snprintf(others + used, others_sz - used, "%s%s",
                             used ? " " : "", de->d_name);
            if (n > 0) {
                used += (size_t)n < others_sz - used ? (size_t)n : others_sz - used - 1;
            }
        }
    }
    closedir(d);
    return clean;
}

static void title_log(const char *line) {
    FILE *out;
    if (!line || !line[0]) {
        return;
    }
    out = fopen("/data/velocity/manager.log", "ab");
    if (!out) {
        return;
    }
    fprintf(out, "%s\n", line);
    fclose(out);
}

static void set_detail(char *detail, size_t detail_sz, const char *text) {
    if (!detail || detail_sz == 0) {
        return;
    }
    snprintf(detail, detail_sz, "%s", text ? text : "");
}

static int ensure_dir(const char *path) {
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    FILE *out;
    char buf[16384];
    size_t n;
    int ok;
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
            return -1;
        }
    }
    ok = !ferror(in);
    fclose(in);
    if (fclose(out) != 0) {
        ok = 0;
    }
    return ok ? 0 : -1;
}

static int copy_tree(const char *src, const char *dst) {
    DIR *d;
    struct dirent *de;
    int rc = 0;
    if (ensure_dir(dst) != 0) {
        return -1;
    }
    d = opendir(src);
    if (!d) {
        return -1;
    }
    while ((de = readdir(d)) != NULL) {
        char s[1024];
        char t[1024];
        struct stat st;
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        if (snprintf(s, sizeof(s), "%s/%s", src, de->d_name) >= (int)sizeof(s) ||
            snprintf(t, sizeof(t), "%s/%s", dst, de->d_name) >= (int)sizeof(t)) {
            rc = -1;
            break;
        }
        if (lstat(s, &st) != 0) {
            continue;
        }
        if (S_ISLNK(st.st_mode)) {
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (copy_tree(s, t) != 0) {
                rc = -1;
                break;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (copy_file(s, t) != 0) {
                rc = -1;
                break;
            }
        }
    }
    closedir(d);
    return rc;
}

int v_title_install_from_dir(const char *src, char *detail, size_t detail_sz) {
    char user_dst[256];
    char eboot_src[320];
    char eboot_dst[320];
    char sys_param_dst[320];
    app_inst_api api;
    int err;

    if (v_title_is_installed()) {
        title_log("title already installed");
        set_detail(detail, detail_sz, "title already installed");
        return V_TITLE_SKIPPED;
    }
    if (!src || !src[0]) {
        title_log("title package path is missing");
        set_detail(detail, detail_sz, "title package path is missing");
        return V_TITLE_FAILED;
    }

    ensure_dir("/user/app");
    ensure_dir("/user/app/" VELOCITY_TITLE_ID);
    ensure_dir("/user/app/" VELOCITY_TITLE_ID "/sce_sys");
    ensure_dir("/system_ex/app");
    ensure_dir("/system_ex/app/" VELOCITY_TITLE_ID);
    ensure_dir("/system_ex/app/" VELOCITY_TITLE_ID "/sce_sys");

    snprintf(user_dst, sizeof(user_dst), "/user/app/%s", VELOCITY_TITLE_ID);
    if (copy_tree(src, user_dst) != 0) {
        title_log("title package copy failed");
        set_detail(detail, detail_sz, "title package copy failed");
        return V_TITLE_FAILED;
    }

    snprintf(eboot_src, sizeof(eboot_src), "%s/eboot.bin", src);
    snprintf(eboot_dst, sizeof(eboot_dst), "/system_ex/app/%s/eboot.bin", VELOCITY_TITLE_ID);
    (void)copy_file(eboot_src, eboot_dst);

    err = load_app_inst(&api);
    if (err != 0) {
        char line[96];
        snprintf(line, sizeof(line), "title registration library load failed (%d)", err);
        title_log(line);
        set_detail(detail, detail_sz, "title registration library load failed");
        return V_TITLE_FAILED;
    }
    err = api.init();
    if (err != 0) {
        char line[96];
        snprintf(line, sizeof(line), "title registration init failed (0x%x)", (unsigned)err);
        title_log(line);
        set_detail(detail, detail_sz, "title registration init failed");
        return V_TITLE_FAILED;
    }
    if (api.title_dir) {
        err = api.title_dir(VELOCITY_TITLE_ID, "/user/app/", 0);
    } else {
        char others[160];
        if (!only_this_title_unregistered(others, sizeof(others))) {
            char line[256];
            snprintf(line, sizeof(line),
                     "title registration skipped: install-all would also register %s",
                     others[0] ? others : "other staged folders");
            title_log(line);
            set_detail(detail, detail_sz, "title registration skipped: other staged titles");
            return V_TITLE_FAILED;
        }
        title_log("title registration using install-all");
        err = api.install_all(NULL);
    }
    if (err != 0) {
        char line[96];
        snprintf(line, sizeof(line), "title registration failed (0x%x)", (unsigned)err);
        title_log(line);
        set_detail(detail, detail_sz, "title registration failed");
        return V_TITLE_FAILED;
    }
    snprintf(sys_param_dst, sizeof(sys_param_dst),
             "/system_ex/app/%s/sce_sys/param.json", VELOCITY_TITLE_ID);
    if (v_title_write_system_param(src, sys_param_dst) != 0) {
        title_log("title system param write failed");
        set_detail(detail, detail_sz, "title system param write failed");
        return V_TITLE_FAILED;
    }
    title_log("title installed");
    set_detail(detail, detail_sz, "title installed");
    return V_TITLE_INSTALLED;
}
