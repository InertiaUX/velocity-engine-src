#ifndef VELOCITY_PS5_IMAGE_H
#define VELOCITY_PS5_IMAGE_H

#include <stddef.h>
#include <stdint.h>
#include "velocity/error.h"

#define V_PS5_SEALED_KEY_OFFSET 0x800u
#define V_PS5_SEALED_KEY_BYTES 96u
#define V_PS5_PARAM_OFFSET 0xC00u
#define V_PS5_PARAM_BYTES 0x8000u
#define V_PS5_ACCOUNT_HEX_LEN 16
#define V_PS5_MAX_OWNERSHIP 256

typedef struct {
    char path[256];
    uint32_t uid;
    uint32_t gid;
    uint16_t mode;
} v_ps5_ownership;

typedef struct {
    int schema_version;
    char platform[8];
    int64_t pfs_version;
    uint32_t block_size_bytes;
    uint64_t block_count;
    uint16_t mode_raw;
    uint32_t backup_header_count;
    uint32_t fs_ext;
    int has_fs_ext;
    uint64_t original_image_size_bytes;
    char original_image_name[128];
    char encrypted_name[128];
    char title_id[16];
    char save_directory[64];
    char save_format[16];
    uint64_t savedata_blocks;
    uint64_t system_blocks;
    int has_sfo_blocks;
    v_ps5_ownership ownership[V_PS5_MAX_OWNERSHIP];
    uint32_t ownership_count;
} v_ps5_geometry;

typedef struct {
    uint64_t output_size_bytes;
    char account_id[V_PS5_ACCOUNT_HEX_LEN + 1];
    char original_image[1024];
    char geometry_path[1024];
    char key_path[1024];
    v_ps5_geometry geometry;
} v_ps5_encrypt_plan;

int v_ps5_account_id_ok(const char *account_id);
int v_ps5_key_is_zero(const uint8_t key[32]);
int v_ps5_sidecar_name(const char *name);
/* True when name can be a rebuilt image file in the job workspace. */
int v_ps5_image_name_ok(const char *name);
/* Copy a usable output image name. Reserved workspace names become sdimg_velocity. */
void v_ps5_output_image_name(const char *wanted, char *out, size_t out_sz);

int v_ps5_read_sealed_key(const char *image_path, uint8_t sealed[V_PS5_SEALED_KEY_BYTES]);
int v_ps5_geometry_from_image(const char *image_path, v_ps5_geometry *out);
int v_ps5_geometry_from_sfo(const uint8_t *sfo, size_t sfo_len, uint64_t image_size, v_ps5_geometry *out);
int v_ps5_geometry_fill_sfo_meta(const uint8_t *sfo, size_t sfo_len, v_ps5_geometry *out);
int v_ps5_geometry_collect_ownership(const char *tree, v_ps5_geometry *out);
int v_ps5_geometry_write(const char *path, const v_ps5_geometry *geometry);
int v_ps5_geometry_read(const char *path, v_ps5_geometry *out);

int v_ps5_find_sidecar(const char *tree, const char *name, char *out, size_t out_sz);
int v_ps5_load_rebuild_key(const char *tree, const char *original_image, const char *explicit_key_hex,
                           uint8_t key[32], v_error *err);

v_error v_ps5_plan_encrypt(const char *tree, const char *account_id, v_ps5_encrypt_plan *plan);
int v_ps5_sfo_account_id(const uint8_t *sfo, size_t sfo_len, char *out, size_t out_sz);
int v_ps5_write_bytes(const char *path, const uint8_t *buf, size_t len);
int v_ps5_read_bytes(const char *path, uint8_t **out, size_t *out_len, size_t max_len);
/* True when the image header's param region starts with zeros. Some PS5
 * images keep param.sfo as a file inside the save and leave that region blank. */
int v_ps5_param_region_starts_blank(const char *image_path);

#ifdef VELOCITY_PLATFORM_PS5_BUILD
int v_ps5_unwrap_sealed_key(const uint8_t sealed[V_PS5_SEALED_KEY_BYTES], uint8_t key[32]);
int v_ps5_unwrap_sealed_key_reason(const uint8_t sealed[V_PS5_SEALED_KEY_BYTES], uint8_t key[32],
                                   char *why, size_t why_sz);
int v_ps5_param_read_sfo(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len);
int v_ps5_param_read_sfo_reason(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len,
                                char *why, size_t why_sz);
int v_ps5_param_read_sfo_status(const char *image_path, uint8_t *sfo, size_t sfo_cap, size_t *sfo_len,
                                char *why, size_t why_sz, int *unsupported);
int v_ps5_param_write_sfo(const char *image_path, const uint8_t *sfo, size_t sfo_len);
int v_ps5_param_write_sfo_status(const char *image_path, const uint8_t *sfo, size_t sfo_len, int *unsupported);
#endif

#endif
