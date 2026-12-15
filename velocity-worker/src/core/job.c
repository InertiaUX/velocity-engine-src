#include "velocity/job.h"
#include "velocity/version.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static void utc_now(char *buf, size_t sz) {
    time_t t = time(NULL);
    struct tm tmv;
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    strftime(buf, sz, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

const char *v_job_state_name(v_job_state state) {
    switch (state) {
        case V_JOB_QUEUED: return "queued";
        case V_JOB_VALIDATING: return "validating";
        case V_JOB_RUNNING: return "running";
        case V_JOB_COMPLETED: return "completed";
        case V_JOB_FAILED: return "failed";
        case V_JOB_CANCELLED: return "cancelled";
        default: return "unknown";
    }
}

static void make_job_id(char *out, size_t out_sz) {
    static unsigned int counter = 0;
    time_t t = time(NULL);
    snprintf(out, out_sz, "vw-%lld-%06u", (long long)t, ++counter);
}

void v_job_init(v_job *job) {
    if (!job) return;
    memset(job, 0, sizeof(*job));
    make_job_id(job->job_id, sizeof(job->job_id));
    snprintf(job->contract_version, sizeof(job->contract_version), "%s", VELOCITY_JOB_CONTRACT_VERSION);
    job->state = V_JOB_QUEUED;
    job->timeout_seconds = 120;
    v_error_clear(&job->error);
    v_artifact_list_init(&job->inputs);
    v_artifact_list_init(&job->outputs);
    utc_now(job->created_at_utc, sizeof(job->created_at_utc));
}

int v_job_add_option(v_job *job, const char *key, const char *value) {
    if (!job || !key || !value) return -1;
    if (job->option_count >= V_MAX_OPTIONS) return -1;
    snprintf(job->options[job->option_count].key, sizeof(job->options[0].key), "%s", key);
    snprintf(job->options[job->option_count].value, sizeof(job->options[0].value), "%s", value);
    job->option_count++;
    return 0;
}

const char *v_job_get_option(const v_job *job, const char *key) {
    if (!job || !key) return NULL;
    for (size_t i=0;i<job->option_count;i++) {
        if (strcmp(job->options[i].key, key) == 0) return job->options[i].value;
    }
    return NULL;
}

void v_job_add_progress(v_job *job, v_job_state state, uint32_t percent, const char *message) {
    if (!job || job->progress_count >= V_MAX_PROGRESS) return;
    v_progress *p = &job->progress[job->progress_count++];
    p->state = state;
    p->percent = percent;
    snprintf(p->message, sizeof(p->message), "%s", message ? message : "");
    utc_now(p->ts_utc, sizeof(p->ts_utc));
}

void v_job_add_diagnostic(v_job *job, const char *message) {
    if (!job || !message || job->diagnostics_count >= V_MAX_DIAGNOSTICS) return;
    snprintf(job->diagnostics[job->diagnostics_count++], 128, "%s", message);
}

int v_job_is_terminal(v_job_state state) {
    return state == V_JOB_COMPLETED || state == V_JOB_FAILED || state == V_JOB_CANCELLED;
}

static int valid_transition(v_job_state from, v_job_state to) {
    if (from == to) return 1;
    switch (from) {
        case V_JOB_QUEUED: return to == V_JOB_VALIDATING || to == V_JOB_CANCELLED || to == V_JOB_FAILED;
        case V_JOB_VALIDATING: return to == V_JOB_RUNNING || to == V_JOB_FAILED || to == V_JOB_CANCELLED;
        case V_JOB_RUNNING: return to == V_JOB_COMPLETED || to == V_JOB_FAILED || to == V_JOB_CANCELLED;
        default: return 0;
    }
}

int v_job_transition(v_job *job, v_job_state next, v_error *err) {
    if (!job) return -1;
    if (!valid_transition(job->state, next)) {
        char detail[160];
        snprintf(detail, sizeof(detail), "cannot transition from %s to %s", v_job_state_name(job->state), v_job_state_name(next));
        if (err) v_error_set(err, VERR_INVALID_JOB, "invalid job state transition", detail);
        return -1;
    }
    job->state = next;
    if (next == V_JOB_RUNNING && job->started_at_utc[0] == '\0') utc_now(job->started_at_utc, sizeof(job->started_at_utc));
    if (v_job_is_terminal(next)) utc_now(job->finished_at_utc, sizeof(job->finished_at_utc));
    v_job_add_progress(job, next, (next == V_JOB_COMPLETED) ? 100 : (next == V_JOB_RUNNING ? 10 : 0), v_job_state_name(next));
    if (err) v_error_clear(err);
    return 0;
}

void v_job_request_cancel(v_job *job) { if (job) job->cancel_requested = 1; }
int v_job_cancelled(const v_job *job) { return job && job->cancel_requested; }
