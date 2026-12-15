#include "velocity/ps5_priv.h"

#ifdef VELOCITY_PLATFORM_PS5_BUILD

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ps5/kernel.h>

/*
 * The save-service authorization id. This constant selects the credential the
 * pfs mount and key ioctls accept. It is a firmware-level identifier, not
 * upstream code.
 */
#define V_PS5_SAVE_AUTHID 0x4800000000000010ULL

/*
 * ucred is a per-process field and the resident manager is multi-threaded, so
 * only one privileged save operation may raise credentials at a time. This
 * mutex both serializes those operations and bounds the elevation window.
 */
static pthread_mutex_t g_priv_mu = PTHREAD_MUTEX_INITIALIZER;

int v_ps5_priv_begin(v_ps5_priv_state *saved, char *why, size_t why_sz) {
    pid_t pid;
    uint8_t full_caps[16];
    if (!saved) {
        if (why && why_sz) snprintf(why, why_sz, "privilege state is null");
        return -1;
    }
    memset(saved, 0, sizeof(*saved));
    pthread_mutex_lock(&g_priv_mu);
    pid = getpid();

    saved->authid = kernel_get_ucred_authid(pid);
    if (saved->authid == 0) {
        if (why && why_sz) snprintf(why, why_sz, "could not read current authid");
        pthread_mutex_unlock(&g_priv_mu);
        return -1;
    }
    if (kernel_get_ucred_caps(pid, saved->caps) != 0) {
        if (why && why_sz) snprintf(why, why_sz, "could not read current caps");
        pthread_mutex_unlock(&g_priv_mu);
        return -1;
    }
    saved->uid = kernel_get_ucred_uid(pid);
    saved->ruid = kernel_get_ucred_ruid(pid);
    saved->svuid = kernel_get_ucred_svuid(pid);

    /*
     * Raise the authorization id and capabilities the save ioctls require,
     * then call setuid(0) so the running thread credential is refreshed from
     * the updated process credential. Poking the process ucred alone does not
     * reliably reach the thread the ioctl runs on.
     *
     * Grant full caps (all bits set), matching the public SDK privileged-syscall
     * sample pattern, so pfsmgr mount/unwrap ioctls are not denied by a missing
     * capability bit. The previous creds are restored by v_ps5_priv_end.
     */
    memset(full_caps, 0xff, sizeof(full_caps));
    if (kernel_set_ucred_authid(pid, V_PS5_SAVE_AUTHID) != 0 ||
        kernel_set_ucred_caps(pid, full_caps) != 0) {
        if (why && why_sz) snprintf(why, why_sz, "privilege elevation failed (authid/caps)");
        kernel_set_ucred_caps(pid, saved->caps);
        kernel_set_ucred_authid(pid, saved->authid);
        pthread_mutex_unlock(&g_priv_mu);
        return -1;
    }
    setuid(0);
    saved->active = 1;
    return 0;
}

void v_ps5_priv_end(const v_ps5_priv_state *saved) {
    pid_t pid;
    if (!saved || !saved->active) {
        return;
    }
    pid = getpid();
    kernel_set_ucred_uid(pid, saved->uid);
    kernel_set_ucred_ruid(pid, saved->ruid);
    kernel_set_ucred_svuid(pid, saved->svuid);
    kernel_set_ucred_caps(pid, saved->caps);
    kernel_set_ucred_authid(pid, saved->authid);
    pthread_mutex_unlock(&g_priv_mu);
}

#else /* not VELOCITY_PLATFORM_PS5_BUILD */

typedef int v_ps5_priv_translation_unit_not_empty;

#endif /* VELOCITY_PLATFORM_PS5_BUILD */
