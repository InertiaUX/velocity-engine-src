#include "velocity/adapter.h"
#include "velocity/inspect.h"
#include "velocity/validate.h"
#include "velocity/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Host-side simulation adapter. This adapter exists so the shared worker core
 * can be executed and tested WITHOUT a PS5 console or PS5 SDK.
 *
 * It performs REAL host-side file inspection of the supplied inputs, but it
 * NEVER represents that as real PS5 save processing. Every job it runs emits
 * an explicit simulation notice artifact and diagnostic. */

static const v_op_spec SIM_OPS[] = {
    { "inspect", "Host-side simulated inspection; no console processing", 1 },
    { "validate", "Host-side simulated integrity checks; no console processing", 1 },
    { "decrypt", "Simulated only; no real save transformation", 0 },
    { "encrypt", "Simulated only; no real save transformation", 0 },
    { "resign", "Simulated only; no real save transformation", 0 },
    { "reregion", "Simulated only; no real save transformation", 0 }
};

static v_error sim_probe(v_adapter *self, char *details, size_t details_sz) {
    (void)self;
    snprintf(details, details_sz,
             "SIMULATION adapter active. Host-side execution only. "
             "NO real PS4/PS5 save processing occurs in this adapter.");
    v_error err; v_error_clear(&err);
    return err;
}

static v_op_list sim_list_ops(v_adapter *self) {
    (void)self;
    v_op_list list;
    list.items = SIM_OPS;
    list.count = sizeof(SIM_OPS)/sizeof(SIM_OPS[0]);
    return list;
}

static int sim_supports(v_adapter *self, const char *operation) {
    (void)self;
    if (!operation) return 0;
    for (size_t i = 0; i < sizeof(SIM_OPS)/sizeof(SIM_OPS[0]); ++i) {
        if (strcmp(SIM_OPS[i].name, operation) == 0) return SIM_OPS[i].implemented;
    }
    return 0;
}

static v_error sim_validate_job(v_adapter *self, const v_job *job, const v_config *config) {
    v_error err; v_error_clear(&err);
    if (!job || !config) { v_error_set(&err, VERR_INVALID_ARGUMENT, "job/config is null", NULL); return err; }
    if (!config->allow_simulation) {
        v_error_set(&err, VERR_PERMISSION,
                    "simulation adapter is disabled by configuration",
                    "VELOCITY_ALLOW_SIMULATION=0");
        return err;
    }
    if (strcmp(job->platform, "sim") != 0) {
        v_error_set(&err, VERR_UNSUPPORTED_PLATFORM,
                    "simulation adapter requires platform=sim", job->platform);
        return err;
    }
    if (!sim_supports(self, job->operation)) {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "operation '%s' is not implemented even in simulation", job->operation);
        v_error_set(&err, VERR_NOT_IMPLEMENTED, "unsupported simulated operation", detail);
        return err;
    }
    if (job->inputs.count == 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "no input artifacts", job->job_id);
        return err;
    }
    for (size_t i = 0; i < job->inputs.count; ++i) {
        err = v_artifact_validate_local_input(&job->inputs.items[i], config->max_input_bytes);
        if (err.code != VERR_OK) return err;
    }
    return err;
}

static void maybe_delay(v_job *job) {
    const char *raw = v_job_get_option(job, "delay_ms");
    if (!raw) return;
    long ms = strtol(raw, NULL, 10);
    if (ms <= 0) return;
    if (ms > 15000) ms = 15000;
    while (ms > 0) {
        if (v_job_cancelled(job)) return;
        unsigned int slice = ms > 100 ? 100 : (unsigned int)ms;
        usleep(slice * 1000);
        ms -= (long)slice;
    }
}

static v_error write_notice(v_job *job, const v_config *cfg) {
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/simulation-notice.txt", job->workspace_path);
    FILE *f = fopen(path, "wb");
    if (!f) {
        v_error err;
        v_error_set(&err, VERR_IO, "failed to write simulation notice", path);
        return err;
    }
    fputs("VELOCITY WORKER SIMULATION NOTICE\n", f);
    fputs("====================================\n", f);
    fputs("This job was executed by the simulation adapter.\n", f);
    fputs("NO real PS4 or PS5 save processing occurred.\n", f);
    fputs("NO console SDK, payload, or privileged operation was used.\n", f);
    fputs("Any inspection results describe host-side file bytes only.\n", f);
    fprintf(f, "job_id: %s\n", job->job_id);
    fclose(f);

    v_artifact notice;
    memset(&notice, 0, sizeof(notice));
    snprintf(notice.id, sizeof(notice.id), "simulation-notice");
    snprintf(notice.uri, sizeof(notice.uri), "file://%s", path);
    snprintf(notice.local_path, sizeof(notice.local_path), "%s", path);
    snprintf(notice.media_type, sizeof(notice.media_type), "text/plain");
    notice.role = V_ARTIFACT_OUTPUT;
    notice.read_only = 1;
    if (v_artifact_list_add(&job->outputs, &notice) != 0) {
        v_error err;
        v_error_set(&err, VERR_INTERNAL, "too many output artifacts", job->job_id);
        return err;
    }
    return v_artifact_stat_and_hash(&job->outputs.items[job->outputs.count - 1],
                                    cfg->max_input_bytes);
}

static v_error sim_execute(v_adapter *self, v_job *job, const v_config *config) {
    v_error err = sim_validate_job(self, job, config);
    if (err.code != VERR_OK) return err;

    maybe_delay(job);
    if (v_job_cancelled(job)) {
        v_error_set(&err, VERR_CANCELLED, "simulated job cancelled", job->job_id);
        return err;
    }

    if (strcmp(job->operation, "inspect") == 0) {
        err = v_op_inspect(job, config);
    } else if (strcmp(job->operation, "validate") == 0) {
        err = v_op_validate(job, config);
    } else {
        v_error_set(&err, VERR_NOT_IMPLEMENTED,
                    "simulated operation not implemented", job->operation);
        return err;
    }
    if (err.code != VERR_OK) return err;

    err = write_notice(job, config);
    if (err.code != VERR_OK) return err;

    v_job_add_diagnostic(job, "SIMULATION: no real PS5 save processing occurred");
    VLOGW("sim", "simulation_job", job->job_id,
          "SIMULATION job completed; no real console processing occurred");
    return err;
}

v_adapter *v_sim_adapter_create(void) {
    v_adapter *a = (v_adapter *)calloc(1, sizeof(v_adapter));
    if (!a) return NULL;
    a->name = "sim";
    a->kind = "simulation";
    a->simulation = 1;
    a->probe = sim_probe;
    a->list_ops = sim_list_ops;
    a->supports = sim_supports;
    a->validate_job = sim_validate_job;
    a->execute = sim_execute;
    a->impl = NULL;
    return a;
}
