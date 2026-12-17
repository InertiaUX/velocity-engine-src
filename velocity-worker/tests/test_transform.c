#include "velocity/sfo.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/config.h"
#include "velocity/registry.h"
#include "velocity/runner.h"
#include "velocity/adapter.h"
#include "velocity/artifact.h"
#include "velocity/worker.h"
#include "velocity/classify.h"
#include "velocity/ps5_image.h"
#include "velocity/savedata.h"
#include "velocity/fsutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <signal.h>
#include <fcntl.h>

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

/* TITLE utf8, TITLE_ID utf8, ACCOUNT_ID utf8 */
static size_t make_identity_sfo(uint8_t *buf, size_t cap) {
    if (cap < 160) return 0;
    memset(buf, 0, cap);
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 68);   /* 20 + 3*16 */
    put32(buf + 12, 104); /* 68 + 36 */
    put32(buf + 16, 3);

    put16(buf + 20, 0); put16(buf + 22, 0x0204);
    put32(buf + 24, 10); put32(buf + 28, 12); put32(buf + 32, 0);

    put16(buf + 36, 6); put16(buf + 38, 0x0204);
    put32(buf + 40, 12); put32(buf + 44, 12); put32(buf + 48, 12);

    put16(buf + 52, 15); put16(buf + 54, 0x0204);
    put32(buf + 56, 17); put32(buf + 60, 20); put32(buf + 64, 24);

    memcpy(buf + 68, "TITLE\0TITLE_ID\0ACCOUNT_ID\0", 26);
    memcpy(buf + 104, "Test Game\0", 10);
    memcpy(buf + 116, "PPSA00001\0", 10);
    memcpy(buf + 128, "0123456789abcdef\0", 17);
    return 148;
}

static int write_bytes(const char *path, const uint8_t *buf, size_t n) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t got = fwrite(buf, 1, n, f);
    fclose(f);
    return got == n ? 0 : -1;
}

static void test_sfo_patch(void) {
    uint8_t buf[160];
    size_t n = make_identity_sfo(buf, sizeof(buf));
    CHECK(n == 148, "identity SFO built");
    CHECK(v_sfo_patch_value(buf, n, "ACCOUNT_ID", "fedcba9876543210") == 0, "ACCOUNT_ID patched");
    CHECK(v_sfo_patch_value(buf, n, "TITLE_ID", "PPSA11011") == 0, "TITLE_ID patched");
    v_sfo_document doc;
    CHECK(v_sfo_parse(buf, n, &doc) == 0, "patched SFO parses");
    const v_sfo_entry *acc = v_sfo_get(&doc, "ACCOUNT_ID");
    const v_sfo_entry *tid = v_sfo_get(&doc, "TITLE_ID");
    CHECK(acc && strcmp(acc->value, "fedcba9876543210") == 0, "ACCOUNT_ID value updated");
    CHECK(tid && strcmp(tid->value, "PPSA11011") == 0, "TITLE_ID value updated");
    CHECK(v_sfo_patch_value(buf, n, "MISSING", "x") != 0, "missing key rejected");
    CHECK(v_sfo_patch_value(buf, n, "TITLE_ID", "THIS_TITLE_ID_IS_TOO_LONG") != 0,
          "oversized value rejected");
}

