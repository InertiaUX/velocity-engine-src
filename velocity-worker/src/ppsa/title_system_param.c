#include "title_system_param.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int ensure_parent(const char *dst_path) {
    char dir[512];
    char *slash;
    size_t n;

    if (!dst_path || !dst_path[0]) {
        return -1;
    }
    n = strlen(dst_path);
    if (n >= sizeof(dir)) {
        return -1;
    }
    memcpy(dir, dst_path, n + 1);
    slash = strrchr(dir, '/');
    if (!slash || slash == dir) {
        return 0;
    }
    *slash = '\0';
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

int v_title_write_system_param(const char *package_dir, const char *dst_path) {
    char src[512];
    FILE *in;
    FILE *out;
    char buf[4096];
    size_t n;
    int ok;

    if (!package_dir || !package_dir[0] || !dst_path || !dst_path[0]) {
        return -1;
    }
    if (snprintf(src, sizeof(src), "%s/sce_sys/param.json.system", package_dir) >= (int)sizeof(src)) {
        return -1;
    }
    if (ensure_parent(dst_path) != 0) {
        return -1;
    }
    in = fopen(src, "rb");
    if (!in) {
        return -1;
    }
    out = fopen(dst_path, "wb");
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
