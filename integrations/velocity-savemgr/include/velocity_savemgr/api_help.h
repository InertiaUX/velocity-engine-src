#ifndef VELOCITY_SAVEMGR_API_HELP_H
#define VELOCITY_SAVEMGR_API_HELP_H

#include "velocity_savemgr/jobs.h"
#include <stddef.h>

typedef struct {
    int enabled;
    char broker_url[256];
    char device_token[80];
    char enroll_token[80];
    char last_error[160];
    char last_job_id[64];
    char token_path[512];
    char enroll_token_path[512];
    char work_root[512];
} vsm_api_help;

void vsm_api_help_init(vsm_api_help *help, const char *work_root);
int vsm_api_help_load_token(vsm_api_help *help);
void vsm_api_help_apply_builtin_enroll(vsm_api_help *help);
int vsm_api_help_set_enroll_token(vsm_api_help *help, const char *token);
int vsm_api_help_enroll(vsm_api_help *help, const char *broker_url);
int vsm_api_help_set_enabled(vsm_api_help *help, int enabled);
int vsm_api_help_claim_prepare(vsm_api_help *help, char *job_json, size_t job_json_sz, char *job_id, size_t job_id_sz,
                               int *used_artifacts);
int vsm_api_help_claim_pairing(vsm_api_help *help);
int vsm_api_help_finish(vsm_api_help *help, const char *job_id, const char *result_json, int used_artifacts);
int vsm_api_help_claim_once(vsm_api_help *help, vsm_jobs *jobs);
void vsm_api_help_status_json(const vsm_api_help *help, const char *mode, char *out, size_t out_sz);

#endif
