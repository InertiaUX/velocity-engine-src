#include "title_system_param.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static int write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    fputs(text, f);
    return fclose(f) == 0 ? 0 : -1;
}

static int read_file(const char *path, char *out, size_t out_sz) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f) {
        return -1;
    }
    n = fread(out, 1, out_sz - 1, f);
    out[n] = '\0';
    fclose(f);
    return 0;
}

int main(void) {
    char root[] = "/tmp/velocity-sysparam-XXXXXX";
    char pkg[256];
    char sysdir[256];
    char src[320];
    char dst_dir[320];
    char dst[384];
    char got[256];
    struct stat st;
    const char *body =
        "{\n  \"applicationCategoryType\": 33554432,\n  \"titleId\": \"PPSA11011\"\n}\n";

    CHECK(mkdtemp(root) != NULL, "temp system param root");
    snprintf(pkg, sizeof(pkg), "%s/pkg", root);
    snprintf(sysdir, sizeof(sysdir), "%s/pkg/sce_sys", root);
    snprintf(src, sizeof(src), "%s/param.json.system", sysdir);
    /* The console install path creates sce_sys before this write. */
    snprintf(dst_dir, sizeof(dst_dir), "%s/system-sce-sys", root);
    snprintf(dst, sizeof(dst), "%s/param.json", dst_dir);

    CHECK(mkdir(dst_dir, 0755) == 0, "system sce_sys dir");
    CHECK(v_title_write_system_param(NULL, dst) != 0, "null package fails");
    CHECK(v_title_write_system_param(pkg, NULL) != 0, "null dest fails");
    CHECK(v_title_write_system_param(pkg, dst) != 0, "missing system param fails");

    CHECK(mkdir(pkg, 0755) == 0, "package dir");
    CHECK(mkdir(sysdir, 0755) == 0, "package sce_sys");
    CHECK(write_file(src, body) == 0, "write system param");
    CHECK(v_title_write_system_param(pkg, dst) == 0, "write system param dest");
    CHECK(stat(dst, &st) == 0 && S_ISREG(st.st_mode), "dest is a file");
    CHECK(read_file(dst, got, sizeof(got)) == 0, "read dest");
    CHECK(strcmp(got, body) == 0, "dest matches system param");
    CHECK(strstr(got, "33554432") != NULL, "system category is present");
    CHECK(strstr(got, "\"applicationCategoryType\": 0") == NULL, "user category is not copied");

    unlink(dst);
    unlink(src);
    rmdir(dst_dir);
    rmdir(sysdir);
    rmdir(pkg);
    rmdir(root);

    if (failures) {
        fprintf(stderr, "%d/%d checks failed\n", failures, checks);
        return 1;
    }
    printf("%d checks passed\n", checks);
    return 0;
}
