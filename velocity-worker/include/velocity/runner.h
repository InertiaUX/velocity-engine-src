#ifndef VELOCITY_RUNNER_H
#define VELOCITY_RUNNER_H

#include "velocity/registry.h"
#include "velocity/job.h"
#include "velocity/config.h"

typedef struct {
    v_registry *registry;
    const v_config *config;
} v_runner;

v_error v_runner_run(v_runner *runner, v_job *job);
v_error v_runner_run_supervised(v_runner *runner, v_job *job);
v_error v_runner_validate_only(v_runner *runner, v_job *job);

#endif
