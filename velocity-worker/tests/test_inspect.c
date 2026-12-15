#include "velocity/sfo.h"
#include "velocity/inspect.h"
#include "velocity/job.h"
#include "velocity/config.h"
#include "velocity/artifact.h"
#include "velocity/fsutil.h"
#include "velocity/classify.h"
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
    put32(buf + 4, 0x00000101);   /* version */
    put32(buf + 8, 52);           /* key table offset: 20 + 2*16 */
    put32(buf + 12, 68);          /* data table offset: 52 + 16 */
    put32(buf + 16, 2);           /* entries */

    put16(buf + 20, 0); put16(buf + 22, 0x0204); /* TITLE, UTF8 */
    put32(buf + 24, 10); put32(buf + 28, 12); put32(buf + 32, 0);

    put16(buf + 36, 6); put16(buf + 38, 0x0404); /* TITLE_ID, uint32 */
    put32(buf + 40, 4); put32(buf + 44, 4); put32(buf + 48, 12);

    memcpy(buf + 52, "TITLE\0TITLE_ID\0", 15);
    memcpy(buf + 68, "Test Game\0", 10);
    put32(buf + 80, 0x00001234);
    return 84;
}

static size_t make_sfo_special(uint8_t *buf, size_t cap) {
    if (cap < 80) return 0;
    memset(buf, 0, cap);
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 36);  /* 20 + 16 */
    put32(buf + 12, 52); /* 36 + 16 */
    put32(buf + 16, 1);
    put16(buf + 20, 0); buf[22] = 4; buf[23] = 0x04; /* SAVEDATA_DIRECTORY special */
    put32(buf + 24, 8); put32(buf + 28, 0); put32(buf + 32, 8);
    memcpy(buf + 36, "SAVEDATA_DIRECTORY\0", 19);
    /* key is longer than 15 chars; use shorter key */
    return 0;
}

static void test_sfo_parse(void) {
    uint8_t buf[128];
    size_t n = make_sfo(buf, sizeof(buf));
    CHECK(n == 84, "synthetic SFO built");

    v_sfo_document doc;
    CHECK(v_sfo_parse(buf, n, &doc) == 0, "valid SFO parses");
    CHECK(doc.count == 2, "two SFO entries");
    const v_sfo_entry *title = v_sfo_get(&doc, "TITLE");
    const v_sfo_entry *tid = v_sfo_get(&doc, "TITLE_ID");
    CHECK(title != NULL, "TITLE found");
    CHECK(title && strcmp(title->value, "Test Game") == 0, "TITLE value");
    CHECK(tid != NULL, "TITLE_ID found");
    CHECK(tid && strcmp(tid->value, "4660") == 0, "TITLE_ID uint32 as decimal");
    CHECK(v_sfo_get(&doc, "MISSING") == NULL, "missing key returns null");

    uint8_t bad[32] = {0};
    CHECK(v_sfo_parse(bad, sizeof(bad), &doc) == -1, "invalid magic rejected");
    CHECK(v_sfo_parse(buf, 10, &doc) == -1, "truncated header rejected");
    buf[16] = 0xFF; /* absurd entry count */
    CHECK(v_sfo_parse(buf, n, &doc) == -1, "absurd entry count rejected");
}

static void test_sfo_special(void) {
    uint8_t buf[96];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 36);
    put32(buf + 12, 48);
    put32(buf + 16, 1);
    put16(buf + 20, 0); put16(buf + 22, 0x0004);
    put32(buf + 24, 5); put32(buf + 28, 8); put32(buf + 32, 0);
    memcpy(buf + 36, "TITLE\0", 6);
    memcpy(buf + 48, "Game\0", 5);
    v_sfo_document doc;
    CHECK(v_sfo_parse(buf, 56, &doc) == 0, "utf8 special SFO parses");
    const v_sfo_entry *title = v_sfo_get(&doc, "TITLE");
    CHECK(title != NULL, "special TITLE found");
    CHECK(title && title->type == V_SFO_TYPE_UTF8_SPECIAL, "special type recorded");
    CHECK(title && strcmp(title->value, "Game") == 0, "special TITLE value");
    (void)make_sfo_special;
}

