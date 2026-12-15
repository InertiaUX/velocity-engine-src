#include "velocity/version.h"
#include "velocity/config.h"
#include "velocity/error.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/json.h"
#include "velocity/registry.h"
#include "velocity/runner.h"
#include "velocity/adapter.h"
#include "velocity/fsutil.h"
#include "velocity/artifact.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static void test_error(void) {
    v_error err;
    v_error_clear(&err);
    CHECK(v_error_is_ok(&err), "cleared error should be OK");
    CHECK(strcmp(v_error_code_name(VERR_NOT_IMPLEMENTED), "NOT_IMPLEMENTED") == 0, "error name");
    v_error_set(&err, VERR_VALIDATION_FAILED, "bad input", "detail");
    CHECK(err.code == VERR_VALIDATION_FAILED, "error code set");
    CHECK(strcmp(err.message, "bad input") == 0, "error message set");
    CHECK(strcmp(err.detail, "detail") == 0, "error detail set");
}

static void test_config(void) {
    v_config cfg;
    v_config_init_defaults(&cfg);
    CHECK(cfg.work_dir[0] == '/', "default work_dir absolute");
    CHECK(cfg.output_dir[0] == '/', "default output_dir absolute");
    CHECK(cfg.default_timeout_seconds > 0, "default timeout positive");
    CHECK(cfg.max_input_bytes > 0, "default max bytes positive");
    CHECK(v_config_validate(&cfg, NULL, 0) == 0, "default config validates");
}

static void test_job_lifecycle(void) {
    v_job job;
    v_job_init(&job);
    CHECK(job.state == V_JOB_QUEUED, "initial state queued");
    CHECK(strcmp(job.contract_version, VELOCITY_JOB_CONTRACT_VERSION) == 0, "contract version");
    CHECK(job.job_id[0] != '\0', "job id generated");

    v_error err;
    CHECK(v_job_transition(&job, V_JOB_RUNNING, &err) == -1, "cannot skip validating");
    CHECK(err.code == VERR_INVALID_JOB, "invalid transition error");
    CHECK(v_job_transition(&job, V_JOB_VALIDATING, &err) == 0, "queued -> validating");
    CHECK(v_job_transition(&job, V_JOB_RUNNING, &err) == 0, "validating -> running");
    CHECK(job.started_at_utc[0] != '\0', "start timestamp set");
    CHECK(v_job_transition(&job, V_JOB_COMPLETED, &err) == 0, "running -> completed");
    CHECK(job.finished_at_utc[0] != '\0', "finish timestamp set");
    CHECK(v_job_is_terminal(job.state), "completed is terminal");
    CHECK(v_job_transition(&job, V_JOB_VALIDATING, &err) == -1, "no transition from terminal");

    v_job_init(&job);
    CHECK(v_job_transition(&job, V_JOB_CANCELLED, &err) == 0, "queued -> cancelled");
    CHECK(v_job_is_terminal(job.state), "cancelled is terminal");
}

static void test_json(void) {
    char err[128];
    const char *text = "{\"a\":1,\"b\":\"hello\\nworld\",\"c\":true,\"arr\":[1,2,3],\"obj\":{\"x\":\"y\"}}";
    vjson *v = vjson_parse(text, strlen(text), err, sizeof(err));
    CHECK(v != NULL, "JSON parses");
    if (!v) { fprintf(stderr, "  parse error: %s\n", err); return; }
    CHECK(vjson_int(vjson_get(v, "a"), -1) == 1, "integer field");
    CHECK(strcmp(vjson_string(vjson_get(v, "b")), "hello\nworld") == 0, "escaped string");
    CHECK(vjson_bool(vjson_get(v, "c"), 0) == 1, "bool field");
    CHECK(vjson_array_len(vjson_get(v, "arr")) == 3, "array length");
    CHECK(vjson_int(vjson_array_at(vjson_get(v, "arr"), 2), -1) == 3, "array element");
    CHECK(strcmp(vjson_string(vjson_get(vjson_get(v, "obj"), "x")), "y") == 0, "nested object");
    vjson_free(v);

    v = vjson_parse("{\"a\":1} trailing", strlen("{\"a\":1} trailing"), err, sizeof(err));
    CHECK(v == NULL, "trailing data rejected");
    vjson_free(v);

    v = vjson_parse("{\"a\": ", 6, err, sizeof(err));
    CHECK(v == NULL, "truncated JSON rejected");
    vjson_free(v);
}

