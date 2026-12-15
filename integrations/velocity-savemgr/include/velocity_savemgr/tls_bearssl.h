#ifndef VELOCITY_SAVEMGR_TLS_BEARSSL_H
#define VELOCITY_SAVEMGR_TLS_BEARSSL_H

#include <stddef.h>
#include <sys/types.h>

typedef struct vsm_bearssl vsm_bearssl;

vsm_bearssl *vsm_bearssl_connect(int fd, const char *host);
ssize_t vsm_bearssl_read(vsm_bearssl *tls, void *buf, size_t len);
int vsm_bearssl_write_all(vsm_bearssl *tls, const void *buf, size_t len);
void vsm_bearssl_close(vsm_bearssl *tls);

#endif
