#include "velocity/validate.h"
#include "velocity/job.h"
#include "velocity/config.h"
#include "velocity/artifact.h"
#include "velocity/fsutil.h"
#include "velocity/zipscan.h"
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

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static size_t make_sfo(uint8_t *buf, size_t cap) {
    if (cap < 96) return 0;
    memset(buf, 0, cap);
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 52);
    put32(buf + 12, 68);
    put32(buf + 16, 2);
    put16(buf + 20, 0); put16(buf + 22, 0x0204);
    put32(buf + 24, 10); put32(buf + 28, 12); put32(buf + 32, 0);
    put16(buf + 36, 6); put16(buf + 38, 0x0404);
    put32(buf + 40, 4); put32(buf + 44, 4); put32(buf + 48, 12);
    memcpy(buf + 52, "TITLE\0TITLE_ID\0", 15);
    memcpy(buf + 68, "Test Game\0", 10);
    put32(buf + 80, 0x00001234);
    return 84;
}

static size_t make_zip(uint8_t *buf, size_t cap, const char *name, const char *payload) {
    size_t nlen = strlen(name);
    size_t plen = strlen(payload);
    size_t need = 30 + nlen + plen + 46 + nlen + 22;
    if (cap < need) return 0;
    memset(buf, 0, cap);
    size_t off = 0;
    put32(buf + off, 0x04034b50); off += 4;
    put16(buf + off, 20); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2; /* stored */
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put32(buf + off, 0); off += 4;
    put32(buf + off, (uint32_t)plen); off += 4;
    put32(buf + off, (uint32_t)plen); off += 4;
    put16(buf + off, (uint16_t)nlen); off += 2;
    put16(buf + off, 0); off += 2;
    memcpy(buf + off, name, nlen); off += nlen;
    memcpy(buf + off, payload, plen); off += plen;
    size_t cd = off;
    put32(buf + off, 0x02014b50); off += 4;
    put16(buf + off, 20); off += 2;
    put16(buf + off, 20); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put32(buf + off, 0); off += 4;
    put32(buf + off, (uint32_t)plen); off += 4;
    put32(buf + off, (uint32_t)plen); off += 4;
    put16(buf + off, (uint16_t)nlen); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put32(buf + off, 0); off += 4;
    put32(buf + off, 0); off += 4;
    memcpy(buf + off, name, nlen); off += nlen;
    size_t cd_size = off - cd;
    put32(buf + off, 0x06054b50); off += 4;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 0); off += 2;
    put16(buf + off, 1); off += 2;
    put16(buf + off, 1); off += 2;
    put32(buf + off, (uint32_t)cd_size); off += 4;
    put32(buf + off, (uint32_t)cd); off += 4;
    put16(buf + off, 0); off += 2;
    return off;
}

static int run_validate(const char *path, const char *id, char *report, size_t report_sz) {
    char root[] = "/tmp/velocity-test-validate-XXXXXX";
    /* caller supplies unique workspace via config; this helper uses a fixed work dir under /tmp */
    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "/tmp/velocity-validate-ws");
    mkdir(cfg.work_dir, 0700);

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "sim");
    snprintf(job.operation, sizeof(job.operation), "validate");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "%s", id);
    snprintf(a.local_path, sizeof(a.local_path), "%s", path);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job.inputs, &a);
    char ws[V_PATH_MAX];
    if (v_make_workspace(&cfg, job.job_id, ws, sizeof(ws)) != 0) return -1;
    snprintf(job.workspace_path, sizeof(job.workspace_path), "%s", ws);
    v_error err = v_op_validate(&job, &cfg);
    if (err.code != VERR_OK) {
        v_cleanup_workspace(ws);
        return -1;
    }
    FILE *rep = fopen(job.outputs.items[0].local_path, "rb");
    if (!rep) { v_cleanup_workspace(ws); return -1; }
    size_t got = fread(report, 1, report_sz - 1, rep);
    report[got] = '\0';
    fclose(rep);
    v_cleanup_workspace(ws);
    (void)root;
    return 0;
}

static void test_validate_sfo(void) {
    char dir[] = "/tmp/velocity-test-val-sfo-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(0, "temp dir"); return; }
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/PARAM.SFO", dir);
    uint8_t buf[128];
    size_t n = make_sfo(buf, sizeof(buf));
    FILE *f = fopen(path, "wb"); if (f) { fwrite(buf, 1, n, f); fclose(f); }
    char report[4096];
    CHECK(run_validate(path, "sfo", report, sizeof(report)) == 0, "validate SFO ran");
    CHECK(strstr(report, "velocity.validate.v1") != NULL, "validate report type");
    CHECK(strstr(report, "\"valid\": true") != NULL, "valid SFO accepted");
    CHECK(strstr(report, "\"playable_claim\": false") != NULL, "validate denies playable claim");
    unlink(path);
    rmdir(dir);
}

