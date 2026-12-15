#ifndef VELOCITY_ARTIFACT_H
#define VELOCITY_ARTIFACT_H

#include <stddef.h>
#include <stdint.h>
#include "velocity/error.h"

#define V_PATH_MAX 1024
#define V_SHA256_HEX_LEN 65
#define V_MAX_ARTIFACTS 16

typedef enum {
    V_ARTIFACT_INPUT = 1,
    V_ARTIFACT_OUTPUT = 2,
    V_ARTIFACT_TEMP = 3
} v_artifact_role;

typedef struct {
    char id[64];
    char uri[V_PATH_MAX];      /* local path or opaque URI */
    char local_path[V_PATH_MAX];
    char work_path[V_PATH_MAX]; /* workspace copy; empty until runner stages inputs */
    char media_type[64];
    v_artifact_role role;
    uint64_t size_bytes;
    int has_size;
    char sha256[V_SHA256_HEX_LEN];
    int has_sha256;
    int read_only;
} v_artifact;

typedef struct {
    v_artifact items[V_MAX_ARTIFACTS];
    size_t count;
} v_artifact_list;

void v_artifact_list_init(v_artifact_list *list);
int v_artifact_list_add(v_artifact_list *list, const v_artifact *a);
const v_artifact *v_artifact_list_find_id(const v_artifact_list *list, const char *id);
v_error v_artifact_validate_local_input(const v_artifact *a, size_t max_bytes);
v_error v_artifact_stat_and_hash(v_artifact *a, size_t max_bytes);
int v_path_is_safe_relative(const char *path);
const char *v_artifact_read_path(const v_artifact *a);

#endif
