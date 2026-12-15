#include "velocity/runner.h"
#include "velocity/fsutil.h"
#include "velocity/log.h"
#include "velocity/version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>

#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif

static int dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int unique_output_target(const v_config *cfg, const char *job_id, char *out, size_t out_sz) {
    unsigned n;
    if (!cfg || !job_id || !out || out_sz < 8) {
        return -1;
    }
    if (snprintf(out, out_sz, "%s/%s", cfg->output_dir, job_id) >= (int)out_sz) {
        return -1;
    }
    if (!dir_exists(out)) {
        return 0;
    }
    for (n = 2; n < 10000; n++) {
        if (snprintf(out, out_sz, "%s/%s-%u", cfg->output_dir, job_id, n) >= (int)out_sz) {
            return -1;
        }
        if (!dir_exists(out)) {
            return 0;
        }
    }
    return -1;
}

static int copy_file(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    FILE *out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { fclose(in); fclose(out); return -1; }
    }
    int ok = !ferror(in);
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    return ok ? 0 : -1;
}

static int copy_dir_recursive(const char *src, const char *dst) {
    if (mkdir(dst, 0700) != 0 && errno != EEXIST) return -1;
    DIR *d = opendir(src);
    if (!d) return -1;
    struct dirent *de;
    int rc = 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char s[V_PATH_MAX], t[V_PATH_MAX];
        snprintf(s, sizeof(s), "%s/%s", src, de->d_name);
        snprintf(t, sizeof(t), "%s/%s", dst, de->d_name);
        struct stat st;
        if (lstat(s, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (copy_dir_recursive(s, t) != 0) { rc = -1; break; }
        } else if (S_ISREG(st.st_mode)) {
            if (copy_file(s, t) != 0) { rc = -1; break; }
        }
    }
    closedir(d);
    return rc;
}

/* Promote the temporary workspace into the persistent output directory.
 * On success the temporary workspace no longer exists. */
static v_error promote_workspace(const v_config *cfg, v_job *job) {
    v_error err; v_error_clear(&err);
    if (mkdir(cfg->output_dir, 0700) != 0 && errno != EEXIST) {
        v_error_set(&err, VERR_IO, "failed to create output directory", cfg->output_dir);
        return err;
    }
    char target[V_PATH_MAX];
    if (unique_output_target(cfg, job->job_id, target, sizeof(target)) != 0) {
        v_error_set(&err, VERR_IO, "failed to allocate output directory", job->job_id);
        return err;
    }
    if (rename(job->workspace_path, target) != 0) {
        if (copy_dir_recursive(job->workspace_path, target) != 0) {
            v_error_set(&err, VERR_IO, "failed to persist outputs", target);
            return err;
        }
        if (v_cleanup_workspace(job->workspace_path) != 0) {
            VLOGW("runner", "cleanup_after_copy", job->job_id, "temporary workspace removal failed");
        }
    }

    for (size_t i = 0; i < job->outputs.count; ++i) {
        v_artifact *a = &job->outputs.items[i];
        const char *rel = strstr(a->local_path, job->workspace_path);
        if (rel) {
            size_t prefix_len = strlen(job->workspace_path);
            char updated[V_PATH_MAX];
            snprintf(updated, sizeof(updated), "%s%s", target, rel + prefix_len);
            snprintf(a->local_path, sizeof(a->local_path), "%s", updated);
            snprintf(a->uri, sizeof(a->uri), "file://%s", updated);
        }
    }
    job->workspace_path[0] = '\0';
    return err;
}

static v_error fail_job(v_job *job, v_job_state from, v_error cause) {
    v_error err;
    if (from == V_JOB_VALIDATING || from == V_JOB_RUNNING) {
        v_job_transition(job, V_JOB_FAILED, &err);
    }
    job->error = cause;
    v_job_add_progress(job, V_JOB_FAILED, 0, cause.message);
    VLOGE("runner", "job_failed", job->job_id, cause.message);
    return cause;
}

static v_error preflight(v_runner *runner, v_job *job, v_adapter **out_adapter) {
    v_error err; v_error_clear(&err);
    if (!runner || !runner->registry || !runner->config || !job) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "runner/job is null", NULL);
        return err;
    }
    if (job->state != V_JOB_QUEUED) {
        char detail[128];
        snprintf(detail, sizeof(detail), "expected queued, got %s", v_job_state_name(job->state));
        v_error_set(&err, VERR_INVALID_JOB, "job is not in queued state", detail);
        return err;
    }
    if (strcmp(job->contract_version, VELOCITY_JOB_CONTRACT_VERSION) != 0) {
        v_error_set(&err, VERR_INVALID_JOB,
                    "unsupported job contract version", job->contract_version);
        return err;
    }
    if (job->platform[0] == '\0' || job->operation[0] == '\0') {
        v_error_set(&err, VERR_INVALID_JOB, "platform and operation are required", job->job_id);
        return err;
    }
    v_adapter *adapter = v_registry_find(runner->registry, job->platform);
    if (!adapter) {
        v_error_set(&err, VERR_UNSUPPORTED_PLATFORM,
                    "no adapter registered for platform", job->platform);
        return err;
    }
    *out_adapter = adapter;
    return err;
}

