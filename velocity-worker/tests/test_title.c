#include "../src/ppsa/title_present.h"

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

int main(void) {
    char root[] = "/tmp/velocity-title-XXXXXX";
    char eboot[256];
    char param[256];
    char app_dir[256];
    char meta_dir[256];

    CHECK(mkdtemp(root) != NULL, "temp title root");
    snprintf(app_dir, sizeof(app_dir), "%s/user-app", root);
    snprintf(meta_dir, sizeof(meta_dir), "%s/appmeta", root);
    snprintf(eboot, sizeof(eboot), "%s/eboot.bin", app_dir);
    snprintf(param, sizeof(param), "%s/param.json", meta_dir);

    CHECK(!v_title_installed_at(eboot, param), "missing title is not installed");
    CHECK(mkdir(app_dir, 0755) == 0, "app dir");
    CHECK(write_file(eboot, "eboot") == 0, "write eboot");
    CHECK(!v_title_installed_at(eboot, param), "eboot alone is not installed");
    CHECK(mkdir(meta_dir, 0755) == 0, "appmeta dir");
    CHECK(write_file(param, "{}") == 0, "write param");
    CHECK(v_title_installed_at(eboot, param), "eboot and param mean installed");
    CHECK(unlink(eboot) == 0, "remove eboot");
    CHECK(!v_title_installed_at(eboot, param), "param alone is not installed");

    unlink(param);
    rmdir(app_dir);
    rmdir(meta_dir);
    rmdir(root);

    if (failures) {
        fprintf(stderr, "%d/%d checks failed\n", failures, checks);
        return 1;
    }
    printf("%d checks passed\n", checks);
    return 0;
}