static void test_sfo_block_counts(void) {
    uint8_t buf[128];
    v_sfo_document doc;
    const v_sfo_entry *saved;
    const v_sfo_entry *system;
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 52);  /* 20 + 2*16 */
    put32(buf + 12, 82); /* 52 + SAVEDATA_BLOCKS\0SYSTEM_BLOCKS\0 (30) */
    put32(buf + 16, 2);

    put16(buf + 20, 0); put16(buf + 22, 0x0004);
    put32(buf + 24, 8); put32(buf + 28, 8); put32(buf + 32, 0);

    put16(buf + 36, 16); put16(buf + 38, 0x0004);
    put32(buf + 40, 8); put32(buf + 44, 8); put32(buf + 48, 8);

    memcpy(buf + 52, "SAVEDATA_BLOCKS\0SYSTEM_BLOCKS\0", 30);
    buf[82] = 0x40; /* 64 little-endian */
    buf[90] = 0x40;

    CHECK(v_sfo_parse(buf, 98, &doc) == 0, "block-count SFO parses");
    saved = v_sfo_get(&doc, "SAVEDATA_BLOCKS");
    system = v_sfo_get(&doc, "SYSTEM_BLOCKS");
    CHECK(saved && strcmp(saved->value, "64") == 0, "SAVEDATA_BLOCKS decoded as 64");
    CHECK(system && strcmp(system->value, "64") == 0, "SYSTEM_BLOCKS decoded as 64");
}

static void test_sfo_large_params_skipped(void) {
    uint8_t buf[1600];
    v_sfo_document doc;
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 52);   /* 20 + 2*16 */
    put32(buf + 12, 72);  /* 52 + TITLE_ID\0PARAMS\0 */
    put32(buf + 16, 2);

    put16(buf + 20, 0); put16(buf + 22, 0x0204);
    put32(buf + 24, 10); put32(buf + 28, 12); put32(buf + 32, 0);

    put16(buf + 36, 9); put16(buf + 38, 0x0004);
    put32(buf + 40, 1024); put32(buf + 44, 1024); put32(buf + 48, 12);

    memcpy(buf + 52, "TITLE_ID\0PARAMS\0", 16);
    memcpy(buf + 72, "PPSA38500\0", 10);
    memset(buf + 84, 0xA5, 1024);

    CHECK(v_sfo_parse(buf, 84 + 1024, &doc) == 0, "SFO with oversized PARAMS still parses");
    CHECK(v_sfo_get(&doc, "TITLE_ID") != NULL, "TITLE_ID remains readable");
    CHECK(v_sfo_get(&doc, "TITLE_ID") && strcmp(v_sfo_get(&doc, "TITLE_ID")->value, "PPSA38500") == 0,
          "TITLE_ID value kept");
    CHECK(v_sfo_get(&doc, "PARAMS") == NULL, "oversized PARAMS skipped from the report");
    CHECK(doc.skipped >= 1, "oversized PARAMS counted as skipped");
    CHECK(v_sfo_patch_value(buf, 84 + 1024, "TITLE_ID", "PPSA99999") == 0,
          "TITLE_ID can still be patched");
    CHECK(v_sfo_parse(buf, 84 + 1024, &doc) == 0, "patched oversized SFO parses");
    CHECK(v_sfo_get(&doc, "TITLE_ID") && strcmp(v_sfo_get(&doc, "TITLE_ID")->value, "PPSA99999") == 0,
          "patched TITLE_ID round trip");
}

