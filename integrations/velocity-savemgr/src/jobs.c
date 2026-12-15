#include "velocity_savemgr/jobs.h"
#include "velocity_savemgr/app.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/path.h"
#include "velocity_savemgr/saves.h"

#include "velocity/error.h"
#include "velocity/adapter.h"
#include "velocity/config.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/log.h"
#include "velocity/registry.h"
#include "velocity/runner.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static v_registry g_registry;
static v_config g_config;
static int g_worker_ready;

static int ensure_dir(const char *path) {
    if (!path || !path[0]) {
        return -1;
    }
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int worker_ready(vsm_adapter *adapter) {
    char err[160];
    if (g_worker_ready) {
        return 0;
    }
    if (!adapter) {
        return -1;
    }
    v_config_init_defaults(&g_config);
    snprintf(g_config.work_dir, sizeof(g_config.work_dir), "%s/work", adapter->work_root);
    snprintf(g_config.output_dir, sizeof(g_config.output_dir), "%s/out", adapter->work_root);
    g_config.allow_simulation = 0;
    if (ensure_dir(adapter->work_root) != 0 || ensure_dir(g_config.work_dir) != 0 ||
        ensure_dir(g_config.output_dir) != 0) {
        return -1;
    }
    if (v_config_validate(&g_config, err, sizeof(err)) != 0) {
        return -1;
    }
    v_log_set_level(VLOG_WARN);
    v_registry_init(&g_registry);
    if (v_registry_register(&g_registry, v_ps5_adapter_create()).code != VERR_OK) {
        return -1;
    }
    g_worker_ready = 1;
    return 0;
}

int vsm_adapter_save_path(const vsm_adapter *adapter, const vsm_save *save, char *out, size_t out_sz) {
    if (!adapter || !save || !out || out_sz < 2) {
        return -1;
    }
    if (save->path[0]) {
        snprintf(out, out_sz, "%s", save->path);
        return 0;
    }
    if (!adapter->data_root[0]) {
        return -1;
    }
    return snprintf(out, out_sz, "%s/saves/%s", adapter->data_root, save->id) < (int)out_sz ? 0 : -1;
}

int vsm_jobs_op_supported(const char *operation) {
    if (!operation) {
        return 0;
    }
    if (strcmp(operation, "inspect") == 0 || strcmp(operation, "validate") == 0 ||
        strcmp(operation, "decrypt") == 0 || strcmp(operation, "resign") == 0 ||
        strcmp(operation, "reregion") == 0) {
        return 1;
    }
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    if (strcmp(operation, "encrypt") == 0) {
        return 1;
    }
#endif
    return 0;
}

int vsm_jobs_init(vsm_jobs *jobs, vsm_adapter *adapter) {
    if (!jobs) {
        return -1;
    }
    memset(jobs, 0, sizeof(*jobs));
    jobs->ready = worker_ready(adapter) == 0;
    return 0;
}

static vsm_job_record *alloc_job(vsm_jobs *jobs) {
    if (jobs->count >= VSM_MAX_JOBS) {
        memmove(&jobs->items[0], &jobs->items[1], sizeof(jobs->items[0]) * (VSM_MAX_JOBS - 1));
        jobs->count = VSM_MAX_JOBS - 1;
    }
    return &jobs->items[jobs->count++];
}

static int open_job_temp(char *path, size_t path_sz) {
    int fd;
    snprintf(path, path_sz, "/tmp/vsm-job-XXXXXX");
    fd = mkstemp(path);
    if (fd >= 0) {
        return fd;
    }
    snprintf(path, path_sz, "/data/velocity/vsm-job-XXXXXX");
    return mkstemp(path);
}

static int job_to_json(const v_job *job, char *out, size_t out_sz) {
    char path[96];
    FILE *tmp;
    int fd;
    long n;
    if (!job || !out || out_sz < 2) {
        return -1;
    }
    out[0] = '\0';
    fd = open_job_temp(path, sizeof(path));
    if (fd < 0) {
        return -1;
    }
    tmp = fdopen(fd, "w+");
    if (!tmp) {
        close(fd);
        unlink(path);
        return -1;
    }
    v_job_to_json(tmp, job);
    if (fflush(tmp) != 0 || fseek(tmp, 0, SEEK_END) != 0) {
        fclose(tmp);
        unlink(path);
        return -1;
    }
    n = ftell(tmp);
    if (n <= 0 || (size_t)n >= out_sz || fseek(tmp, 0, SEEK_SET) != 0) {
        fclose(tmp);
        unlink(path);
        return -1;
    }
    if (fread(out, 1, (size_t)n, tmp) != (size_t)n) {
        fclose(tmp);
        unlink(path);
        out[0] = '\0';
        return -1;
    }
    out[n] = '\0';
    fclose(tmp);
    unlink(path);
    return 0;
}

static int run_parsed_job(vsm_jobs *jobs, v_job *job, const char *save_id, vsm_job_record **out,
                          vsm_error_code *code, char *message, size_t message_sz) {
    v_runner runner;
    vsm_job_record *record;
    v_error err;
    if (!jobs->ready) {
        *code = VSM_IO_ERROR;
        snprintf(message, message_sz, "Worker core is not ready.");
        return -1;
    }
    record = alloc_job(jobs);
    snprintf(record->id, sizeof(record->id), "%s", job->job_id);
    snprintf(record->operation, sizeof(record->operation), "%s", job->operation);
    snprintf(record->save_id, sizeof(record->save_id), "%s", save_id ? save_id : "");
    snprintf(record->state, sizeof(record->state), "running");
    runner.registry = &g_registry;
    runner.config = &g_config;
    err = v_runner_run(&runner, job);
    if (job->state != V_JOB_COMPLETED && job->state != V_JOB_FAILED && job->state != V_JOB_CANCELLED) {
        job->state = V_JOB_FAILED;
        if (job->error.code == VERR_OK) {
            job->error = err.code != VERR_OK ? err : (v_error){ VERR_INTERNAL, "job did not finish", {0} };
        }
    }
    snprintf(record->state, sizeof(record->state), "%s", v_job_state_name(job->state));
    snprintf(record->error_code, sizeof(record->error_code), "%s", v_error_code_name(job->error.code));
    snprintf(record->error_message, sizeof(record->error_message), "%s",
             job->error.message[0] ? job->error.message : "");
    snprintf(record->error_detail, sizeof(record->error_detail), "%s", job->error.detail);
    if (job_to_json(job, record->result_json, sizeof(record->result_json)) != 0) {
        snprintf(record->result_json, sizeof(record->result_json),
                 "{\"job_id\":\"%s\",\"state\":\"failed\",\"error\":{\"code\":\"INTERNAL_ERROR\","
                 "\"message\":\"Result JSON overflow.\",\"detail\":null}}",
                 record->id);
        snprintf(record->state, sizeof(record->state), "failed");
        snprintf(record->error_code, sizeof(record->error_code), "INTERNAL_ERROR");
        snprintf(record->error_message, sizeof(record->error_message), "Result JSON overflow.");
        record->error_detail[0] = '\0';
    }
    *out = record;
    if (err.code != VERR_OK && job->state != V_JOB_COMPLETED) {
        *code = VSM_OK;
    } else {
        *code = VSM_OK;
    }
    message[0] = '\0';
    return 0;
}

int vsm_jobs_run_contract(vsm_jobs *jobs, const char *job_json, size_t job_len, vsm_job_record **out,
                          vsm_error_code *code, char *message, size_t message_sz) {
    v_job job;
    char parse_err[160];
    v_error err;
    if (!jobs || !job_json || !out || !code || !message) {
        return -1;
    }
    err = v_job_from_json(job_json, job_len, &job, parse_err, sizeof(parse_err));
    if (err.code != VERR_OK) {
        *code = VSM_INVALID_REQUEST;
        snprintf(message, message_sz, "Job JSON is invalid.");
        return -1;
    }
    if (!vsm_jobs_op_supported(job.operation)) {
        *code = VSM_NOT_IMPLEMENTED;
        snprintf(message, message_sz, "This operation is not available on this process.");
        return -1;
    }
    return run_parsed_job(jobs, &job, "", out, code, message, message_sz);
}

int vsm_jobs_submit(vsm_jobs *jobs, vsm_app *app, const char *body, size_t body_len,
                    vsm_job_record **out, vsm_error_code *code, char *message, size_t message_sz) {
    vsm_json *root;
    const char *operation;
    const char *save_id;
    const char *account_id;
    const char *username;
    const char *title_id;
    const char *key;
    const vsm_save *save;
    const vsm_upload *upload;
    vsm_adapter *adapter;
    vsm_uploads *uploads;
    char operation_buf[32];
    char save_id_buf[65];
    char account_buf[80];
    char username_buf[40];
    char title_buf[40];
    char key_buf[80];
    char path[512];
    char job_json[2048];
    char escaped_path[1024];
    char escaped_account[80];
    char escaped_title[40];
    char resolved_uid[17];
    char resolved_source[24];
    char err[128];
    v_job job;
    v_error parse;

    if (!jobs || !app || !app->adapter || !body || !out || !code || !message) {
        return -1;
    }
    adapter = app->adapter;
    uploads = &app->uploads;
    root = vsm_json_parse(body, body_len, err, sizeof(err));
    if (!root) {
        *code = VSM_INVALID_REQUEST;
        snprintf(message, message_sz, "Job request JSON is invalid.");
        return -1;
    }
    operation = vsm_json_string(vsm_json_get(root, "operation"));
    save_id = vsm_json_string(vsm_json_get(root, "save_id"));
    account_id = vsm_json_string(vsm_json_get(vsm_json_get(root, "options"), "account_id"));
    if (!account_id) {
        account_id = vsm_json_string(vsm_json_get(root, "account_id"));
    }
    username = vsm_json_string(vsm_json_get(vsm_json_get(root, "options"), "username"));
    if (!username) {
        username = vsm_json_string(vsm_json_get(root, "username"));
    }
    title_id = vsm_json_string(vsm_json_get(vsm_json_get(root, "options"), "title_id"));
    if (!title_id) {
        title_id = vsm_json_string(vsm_json_get(root, "title_id"));
    }
    key = vsm_json_string(vsm_json_get(vsm_json_get(root, "options"), "key"));
    if (!operation || !save_id || !vsm_id_ok(save_id)) {
        vsm_json_free(root);
        *code = VSM_INVALID_REQUEST;
        snprintf(message, message_sz, "operation and save_id are required.");
        return -1;
    }
    snprintf(operation_buf, sizeof(operation_buf), "%s", operation);
    snprintf(save_id_buf, sizeof(save_id_buf), "%s", save_id);
    snprintf(account_buf, sizeof(account_buf), "%s", account_id ? account_id : "");
    snprintf(username_buf, sizeof(username_buf), "%s", username ? username : "");
    snprintf(title_buf, sizeof(title_buf), "%s", title_id ? title_id : "");
    snprintf(key_buf, sizeof(key_buf), "%s", key ? key : "");
    vsm_json_free(root);
    operation = operation_buf;
    save_id = save_id_buf;
    account_id = account_buf;
    username = username_buf;
    title_id = title_buf;
    key = key_buf;
    if (!vsm_jobs_op_supported(operation)) {
        *code = VSM_NOT_IMPLEMENTED;
        snprintf(message, message_sz, "This operation is not available on this process.");
        return -1;
    }
    save = vsm_catalog_find_save(&adapter->catalog, save_id);
    upload = uploads ? vsm_uploads_find(uploads, save_id) : NULL;
    if (save) {
        if (vsm_adapter_save_path(adapter, save, path, sizeof(path)) != 0) {
            *code = VSM_IO_ERROR;
            snprintf(message, message_sz, "Save path could not be resolved.");
            return -1;
        }
    } else if (upload) {
        if (upload->tree_path[0]) {
            snprintf(path, sizeof(path), "%s", upload->tree_path);
        } else {
            snprintf(path, sizeof(path), "%s", upload->path);
        }
    } else {
        *code = VSM_NOT_FOUND;
        snprintf(message, message_sz, "Save was not found.");
        return -1;
    }
    if (strcmp(operation, "encrypt") == 0 || strcmp(operation, "resign") == 0 ||
        strcmp(operation, "reregion") == 0) {
        if (vsm_saves_prepare_job_tree(app, save_id, path, sizeof(path), message, message_sz) != 0) {
            *code = VSM_IO_ERROR;
            if (!message[0]) {
                snprintf(message, message_sz, "Staged save tree could not be prepared.");
            }
            return -1;
        }
    }
    if (strcmp(operation, "resign") == 0 && !account_id[0] && username[0]) {
        if (vsm_resolve_account(adapter, username, account_buf, sizeof(account_buf), resolved_uid,
                                sizeof(resolved_uid), resolved_source, sizeof(resolved_source)) != 0) {
            *code = VSM_NOT_FOUND;
            snprintf(message, message_sz, "PlayStation username could not be matched to an account ID.");
            return -1;
        }
        account_id = account_buf;
    }
    vsm_json_escape(path, escaped_path, sizeof(escaped_path));
    escaped_account[0] = '\0';
    escaped_title[0] = '\0';
    if (account_id[0]) {
        vsm_json_escape(account_id, escaped_account, sizeof(escaped_account));
    }
    if (title_id[0]) {
        vsm_json_escape(title_id, escaped_title, sizeof(escaped_title));
    }
    if (strcmp(operation, "resign") == 0) {
        if (!account_id[0]) {
            *code = VSM_INVALID_REQUEST;
            snprintf(message, message_sz, "username or account_id is required for resign.");
            return -1;
        }
        snprintf(job_json, sizeof(job_json),
                 "{\"platform\":\"ps5\",\"operation\":\"resign\",\"inputs\":[{\"id\":\"%s\",\"local_path\":\"%s\"}],"
                 "\"options\":{\"account_id\":\"%s\"}}",
                 save_id, escaped_path, escaped_account);
    } else if (strcmp(operation, "reregion") == 0) {
        if (!title_id[0]) {
            *code = VSM_INVALID_REQUEST;
            snprintf(message, message_sz, "title_id is required for reregion.");
            return -1;
        }
        snprintf(job_json, sizeof(job_json),
                 "{\"platform\":\"ps5\",\"operation\":\"reregion\",\"inputs\":[{\"id\":\"%s\",\"local_path\":\"%s\"}],"
                 "\"options\":{\"title_id\":\"%s\"}}",
                 save_id, escaped_path, escaped_title);
    } else {
        char escaped_key[140];
        char escaped_bin[560];
        char bin[512];
        const char *fmt = "ps5";
        if (save && strcmp(save->platform, "ps4") == 0) {
            fmt = "ps4";
        } else if (upload && strcmp(upload->info.platform, "ps4") == 0) {
            fmt = "ps4";
        }
        bin[0] = '\0';
        if (upload && upload->bin_path[0]) {
            snprintf(bin, sizeof(bin), "%s", upload->bin_path);
        }
        escaped_key[0] = '\0';
        escaped_bin[0] = '\0';
        if (key[0]) {
            vsm_json_escape(key, escaped_key, sizeof(escaped_key));
        }
        if (bin[0]) {
            vsm_json_escape(bin, escaped_bin, sizeof(escaped_bin));
        }
        if (strcmp(operation, "encrypt") == 0) {
            snprintf(job_json, sizeof(job_json),
                     "{\"platform\":\"ps5\",\"operation\":\"encrypt\",\"inputs\":[{\"id\":\"%s\",\"local_path\":\"%s\"}],"
                     "\"options\":{\"image_format\":\"%s\",\"key\":\"%s\",\"key_path\":\"%s\",\"account_id\":\"%s\"}}",
                     save_id, escaped_path, fmt, escaped_key, escaped_bin, escaped_account);
        } else if (strcmp(operation, "decrypt") == 0) {
            snprintf(job_json, sizeof(job_json),
                     "{\"platform\":\"ps5\",\"operation\":\"decrypt\",\"inputs\":[{\"id\":\"%s\",\"local_path\":\"%s\"}],"
                     "\"options\":{\"image_format\":\"%s\",\"key\":\"%s\",\"key_path\":\"%s\"}}",
                     save_id, escaped_path, fmt, escaped_key, escaped_bin);
        } else {
            snprintf(job_json, sizeof(job_json),
                     "{\"platform\":\"ps5\",\"operation\":\"%s\",\"inputs\":[{\"id\":\"%s\",\"local_path\":\"%s\"}]}",
                     operation, save_id, escaped_path);
        }
    }
    parse = v_job_from_json(job_json, strlen(job_json), &job, err, sizeof(err));
    if (parse.code != VERR_OK) {
        *code = VSM_INVALID_REQUEST;
        snprintf(message, message_sz, "Worker job could not be built.");
        return -1;
    }
    if (run_parsed_job(jobs, &job, save_id, out, code, message, message_sz) != 0) {
        return -1;
    }
    if (*out && strcmp((*out)->state, "completed") == 0 &&
        (strcmp(operation, "resign") == 0 || strcmp(operation, "reregion") == 0)) {
        const v_artifact *tree = v_artifact_list_find_id(&job.outputs, "save-tree");
        if (!tree || !tree->local_path[0] ||
            vsm_saves_adopt_job_tree(app, save_id, tree->local_path) != 0) {
            *code = VSM_IO_ERROR;
            snprintf(message, message_sz, "Staged save copy could not be updated.");
            snprintf((*out)->state, sizeof((*out)->state), "failed");
            snprintf((*out)->error_code, sizeof((*out)->error_code), "IO_ERROR");
            snprintf((*out)->error_message, sizeof((*out)->error_message), "%s", message);
            return -1;
        }
    }
    return 0;
}

vsm_job_record *vsm_jobs_find(vsm_jobs *jobs, const char *id) {
    size_t i;
    if (!jobs || !id) {
        return NULL;
    }
    for (i = 0; i < jobs->count; i++) {
        if (strcmp(jobs->items[i].id, id) == 0) {
            return &jobs->items[i];
        }
    }
    return NULL;
}

int vsm_jobs_cancel(vsm_jobs *jobs, const char *id) {
    vsm_job_record *record = vsm_jobs_find(jobs, id);
    if (!record) {
        return -1;
    }
    if (strcmp(record->state, "completed") != 0 && strcmp(record->state, "failed") != 0 &&
        strcmp(record->state, "cancelled") != 0) {
        snprintf(record->state, sizeof(record->state), "cancelled");
    }
    return 0;
}
