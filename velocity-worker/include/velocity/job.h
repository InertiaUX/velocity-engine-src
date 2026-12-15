#ifndef VELOCITY_JOB_H
#define VELOCITY_JOB_H

#include <stddef.h>
#include <stdint.h>
#include "velocity/artifact.h"
#include "velocity/error.h"

#define V_MAX_OPTIONS 16
#define V_MAX_PROGRESS 32
#define V_MAX_DIAGNOSTICS 16

typedef enum {
    V_JOB_QUEUED = 0,
    V_JOB_VALIDATING,
    V_JOB_RUNNING,
    V_JOB_COMPLETED,
    V_JOB_FAILED,
    V_JOB_CANCELLED
} v_job_state;

typedef struct {
    char key[64];
    char value[256];
} v_kv;

typedef struct {
    v_job_state state;
    uint32_t percent; /* 0-100 or UINT32_MAX for unknown */
    char message[128];
    char ts_utc[32];
} v_progress;

typedef struct {
    char job_id[64];
    char contract_version[16];
    char platform[32];     /* e.g. ps5, sim */
    char operation[64];    /* e.g. inspect */
    v_kv options[V_MAX_OPTIONS];
    size_t option_count;
    v_artifact_list inputs;
    v_artifact_list outputs;
    v_job_state state;
    v_progress progress[V_MAX_PROGRESS];
    size_t progress_count;
    v_error error;
    char created_at_utc[32];
    char started_at_utc[32];
    char finished_at_utc[32];
    unsigned int timeout_seconds;
    int cancel_requested;
    char diagnostics[V_MAX_DIAGNOSTICS][128];
    size_t diagnostics_count;
    /* internal */
    char workspace_path[V_PATH_MAX];
} v_job;

const char *v_job_state_name(v_job_state state);
void v_job_init(v_job *job);
int v_job_add_option(v_job *job, const char *key, const char *value);
const char *v_job_get_option(const v_job *job, const char *key);
void v_job_add_progress(v_job *job, v_job_state state, uint32_t percent, const char *message);
void v_job_add_diagnostic(v_job *job, const char *message);
int v_job_is_terminal(v_job_state state);
int v_job_transition(v_job *job, v_job_state next, v_error *err);
void v_job_request_cancel(v_job *job);
int v_job_cancelled(const v_job *job);

#endif