static void test_classify(void) {
    uint8_t sfo[4] = { 0x00, 'P', 'S', 'F' };
    uint8_t zip[4] = { 'P', 'K', 0x03, 0x04 };
    uint8_t ps5[8] = { 0x02, 0, 0, 0, 0, 0, 0, 0 };
    uint8_t ps4[8] = { 0x01, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(v_classify_file_header("PARAM.SFO", sfo, 4, 84) == V_CONTAINER_SFO, "SFO classified");
    CHECK(v_classify_file_header("save.zip", zip, 4, 100) == V_CONTAINER_ZIP, "ZIP classified");
    CHECK(v_classify_file_header("sdimg_SAVE", ps5, 8, 4096) == V_CONTAINER_PS5_IMAGE, "PS5 image classified");
    CHECK(v_classify_file_header("sdimg_SAVE", ps4, 8, 4096) == V_CONTAINER_PS4_IMAGE, "PS4 image classified");
    CHECK(v_classify_file_header("tiny", ps5, 8, 16) == V_CONTAINER_UNKNOWN, "tiny 0x02 is not an image");
}

static void test_inspect_file(void) {
    char root[] = "/tmp/velocity-test-inspect-XXXXXX";
    if (!mkdtemp(root)) { CHECK(0, "temp dir created"); return; }

    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", root);

    char input[V_PATH_MAX], ws[V_PATH_MAX];
    snprintf(input, sizeof(input), "%s/PARAM.SFO", root);
    uint8_t buf[128];
    size_t n = make_sfo(buf, sizeof(buf));
    FILE *f = fopen(input, "wb");
    CHECK(f != NULL, "SFO input written");
    if (f) { fwrite(buf, 1, n, f); fclose(f); }

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "sim");
    snprintf(job.operation, sizeof(job.operation), "inspect");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "save");
    snprintf(a.local_path, sizeof(a.local_path), "%s", input);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job.inputs, &a);

    CHECK(v_make_workspace(&cfg, job.job_id, ws, sizeof(ws)) == 0, "workspace created");
    snprintf(job.workspace_path, sizeof(job.workspace_path), "%s", ws);

    v_error err = v_op_inspect(&job, &cfg);
    CHECK(err.code == VERR_OK, "inspect on file succeeded");
    if (err.code != VERR_OK) fprintf(stderr, "  %s: %s\n", err.message, err.detail);
    CHECK(job.outputs.count == 1, "one output artifact");
    if (job.outputs.count) {
        FILE *rep = fopen(job.outputs.items[0].local_path, "rb");
        CHECK(rep != NULL, "report file exists");
        if (rep) {
            char text[8192];
            size_t got = fread(text, 1, sizeof(text)-1, rep);
            text[got] = '\0';
            CHECK(strstr(text, "velocity.inspect.v2") != NULL, "report type present");
            CHECK(strstr(text, "Test Game") != NULL, "SFO title in report");
            CHECK(strstr(text, "4660") != NULL, "SFO title id in report");
            CHECK(strstr(text, "\"console_processing_performed\": false") != NULL,
                  "report denies console processing");
            CHECK(strstr(text, "\"playable_claim\": false") != NULL, "report denies playable claim");
            CHECK(strstr(text, "\"sfo_detected\": true") != NULL, "SFO detection reported");
            CHECK(strstr(text, "\"container_kind\": \"sfo\"") != NULL, "SFO container classified");
            fclose(rep);
        }
    }

    v_cleanup_workspace(ws);
    unlink(input);
    rmdir(root);
}