/* Real PARAM.SFO layout: ACCOUNT_ID format 0x0004, 8 little-endian bytes. */
static size_t make_real_identity_sfo(uint8_t *buf, size_t cap) {
    if (cap < 160) return 0;
    memset(buf, 0, cap);
    memcpy(buf, "\x00PSF", 4);
    put32(buf + 4, 0x00000101);
    put32(buf + 8, 68);
    put32(buf + 12, 104);
    put32(buf + 16, 3);

    put16(buf + 20, 0); put16(buf + 22, 0x0204);
    put32(buf + 24, 10); put32(buf + 28, 12); put32(buf + 32, 0);

    put16(buf + 36, 6); put16(buf + 38, 0x0204);
    put32(buf + 40, 10); put32(buf + 44, 12); put32(buf + 48, 12);

    put16(buf + 52, 15); put16(buf + 54, 0x0004);
    put32(buf + 56, 8); put32(buf + 60, 8); put32(buf + 64, 24);

    memcpy(buf + 68, "TITLE\0TITLE_ID\0ACCOUNT_ID\0", 26);
    memcpy(buf + 104, "Test Game\0", 10);
    memcpy(buf + 116, "PPSA01547\0", 10);
    /* 019c2adb75a6f988 as little-endian bytes */
    buf[128] = 0x88; buf[129] = 0xf9; buf[130] = 0xa6; buf[131] = 0x75;
    buf[132] = 0xdb; buf[133] = 0x2a; buf[134] = 0x9c; buf[135] = 0x01;
    return 136;
}

static void test_real_sfo_layout(void) {
    uint8_t buf[160];
    size_t n = make_real_identity_sfo(buf, sizeof(buf));
    v_sfo_document doc;
    const v_sfo_entry *acc;
    const v_sfo_entry *tid;
    CHECK(n == 136, "real identity SFO built");
    CHECK(v_sfo_parse(buf, n, &doc) == 0, "real layout SFO parses");
    acc = v_sfo_get(&doc, "ACCOUNT_ID");
    tid = v_sfo_get(&doc, "TITLE_ID");
    CHECK(acc && strcmp(acc->value, "019c2adb75a6f988") == 0, "ACCOUNT_ID decoded from 8 LE bytes");
    CHECK(tid && strcmp(tid->value, "PPSA01547") == 0, "TITLE_ID read from real layout");
    CHECK(v_sfo_patch_value(buf, n, "ACCOUNT_ID", "019c2adb75a6f988") != 0,
          "16-char hex text does not fit the 8-byte ACCOUNT_ID field");
    CHECK(v_sfo_patch_account_id(buf, n, "fedcba9876543210") == 0, "ACCOUNT_ID patched as LE bytes");
    CHECK(buf[128] == 0x10 && buf[129] == 0x32 && buf[130] == 0x54 && buf[131] == 0x76 &&
              buf[132] == 0x98 && buf[133] == 0xba && buf[134] == 0xdc && buf[135] == 0xfe,
          "ACCOUNT_ID stored little-endian");
    CHECK(v_sfo_patch_account_id(buf, n, "019c2adb75a6f988") == 0, "ACCOUNT_ID restored");
    CHECK(v_sfo_patch_value(buf, n, "TITLE_ID", "PPSA01547") == 0, "TITLE_ID rewritten in place");
    CHECK(v_sfo_parse(buf, n, &doc) == 0, "patched real SFO parses");
    acc = v_sfo_get(&doc, "ACCOUNT_ID");
    tid = v_sfo_get(&doc, "TITLE_ID");
    CHECK(acc && strcmp(acc->value, "019c2adb75a6f988") == 0, "ACCOUNT_ID round trip");
    CHECK(tid && strcmp(tid->value, "PPSA01547") == 0, "TITLE_ID round trip");
    CHECK(v_sfo_patch_value(buf, n, "TITLE_ID", "THIS_TITLE_ID_IS_TOO_LONG") != 0,
          "oversized TITLE_ID still rejected");
}

static void add_input(v_job *job, const char *path) {
    v_artifact a;
    memset(&a, 0, sizeof(a));
    snprintf(a.id, sizeof(a.id), "save-1");
    snprintf(a.local_path, sizeof(a.local_path), "%s", path);
    a.role = V_ARTIFACT_INPUT;
    v_artifact_list_add(&job->inputs, &a);
}

