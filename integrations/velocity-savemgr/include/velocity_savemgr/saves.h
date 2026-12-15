#ifndef VELOCITY_SAVEMGR_SAVES_H
#define VELOCITY_SAVEMGR_SAVES_H

#include "velocity_savemgr/app.h"
#include "velocity_savemgr/detect.h"
#include <stddef.h>

int vsm_saves_stage_root(vsm_app *app, const char *save_id, char *out, size_t out_sz);
int vsm_saves_tree_path(vsm_app *app, const char *save_id, char *out, size_t out_sz);
int vsm_saves_source_path(vsm_app *app, const char *save_id, char *out, size_t out_sz);
int vsm_saves_find_bin(vsm_app *app, const char *save_id, char *out, size_t out_sz);
int vsm_saves_load_key(const char *bin_path, unsigned char key[32]);
int vsm_saves_decrypt(vsm_app *app, const char *save_id, char *detail, size_t detail_sz);
int vsm_saves_prepare_job_tree(vsm_app *app, const char *save_id, char *out, size_t out_sz,
                               char *detail, size_t detail_sz);
int vsm_saves_adopt_job_tree(vsm_app *app, const char *save_id, const char *src_tree);
int vsm_saves_list_files_json(vsm_app *app, const char *save_id, char *out, size_t out_sz);
int vsm_saves_file_path(vsm_app *app, const char *save_id, const char *rel, char *out, size_t out_sz);
int vsm_saves_write_file(vsm_app *app, const char *save_id, const char *rel, const char *src_path);
int vsm_saves_mount(vsm_app *app, const char *save_id, char *detail, size_t detail_sz);
int vsm_saves_unmount(vsm_app *app, char *detail, size_t detail_sz);
int vsm_saves_import(vsm_app *app, const char *save_id, const char *uid, int overwrite, char *detail,
                     size_t detail_sz);
int vsm_saves_usb_export(vsm_app *app, const char *save_id, const char *usb_id, const char *mode,
                         char *detail, size_t detail_sz);
int vsm_saves_after_upload(vsm_app *app, vsm_upload *upload, char *detail, size_t detail_sz);
int vsm_saves_is_image(const vsm_detect *info);

#endif