static void test_validate_bad_sfo(void) {
    char dir[] = "/tmp/velocity-test-val-badsfo-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(0, "temp dir"); return; }
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/PARAM.SFO", dir);
    FILE *f = fopen(path, "wb"); if (f) { fwrite("\x00PSFxxxx", 1, 8, f); fclose(f); }
    char report[4096];
    CHECK(run_validate(path, "sfo", report, sizeof(report)) == 0, "validate truncated SFO ran");
    CHECK(strstr(report, "\"valid\": false") != NULL, "truncated SFO marked invalid");
    unlink(path);
    rmdir(dir);
}

static void test_validate_zip(void) {
    char dir[] = "/tmp/velocity-test-val-zip-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(0, "temp dir"); return; }
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/save.zip", dir);
    uint8_t buf[512];
    size_t n = make_zip(buf, sizeof(buf), "sce_sys/param.sfo", "sfo");
    FILE *f = fopen(path, "wb"); if (f) { fwrite(buf, 1, n, f); fclose(f); }
    v_zip_scan scan;
    v_error zerr = v_zip_scan_file(path, &scan);
    CHECK(zerr.code == VERR_OK, "zip scan ok");
    CHECK(scan.count == 1, "one zip member");
    CHECK(scan.has_param_sfo == 1, "PARAM.SFO listed");
    char report[4096];
    CHECK(run_validate(path, "zip", report, sizeof(report)) == 0, "validate zip ran");
    CHECK(strstr(report, "\"valid\": true") != NULL, "safe zip accepted");
    unlink(path);
    rmdir(dir);
}

static void test_validate_zipslip(void) {
    char dir[] = "/tmp/velocity-test-val-slip-XXXXXX";
    if (!mkdtemp(dir)) { CHECK(0, "temp dir"); return; }
    char path[V_PATH_MAX];
    snprintf(path, sizeof(path), "%s/bad.zip", dir);
    uint8_t buf[512];
    size_t n = make_zip(buf, sizeof(buf), "../escape.txt", "nope");
    FILE *f = fopen(path, "wb"); if (f) { fwrite(buf, 1, n, f); fclose(f); }
    char report[4096];
    CHECK(run_validate(path, "zip", report, sizeof(report)) == 0, "validate zip-slip ran");
    CHECK(strstr(report, "\"valid\": false") != NULL, "zip-slip marked invalid");
    unlink(path);
    rmdir(dir);
}

static void test_extract_stored_zip(void) {
    char dir[] = "/tmp/velocity-test-val-unzip-XXXXXX";
    char path[V_PATH_MAX];
    char out_dir[V_PATH_MAX];
    char sfo_path[V_PATH_MAX];
    uint8_t buf[512];
    size_t n;
    FILE *f;
    char got[8];
    v_error err;
    if (!mkdtemp(dir)) { CHECK(0, "temp dir"); return; }
    snprintf(path, sizeof(path), "%s/save.zip", dir);
    snprintf(out_dir, sizeof(out_dir), "%s/tree", dir);
    n = make_zip(buf, sizeof(buf), "sce_sys/param.sfo", "sfo");
    f = fopen(path, "wb");
    if (f) { fwrite(buf, 1, n, f); fclose(f); }
    err = v_zip_extract_stored(path, out_dir);
    CHECK(err.code == VERR_OK, "stored zip extracted");
    snprintf(sfo_path, sizeof(sfo_path), "%s/sce_sys/param.sfo", out_dir);
    f = fopen(sfo_path, "rb");
    CHECK(f != NULL, "extracted param.sfo exists");
    if (f) {
        CHECK(fread(got, 1, 3, f) == 3 && memcmp(got, "sfo", 3) == 0, "extracted param.sfo bytes");
        fclose(f);
    }
    n = make_zip(buf, sizeof(buf), "sce_sys/param.sfo", "sfo");
    if (n > 62) {
        buf[8] = 8;
        buf[60] = 8;
    }
    f = fopen(path, "wb");
    if (f) { fwrite(buf, 1, n, f); fclose(f); }
    err = v_zip_extract_stored(path, out_dir);
    CHECK(err.code != VERR_OK, "compressed zip is refused");
    unlink(sfo_path);
    {
        char sce[V_PATH_MAX];
        snprintf(sce, sizeof(sce), "%s/sce_sys", out_dir);
        rmdir(sce);
    }
    rmdir(out_dir);
    unlink(path);
    rmdir(dir);
}

int main(void) {
    printf("Running validate tests...\n");
    test_validate_sfo();
    test_validate_bad_sfo();
    test_validate_zip();
    test_validate_zipslip();
    test_extract_stored_zip();
    printf("validate: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