static void test_host_transforms(void) {
    char work[] = "/tmp/velocity-tf-work-XXXXXX";
    char out[] = "/tmp/velocity-tf-out-XXXXXX";
    char save[] = "/tmp/velocity-tf-save-XXXXXX";
    char *w = mkdtemp(work);
    char *o = mkdtemp(out);
    char *s = mkdtemp(save);
    CHECK(w && o && s, "transform temp dirs created");
    if (!w || !o || !s) return;

    char sfo_path[512];
    snprintf(sfo_path, sizeof(sfo_path), "%s/PARAM.SFO", save);
    uint8_t sfo[160];
    size_t n = make_identity_sfo(sfo, sizeof(sfo));
    CHECK(write_bytes(sfo_path, sfo, n) == 0, "save tree SFO written");
    char data_path[512];
    snprintf(data_path, sizeof(data_path), "%s/game.dat", save);
    FILE *df = fopen(data_path, "wb");
    CHECK(df != NULL, "save data file created");
    if (df) { fputs("save-bytes", df); fclose(df); }

    v_config cfg;
    v_config_init_defaults(&cfg);
    snprintf(cfg.work_dir, sizeof(cfg.work_dir), "%s", work);
    snprintf(cfg.output_dir, sizeof(cfg.output_dir), "%s", out);

    v_registry reg;
    v_registry_init(&reg);
    CHECK(v_registry_register(&reg, v_ps5_adapter_create()).code == VERR_OK, "ps5 registered");
    v_runner runner = { &reg, &cfg };

    v_job decrypt;
    v_job_init(&decrypt);
    snprintf(decrypt.job_id, sizeof(decrypt.job_id), "tf-decrypt");
    snprintf(decrypt.platform, sizeof(decrypt.platform), "ps5");
    snprintf(decrypt.operation, sizeof(decrypt.operation), "decrypt");
    add_input(&decrypt, save);
    v_error err = v_runner_run(&runner, &decrypt);
    CHECK(err.code == VERR_OK, "host decrypt of open tree succeeds");
    CHECK(decrypt.state == V_JOB_COMPLETED, "decrypt completed");
    CHECK(decrypt.outputs.count >= 2, "decrypt produced outputs");

    char image_path[] = "/tmp/velocity-tf-image-XXXXXX";
    int ifd = mkstemp(image_path);
    CHECK(ifd >= 0, "image temp created");
    if (ifd >= 0) {
        uint8_t img[4096];
        memset(img, 0, sizeof(img));
        img[0] = 0x02;
        write(ifd, img, sizeof(img));
        close(ifd);
        v_job bad;
        v_job_init(&bad);
        snprintf(bad.job_id, sizeof(bad.job_id), "tf-image");
        snprintf(bad.platform, sizeof(bad.platform), "ps5");
        snprintf(bad.operation, sizeof(bad.operation), "decrypt");
        add_input(&bad, image_path);
        err = v_runner_run(&runner, &bad);
        CHECK(err.code == VERR_NOT_IMPLEMENTED, "host encrypted image decrypt fails closed");
        unlink(image_path);
    }

    v_job encrypt;
    v_job_init(&encrypt);
    snprintf(encrypt.job_id, sizeof(encrypt.job_id), "tf-encrypt");
    snprintf(encrypt.platform, sizeof(encrypt.platform), "ps5");
    snprintf(encrypt.operation, sizeof(encrypt.operation), "encrypt");
    add_input(&encrypt, save);
    err = v_runner_run(&runner, &encrypt);
    CHECK(err.code == VERR_NOT_IMPLEMENTED, "host encrypt remains unimplemented");

    v_job resign;
    v_job_init(&resign);
    snprintf(resign.job_id, sizeof(resign.job_id), "tf-resign");
    snprintf(resign.platform, sizeof(resign.platform), "ps5");
    snprintf(resign.operation, sizeof(resign.operation), "resign");
    v_job_add_option(&resign, "account_id", "aaaaaaaaaaaaaaaa");
    add_input(&resign, save);
    err = v_runner_run(&runner, &resign);
    CHECK(err.code == VERR_OK, "host resign succeeds on open tree");
    if (err.code != VERR_OK) fprintf(stderr, "  resign: %s %s\n", err.message, err.detail);
    char out_sfo[640];
    snprintf(out_sfo, sizeof(out_sfo), "%s/tf-resign/save/PARAM.SFO", out);
    uint8_t *patched = NULL;
    size_t plen = 0;
    FILE *pf = fopen(out_sfo, "rb");
    CHECK(pf != NULL, "resigned SFO exists");
    if (pf) {
        uint8_t buf[160];
        plen = fread(buf, 1, sizeof(buf), pf);
        fclose(pf);
        v_sfo_document doc;
        CHECK(v_sfo_parse(buf, plen, &doc) == 0, "resigned SFO parses");
        const v_sfo_entry *acc = v_sfo_get(&doc, "ACCOUNT_ID");
        CHECK(acc && strcmp(acc->value, "aaaaaaaaaaaaaaaa") == 0, "ACCOUNT_ID rewritten");
        (void)patched;
    }

    v_job region;
    v_job_init(&region);
    snprintf(region.job_id, sizeof(region.job_id), "tf-region");
    snprintf(region.platform, sizeof(region.platform), "ps5");
    snprintf(region.operation, sizeof(region.operation), "reregion");
    v_job_add_option(&region, "title_id", "PPSA99999");
    add_input(&region, save);
    err = v_runner_run(&runner, &region);
    CHECK(err.code == VERR_OK, "host reregion succeeds on open tree");
    snprintf(out_sfo, sizeof(out_sfo), "%s/tf-region/save/PARAM.SFO", out);
    pf = fopen(out_sfo, "rb");
    CHECK(pf != NULL, "reregioned SFO exists");
    if (pf) {
        uint8_t buf[160];
        plen = fread(buf, 1, sizeof(buf), pf);
        fclose(pf);
        v_sfo_document doc;
        CHECK(v_sfo_parse(buf, plen, &doc) == 0, "reregioned SFO parses");
        const v_sfo_entry *tid = v_sfo_get(&doc, "TITLE_ID");
        CHECK(tid && strcmp(tid->value, "PPSA99999") == 0, "TITLE_ID rewritten");
    }

    v_registry_destroy_all(&reg);
    unlink(sfo_path);
    unlink(data_path);
    rmdir(save);
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)(v & 0xFFFFFFFFu));
    put32(p + 4, (uint32_t)(v >> 32));
}

