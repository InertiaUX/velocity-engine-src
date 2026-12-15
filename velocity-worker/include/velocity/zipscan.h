#ifndef VELOCITY_ZIPSCAN_H
#define VELOCITY_ZIPSCAN_H

#include <stddef.h>
#include <stdint.h>
#include "velocity/error.h"

#define V_ZIP_MAX_MEMBERS 256
#define V_ZIP_NAME_MAX 256

typedef struct {
    char name[V_ZIP_NAME_MAX];
    uint32_t compressed_size;
    uint32_t uncompressed_size;
    int unsafe;
} v_zip_member;

typedef struct {
    v_zip_member members[V_ZIP_MAX_MEMBERS];
    size_t count;
    int truncated;
    int has_param_sfo;
    int unsafe_member;
    char warning[160];
} v_zip_scan;

/* Bounded ZIP central-directory scan. Does not extract or decompress. */
v_error v_zip_scan_file(const char *path, v_zip_scan *out);

#endif
