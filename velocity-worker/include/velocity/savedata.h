#ifndef VELOCITY_SAVEDATA_H
#define VELOCITY_SAVEDATA_H

#include <stddef.h>
#include <stdint.h>
#include "velocity/error.h"

typedef struct {
    char mount_point[256];
    int mounted;
    /* sceFsMountSaveData returns a handle. A negative value is the failure. */
    int handle;
    /* Copy used as the mount source when the original is outside /data. */
    char stage_copy[512];
    /* When set, unmount copies stage_copy back here. Decrypt leaves this empty. */
    char restore_to[512];
} v_save_mount;

int v_savedata_available(void);
v_error v_savedata_decrypt_image(const char *image_path, const char *out_dir,
                                 const uint8_t *key, v_save_mount *mount);
v_error v_savedata_encrypt_dir(const char *src_dir, const char *image_path,
                               const uint8_t *key, int ps5_image);
/* Stage the image, patch one SFO field, and write a separate sealed image.
 * The catalog path is not modified. */
v_error v_savedata_rewrite_mounted_sfo(const char *image_path, const char *out_image,
                                       const char *out_tree, const char *sfo_key,
                                       const char *sfo_value);
v_error v_savedata_unmount(v_save_mount *mount);

#endif
