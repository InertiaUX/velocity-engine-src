#include "velocity_savemgr/layout.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

int vsm_process_is_console(void) {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    return 1;
#else
    return 0;
#endif
}

int vsm_ensure_dir(const char *path) {
    if (!path || !path[0]) {
        return -1;
    }
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int vsm_path_is_dir(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int vsm_path_is_reg(const char *path) {
    struct stat st;
    return path && lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

long vsm_path_size(const char *path) {
    struct stat st;
    if (!path || lstat(path, &st) != 0) {
        return -1;
    }
    if (st.st_size < 0) {
        return -1;
    }
    return (long)st.st_size;
}

int vsm_copy_file(const char *src, const char *dst) {
    FILE *in;
    FILE *out;
    unsigned char buf[8192];
    size_t n;
    if (!src || !dst) {
        return -1;
    }
    in = fopen(src, "rb");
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
    if (fclose(out) != 0) {
        fclose(in);
        return -1;
    }
    fclose(in);
    return 0;
}

int vsm_layout_prepare(vsm_adapter *adapter) {
    char child[512];
    if (!adapter) {
        return -1;
    }
    if (vsm_process_is_console()) {
        snprintf(adapter->work_root, sizeof(adapter->work_root), "/data/velocity");
        snprintf(adapter->save_files_root, sizeof(adapter->save_files_root), "/data/save_files");
        snprintf(adapter->mount_root, sizeof(adapter->mount_root), "/data/mount_sd");
    } else {
        if (!adapter->work_root[0]) {
            snprintf(adapter->work_root, sizeof(adapter->work_root), "/tmp/velocity-savemgr");
        }
        if (snprintf(adapter->save_files_root, sizeof(adapter->save_files_root), "%s/save_files",
                     adapter->work_root) >= (int)sizeof(adapter->save_files_root) ||
            snprintf(adapter->mount_root, sizeof(adapter->mount_root), "%s/mount_sd", adapter->work_root) >=
                (int)sizeof(adapter->mount_root)) {
            return -1;
        }
    }
    if (vsm_ensure_dir(adapter->work_root) != 0 || vsm_ensure_dir(adapter->save_files_root) != 0 ||
        vsm_ensure_dir(adapter->mount_root) != 0) {
        return -1;
    }
    if (snprintf(child, sizeof(child), "%s/uploads", adapter->save_files_root) >= (int)sizeof(child) ||
        vsm_ensure_dir(child) != 0) {
        return -1;
    }
    if (snprintf(child, sizeof(child), "%s/keys", adapter->save_files_root) >= (int)sizeof(child) ||
        vsm_ensure_dir(child) != 0) {
        return -1;
    }
    if (snprintf(child, sizeof(child), "%s/staged", adapter->save_files_root) >= (int)sizeof(child) ||
        vsm_ensure_dir(child) != 0) {
        return -1;
    }
    if (snprintf(child, sizeof(child), "%s/tmp", adapter->save_files_root) >= (int)sizeof(child) ||
        vsm_ensure_dir(child) != 0) {
        return -1;
    }
    if (snprintf(child, sizeof(child), "%s/backups", adapter->work_root) >= (int)sizeof(child) ||
        vsm_ensure_dir(child) != 0) {
        return -1;
    }
    return 0;
}
