#include "velocity/artifact.h"
#include "velocity/log.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>

int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);

static int has_dotdot(const char *p) {
    if (!p) return 0;
    for (const char *s = p; *s; s++) {
        if (s[0]=='.' && s[1]=='.' && (s[2]=='/' || s[2]=='\\' || s[2]=='\0')) return 1;
    }
    return 0;
}

int v_path_is_safe_relative(const char *path) {
    if (!path || !*path) return 0;
    if (path[0] == '/') return 0;
    if (has_dotdot(path)) return 0;
    if (strstr(path, "\\") != NULL) return 0;
    return 1;
}

void v_artifact_list_init(v_artifact_list *list) {
    if (!list) return;
    memset(list, 0, sizeof(*list));
}

int v_artifact_list_add(v_artifact_list *list, const v_artifact *a) {
    if (!list || !a) return -1;
    if (list->count >= V_MAX_ARTIFACTS) return -1;
    list->items[list->count++] = *a;
    return 0;
}

const v_artifact *v_artifact_list_find_id(const v_artifact_list *list, const char *id) {
    if (!list || !id) return NULL;
    for (size_t i=0;i<list->count;i++) {
        if (strcmp(list->items[i].id, id) == 0) return &list->items[i];
    }
    return NULL;
}

const char *v_artifact_read_path(const v_artifact *a) {
    if (!a) return "";
    return a->work_path[0] ? a->work_path : a->local_path;
}

v_error v_artifact_validate_local_input(const v_artifact *a, size_t max_bytes) {
    v_error err; v_error_clear(&err);
    if (!a) { v_error_set(&err, VERR_INVALID_ARGUMENT, "artifact is null", NULL); return err; }
    if (a->local_path[0] == '\0') { v_error_set(&err, VERR_INVALID_ARGUMENT, "artifact local_path is empty", a->id); return err; }
    if (strstr(a->local_path, "..") != NULL) { v_error_set(&err, VERR_VALIDATION_FAILED, "path traversal is not allowed", a->local_path); return err; }
    struct stat st;
    if (lstat(a->local_path, &st) != 0) {
        v_error_set(&err, VERR_NOT_FOUND, "input artifact not found", a->local_path);
        return err;
    }
    if (S_ISLNK(st.st_mode)) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "symlink inputs are not allowed", a->local_path);
        return err;
    }
    if (S_ISDIR(st.st_mode)) {
        /* directories allowed as input containers; size checked by caller policy */
        return err;
    }
    if (!S_ISREG(st.st_mode)) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "input artifact must be a regular file or directory", a->local_path);
        return err;
    }
    if ((uint64_t)st.st_size > (uint64_t)max_bytes) {
        char detail[128];
        snprintf(detail, sizeof(detail), "size=%llu max=%llu", (unsigned long long)st.st_size, (unsigned long long)max_bytes);
        v_error_set(&err, VERR_VALIDATION_FAILED, "input artifact exceeds max size", detail);
        return err;
    }
    return err;
}

v_error v_artifact_stat_and_hash(v_artifact *a, size_t max_bytes) {
    v_error err = v_artifact_validate_local_input(a, max_bytes);
    if (err.code != VERR_OK) return err;
    struct stat st;
    if (lstat(a->local_path, &st) != 0) { v_error_set(&err, VERR_IO, "stat failed", a->local_path); return err; }
    if (S_ISREG(st.st_mode)) {
        a->size_bytes = (uint64_t)st.st_size;
        a->has_size = 1;
        char hex[65]; uint64_t sz=0;
        if (v_sha256_file_hex(a->local_path, hex, &sz) != 0) {
            v_error_set(&err, VERR_IO, "failed to hash artifact", a->local_path);
            return err;
        }
        snprintf(a->sha256, sizeof(a->sha256), "%s", hex);
        a->has_sha256 = 1;
        a->size_bytes = sz;
    } else {
        a->has_size = 1;
        a->size_bytes = 0;
        a->has_sha256 = 0;
        a->sha256[0] = '\0';
    }
    v_error_clear(&err);
    return err;
}
