#include "velocity/fsutil.h"
#include "velocity/artifact.h"
#include <errno.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int v_id_is_safe(const char *id) {
    if (!id || !id[0] || strlen(id) > 64) return 0;
    for (const char *p = id; *p; ++p) {
        if (!(((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= '0' && *p <= '9') || *p == '-' || *p == '_'))) {
            return 0;
        }
    }
    return 1;
}

int v_path_is_symlink(const char *path) {
    struct stat st;
    if (!path || lstat(path, &st) != 0) return 0;
    return S_ISLNK(st.st_mode) ? 1 : 0;
}

int v_make_workspace(const v_config *cfg, const char *job_id, char *out, size_t out_sz) {
    if (!cfg || !job_id || !out || out_sz == 0) return -1;
    if (!v_id_is_safe(job_id)) return -1;
    snprintf(out, out_sz, "%s/%s", cfg->work_dir, job_id);
    if (mkdir(cfg->work_dir, 0700) != 0 && errno != EEXIST) return -1;
    if (mkdir(out, 0700) != 0) return -1;
    return 0;
}

static int remove_dir_recursive(const char *path) {
    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char child[V_PATH_MAX];
        snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
        struct stat st;
        if (lstat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) remove_dir_recursive(child);
        else unlink(child);
    }
    closedir(d);
    return rmdir(path);
}

int v_cleanup_workspace(const char *path) {
    if (!path || path[0] == '\0') return 0;
    return remove_dir_recursive(path);
}

static int copy_file(const char *src, const char *dst) {
    struct stat dst_st;
    FILE *in;
    FILE *out;
    if (lstat(dst, &dst_st) == 0 && !S_ISREG(dst_st.st_mode)) {
        errno = EISDIR;
        return -1;
    }
    in = fopen(src, "rb");
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); return -1; }
    }
    int ok = !ferror(in);
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int copy_dir_recursive(const char *src, const char *dst, int *skipped_symlinks) {
    if (mkdir(dst, 0700) != 0 && errno != EEXIST) return -1;
    DIR *d = opendir(src);
    if (!d) return -1;
    struct dirent *de;
    int rc = 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char s[V_PATH_MAX], t[V_PATH_MAX];
        snprintf(s, sizeof(s), "%s/%s", src, de->d_name);
        snprintf(t, sizeof(t), "%s/%s", dst, de->d_name);
        struct stat st;
        if (lstat(s, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            if (skipped_symlinks) (*skipped_symlinks)++;
            continue;
        }
        if (S_ISDIR(st.st_mode)) {
            if (copy_dir_recursive(s, t, skipped_symlinks) != 0) { rc = -1; break; }
        } else if (S_ISREG(st.st_mode)) {
            if (copy_file(s, t) != 0) { rc = -1; break; }
        }
    }
    closedir(d);
    return rc;
}

int v_copy_path(const char *src, const char *dst, int *skipped_symlinks) {
    struct stat st;
    if (!src || !dst) return -1;
    if (lstat(src, &st) != 0) return -1;
    if (S_ISLNK(st.st_mode)) return -1;
    if (S_ISDIR(st.st_mode)) return copy_dir_recursive(src, dst, skipped_symlinks);
    if (S_ISREG(st.st_mode)) return copy_file(src, dst);
    return -1;
}
