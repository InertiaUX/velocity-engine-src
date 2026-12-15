#ifndef VELOCITY_PS5_PRIV_H
#define VELOCITY_PS5_PRIV_H

/*
 * Velocity-owned privilege window for console save ioctls.
 *
 * The console sealed-key unwrap (/dev/pfsmgr), the save mount, and the PS5
 * param ioctls require elevated process credentials. Without them the driver
 * returns a zero key instead of an error. This helper raises the running
 * process credentials just for the privileged call, then restores them.
 *
 * It is written against the public ps5-payload-sdk kernel API
 * (<ps5/kernel.h>, resolved from the SDK crt). It does not include or copy
 * any upstream save-tool source.
 */

#ifdef VELOCITY_PLATFORM_PS5_BUILD

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct {
    int active;
    uint64_t authid;
    uint8_t caps[16];
    uid_t uid;
    uid_t ruid;
    uid_t svuid;
} v_ps5_priv_state;

/*
 * Serialize and raise credentials. On success returns 0 with the previous
 * credentials captured in *saved and the privilege mutex held. On failure
 * returns -1, writes a short reason into why (if provided), and does not hold
 * the mutex. Always pair a successful call with v_ps5_priv_end.
 */
int v_ps5_priv_begin(v_ps5_priv_state *saved, char *why, size_t why_sz);

/* Restore the captured credentials and release the privilege mutex. */
void v_ps5_priv_end(const v_ps5_priv_state *saved);

#endif /* VELOCITY_PLATFORM_PS5_BUILD */

#endif /* VELOCITY_PS5_PRIV_H */
