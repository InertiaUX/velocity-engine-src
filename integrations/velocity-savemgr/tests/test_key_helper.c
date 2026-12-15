#include "velocity_savemgr/key_helper.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int g_fail;

static void check(int cond, const char *name) {
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_fail = 1;
    } else {
        printf("ok %s\n", name);
    }
}

static int fake_derive(const uint8_t client[16], const uint8_t server[16], uint8_t keys[40],
                       char *why, size_t why_sz) {
    unsigned i;
    (void)why;
    (void)why_sz;
    for (i = 0; i < 16; i++) {
        keys[i] = (uint8_t)(client[i] ^ 0xa5);
        keys[16 + i] = (uint8_t)(server[i] ^ 0x5a);
    }
    keys[32] = 1;
    keys[33] = 2;
    keys[34] = 3;
    keys[35] = 4;
    keys[36] = 5;
    keys[37] = 6;
    keys[38] = 7;
    keys[39] = 8;
    return 0;
}

static int connect_local(unsigned port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    if (fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(void) {
    unsigned port = 18887;
    int fd;
    uint8_t request[37];
    uint8_t reply[45];
    ssize_t n;
    uint8_t client[16];
    uint8_t server[16];
    unsigned i;

    check(vsm_key_helper_listening() == 0, "helper starts stopped");
    check(vsm_key_helper_start_on(port, fake_derive) == 0, "helper listens");
    check(vsm_key_helper_listening() == 1, "helper reports listening");
    check(vsm_key_helper_port() == port, "helper reports port");
    check(vsm_key_helper_derive_ready() == 1, "fake derive is ready");

    memset(client, 0x11, sizeof(client));
    memset(server, 0x22, sizeof(server));
    memcpy(request, "VLCY", 4);
    request[4] = 1;
    memcpy(request + 5, client, 16);
    memcpy(request + 21, server, 16);

    fd = connect_local(port);
    check(fd >= 0, "client connects");
    n = write(fd, request, sizeof(request));
    check(n == (ssize_t)sizeof(request), "client sends VLCY request");
    n = read(fd, reply, sizeof(reply));
    check(n == (ssize_t)sizeof(reply), "helper returns 45-byte reply");
    check(memcmp(reply, "VLCY", 4) == 0, "reply magic");
    check(reply[4] == 0, "reply status success");
    for (i = 0; i < 16; i++) {
        check(reply[5 + i] == (uint8_t)(client[i] ^ 0xa5), "send key bytes");
        check(reply[21 + i] == (uint8_t)(server[i] ^ 0x5a), "recv key bytes");
    }
    check(reply[37] == 1 && reply[41] == 5, "nonce prefixes");
    close(fd);

    memcpy(request, "XXXX", 4);
    fd = connect_local(port);
    check(fd >= 0, "bad magic client connects");
    (void)write(fd, request, sizeof(request));
    n = read(fd, reply, sizeof(reply));
    check(n == (ssize_t)sizeof(reply), "bad magic still gets a reply");
    check(reply[4] != 0, "bad magic fails closed");
    close(fd);

    vsm_key_helper_stop();
    check(vsm_key_helper_listening() == 0, "helper stops");
    check(vsm_key_helper_port() == 0, "stopped helper hides port");

    if (g_fail) {
        return 1;
    }
    printf("all key helper tests passed\n");
    return 0;
}