static void test_path_safety(void) {
    CHECK(v_path_is_safe_relative("save/sram.dat") == 1, "safe relative path accepted");
    CHECK(v_path_is_safe_relative("../escape") == 0, "parent traversal rejected");
    CHECK(v_path_is_safe_relative("/absolute/path") == 0, "absolute path rejected");
    CHECK(v_path_is_safe_relative("a\\..\\b") == 0, "backslash traversal rejected");
}

static void test_checksum(void) {
    char path[] = "/tmp/velocity-test-checksum-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0, "temp file created");
    if (fd < 0) return;
    const char *data = "abc";
    write(fd, data, 3);
    close(fd);
    char hex[65];
    uint64_t sz = 0;
    extern int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);
    CHECK(v_sha256_file_hex(path, hex, &sz) == 0, "sha256 computed");
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
          "sha256 of 'abc' matches known vector");
    CHECK(sz == 3, "sha256 size");
    unlink(path);
}

static void test_job_io(void) {
    const char *text =
        "{\"platform\":\"sim\",\"operation\":\"inspect\","
        "\"inputs\":[{\"id\":\"s1\",\"local_path\":\"/tmp/x\",\"media_type\":\"application/octet-stream\"}],"
        "\"options\":{\"detail\":\"basic\",\"n\":2}}";
    v_job job;
    char err[128];
    v_error e = v_job_from_json(text, strlen(text), &job, err, sizeof(err));
    CHECK(e.code == VERR_OK, "job JSON parses");
    if (e.code != VERR_OK) { fprintf(stderr, "  %s: %s\n", err, e.detail); return; }
    CHECK(strcmp(job.platform, "sim") == 0, "platform parsed");
    CHECK(strcmp(job.operation, "inspect") == 0, "operation parsed");
    CHECK(job.inputs.count == 1, "one input parsed");
    CHECK(strcmp(job.inputs.items[0].id, "s1") == 0, "input id parsed");
    CHECK(job.option_count == 2, "options parsed");
    CHECK(strcmp(v_job_get_option(&job, "detail"), "basic") == 0, "option value parsed");

    char buf[4096];
    FILE *mem = tmpfile();
    v_job_to_json(mem, &job);
    rewind(mem);
    size_t n = fread(buf, 1, sizeof(buf) - 1, mem);
    buf[n] = '\0';
    fclose(mem);
    CHECK(strstr(buf, "\"state\": \"queued\"") != NULL, "serialized state present");
    CHECK(strstr(buf, "\"contract_version\"") != NULL, "serialized contract version present");
}

static void test_workspace(void) {
    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "/tmp/velocity-test-ws-XXXXXX");
    char *made = mkdtemp(cfg.work_dir);
    CHECK(made != NULL, "test work dir created");
    if (!made) return;
    char ws[V_PATH_MAX];
    CHECK(v_make_workspace(&cfg, "job-1", ws, sizeof(ws)) == 0, "workspace created");
    struct stat st;
    CHECK(stat(ws, &st) == 0 && S_ISDIR(st.st_mode), "workspace is directory");
    CHECK(v_make_workspace(&cfg, "job-1", ws, sizeof(ws)) == -1, "duplicate workspace rejected");
    CHECK(v_make_workspace(&cfg, "../bad", ws, sizeof(ws)) == -1, "unsafe job id rejected");
    CHECK(v_cleanup_workspace(ws) == 0, "workspace cleaned");
    CHECK(stat(ws, &st) != 0, "workspace no longer exists");
    rmdir(cfg.work_dir);
}