static void test_inspect_directory(void) {
    char root[] = "/tmp/velocity-test-inspect-dir-XXXXXX";
    if (!mkdtemp(root)) { CHECK(0, "temp dir created"); return; }

    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", root);

    char sub[V_PATH_MAX];
    snprintf(sub, sizeof(sub), "%s/save", root);
    mkdir(sub, 0700);
    char f1[V_PATH_MAX], f2[V_PATH_MAX];
    snprintf(f1, sizeof(f1), "%s/PARAM.SFO", sub);
    snprintf(f2, sizeof(f2), "%s/sram.dat", sub);
    uint8_t buf[128];
    size_t n = make_sfo(buf, sizeof(buf));
    FILE *f = fopen(f1, "wb"); if (f) { fwrite(buf, 1, n, f); fclose(f); }
    f = fopen(f2, "wb"); if (f) { fputs("sram-bytes", f); fclose(f); }

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "ps5");
    snprintf(job.operation, sizeof(job.operation), "inspect");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "save-dir");
    snprintf(a.local_path, sizeof(a.local_path), "%s", sub);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job.inputs, &a);

    char ws[V_PATH_MAX];
    CHECK(v_make_workspace(&cfg, job.job_id, ws, sizeof(ws)) == 0, "workspace created");
    snprintf(job.workspace_path, sizeof(job.workspace_path), "%s", ws);

    v_error err = v_op_inspect(&job, &cfg);
    CHECK(err.code == VERR_OK, "inspect on directory succeeded");
    if (job.outputs.count) {
        FILE *rep = fopen(job.outputs.items[0].local_path, "rb");
        if (rep) {
            char text[8192];
            size_t got = fread(text, 1, sizeof(text)-1, rep);
            text[got] = '\0';
            CHECK(strstr(text, "sram.dat") != NULL, "directory file listed");
            CHECK(strstr(text, "PARAM.SFO") != NULL, "SFO file listed");
            CHECK(strstr(text, "Test Game") != NULL, "SFO parsed from directory walk");
            CHECK(strstr(text, "\"container_kind\": \"save_tree\"") != NULL, "save tree classified");
            fclose(rep);
        }
    }

    v_cleanup_workspace(ws);
    unlink(f1); unlink(f2); rmdir(sub); rmdir(root);
}

static void test_inspect_image(void) {
    char root[] = "/tmp/velocity-test-inspect-img-XXXXXX";
    if (!mkdtemp(root)) { CHECK(0, "temp dir created"); return; }
    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", root);

    char input[V_PATH_MAX];
    snprintf(input, sizeof(input), "%s/sdimg_SAVE", root);
    uint8_t img[4096];
    memset(img, 0, sizeof(img));
    img[0] = 0x02;
    FILE *f = fopen(input, "wb");
    CHECK(f != NULL, "image written");
    if (f) { fwrite(img, 1, sizeof(img), f); fclose(f); }

    v_job job;
    v_job_init(&job);
    snprintf(job.platform, sizeof(job.platform), "ps5");
    snprintf(job.operation, sizeof(job.operation), "inspect");
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "image");
    snprintf(a.local_path, sizeof(a.local_path), "%s", input);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job.inputs, &a);
    char ws[V_PATH_MAX];
    CHECK(v_make_workspace(&cfg, job.job_id, ws, sizeof(ws)) == 0, "workspace created");
    snprintf(job.workspace_path, sizeof(job.workspace_path), "%s", ws);

    v_error err = v_op_inspect(&job, &cfg);
    CHECK(err.code == VERR_OK, "inspect on image succeeded");
    if (job.outputs.count) {
        FILE *rep = fopen(job.outputs.items[0].local_path, "rb");
        if (rep) {
            char text[8192];
            size_t got = fread(text, 1, sizeof(text)-1, rep);
            text[got] = '\0';
            CHECK(strstr(text, "\"container_kind\": \"ps5_image\"") != NULL, "PS5 image classified");
            CHECK(strstr(text, "\"platform_hint\": \"ps5\"") != NULL, "PS5 platform hint");
            CHECK(strstr(text, "inner files were not inspected") != NULL, "image contents not claimed");
            fclose(rep);
        }
    }
    v_cleanup_workspace(ws);
    unlink(input);
    rmdir(root);
}

static void test_inspect_rejects_empty(void) {
    v_config cfg;
    v_config_init_defaults(&cfg);
    v_job job;
    v_job_init(&job);
    snprintf(job.workspace_path, sizeof(job.workspace_path), "/tmp/nope");
    v_error err = v_op_inspect(&job, &cfg);
    CHECK(err.code == VERR_VALIDATION_FAILED, "empty input rejected");
}

int main(void) {
    printf("Running inspect tests...\n");
    test_sfo_parse();
    test_sfo_special();
    test_sfo_block_counts();
    test_sfo_large_params_skipped();
    test_classify();
    test_inspect_file();
    test_inspect_directory();
    test_inspect_image();
    test_inspect_rejects_empty();
    printf("inspect: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
