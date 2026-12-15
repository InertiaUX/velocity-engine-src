#include "velocity_savemgr/identity.h"

#include <stdio.h>
#include <string.h>

#ifdef VELOCITY_PLATFORM_PS5_BUILD
#include <dlfcn.h>
#include <ps5/kernel.h>
#include <stdint.h>
#include <stdlib.h>

#define NID_USER_INITIALIZE "j3YMu1MVNNo"
#define NID_USER_ACCOUNT "6dfDreosXGY"
#define NID_BROWSER_LAUNCH "-+3hY+y8bNo"

typedef int (*user_init_fn)(void *param);
typedef int (*user_account_fn)(int user_id, unsigned long long *account_id);
typedef int (*browser_launch_fn)(const char *uri, void *param);

static void *g_user_lib;
static user_init_fn g_user_init;
static user_account_fn g_user_account;
static int g_user_ready;

static void *resolve_export(void *lib, const char *module, const char *nid, const char *name) {
    uint32_t handle = 0;
    void *fn = NULL;
    if (kernel_dynlib_handle(-1, module, &handle) == 0) {
        fn = (void *)kernel_dynlib_resolve(-1, handle, nid);
    }
    if (!fn && lib) {
        fn = dlsym(lib, name);
    }
    return fn;
}

static int ensure_user_service(void) {
    if (g_user_ready) {
        return 0;
    }
    g_user_lib = dlopen("libSceUserService.sprx", RTLD_LAZY);
    if (!g_user_lib) {
        return -1;
    }
    g_user_init = (user_init_fn)resolve_export(g_user_lib, "libSceUserService.sprx", NID_USER_INITIALIZE,
                                               "sceUserServiceInitialize");
    g_user_account = (user_account_fn)resolve_export(g_user_lib, "libSceUserService.sprx", NID_USER_ACCOUNT,
                                                     "sceUserServiceGetNpAccountId");
    if (!g_user_init || !g_user_account) {
        return -1;
    }
    if (g_user_init(NULL) != 0) {
        /* A second start can fail if the service is already up. The account
         * call below is the check that matters. */
    }
    g_user_ready = 1;
    return 0;
}

static int parse_user_id(const char *uid, int *out) {
    char *end = NULL;
    unsigned long value;
    if (!uid || !uid[0] || !out) {
        return -1;
    }
    value = strtoul(uid, &end, 16);
    if (!end || *end != '\0' || value == 0 || value > 0x7ffffffful) {
        return -1;
    }
    *out = (int)value;
    return 0;
}

int vsm_console_account_lookup(const char *uid, char *account_id, size_t account_sz) {
    int user_id = 0;
    unsigned long long raw = 0;
    if (!account_id || account_sz < 17) {
        return -1;
    }
    account_id[0] = '\0';
    if (ensure_user_service() != 0 || parse_user_id(uid, &user_id) != 0) {
        return -1;
    }
    if (g_user_account(user_id, &raw) != 0 || raw == 0) {
        return -1;
    }
    snprintf(account_id, account_sz, "%016llx", raw);
    return 0;
}

int vsm_console_tv_open(unsigned port, char *err, size_t err_sz) {
    void *system_lib;
    browser_launch_fn launch;
    char uri[80];
    int rc;
    if (err && err_sz) {
        err[0] = '\0';
    }
    if (port == 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "manager port is not set");
        }
        return -1;
    }
    if (ensure_user_service() != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "console user service did not start");
        }
        return -1;
    }
    system_lib = dlopen("libSceSystemService.sprx", RTLD_LAZY);
    if (!system_lib) {
        if (err && err_sz) {
            snprintf(err, err_sz, "console system service did not open");
        }
        return -1;
    }
    launch = (browser_launch_fn)resolve_export(system_lib, "libSceSystemService.sprx", NID_BROWSER_LAUNCH,
                                               "sceSystemServiceLaunchWebBrowser");
    if (!launch) {
        if (err && err_sz) {
            snprintf(err, err_sz, "console browser launch was not found");
        }
        return -1;
    }
    snprintf(uri, sizeof(uri), "http://127.0.0.1:%u/tv", port);
    rc = launch(uri, NULL);
    if (rc != 0) {
        if (err && err_sz) {
            snprintf(err, err_sz, "console browser did not open");
        }
        return -1;
    }
    return 0;
}
#else
int vsm_console_account_lookup(const char *uid, char *account_id, size_t account_sz) {
    (void)uid;
    if (account_id && account_sz) {
        account_id[0] = '\0';
    }
    return -1;
}

int vsm_console_tv_open(unsigned port, char *err, size_t err_sz) {
    (void)port;
    if (err && err_sz) {
        snprintf(err, err_sz, "opening the console browser is not available on this process");
    }
    return -1;
}
#endif
