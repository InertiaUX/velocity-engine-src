#include "velocity_savemgr/session.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int vsm_random_hex(char *out, size_t bytes) {
    unsigned char buf[32];
    size_t i;
    int fd;
    if (!out || bytes == 0 || bytes > sizeof(buf)) {
        return -1;
    }
    fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0 || read(fd, buf, bytes) != (ssize_t)bytes) {
        unsigned mix = (unsigned)time(NULL) ^ (unsigned)getpid() ^ (unsigned)bytes;
        if (fd >= 0) {
            close(fd);
        }
        for (i = 0; i < bytes; i++) {
            mix = mix * 1664525u + 1013904223u;
            buf[i] = (unsigned char)(mix >> 16);
        }
    } else {
        close(fd);
    }
    for (i = 0; i < bytes; i++) {
        snprintf(out + (i * 2), 3, "%02x", buf[i]);
    }
    out[bytes * 2] = '\0';
    return 0;
}