static v_error stage_inputs(const v_config *cfg, v_job *job) {
    v_error err; v_error_clear(&err);
    char inputs_dir[V_PATH_MAX];
    snprintf(inputs_dir, sizeof(inputs_dir), "%s/inputs", job->workspace_path);
    if (mkdir(inputs_dir, 0700) != 0 && errno != EEXIST) {
        v_error_set(&err, VERR_IO, "failed to create staged input directory", inputs_dir);
        return err;
    }
    for (size_t i = 0; i < job->inputs.count; ++i) {
        v_artifact *a = &job->inputs.items[i];
        err = v_artifact_stat_and_hash(a, cfg->max_input_bytes);
        if (err.code != VERR_OK) return err;
        const char *id = a->id[0] ? a->id : "input";
        if (!v_id_is_safe(id)) {
            v_error_set(&err, VERR_VALIDATION_FAILED, "input id is not safe for workspace use", id);
            return err;
        }
        char dst[V_PATH_MAX];
        snprintf(dst, sizeof(dst), "%s/%s", inputs_dir, id);
        int skipped = 0;
        if (v_copy_path(a->local_path, dst, &skipped) != 0) {
            v_error_set(&err, VERR_IO, "failed to copy input into workspace", a->local_path);
            return err;
        }
        snprintf(a->work_path, sizeof(a->work_path), "%s", dst);
        if (skipped > 0) {
            v_job_add_diagnostic(job, "nested symlinks were skipped while staging inputs");
        }
    }
    return err;
}

v_error v_runner_run(v_runner *runner, v_job *job) {
    v_adapter *adapter = NULL;
    v_error err = preflight(runner, job, &adapter);
    if (err.code != VERR_OK) {
        if (job) {
            v_error terr;
            job->error = err;
            if (job->state == V_JOB_QUEUED) {
                (void)v_job_transition(job, V_JOB_VALIDATING, &terr);
            }
            if (job->state == V_JOB_VALIDATING || job->state == V_JOB_RUNNING) {
                return fail_job(job, job->state, err);
            }
            job->state = V_JOB_FAILED;
        }
        return err;
    }

    if (job->timeout_seconds == 0) job->timeout_seconds = runner->config->default_timeout_seconds;

    {
        char existing_out[V_PATH_MAX];
        if (unique_output_target(runner->config, job->job_id, existing_out, sizeof(existing_out)) != 0) {
            v_error cause;
            v_error terr;
            v_error_set(&cause, VERR_IO, "failed to allocate output directory", job->job_id);
            (void)v_job_transition(job, V_JOB_VALIDATING, &terr);
            return fail_job(job, V_JOB_VALIDATING, cause);
        }
    }

    v_error terr;
    if (v_job_transition(job, V_JOB_VALIDATING, &terr) != 0) return terr;
    VLOGI("runner", "job_validating", job->job_id, "job entered validating state");

    if (v_make_workspace(runner->config, job->job_id, job->workspace_path,
                         sizeof(job->workspace_path)) != 0) {
        v_error cause;
        v_error_set(&cause, VERR_VALIDATION_FAILED, "failed to create exclusive workspace", job->job_id);
        return fail_job(job, V_JOB_VALIDATING, cause);
    }

    for (size_t i = 0; i < job->inputs.count; ++i) {
        err = v_artifact_stat_and_hash(&job->inputs.items[i], runner->config->max_input_bytes);
        if (err.code != VERR_OK) {
            v_cleanup_workspace(job->workspace_path);
            job->workspace_path[0] = '\0';
            return fail_job(job, V_JOB_VALIDATING, err);
        }
    }

    err = adapter->validate_job(adapter, job, runner->config);
    if (err.code != VERR_OK) {
        v_cleanup_workspace(job->workspace_path);
        job->workspace_path[0] = '\0';
        return fail_job(job, V_JOB_VALIDATING, err);
    }

    err = stage_inputs(runner->config, job);
    if (err.code != VERR_OK) {
        v_cleanup_workspace(job->workspace_path);
        job->workspace_path[0] = '\0';
        return fail_job(job, V_JOB_VALIDATING, err);
    }

    if (v_job_cancelled(job)) {
        v_error_clear(&err);
        v_error_set(&err, VERR_CANCELLED, "job cancelled before execution", job->job_id);
        v_cleanup_workspace(job->workspace_path);
        job->workspace_path[0] = '\0';
        return fail_job(job, V_JOB_VALIDATING, err);
    }

    if (v_job_transition(job, V_JOB_RUNNING, &terr) != 0) return terr;
    VLOGI("runner", "job_running", job->job_id, "job entered running state");

    err = adapter->execute(adapter, job, runner->config);
    if (err.code != VERR_OK) {
        v_cleanup_workspace(job->workspace_path);
        job->workspace_path[0] = '\0';
        return fail_job(job, V_JOB_RUNNING, err);
    }

    {
        char inputs_dir[V_PATH_MAX];
        snprintf(inputs_dir, sizeof(inputs_dir), "%s/inputs", job->workspace_path);
        v_cleanup_workspace(inputs_dir);
    }

    err = promote_workspace(runner->config, job);
    if (err.code != VERR_OK) {
        v_cleanup_workspace(job->workspace_path);
        job->workspace_path[0] = '\0';
        return fail_job(job, V_JOB_RUNNING, err);
    }

    if (v_job_transition(job, V_JOB_COMPLETED, &terr) != 0) return terr;
    VLOGI("runner", "job_completed", job->job_id, "job completed and outputs promoted");
    v_error_clear(&err);
    return err;
}

