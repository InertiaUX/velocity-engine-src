#ifndef VELOCITY_SAVEMGR_DETECT_H
#define VELOCITY_SAVEMGR_DETECT_H

#include "velocity_savemgr/adapter.h"
#include <stddef.h>

#define VSM_MAX_UPLOADS 16
#define VSM_MAX_UPLOAD (256 * 1024 * 1024)
#define VSM_MAX_FILENAME 96

typedef struct {
    char container_kind[24];
    char platform[8];
    char title_id[17];
    char title_name[65];
    char account_id[33];
    char save_name[65];
    char header_hex[33];
    int sfo_detected;
    int sfo_from_image;
} vsm_detect;

typedef struct {
    char id[65];
    char filename[VSM_MAX_FILENAME];
    char path[512];
    char dir[512];
    char bin_path[512];
    char tree_path[512];
    vsm_detect info;
    int needs_bin_key;
    int decrypted;
    int companion_key;
} vsm_upload;

typedef struct {
    vsm_upload items[VSM_MAX_UPLOADS];
    size_t count;
} vsm_uploads;

int vsm_detect_path(const char *path, vsm_detect *out);
int vsm_catalog_enrich(vsm_adapter *adapter);
int vsm_account_id_ok(const char *value);
int vsm_username_ok(const char *value);
int vsm_resolve_account(const vsm_adapter *adapter, const char *username, char *account_id,
                        size_t account_sz, char *uid, size_t uid_sz, char *source, size_t source_sz);
int vsm_uploads_init(vsm_uploads *uploads);
int vsm_uploads_store(vsm_uploads *uploads, const char *save_files_root, const char *filename,
                      const unsigned char *bytes, size_t len, vsm_upload **out);
int vsm_uploads_store_file(vsm_uploads *uploads, const char *save_files_root, const char *filename,
                           const char *src_path, vsm_upload **out);
vsm_upload *vsm_uploads_find_mut(vsm_uploads *uploads, const char *id);
const vsm_upload *vsm_uploads_find(const vsm_uploads *uploads, const char *id);
int vsm_filename_ok(const char *name);
int vsm_filename_is_bin(const char *name);
int vsm_find_companion_bin(const char *image_path, const char *fallback, char *out, size_t out_sz);

#endif
