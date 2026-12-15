#include "velocity/version.h"
#include "velocity/config.h"
#include "velocity/log.h"
#include "velocity/registry.h"
#include "velocity/runner.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/adapter.h"
#include "velocity/worker.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/key_helper.h"
#include "velocity_savemgr/version.h"
#include "notify.h"
#include "title_install.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PAYLOAD_STATUS_DIR "/data/velocity"
#define PAYLOAD_JOB_ENV "VELOCITY_JOB_FILE"

static const char *JOB_CANDIDATES[] = {
    "/data/velocity/job.json",
    "/mnt/usb0/velocity/job.json",
    "/mnt/usb1/velocity/job.json"
};

static int ensure_dir(const char *path) {
    if (!path || !path[0]) return -1;
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    return 0;
}

static int path_readable(const char *path) {
    return path && path[0] && access(path, R_OK) == 0;
}

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0 || n > 16 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = '\0';
    *out_len = got;
    return buf;
}

static void write_escaped(FILE *out, const char *s) {
    fputc('"', out);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; ++p) {
            if (*p == '"' || *p == '\\') {
                fputc('\\', out);
                fputc((char)*p, out);
            } else if (*p < 0x20) {
                fprintf(out, "\\u%04x", *p);
            } else {
                fputc((char)*p, out);
            }
        }
    }
    fputc('"', out);
}

static int write_status_fields(const char *state, const char *job_path, const char *detail,
                               const char *probe_details, int resident) {
    char path[256];
    snprintf(path, sizeof(path), "%s/status.json", PAYLOAD_STATUS_DIR);
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "{\n");
    fprintf(f, "  \"schema\": \"velocity.payload.v1\",\n");
    fprintf(f, "  \"worker_version\": ");
    write_escaped(f, VELOCITY_VERSION);
    fprintf(f, ",\n  \"job_contract\": ");
    write_escaped(f, VELOCITY_JOB_CONTRACT_VERSION);
    fprintf(f, ",\n  \"runtime\": \"ps5-payload\",\n");
    fprintf(f, "  \"state\": ");
    write_escaped(f, state);
    fprintf(f, ",\n  \"job_path\": ");
    write_escaped(f, job_path ? job_path : "");
    fprintf(f, ",\n  \"detail\": ");
    write_escaped(f, detail ? detail : "");
    fprintf(f, ",\n  \"probe\": ");
    write_escaped(f, probe_details ? probe_details : "");
    fprintf(f, ",\n  \"inspect_implemented\": true,\n");
    fprintf(f, "  \"validate_implemented\": true,\n");
    fprintf(f, "  \"decrypt_implemented\": true,\n");
    fprintf(f, "  \"encrypt_implemented\": true,\n");
    fprintf(f, "  \"resign_implemented\": true,\n");
    fprintf(f, "  \"reregion_implemented\": true,\n");
    fprintf(f, "  \"console_load_verified\": false,\n");
    fprintf(f, "  \"save_mount_implemented\": true,\n");
    if (resident) {
        fprintf(f, "  \"manager_port\": %u,\n", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
        fprintf(f, "  \"key_helper_port\": %u,\n", VSM_KEY_HELPER_PORT);
        fprintf(f, "  \"worker_http\": false\n");
    } else {
        fprintf(f, "  \"worker_port\": 8090\n");
    }
    fprintf(f, "}\n");
    return fclose(f) == 0 ? 0 : -1;
}

static int write_status(const char *state, const char *job_path, const char *detail,
                        const char *probe_details) {
    return write_status_fields(state, job_path, detail, probe_details, 0);
}

static const char *find_job_path(const char *argv_job) {
    if (path_readable(argv_job)) return argv_job;
    const char *env_job = getenv(PAYLOAD_JOB_ENV);
    if (path_readable(env_job)) return env_job;
    for (size_t i = 0; i < sizeof(JOB_CANDIDATES) / sizeof(JOB_CANDIDATES[0]); ++i) {
        if (path_readable(JOB_CANDIDATES[i])) return JOB_CANDIDATES[i];
    }
    return NULL;
}

static int configure(v_config *cfg) {
    char errbuf[256];
    v_config_init_defaults(cfg);
    v_config_load_env(cfg);
    cfg->allow_simulation = 0;
    if (v_config_validate(cfg, errbuf, sizeof(errbuf)) != 0) {
        fprintf(stderr, "configuration error: %s\n", errbuf);
        return -1;
    }
    v_log_set_level(strcmp(cfg->log_level, "debug") == 0 ? VLOG_DEBUG :
                    strcmp(cfg->log_level, "warn") == 0 ? VLOG_WARN :
                    strcmp(cfg->log_level, "error") == 0 ? VLOG_ERROR : VLOG_INFO);
    v_log_set_json(cfg->log_json);
    return 0;
}

static int write_job_result(const v_config *cfg, const v_job *job) {
    char dir[640];
    char path[704];
    if (job->job_id[0]) {
        snprintf(dir, sizeof(dir), "%s/%s", cfg->output_dir, job->job_id);
        if (ensure_dir(cfg->output_dir) != 0) return -1;
        if (ensure_dir(dir) != 0 && access(dir, W_OK) != 0) return -1;
        snprintf(path, sizeof(path), "%s/result.json", dir);
    } else {
        snprintf(path, sizeof(path), "%s/last-result.json", PAYLOAD_STATUS_DIR);
    }
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    v_job_to_json(f, job);
    int rc = fclose(f);
    char last[256];
    snprintf(last, sizeof(last), "%s/last-result.json", PAYLOAD_STATUS_DIR);
    FILE *copy = fopen(last, "wb");
    if (copy) {
        v_job_to_json(copy, job);
        fclose(copy);
    }
    return rc == 0 ? 0 : -1;
}

