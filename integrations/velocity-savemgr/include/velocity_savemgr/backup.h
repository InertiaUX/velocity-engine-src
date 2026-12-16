#ifndef VELOCITY_SAVEMGR_BACKUP_H
#define VELOCITY_SAVEMGR_BACKUP_H

#include "velocity_savemgr/app.h"
#include <stddef.h>

typedef struct {
    char local_dir[512];
    char usb_dir[512];
    char ftp_host[128];
    unsigned ftp_port;
    char ftp_user[64];
    char ftp_pass[64];
    char ftp_path[256];
    char drive_folder_id[128];
    int keep_last;
} vsm_backup_settings;

int vsm_backup_settings_load(vsm_app *app, vsm_backup_settings *settings);
int vsm_backup_settings_save(vsm_app *app, const vsm_backup_settings *settings);
int vsm_backup_settings_json(vsm_app *app, char *out, size_t out_sz);
int vsm_backup_write_archive(vsm_app *app, const char *save_id, const char *zip_path);
int vsm_zip_directory(const char *dir, const char *zip_path);
int vsm_backup_run(vsm_app *app, const char *save_id, const char *title_id, const char *destination,
                   char *out, size_t out_sz);
int vsm_backup_drive_json(vsm_app *app, char *out, size_t out_sz);
int vsm_backup_archive_path(vsm_app *app, const char *id, char *out, size_t out_sz);
int vsm_backup_drive_done(vsm_app *app, const char *id);

#endif
