#include "notify.h"
#include <string.h>

/*
 * Console toast helper. The request layout and kernel call match the public
 * notification pattern used by ps5-payload-sdk samples. This file does not
 * include SDK sample sources.
 */
typedef struct {
    char unused[45];
    char message[3075];
} v_notify_request;

int sceKernelSendNotificationRequest(int unused, v_notify_request *req, size_t size, int flags);

void v_payload_notify(const char *message) {
    v_notify_request req;
    memset(&req, 0, sizeof(req));
    if (message && message[0]) {
        strncpy(req.message, message, sizeof(req.message) - 1);
        req.message[sizeof(req.message) - 1] = '\0';
    }
    (void)sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
}