static int setup_ps5(v_registry *reg, v_adapter **ps5_out, char *probe_details, size_t probe_sz) {
    v_error err;
    v_error_clear(&err);
    v_registry_init(reg);
    v_adapter *ps5 = v_ps5_adapter_create();
    if (!ps5) return -1;
    err = v_registry_register(reg, ps5);
    if (err.code != VERR_OK) {
        v_adapter_destroy(ps5);
        return -1;
    }
    err = ps5->probe(ps5, probe_details, probe_sz);
    (void)err;
    if (ps5_out) *ps5_out = ps5;
    return 0;
}

static int run_oneshot(const char *job_path, v_registry *reg, const v_config *cfg,
                       const char *probe_details) {
    size_t len = 0;
    char *text = read_file(job_path, &len);
    if (!text) {
        write_status("read_error", job_path, "failed to read job file", probe_details);
        v_payload_notify("Velocity: failed to read job");
        return 2;
    }

    v_job job;
    char parse_err[256];
    v_error err = v_job_from_json(text, len, &job, parse_err, sizeof(parse_err));
    free(text);
    if (err.code != VERR_OK) {
        write_status("invalid_job", job_path, parse_err, probe_details);
        v_payload_notify("Velocity: invalid job");
        return 2;
    }

    v_runner runner = { reg, cfg };
    err = v_runner_run(&runner, &job);
    write_job_result(cfg, &job);
    if (err.code == VERR_OK) {
        write_status("completed", job_path, job.job_id, probe_details);
        v_payload_notify("Velocity job completed");
        return 0;
    }
    write_status("failed", job_path, err.message, probe_details);
    v_payload_notify("Velocity job failed");
    return 1;
}

int main(int argc, char **argv) {
    int oneshot = 0;
    const char *argv_job = NULL;
    if (argc > 1 && argv[1]) {
        if (strcmp(argv[1], "--oneshot") == 0) {
            oneshot = 1;
            if (argc > 2 && argv[2] && argv[2][0] != '-') argv_job = argv[2];
        } else if (argv[1][0] != '-') {
            oneshot = 1;
            argv_job = argv[1];
        }
    }

    char probe_details[512];
    probe_details[0] = '\0';

    if (ensure_dir(PAYLOAD_STATUS_DIR) != 0) {
        v_payload_notify("Velocity: cannot create /data/velocity");
        return 2;
    }

    v_payload_notify("velocity-engine started");

    /* Replace a running manager before the title step. A blocked start logs
     * and leaves status.json to the manager that is already serving. */
    if (!oneshot) {
        int takeover = vsm_manager_takeover("127.0.0.1", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
        if (takeover != 0) {
            char toast[160];
            vsm_manager_log(vsm_manager_takeover_message(takeover));
            snprintf(toast, sizeof(toast), "Velocity: %s", vsm_manager_takeover_message(takeover));
            v_payload_notify(toast);
            return 2;
        }
    }

    v_config cfg;
    if (configure(&cfg) != 0) {
        write_status("config_error", "", "payload configuration is invalid", "");
        v_payload_notify("Velocity: configuration error");
        return 2;
    }
    if (ensure_dir(cfg.work_dir) != 0 || ensure_dir(cfg.output_dir) != 0) {
        write_status("io_error", "", "cannot create payload work or output directories", "");
        v_payload_notify("Velocity: cannot create work directories");
        return 2;
    }

    v_registry reg;
    if (setup_ps5(&reg, NULL, probe_details, sizeof(probe_details)) != 0) {
        write_status("internal_error", "", "failed to create PS5 adapter", "");
        v_payload_notify("Velocity: adapter setup failed");
        return 2;
    }

    if (oneshot) {
        const char *job_path = find_job_path(argv_job);
        int rc = 0;
        if (!job_path) {
            write_status("idle", "",
                         "no job file found; place job.json under /data/velocity or USB velocity/",
                         probe_details);
            v_payload_notify("Velocity idle: no job.json");
            rc = 0;
        } else {
            rc = run_oneshot(job_path, &reg, &cfg, probe_details);
        }
        v_registry_destroy_all(&reg);
        return rc;
    }

    {
        char detail[160];
        char title_detail[96];
        int title_rc;
        title_detail[0] = '\0';
        title_rc = v_title_install_embedded(title_detail, sizeof(title_detail));
        if (title_rc == V_TITLE_INSTALLED) {
            v_payload_notify("Velocity is on the home screen");
        } else if (title_rc == V_TITLE_FAILED) {
            v_payload_notify("Velocity: home screen title was not added");
        }
        snprintf(detail, sizeof(detail), "manager HTTP server starting on %u; %s",
                 VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT,
                 title_detail[0] ? title_detail : "title check finished");
        write_status_fields("starting", "", detail, probe_details, 1);
        vsm_manager_log(title_detail[0] ? title_detail : "title check finished");
    }
    v_registry_destroy_all(&reg);
    return vsm_console_run();
}
