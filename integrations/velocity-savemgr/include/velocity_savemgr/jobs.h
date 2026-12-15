#ifndef VELOCITY_SAVEMGR_JOBS_H
#define VELOCITY_SAVEMGR_JOBS_H

#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/error.h"
#include <stddef.h>

#define VSM_MAX_JOBS 16
#define VSM_JOB_JSON_MAX 32768

typedef struct {
    char id[64];
    char operation[32];
    char save_id[65];
    char state[16];
    char error_code[32];
    char error_message[256];
    char error_detail[256];
    char result_json[VSM_JOB_JSON_MAX];
} vsm_job_record;

typedef struct {
    vsm_job_record items[VSM_MAX_JOBS];
    size_t count;
    int ready;
} vsm_jobs;

int vsm_jobs_init(vsm_jobs *jobs, vsm_adapter *adapter);
int vsm_jobs_op_supported(const char *operation);
int vsm_jobs_submit(vsm_jobs *jobs, vsm_adapter *adapter, vsm_uploads *uploads, const char *body,
                    size_t body_len, vsm_job_record **out, vsm_error_code *code, char *message,
                    size_t message_sz);
int vsm_jobs_run_contract(vsm_jobs *jobs, const char *job_json, size_t job_len, vsm_job_record **out,
                          vsm_error_code *code, char *message, size_t message_sz);
vsm_job_record *vsm_jobs_find(vsm_jobs *jobs, const char *id);
int vsm_jobs_cancel(vsm_jobs *jobs, const char *id);
int vsm_adapter_save_path(const vsm_adapter *adapter, const vsm_save *save, char *out, size_t out_sz);

#endif
