#include "velocity_savemgr/tls_bearssl.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int fd;
    vsm_bearssl *tls;
    char req[256];
    char raw[2048];
    ssize_t n;
    size_t got = 0;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo("api.vty.dev", "443", &hints, &res) != 0 || !res) {
        fprintf(stderr, "dns failed\n");
        return 1;
    }
    fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
        fprintf(stderr, "connect failed\n");
        freeaddrinfo(res);
        return 1;
    }
    freeaddrinfo(res);
    tls = vsm_bearssl_connect(fd, "api.vty.dev");
    if (!tls) {
        fprintf(stderr, "tls handshake failed\n");
        close(fd);
        return 1;
    }
    snprintf(req, sizeof(req),
             "GET /v1/health HTTP/1.1\r\nHost: api.vty.dev\r\nConnection: close\r\n\r\n");
    if (vsm_bearssl_write_all(tls, req, strlen(req)) != 0) {
        fprintf(stderr, "tls write failed\n");
        vsm_bearssl_close(tls);
        close(fd);
        return 1;
    }
    while (got + 1 < sizeof(raw)) {
        n = vsm_bearssl_read(tls, raw + got, sizeof(raw) - 1 - got);
        if (n <= 0) {
            break;
        }
        got += (size_t)n;
    }
    raw[got] = '\0';
    vsm_bearssl_close(tls);
    close(fd);
    if (!strstr(raw, "\"ok\":true") || !strstr(raw, "\"accounts\":false")) {
        fprintf(stderr, "health body missing\n");
        return 1;
    }
    printf("bearssl health ok\n");
    return 0;
}