static void test_registry(void) {
    v_registry reg;
    v_registry_init(&reg);
    v_adapter *sim = v_sim_adapter_create();
    v_adapter *ps5 = v_ps5_adapter_create();
    CHECK(sim != NULL && ps5 != NULL, "adapters created");
    CHECK(sim->simulation == 1, "sim adapter identifies as simulation");
    CHECK(ps5->simulation == 0, "ps5 adapter is not simulation");
    CHECK(v_registry_register(&reg, sim).code == VERR_OK, "sim registered");
    CHECK(v_registry_register(&reg, ps5).code == VERR_OK, "ps5 registered");
    CHECK(v_registry_find(&reg, "sim") == sim, "find sim");
    CHECK(v_registry_find(&reg, "ps5") == ps5, "find ps5");
    CHECK(v_registry_find(&reg, "ps4") == NULL, "ps4 not registered");

    char details[512];
    v_error pe = sim->probe(sim, details, sizeof(details));
    CHECK(pe.code == VERR_OK, "sim probe ok");
    CHECK(strstr(details, "SIMULATION") != NULL, "sim probe says SIMULATION");
    pe = ps5->probe(ps5, details, sizeof(details));
    CHECK(strstr(details, "PS5 adapter boundary present") != NULL,
          "ps5 probe describes boundary");
    CHECK(strstr(details, "Console load is not verified") != NULL,
          "ps5 probe denies verified console load");
    CHECK(strstr(details, "Host decrypt copies already-open trees") != NULL,
          "ps5 probe describes host decrypt limits");
    {
        const char *sdk = getenv("PS5_PAYLOAD_SDK");
        char compiler[1024];
        int sdk_ok = 0;
        if (sdk && sdk[0]) {
            snprintf(compiler, sizeof(compiler), "%s/bin/prospero-clang", sdk);
            sdk_ok = access(compiler, X_OK) == 0;
        }
        if (sdk_ok) {
            CHECK(pe.code == VERR_OK, "ps5 probe succeeds when toolchain is present");
            CHECK(strstr(details, "PS5 SDK/toolchain detected: yes") != NULL,
                  "ps5 probe reports toolchain present");
        } else {
            CHECK(pe.code == VERR_NOT_IMPLEMENTED, "ps5 probe reports not implemented");
            CHECK(strstr(details, "PS5 SDK/toolchain detected: no") != NULL,
                  "ps5 probe reports missing toolchain");
        }
        if (strstr(details, "Payload binary: yes") != NULL) {
            CHECK(1, "ps5 probe reports payload binary present");
        } else {
            CHECK(strstr(details, "Payload binary: not present") != NULL,
                  "ps5 probe reports no payload");
        }
    }

    CHECK(ps5->supports(ps5, "inspect") == 1, "ps5 supports inspect");
    CHECK(ps5->supports(ps5, "validate") == 1, "ps5 supports validate");
    CHECK(ps5->supports(ps5, "decrypt") == 1, "ps5 host supports tree decrypt");
    CHECK(ps5->supports(ps5, "encrypt") == 0, "ps5 host does not claim encrypt");
    CHECK(ps5->supports(ps5, "resign") == 1, "ps5 host supports resign");
    CHECK(ps5->supports(ps5, "reregion") == 1, "ps5 host supports reregion");
    v_registry_destroy_all(&reg);
}

static void test_runner_simulation(void) {
    char work[] = "/tmp/velocity-test-run-work-XXXXXX";
    char out[] = "/tmp/velocity-test-run-out-XXXXXX";
    char *w = mkdtemp(work);
    char *o = mkdtemp(out);
    CHECK(w != NULL && o != NULL, "runner temp dirs created");
    if (!w || !o) return;

    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", work);
    snprintf(cfg.output_dir, sizeof(cfg.output_dir), "%s", out);
    cfg.allow_simulation = 1;

    char input_path[V_PATH_MAX];
    snprintf(input_path, sizeof(input_path), "%s/sample.save", o);
    FILE *f = fopen(input_path, "wb");
    CHECK(f != NULL, "sample input created");
    if (f) { fputs("sample save bytes", f); fclose(f); }

    v_registry reg;
    v_registry_init(&reg);
    CHECK(v_registry_register(&reg, v_sim_adapter_create()).code == VERR_OK, "sim registered for runner");
    CHECK(v_registry_register(&reg, v_ps5_adapter_create()).code == VERR_OK, "ps5 registered for runner");

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "sim");
    snprintf(job.operation, sizeof(job.operation), "inspect");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "input-1");
    snprintf(a.local_path, sizeof(a.local_path), "%s", input_path);
    a.role = V_ARTIFACT_INPUT;
    CHECK(v_artifact_list_add(&job.inputs, &a) == 0, "input added");

    v_runner runner = { &reg, &cfg };
    v_error err = v_runner_run(&runner, &job);
    CHECK(err.code == VERR_OK, "simulation job ran");
    if (err.code != VERR_OK) fprintf(stderr, "  %s: %s\n", err.message, err.detail);
    CHECK(job.state == V_JOB_COMPLETED, "job state completed");
    CHECK(job.outputs.count == 2, "two outputs produced");
    CHECK(job.diagnostics_count >= 1, "diagnostics present");
    CHECK(job.workspace_path[0] == '\0', "temporary workspace path cleared");

    if (job.outputs.count == 2) {
        struct stat st;
        CHECK(stat(job.outputs.items[0].local_path, &st) == 0, "report persisted");
        CHECK(stat(job.outputs.items[1].local_path, &st) == 0, "simulation notice persisted");
        FILE *n = fopen(job.outputs.items[1].local_path, "rb");
        if (n) {
            char buf[512];
            size_t got = fread(buf, 1, sizeof(buf)-1, n);
            buf[got] = '\0';
            CHECK(strstr(buf, "SIMULATION") != NULL, "notice says SIMULATION");
            CHECK(strstr(buf, "NO real PS4 or PS5 save processing occurred") != NULL,
                  "notice denies real processing");
            fclose(n);
        }
    }

    /* Host encrypt remains unimplemented and must fail explicitly. */
    v_job bad;
    v_job_init(&bad);
    snprintf(bad.platform, sizeof(bad.platform), "ps5");
    snprintf(bad.operation, sizeof(bad.operation), "encrypt");
    v_artifact badin;
    memset(&badin, 0, sizeof(badin));
    snprintf(badin.id, sizeof(badin.id), "in");
    snprintf(badin.local_path, sizeof(badin.local_path), "%s", input_path);
    badin.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&bad.inputs, &badin);
    err = v_runner_run(&runner, &bad);
    CHECK(err.code == VERR_NOT_IMPLEMENTED, "PS5 host encrypt reported not implemented");
    CHECK(bad.state == V_JOB_FAILED, "unsupported job failed");

    /* Disabled simulation must be rejected. */
    cfg.allow_simulation = 0;
    v_job dis;
    v_job_init(&dis);
    snprintf(dis.platform, sizeof(dis.platform), "sim");
    snprintf(dis.operation, sizeof(dis.operation), "inspect");
    v_artifact din;
    memset(&din, 0, sizeof(din));
    snprintf(din.id, sizeof(din.id), "in");
    snprintf(din.local_path, sizeof(din.local_path), "%s", input_path);
    din.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&dis.inputs, &din);
    err = v_runner_run(&runner, &dis);
    CHECK(err.code == VERR_PERMISSION, "disabled simulation rejected");

    v_registry_destroy_all(&reg);
    unlink(input_path);
    rmdir(o);
    rmdir(w);
}

