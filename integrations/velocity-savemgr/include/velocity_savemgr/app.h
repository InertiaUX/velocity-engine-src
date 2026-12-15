#ifndef VELOCITY_SAVEMGR_APP_H
#define VELOCITY_SAVEMGR_APP_H

#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/api_help.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/jobs.h"
#include <pthread.h>
#include <stddef.h>

#define VSM_MAX_METHOD 8
#define VSM_MAX_PATH 512
#define VSM_MAX_QUERY 256
#define VSM_MAX_AUTH 128
#define VSM_MAX_CONFIRM 32
#define VSM_MAX_FILENAME_HDR 96
#define VSM_MAX_REL_PATH 256
#define VSM_MAX_BODY 32768
#define VSM_MAX_RESPONSE 65536
#define VSM_MAX_REQUEST 65536

typedef struct {
    char method[VSM_MAX_METHOD];
    char path[VSM_MAX_PATH];
    char query[VSM_MAX_QUERY];
    char authorization[VSM_MAX_AUTH];
    char confirm[VSM_MAX_CONFIRM];
    char filename[VSM_MAX_FILENAME_HDR];
    char rel_path[VSM_MAX_REL_PATH];
    char body[VSM_MAX_BODY];
    size_t body_len;
} vsm_request;

typedef struct {
    int status;
    char content_type[64];
    char body[VSM_MAX_RESPONSE];
    size_t body_len;
    char file_path[512];
    size_t file_len;
} vsm_response;

typedef struct vsm_app {
    vsm_adapter *adapter;
    vsm_jobs jobs;
    vsm_uploads uploads;
    vsm_api_help api_help;
    char ui_dir[512];
    char mode[16];
    unsigned http_port;
    pthread_mutex_t mu;
    volatile int local_pending;
    char last_bin_path[512];
    char last_image_id[65];
    char mounted_id[65];
    char mounted_image[512];
    int mount_active;
    volatile int stop_requested;
} vsm_app;

int vsm_app_init(vsm_app *app, vsm_adapter *adapter, const char *ui_dir);
int vsm_app_handle(vsm_app *app, const vsm_request *req, vsm_response *res);
int vsm_app_handle_upload(vsm_app *app, const char *filename, const unsigned char *bytes, size_t len,
                          vsm_response *res);
int vsm_app_handle_upload_file(vsm_app *app, const char *filename, const char *src_path, vsm_response *res);
int vsm_app_handle_file_write(vsm_app *app, const char *save_id, const char *rel, const char *src_path,
                              vsm_response *res);
int vsm_app_serve_static(vsm_app *app, const char *url_path, vsm_response *res);
void vsm_app_idle(vsm_app *app);
int vsm_app_start_help(vsm_app *app);

#endif
