#include "velocity/version.h"
#include "velocity/config.h"
#include "velocity/log.h"
#include "velocity/registry.h"
#include "velocity/runner.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/adapter.h"
#include "velocity/worker.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(FILE *out) {
    fputs("Velocity Worker: independent save-processing engine\n", out);
    fputs("\nUsage:\n", out);
    fputs("  velocity-worker version\n", out);
    fputs("  velocity-worker capabilities [--platform sim|ps5]\n", out);
    fputs("  velocity-worker probe [--platform sim|ps5]\n", out);
    fputs("  velocity-worker validate <job.json>\n", out);
    fputs("  velocity-worker run <job.json>\n", out);
    fputs("  velocity-worker worker\n", out);
    fputs("\nEnvironment:\n", out);
    fputs("  VELOCITY_WORK_DIR, VELOCITY_OUTPUT_DIR, VELOCITY_LOG_LEVEL,\n", out);
    fputs("  VELOCITY_LOG_JSON, VELOCITY_TIMEOUT_SECONDS,\n", out);
    fputs("  VELOCITY_MAX_INPUT_BYTES, VELOCITY_ALLOW_SIMULATION,\n", out);
    fputs("  VELOCITY_WORKER_BIND, VELOCITY_WORKER_PORT, VELOCITY_WORKER_TOKEN\n", out);
}

static int configure(v_config *cfg) {
    char errbuf[256];
    v_config_init_defaults(cfg);
    v_config_load_env(cfg);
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

static void setup_registry(v_registry *reg, v_error *err) {
    v_registry_init(reg);
    v_adapter *sim = v_sim_adapter_create();
    v_adapter *ps5 = v_ps5_adapter_create();
    if (!sim || !ps5) {
        v_error_set(err, VERR_INTERNAL, "failed to create adapters", NULL);
        return;
    }
    *err = v_registry_register(reg, sim);
    if (err->code != VERR_OK) return;
    *err = v_registry_register(reg, ps5);
    if (err->code != VERR_OK) {
        v_adapter_destroy(sim);
        return;
    }
}

static const char *arg_platform(int argc, char **argv, int start) {
    for (int i = start; i < argc; ++i) {
        if (strcmp(argv[i], "--platform") == 0 && i + 1 < argc) return argv[i + 1];
    }
    return NULL;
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

int main(int argc, char **argv) {
    if (argc < 2) { print_usage(stderr); return 2; }
    const char *cmd = argv[1];

    if (strcmp(cmd, "version") == 0) {
        printf("velocity-worker %s (job contract %s)\n", VELOCITY_VERSION, VELOCITY_JOB_CONTRACT_VERSION);
        return 0;
    }

    v_config cfg;
    if (configure(&cfg) != 0) return 2;

    v_registry reg;
    v_error err;
    v_error_clear(&err);
    setup_registry(&reg, &err);
    if (err.code != VERR_OK) {
        fprintf(stderr, "registry error: %s\n", err.message);
        return 2;
    }

    int rc = 0;
    if (strcmp(cmd, "capabilities") == 0 || strcmp(cmd, "probe") == 0) {
        const char *platform = arg_platform(argc, argv, 2);
        if (strcmp(cmd, "probe") == 0) {
            if (!platform) {
                v_adapter **all = reg.items;
                for (size_t i = 0; i < reg.count; ++i) {
                    char details[512];
                    v_error pe = all[i]->probe(all[i], details, sizeof(details));
                    printf("%s (%s): %s\n", all[i]->name, all[i]->kind, details);
                    if (pe.code != VERR_OK) printf("  probe status: %s: %s\n", v_error_code_name(pe.code), pe.message);
                }
            } else {
                v_adapter *a = v_registry_find(&reg, platform);
                if (!a) { fprintf(stderr, "unknown platform: %s\n", platform); rc = 2; }
                else {
                    char details[512];
                    v_error pe = a->probe(a, details, sizeof(details));
                    printf("%s (%s): %s\n", a->name, a->kind, details);
                    if (pe.code != VERR_OK) printf("probe status: %s: %s\n", v_error_code_name(pe.code), pe.message);
                }
            }
        } else {
            if (platform) {
                v_adapter *a = v_registry_find(&reg, platform);
                if (!a) { fprintf(stderr, "unknown platform: %s\n", platform); rc = 2; }
                else {
                    v_op_list ops = a->list_ops(a);
                    printf("platform=%s kind=%s simulation=%s\n", a->name, a->kind, a->simulation ? "yes" : "no");
                    for (size_t i = 0; i < ops.count; ++i) {
                        printf("  %-10s %-3s %s\n", ops.items[i].name,
                               ops.items[i].implemented ? "yes" : "no",
                               ops.items[i].description);
                    }
                }
            } else {
                for (size_t i = 0; i < reg.count; ++i) {
                    v_op_list ops = reg.items[i]->list_ops(reg.items[i]);
                    printf("platform=%s kind=%s simulation=%s\n", reg.items[i]->name,
                           reg.items[i]->kind, reg.items[i]->simulation ? "yes" : "no");
                    for (size_t j = 0; j < ops.count; ++j) {
                        printf("  %-10s %-3s %s\n", ops.items[j].name,
                               ops.items[j].implemented ? "yes" : "no",
                               ops.items[j].description);
                    }
                }
            }
        }
    } else if (strcmp(cmd, "validate") == 0 || strcmp(cmd, "run") == 0) {
        if (argc < 3) { print_usage(stderr); v_registry_destroy_all(&reg); return 2; }
        size_t len = 0;
        char *text = read_file(argv[2], &len);
        if (!text) {
            fprintf(stderr, "failed to read job file: %s\n", argv[2]);
            v_registry_destroy_all(&reg);
            return 2;
        }
        v_job job;
        char parse_err[256];
        err = v_job_from_json(text, len, &job, parse_err, sizeof(parse_err));
        free(text);
        if (err.code != VERR_OK) {
            fprintf(stderr, "invalid job: %s: %s\n", err.message, err.detail);
            v_registry_destroy_all(&reg);
            return 2;
        }
        v_runner runner = { &reg, &cfg };
        err = strcmp(cmd, "validate") == 0 ? v_runner_validate_only(&runner, &job) : v_runner_run_supervised(&runner, &job);
        v_job_to_json(stdout, &job);
        if (err.code != VERR_OK) {
            fprintf(stderr, "job %s: %s: %s\n", v_error_code_name(err.code), err.message, err.detail);
            rc = 1;
        }
    } else if (strcmp(cmd, "worker") == 0) {
        v_worker_listen spec;
        v_worker_listen_defaults(&spec, 0);
        fprintf(stderr, "Velocity worker listening on %s:%u\n", spec.bind_addr, spec.port);
        if (v_worker_serve(&spec, &reg, &cfg) != 0) {
            fprintf(stderr, "worker failed to listen on %s:%u\n", spec.bind_addr, spec.port);
            rc = 2;
        }
    } else {
        print_usage(stderr);
        rc = 2;
    }

    v_registry_destroy_all(&reg);
    return rc;
}