static void test_symlink_and_timeout(void) {
    char work[] = "/tmp/velocity-test-hard-work-XXXXXX";
    char out[] = "/tmp/velocity-test-hard-out-XXXXXX";
    char *w = mkdtemp(work);
    char *o = mkdtemp(out);
    CHECK(w != NULL && o != NULL, "hardening temp dirs created");
    if (!w || !o) return;

    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", work);
    snprintf(cfg.output_dir, sizeof(cfg.output_dir), "%s", out);

    char real_path[V_PATH_MAX], link_path[V_PATH_MAX];
    snprintf(real_path, sizeof(real_path), "%s/real.save", o);
    snprintf(link_path, sizeof(link_path), "%s/link.save", o);
    FILE *f = fopen(real_path, "wb");
    CHECK(f != NULL, "real input created");
    if (f) { fputs("bytes", f); fclose(f); }
    CHECK(symlink(real_path, link_path) == 0, "symlink created");

    v_artifact link_art;
    memset(&link_art, 0, sizeof(link_art));
    snprintf(link_art.local_path, sizeof(link_art.local_path), "%s", link_path);
    v_error serr = v_artifact_validate_local_input(&link_art, cfg.max_input_bytes);
    CHECK(serr.code == VERR_VALIDATION_FAILED, "symlink input rejected");

    v_registry reg;
    v_registry_init(&reg);
    CHECK(v_registry_register(&reg, v_sim_adapter_create()).code == VERR_OK, "sim registered for timeout");
    v_runner runner = { &reg, &cfg };

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "sim");
    snprintf(job.operation, sizeof(job.operation), "inspect");
    job.timeout_seconds = 1;
    v_job_add_option(&job, "delay_ms", "3000");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "input-1");
    snprintf(a.local_path, sizeof(a.local_path), "%s", real_path);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job.inputs, &a);

    v_error err = v_runner_run_supervised(&runner, &job);
    CHECK(err.code == VERR_TIMEOUT, "supervised job times out");
    CHECK(job.state == V_JOB_FAILED, "timed out job failed");

    v_registry_destroy_all(&reg);
    unlink(link_path);
    unlink(real_path);
    rmdir(o);
    rmdir(w);
}

int main(void) {
    printf("Running core tests...\n");
    test_error();
    test_config();
    test_job_lifecycle();
    test_json();
    test_path_safety();
    test_checksum();
    test_job_io();
    test_workspace();
    test_registry();
    test_runner_simulation();
    test_symlink_and_timeout();
    printf("core: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
