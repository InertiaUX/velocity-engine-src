#include "notify.h"
#include "title_install.h"
#include "title_present.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

/* Installer payload for the home-screen Velocity title. It uses the shared
 * title helper so a staged package is registered once and skipped later. */

static const char *STAGING[] = {
    "/data/velocity/app/PPSA11011",
    "/mnt/usb0/velocity/app/PPSA11011",
    "/mnt/usb1/velocity/app/PPSA11011"
};

static const char *find_staging(void) {
    size_t i;
    for (i = 0; i < sizeof(STAGING) / sizeof(STAGING[0]); ++i) {
        struct stat st;
        if (stat(STAGING[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            return STAGING[i];
        }
    }
    return NULL;
}

int main(void) {
    const char *src;
    char detail[96];
    int rc;

    if (v_title_is_installed()) {
        v_payload_notify("Velocity is already on the home screen");
        return 0;
    }
    src = find_staging();
    if (!src) {
        v_payload_notify("Velocity install: staged PPSA11011 package not found");
        return 2;
    }
    rc = v_title_install_from_dir(src, detail, sizeof(detail));
    if (rc == V_TITLE_SKIPPED) {
        v_payload_notify("Velocity is already on the home screen");
        return 0;
    }
    if (rc != V_TITLE_INSTALLED) {
        v_payload_notify("Velocity install: title registration failed");
        return 1;
    }
    v_payload_notify("Velocity is on the home screen");
    return 0;
}
