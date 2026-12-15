#include "velocity_savemgr/console.h"
#include "velocity_savemgr/version.h"
#include "notify.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

/* Former home-screen app entry. The packaged PPSA11011 eboot is now the
 * freestanding launch stub in launch_eboot.c. This file is not linked into
 * that package. It remains as the manager start path for a later handoff.
 * This file is Velocity-owned and does not include SDK samples. */

static int ensure_dir(const char *path) {
    if (!path || !path[0]) return -1;
    if (mkdir(path, 0700) != 0 && errno != EEXIST) return -1;
    return 0;
}

int main(void) {
    v_payload_notify("Velocity is starting the console manager");

    if (ensure_dir("/data/velocity") != 0) {
        v_payload_notify("Velocity: cannot create /data/velocity");
        return 2;
    }

    {
        int takeover = vsm_manager_takeover("127.0.0.1", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
            char toast[160];
            vsm_manager_log(vsm_manager_takeover_message(takeover));
            snprintf(toast, sizeof(toast), "Velocity: %s", vsm_manager_takeover_message(takeover));
            v_payload_notify(toast);
            return 2;
        }
    }

    return vsm_console_run();
}
