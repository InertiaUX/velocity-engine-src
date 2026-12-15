#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/app.h"
#include "velocity_savemgr/http.h"
#include "velocity_savemgr/version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *argv0) {
    fprintf(stderr,
            "Usage: %s [--bind 127.0.0.1] [--port %u] [--ui DIR] [--fixtures DIR]\n", argv0,
            VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
}

int main(int argc, char **argv) {
    const char *bind_addr = "127.0.0.1";
    unsigned port = VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT;
    const char *ui_dir = VELOCITY_SAVEMGR_DEFAULT_UI;
    const char *fixtures_dir = NULL;
    vsm_adapter *adapter = vsm_host_fixture_adapter();
    vsm_app app;
    char err[160];
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bind") == 0 && i + 1 < argc) {
            bind_addr = argv[++i];
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--ui") == 0 && i + 1 < argc) {
            ui_dir = argv[++i];
        } else if (strcmp(argv[i], "--fixtures") == 0 && i + 1 < argc) {
            fixtures_dir = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    if (adapter->load(adapter, fixtures_dir, err, sizeof(err)) != 0) {
        fprintf(stderr, "fixture load failed: %s\n", err);
        return 1;
    }
    if (vsm_app_init(&app, adapter, ui_dir) != 0) {
        fprintf(stderr, "manager init failed\n");
        return 1;
    }

    printf("Velocity SaveMgr %s host preview\n", VELOCITY_SAVEMGR_VERSION);
    printf("UI: http://%s:%u/\n", bind_addr, port);
    printf("Hardware verified: no\n");
    fflush(stdout);

    if (vsm_http_serve(&app, bind_addr, port) != 0) {
        fprintf(stderr, "server failed to bind %s:%u\n", bind_addr, port);
        return 1;
    }
    return 0;
}
