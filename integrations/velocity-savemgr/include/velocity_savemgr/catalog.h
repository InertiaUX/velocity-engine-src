#ifndef VELOCITY_SAVEMGR_CATALOG_H
#define VELOCITY_SAVEMGR_CATALOG_H

#include <stddef.h>

#define VSM_MAX_USERS 16
#define VSM_MAX_SAVES 64
#define VSM_MAX_USB 8

typedef struct {
    char uid[17];
    char username[33];
    char account_id[33];
    char account_source[16];
} vsm_user;

typedef struct {
    char id[65];
    char uid[17];
    char platform[8];
    char title_id[17];
    char title_name[65];
    char save_name[65];
    char account_id[33];
    char container_kind[24];
    char header_hex[33];
    long size_bytes;
    char modified_at[33];
    char path[512];
} vsm_save;

typedef struct {
    char id[17];
    char label[65];
    int present;
} vsm_usb;

typedef struct {
    vsm_user users[VSM_MAX_USERS];
    size_t user_count;
    vsm_save saves[VSM_MAX_SAVES];
    size_t save_count;
    vsm_usb usb[VSM_MAX_USB];
    size_t usb_count;
} vsm_catalog;

int vsm_catalog_load(const char *path, vsm_catalog *catalog, char *err, size_t err_sz);
const vsm_save *vsm_catalog_find_save(const vsm_catalog *catalog, const char *id);

#endif