v_error v_runner_run_supervised(v_runner *runner, v_job *job) {
    v_error err; v_error_clear(&err);
    if (!runner || !runner->config || !job) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "runner/job is null", NULL);
        return err;
    }
    unsigned int timeout = job->timeout_seconds ? job->timeout_seconds : runner->config->default_timeout_seconds;
    if (timeout == 0) timeout = 120;

    v_job *shared = (v_job *)mmap(NULL, sizeof(v_job), PROT_READ | PROT_WRITE,
                                  MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        v_error_set(&err, VERR_INTERNAL, "failed to allocate supervisor memory", NULL);
        return err;
    }
    *shared = *job;

    pid_t pid = fork();
    if (pid < 0) {
        munmap(shared, sizeof(v_job));
        v_error_set(&err, VERR_INTERNAL, "failed to start supervisor child", NULL);
        return err;
    }
    if (pid == 0) {
        v_error child_err = v_runner_run(runner, shared);
        shared->error = child_err.code == VERR_OK ? shared->error : child_err;
        _exit(child_err.code == VERR_OK ? 0 : 1);
    }

    time_t start = time(NULL);
    int status = 0;
    for (;;) {
        pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) break;
        if (waited < 0 && errno != EINTR) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            munmap(shared, sizeof(v_job));
            v_error_set(&err, VERR_INTERNAL, "supervisor wait failed", job->job_id);
            return err;
        }
        if ((unsigned int)(time(NULL) - start) >= timeout) {
            kill(pid, SIGTERM);
            time_t kill_start = time(NULL);
            while (waitpid(pid, &status, WNOHANG) == 0) {
                if (time(NULL) - kill_start >= 1) {
                    kill(pid, SIGKILL);
                    waitpid(pid, &status, 0);
                    break;
                }
            }
            char ws[V_PATH_MAX];
            snprintf(ws, sizeof(ws), "%s/%s", runner->config->work_dir, job->job_id);
            v_cleanup_workspace(ws);
            *job = *shared;
            if (job->state != V_JOB_FAILED && job->state != V_JOB_COMPLETED) {
                v_error cause;
                v_error_set(&cause, VERR_TIMEOUT, "job exceeded timeout_seconds", job->job_id);
                if (job->state == V_JOB_QUEUED) v_job_transition(job, V_JOB_VALIDATING, NULL);
                if (job->state == V_JOB_VALIDATING || job->state == V_JOB_RUNNING) {
                    fail_job(job, job->state, cause);
                    job->error = cause;
                } else {
                    job->error = cause;
                    job->state = V_JOB_FAILED;
                }
            } else if (job->state != V_JOB_COMPLETED) {
                v_error_set(&job->error, VERR_TIMEOUT, "job exceeded timeout_seconds", job->job_id);
            }
            munmap(shared, sizeof(v_job));
            return job->error.code == VERR_OK
                ? (v_error){ VERR_TIMEOUT, "job exceeded timeout_seconds", {0} }
                : job->error;
        }
        struct timespec ts = { 0, 50 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }

    *job = *shared;
    munmap(shared, sizeof(v_job));
    if (WIFSIGNALED(status)) {
        v_error_set(&err, VERR_INTERNAL, "worker child terminated by signal", job->job_id);
        job->error = err;
        if (job->state != V_JOB_FAILED) job->state = V_JOB_FAILED;
        return err;
    }
    return job->error.code == VERR_OK && job->state == V_JOB_COMPLETED
        ? job->error
        : (job->error.code != VERR_OK ? job->error : (v_error){ VERR_INTERNAL, "supervised job did not complete", {0} });
}

v_error v_runner_validate_only(v_runner *runner, v_job *job) {
    v_adapter *adapter = NULL;
    v_error err = preflight(runner, job, &adapter);
    if (err.code != VERR_OK) return err;
    err = adapter->validate_job(adapter, job, runner->config);
    if (err.code != VERR_OK) return err;
    v_job_add_diagnostic(job, "validation-only check passed; no job was executed");
    v_error_clear(&err);
    return err;
}
