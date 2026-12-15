#ifndef VELOCITY_SAVEMGR_IDENTITY_H
#define VELOCITY_SAVEMGR_IDENTITY_H

#include <stddef.h>

/* username.dat is a short printable name padded with zero bytes. */
int vsm_username_from_dat(const unsigned char *bytes, size_t len, char *out, size_t out_sz);
int vsm_username_read(const char *path, char *out, size_t out_sz);

/* Game name from a title param.json. The full file can exceed the request
 * JSON limits, so this reads the default-language titleName only. */
int vsm_title_name_from_param(const char *json, size_t len, char *out, size_t out_sz);
int vsm_title_name_read(const char *appmeta_root, const char *title_id, char *out, size_t out_sz);

void vsm_format_mtime(long unix_seconds, char *out, size_t out_sz);

typedef int (*vsm_account_lookup_fn)(const char *uid, char *account_id, size_t account_sz);
void vsm_set_account_lookup(vsm_account_lookup_fn fn);
int vsm_account_lookup(const char *uid, char *account_id, size_t account_sz);

int vsm_console_account_lookup(const char *uid, char *account_id, size_t account_sz);
int vsm_console_tv_open(unsigned port, char *err, size_t err_sz);

#endif
