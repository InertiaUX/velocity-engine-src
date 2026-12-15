#ifndef VELOCITY_CLASSIFY_H
#define VELOCITY_CLASSIFY_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    V_CONTAINER_UNKNOWN = 0,
    V_CONTAINER_SFO,
    V_CONTAINER_ZIP,
    V_CONTAINER_GZIP,
    V_CONTAINER_PS4_IMAGE,
    V_CONTAINER_PS5_IMAGE,
    V_CONTAINER_SAVE_TREE,
    V_CONTAINER_DIRECTORY
} v_container_kind;

const char *v_container_kind_name(v_container_kind kind);
const char *v_container_platform_hint(v_container_kind kind);

/* Classify a regular file from a bounded header. Never claims playability. */
v_container_kind v_classify_file_header(const char *path, const uint8_t *head,
                                        size_t head_len, uint64_t size);

/* Classify a directory from names already discovered during a bounded walk. */
v_container_kind v_classify_directory(int has_param_sfo, int has_sce_sys,
                                      int has_sdimg);

#endif