static int write_ps5_fixture_image(const char *path) {
    FILE *f = fopen(path, "wb");
    uint8_t hdr[0x50];
    if (!f) return -1;
    memset(hdr, 0, sizeof(hdr));
    put64(hdr, 2);
    put32(hdr + 8, 20130315);
    hdr[0x1C] = 13;
    put32(hdr + 0x20, 65536);
    put32(hdr + 0x24, 1);
    put64(hdr + 0x38, 128);
    if (fwrite(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        fseek(f, 8388608 - 1, SEEK_SET) != 0 ||
        fputc(0, f) == EOF ||
        fclose(f) != 0) {
        return -1;
    }
    return 0;
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fputs(text, f);
    return fclose(f) == 0 ? 0 : -1;
}

static void test_ps5_roundtrip_host(void) {
    char image[] = "/tmp/velocity-ps5-sdimg-XXXXXX";
    char tree[] = "/tmp/velocity-ps5-tree-XXXXXX";
    int img_fd = mkstemp(image);
    char *dir = mkdtemp(tree);
    uint8_t head[16];
    FILE *f;
    v_error err;
    v_ps5_encrypt_plan plan;
    uint8_t key[32];
    CHECK(img_fd >= 0 && dir, "round-trip temp paths created");
    if (img_fd < 0 || !dir) return;
    close(img_fd);
    CHECK(write_ps5_fixture_image(image) == 0, "PS5 image fixture written");
    CHECK(v_ps5_param_region_starts_blank(image) == 1, "fixture param region starts blank");
    {
        FILE *nf = fopen(image, "r+b");
        CHECK(nf != NULL, "fixture opens for a nonzero param byte");
        if (nf) {
            CHECK(fseek(nf, 0xC00, SEEK_SET) == 0 && fputc(0xAA, nf) != EOF, "param region marked nonzero");
            fclose(nf);
            CHECK(v_ps5_param_region_starts_blank(image) == 0, "nonzero param region is not blank");
            CHECK(write_ps5_fixture_image(image) == 0, "blank fixture restored");
        }
    }
    f = fopen(image, "rb");
    CHECK(f != NULL, "PS5 fixture opens");
    if (f) {
        CHECK(fread(head, 1, sizeof(head), f) == sizeof(head), "PS5 fixture header read");
        fclose(f);
        CHECK(v_classify_file_header(image, head, sizeof(head), 8388608) == V_CONTAINER_PS5_IMAGE,
              "PS5 image fixture is classified");
    }

    {
        v_config cfg;
        v_registry reg;
        v_runner runner;
        v_job decrypt;
        v_config_init_defaults(&cfg);
        snprintf(cfg.work_dir, sizeof(cfg.work_dir), "/tmp/velocity-ps5-work");
        snprintf(cfg.output_dir, sizeof(cfg.output_dir), "/tmp/velocity-ps5-out");
        mkdir(cfg.work_dir, 0700);
        mkdir(cfg.output_dir, 0700);
        v_registry_init(&reg);
        v_registry_register(&reg, v_ps5_adapter_create());
        runner.registry = &reg;
        runner.config = &cfg;
        v_job_init(&decrypt);
        snprintf(decrypt.job_id, sizeof(decrypt.job_id), "ps5-image-decrypt");
        snprintf(decrypt.platform, sizeof(decrypt.platform), "ps5");
        snprintf(decrypt.operation, sizeof(decrypt.operation), "decrypt");
        add_input(&decrypt, image);
        err = v_runner_run(&runner, &decrypt);
        CHECK(err.code == VERR_NOT_IMPLEMENTED, "host decrypt of PS5 image fixture fails closed");
        v_registry_destroy_all(&reg);
    }

    {
        v_config cfg;
        v_registry reg;
        v_runner runner;
        v_job encrypt;
        char save[] = "/tmp/velocity-ps5-badacc-XXXXXX";
        char *s = mkdtemp(save);
        CHECK(s != NULL, "bad account tree created");
        if (s) {
            char sfo_path[512];
            uint8_t sfo[160];
            size_t n = make_identity_sfo(sfo, sizeof(sfo));
            snprintf(sfo_path, sizeof(sfo_path), "%s/PARAM.SFO", s);
            CHECK(write_bytes(sfo_path, sfo, n) == 0, "bad account SFO written");
            v_config_init_defaults(&cfg);
            snprintf(cfg.work_dir, sizeof(cfg.work_dir), "/tmp/velocity-ps5-work");
            snprintf(cfg.output_dir, sizeof(cfg.output_dir), "/tmp/velocity-ps5-out");
            v_registry_init(&reg);
            v_registry_register(&reg, v_ps5_adapter_create());
            runner.registry = &reg;
            runner.config = &cfg;
            v_job_init(&encrypt);
            snprintf(encrypt.job_id, sizeof(encrypt.job_id), "ps5-bad-account");
            snprintf(encrypt.platform, sizeof(encrypt.platform), "ps5");
            snprintf(encrypt.operation, sizeof(encrypt.operation), "encrypt");
            v_job_add_option(&encrypt, "account_id", "not-hex");
            add_input(&encrypt, s);
            err = v_runner_run(&runner, &encrypt);
            CHECK(err.code == VERR_INVALID_JOB, "bad account_id fails before any image write");

            v_job_init(&encrypt);
            snprintf(encrypt.job_id, sizeof(encrypt.job_id), "ps5-host-sdimg-encrypt");
            snprintf(encrypt.platform, sizeof(encrypt.platform), "ps5");
            snprintf(encrypt.operation, sizeof(encrypt.operation), "encrypt");
            add_input(&encrypt, image);
            err = v_runner_run(&runner, &encrypt);
            CHECK(err.code == VERR_NOT_IMPLEMENTED, "host encrypt of an sdimg stays unimplemented");
            v_registry_destroy_all(&reg);
        }
    }

    {
        char sce[512];
        char sfo_path[512];
        char image_path[512];
        char key_path[512];
        char geo_path[512];
        uint8_t sfo[160];
        uint8_t rebuild_key[32];
        size_t n = make_identity_sfo(sfo, sizeof(sfo));
        snprintf(sce, sizeof(sce), "%s/sce_sys", dir);
        mkdir(sce, 0700);
        snprintf(sfo_path, sizeof(sfo_path), "%s/sce_sys/param.sfo", dir);
        CHECK(write_bytes(sfo_path, sfo, n) == 0, "fixture tree SFO written");
        snprintf(image_path, sizeof(image_path), "%s/PS5IMAGE", dir);
        CHECK(write_ps5_fixture_image(image_path) == 0, "fixture original image written");
        memset(rebuild_key, 0x5A, sizeof(rebuild_key));
        snprintf(key_path, sizeof(key_path), "%s/PS5KEY", dir);
        CHECK(write_bytes(key_path, rebuild_key, sizeof(rebuild_key)) == 0, "fixture PS5KEY written");

        err = v_ps5_plan_encrypt(dir, "019c2adb75a6f988", &plan);
        CHECK(err.code != VERR_OK, "payload encrypt without geometry fails");
        err = v_savedata_encrypt_dir(dir, "/tmp/velocity-ps5-should-not-write", rebuild_key, 1);
        CHECK(err.code != VERR_OK, "encrypt without geometry does not succeed");
        CHECK(access("/tmp/velocity-ps5-should-not-write", F_OK) != 0, "missing geometry writes no image");

        snprintf(geo_path, sizeof(geo_path), "%s/chives.json", dir);
        CHECK(write_text(geo_path,
                         "{\n"
                         "  \"schema_version\": 1,\n"
                         "  \"platform\": \"PS5\",\n"
                         "  \"pfs_version\": 2,\n"
                         "  \"block_size_bytes\": 65536,\n"
                         "  \"block_count\": 128,\n"
                         "  \"mode_raw\": 13,\n"
                         "  \"backup_header_count\": 1,\n"
                         "  \"fs_ext\": 64,\n"
                         "  \"original_image_size_bytes\": 8388608,\n"
                         "  \"original_image_name\": \"sdimg_SAVEDATASARC0006\"\n"
                         "}\n") == 0,
              "SARC0006 geometry fixture written");

        unlink(image_path);
        err = v_ps5_plan_encrypt(dir, "019c2adb75a6f988", &plan);
        CHECK(err.code != VERR_OK, "payload encrypt without original image fails");
        CHECK(write_ps5_fixture_image(image_path) == 0, "original image restored");

        memset(key, 0, sizeof(key));
        err.detail[0] = '\0';
        CHECK(v_ps5_load_rebuild_key(dir, image_path, NULL, key, &err) == 0, "non-zero PS5KEY loads");
        CHECK(!v_ps5_key_is_zero(key), "rebuild key is not zero");

        unlink(key_path);
        memset(key, 0, sizeof(key));
        CHECK(v_ps5_load_rebuild_key(dir, image_path, NULL, key, &err) != 0,
              "zero key is never the default for a PS5 rebuild");
        CHECK(write_bytes(key_path, rebuild_key, sizeof(rebuild_key)) == 0, "PS5KEY restored");

        err = v_ps5_plan_encrypt(dir, "019c2adb75a6f988", &plan);
        CHECK(err.code == VERR_OK, "SARC0006 encrypt plan succeeds");
        CHECK(plan.output_size_bytes == 8388608, "planned output size is 8388608");
        CHECK(strcmp(plan.account_id, "019c2adb75a6f988") == 0, "planned account ID is the requested one");
        CHECK(strcmp(plan.geometry.original_image_name, "sdimg_SAVEDATASARC0006") == 0,
              "planned output keeps the original sdimg name");
        CHECK(v_ps5_image_name_ok("sdimg_SAVEDATASARC0006"), "sdimg names stay usable");
        CHECK(!v_ps5_image_name_ok("save"), "workspace save folder is not an image name");
        CHECK(!v_ps5_image_name_ok("inputs"), "workspace inputs folder is not an image name");
        CHECK(!v_ps5_image_name_ok("PS5IMAGE"), "sidecar name is not an image name");
        {
            char out_name[128];
            char dest[512];
            char tree_dir[512];
            int skipped = 0;
            v_ps5_output_image_name("save", out_name, sizeof(out_name));
            CHECK(strcmp(out_name, "sdimg_velocity") == 0,
                  "API input id save becomes sdimg_velocity");
            v_ps5_output_image_name("sdimg_SAVEDATASARC0006", out_name, sizeof(out_name));
            CHECK(strcmp(out_name, "sdimg_SAVEDATASARC0006") == 0,
                  "real sdimg names stay unchanged");
            snprintf(tree_dir, sizeof(tree_dir), "%s/save-dir-copy", dir);
            mkdir(tree_dir, 0700);
            snprintf(dest, sizeof(dest), "%s/save", tree_dir);
            mkdir(dest, 0700);
            CHECK(v_copy_path(image_path, dest, &skipped) != 0,
                  "copying PS5IMAGE onto a save directory fails");
        }
        CHECK(plan.geometry.block_size_bytes == 65536, "geometry block size matches");
        CHECK(plan.geometry.block_count == 128, "geometry block count matches");
        CHECK(plan.geometry.fs_ext == 64, "geometry fs_ext matches");

        err = v_ps5_plan_encrypt(dir, "xyz", &plan);
        CHECK(err.code == VERR_INVALID_JOB, "planner rejects a short account_id");
    }

    unlink(image);
}

static int http_get(unsigned short port, const char *path, char *out, size_t out_sz) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    char req[256];
    snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n", path);
    send(fd, req, strlen(req), 0);
    size_t got = 0;
    while (got + 1 < out_sz) {
        ssize_t n = recv(fd, out + got, out_sz - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
    }
    out[got] = '\0';
    close(fd);
    return (int)got;
}

static void test_worker_http(void) {
    char work[] = "/tmp/velocity-wk-work-XXXXXX";
    char outdir[] = "/tmp/velocity-wk-out-XXXXXX";
    char *w = mkdtemp(work);
    char *o = mkdtemp(outdir);
    CHECK(w && o, "worker temp dirs created");
    if (!w || !o) return;

    pid_t pid = fork();
    CHECK(pid >= 0, "worker child forked");
    if (pid < 0) return;
    if (pid == 0) {
        setenv("VELOCITY_WORK_DIR", work, 1);
        setenv("VELOCITY_OUTPUT_DIR", outdir, 1);
        setenv("VELOCITY_WORKER_BIND", "127.0.0.1", 1);
        setenv("VELOCITY_WORKER_PORT", "18090", 1);
        v_config cfg;
        v_config_init_defaults(&cfg);
        v_config_load_env(&cfg);
        v_registry reg;
        v_registry_init(&reg);
        v_registry_register(&reg, v_ps5_adapter_create());
        v_worker_listen spec;
        v_worker_listen_defaults(&spec, 0);
        _exit(v_worker_serve(&spec, &reg, &cfg) == 0 ? 0 : 2);
    }

    char resp[2048];
    int got = -1;
    for (int i = 0; i < 40; ++i) {
        got = http_get(18090, "/v1/health", resp, sizeof(resp));
        if (got > 0) break;
        usleep(50000);
    }
    CHECK(got > 0, "worker health responded");
    CHECK(strstr(resp, "\"ok\":true") != NULL, "health body ok");
    got = http_get(18090, "/v1/capabilities", resp, sizeof(resp));
    CHECK(got > 0, "capabilities responded");
    CHECK(strstr(resp, "\"decrypt\"") != NULL, "capabilities list decrypt");

    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
}

static void test_chives_geometry_roundtrip(void) {
    char dir_template[] = "/tmp/velocity-chives-XXXXXX";
    char *dir = mkdtemp(dir_template);
    char image_path[512];
    char geo_path[512];
    char dat_path[512];
    v_ps5_geometry written;
    v_ps5_geometry read_back;
    v_ps5_geometry from_image;
    CHECK(dir != NULL, "chives temp dir created");
    if (!dir) return;

    snprintf(image_path, sizeof(image_path), "%s/sdimg_SAVEDATASARC0006", dir);
    CHECK(write_ps5_fixture_image(image_path) == 0, "geometry source image written");
    CHECK(v_ps5_geometry_from_image(image_path, &from_image) == 0, "geometry loads from image header");
    CHECK(from_image.block_count == 128, "image geometry uses logical block_count");
    CHECK(from_image.block_size_bytes == 65536, "image geometry keeps block size");
    CHECK(from_image.has_fs_ext == 1, "image geometry records fs_ext");

    snprintf(dat_path, sizeof(dat_path), "%s/chives.dat", dir);
    CHECK(write_text(dat_path, "x") == 0, "ownership sample file written");
    written = from_image;
    snprintf(written.title_id, sizeof(written.title_id), "PPSA38500");
    snprintf(written.save_directory, sizeof(written.save_directory), "SAVEDATASARC0006");
    snprintf(written.save_format, sizeof(written.save_format), "ppr");
    snprintf(written.encrypted_name, sizeof(written.encrypted_name), "sdimg_SAVEDATASARC0006");
    written.savedata_blocks = 64;
    written.system_blocks = 64;
    written.has_sfo_blocks = 1;
    CHECK(v_ps5_geometry_collect_ownership(dir, &written) == 0, "ownership collected");
    CHECK(written.ownership_count >= 2, "ownership includes chives.json and chives.dat");
    CHECK(strcmp(written.ownership[0].path, "chives.json") == 0, "chives.json listed first");

    snprintf(geo_path, sizeof(geo_path), "%s/chives.json", dir);
    CHECK(v_ps5_geometry_write(geo_path, &written) == 0, "nested chives.json written");
    CHECK(v_ps5_geometry_read(geo_path, &read_back) == 0, "nested chives.json reads");
    CHECK(strcmp(read_back.title_id, "PPSA38500") == 0, "title_id round trips");
    CHECK(strcmp(read_back.save_directory, "SAVEDATASARC0006") == 0, "save_directory round trips");
    CHECK(strcmp(read_back.encrypted_name, "sdimg_SAVEDATASARC0006") == 0, "encrypted_name round trips");
    CHECK(read_back.block_count == 128, "pfs block_count round trips");
    CHECK(read_back.savedata_blocks == 64 && read_back.system_blocks == 64, "sfo blocks round trip");
    CHECK(read_back.has_fs_ext == 1 && read_back.fs_ext == 0, "fs_ext round trips");
    CHECK(read_back.ownership_count >= 2, "ownership round trips");

    unlink(geo_path);
    unlink(dat_path);
    unlink(image_path);
    rmdir(dir);
}

int main(void) {
    printf("Running transform tests...\n");
    test_sfo_patch();
    test_real_sfo_layout();
    test_host_transforms();
    test_ps5_roundtrip_host();
    test_chives_geometry_roundtrip();
    test_worker_http();
    printf("transform: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
