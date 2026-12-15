#include "velocity/ncdt_keys.h"

#ifdef VELOCITY_PLATFORM_PS5_BUILD

#include "velocity/ps5_priv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define V_PS5_NCDT_DEVICE "/dev/ncdt"
#define V_PS5_NCDT_IOCTL 0xc04c4e03UL
#define V_PS5_NCDT_BUF 0x4c
#define V_PS5_NCDT_KEYS_OFF 0x20
#define V_PS5_NCDT_STATUS_OFF 0x48
#define V_PS5_NCDT_KEYS 40

static int keys_are_zero(const uint8_t keys[V_PS5_NCDT_KEYS]) {
    unsigned i;
    uint8_t acc = 0;
    for (i = 0; i < V_PS5_NCDT_KEYS; i++) {
        acc |= keys[i];
    }
    return acc == 0;
}

static int derive_once(const uint8_t client[16], const uint8_t server[16], uint8_t keys[40],
                       char *why, size_t why_sz) {
    int fd;
    int rc;
    uint8_t buf[V_PS5_NCDT_BUF];
    uint32_t status;

    memset(buf, 0, sizeof(buf));
    memcpy(buf, client, 16);
    memcpy(buf + 16, server, 16);

    fd = open(V_PS5_NCDT_DEVICE, O_RDWR);
    if (fd < 0) {
        if (why && why_sz) {
            snprintf(why, why_sz, "open %s errno=%d", V_PS5_NCDT_DEVICE, errno);
        }
        memset(buf, 0, sizeof(buf));
        return -1;
    }
    rc = ioctl(fd, V_PS5_NCDT_IOCTL, buf);
    close(fd);
    if (rc != 0) {
        if (why && why_sz) {
            snprintf(why, why_sz, "ncdt ioctl rc=%d errno=%d", rc, errno);
        }
        memset(buf, 0, sizeof(buf));
        return -1;
    }
    memcpy(&status, buf + V_PS5_NCDT_STATUS_OFF, sizeof(status));
    if (status != 0) {
        if (why && why_sz) {
            snprintf(why, why_sz, "ncdt status=0x%x", status);
        }
        memset(buf, 0, sizeof(buf));
        return -1;
    }
    memcpy(keys, buf + V_PS5_NCDT_KEYS_OFF, V_PS5_NCDT_KEYS);
    memset(buf, 0, sizeof(buf));
    if (keys_are_zero(keys)) {
        memset(keys, 0, V_PS5_NCDT_KEYS);
        if (why && why_sz) {
            snprintf(why, why_sz, "ncdt returned empty session keys");
        }
        return -1;
    }
    return 0;
}

int vsm_console_derive_keys(const uint8_t client[16], const uint8_t server[16], uint8_t keys[40],
                            char *why, size_t why_sz) {
    v_ps5_priv_state priv;
    char priv_why[96];
    int rc;

    if (!client || !server || !keys) {
        if (why && why_sz) {
            snprintf(why, why_sz, "key derivation args are null");
        }
        return -1;
    }
    memset(keys, 0, 40);
    if (why && why_sz) {
        why[0] = '\0';
    }

    rc = derive_once(client, server, keys, why, why_sz);
    if (rc == 0) {
        return 0;
    }

    priv_why[0] = '\0';
    if (v_ps5_priv_begin(&priv, priv_why, sizeof(priv_why)) != 0) {
        if (why && why_sz && !why[0]) {
            snprintf(why, why_sz, "%s", priv_why[0] ? priv_why : "privilege elevation failed");
        }
        memset(keys, 0, 40);
        return -1;
    }
    rc = derive_once(client, server, keys, why, why_sz);
    v_ps5_priv_end(&priv);
    if (rc != 0) {
        memset(keys, 0, 40);
        return -1;
    }
    return 0;
}

#else /* not VELOCITY_PLATFORM_PS5_BUILD */

typedef int v_ncdt_keys_translation_unit_not_empty;

#endif
