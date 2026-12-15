#include "velocity_savemgr/key_helper.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define KEY_HELPER_MAGIC "VLCY"
#define KEY_HELPER_VERSION 1
#define KEY_HELPER_REQUEST 37
#define KEY_HELPER_REPLY 45
#define KEY_HELPER_FAIL 1
#define KEY_HELPER_BAD 2

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;
static int g_started;
static volatile int g_stop;
static int g_listen_fd = -1;
static unsigned g_port;
static int g_listening;
static int g_derive_ready;
static vsm_key_derive_fn g_derive;

static int local_peer(const struct sockaddr_in *peer) {
    uint32_t ip;
    if (!peer || peer->sin_family != AF_INET) {
        return 0;
    }
    ip = ntohl(peer->sin_addr.s_addr);
    if ((ip & 0xff000000u) == 0x7f000000u) {
        return 1;
    }
    if ((ip & 0xff000000u) == 0x0a000000u) {
        return 1;
    }
    if ((ip & 0xfff00000u) == 0xac100000u) {
        return 1;
    }
    if ((ip & 0xffff0000u) == 0xc0a80000u) {
        return 1;
    }
    if ((ip & 0xffff0000u) == 0xa9fe0000u) {
        return 1;
    }
    return 0;
}

static int read_full(int fd, uint8_t *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        ssize_t n = read(fd, buf + done, size - done);
        if (n <= 0) {
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int write_full(int fd, const uint8_t *buf, size_t size) {
    size_t done = 0;
    while (done < size) {
        ssize_t n = write(fd, buf + done, size - done);
        if (n <= 0) {
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static void reply_fail(int fd, uint8_t status) {
    uint8_t reply[KEY_HELPER_REPLY];
    memset(reply, 0, sizeof(reply));
    memcpy(reply, KEY_HELPER_MAGIC, 4);
    reply[4] = status;
    (void)write_full(fd, reply, sizeof(reply));
}

static void handle_client(int fd) {
    uint8_t request[KEY_HELPER_REQUEST];
    uint8_t keys[VSM_KEY_HELPER_KEYS];
    uint8_t reply[KEY_HELPER_REPLY];
    char why[96];
    vsm_key_derive_fn derive;
    int rc;

    if (read_full(fd, request, sizeof(request)) != 0) {
        return;
    }
    if (memcmp(request, KEY_HELPER_MAGIC, 4) != 0 || request[4] != KEY_HELPER_VERSION) {
        reply_fail(fd, KEY_HELPER_BAD);
        return;
    }

    pthread_mutex_lock(&g_mu);
    derive = g_derive;
    pthread_mutex_unlock(&g_mu);
    if (!derive) {
        reply_fail(fd, KEY_HELPER_FAIL);
        return;
    }

    memset(keys, 0, sizeof(keys));
    why[0] = '\0';
    rc = derive(request + 5, request + 21, keys, why, sizeof(why));
    if (rc != 0) {
        memset(keys, 0, sizeof(keys));
        reply_fail(fd, KEY_HELPER_FAIL);
        return;
    }

    memset(reply, 0, sizeof(reply));
    memcpy(reply, KEY_HELPER_MAGIC, 4);
    reply[4] = 0;
    memcpy(reply + 5, keys, sizeof(keys));
    (void)write_full(fd, reply, sizeof(reply));
    memset(keys, 0, sizeof(keys));
    memset(reply, 0, sizeof(reply));
}

static void *helper_thread(void *arg) {
    (void)arg;
    while (!g_stop) {
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof(peer);
        int client;
        struct timeval timeout;
        fd_set fds;
        int ready;

        if (g_listen_fd < 0) {
            break;
        }
        FD_ZERO(&fds);
        FD_SET(g_listen_fd, &fds);
        timeout.tv_sec = 0;
        timeout.tv_usec = 200000;
        ready = select(g_listen_fd + 1, &fds, NULL, NULL, &timeout);
        if (ready <= 0) {
            continue;
        }
        memset(&peer, 0, sizeof(peer));
        client = accept(g_listen_fd, (struct sockaddr *)&peer, &peer_len);
        if (client < 0) {
            continue;
        }
        if (!local_peer(&peer)) {
            close(client);
            continue;
        }
        handle_client(client);
        close(client);
    }
    return NULL;
}

#ifndef VELOCITY_PLATFORM_PS5_BUILD
int vsm_console_derive_keys(const uint8_t client[16], const uint8_t server[16],
                            uint8_t keys[VSM_KEY_HELPER_KEYS], char *why, size_t why_sz) {
    (void)client;
    (void)server;
    if (keys) {
        memset(keys, 0, VSM_KEY_HELPER_KEYS);
    }
    if (why && why_sz) {
        snprintf(why, why_sz, "host preview cannot derive console session keys");
    }
    return -1;
}
#endif

static int probe_derive(void) {
    uint8_t client[16];
    uint8_t server[16];
    uint8_t keys[VSM_KEY_HELPER_KEYS];
    char why[96];
    int rc;
    memset(client, 0, sizeof(client));
    memset(server, 0, sizeof(server));
    memset(keys, 0, sizeof(keys));
    why[0] = '\0';
    if (!g_derive) {
        return 0;
    }
    /*
     * A zero probe only checks that the console derivation call is reachable.
     * The helper still derives each real pairing request on its own.
     */
    rc = g_derive(client, server, keys, why, sizeof(why));
    memset(keys, 0, sizeof(keys));
    return rc == 0;
}

int vsm_key_helper_start_on(unsigned port, vsm_key_derive_fn derive) {
    int fd;
    int yes = 1;
    struct sockaddr_in addr;

    if (port == 0 || port > 65535u || !derive) {
        return -1;
    }
    vsm_key_helper_stop();

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(fd, 4) != 0) {
        close(fd);
        return -1;
    }

    pthread_mutex_lock(&g_mu);
    g_listen_fd = fd;
    g_port = port;
    g_derive = derive;
    g_stop = 0;
    g_listening = 1;
    g_derive_ready = 0;
    pthread_mutex_unlock(&g_mu);

    if (pthread_create(&g_thread, NULL, helper_thread, NULL) != 0) {
        close(fd);
        pthread_mutex_lock(&g_mu);
        g_listen_fd = -1;
        g_listening = 0;
        g_derive = NULL;
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    g_started = 1;
    g_derive_ready = probe_derive();
    return 0;
}

int vsm_key_helper_start(void) {
    return vsm_key_helper_start_on(VSM_KEY_HELPER_PORT, vsm_console_derive_keys);
}

void vsm_key_helper_stop(void) {
    int fd;
    if (!g_started && g_listen_fd < 0) {
        return;
    }
    g_stop = 1;
    pthread_mutex_lock(&g_mu);
    fd = g_listen_fd;
    g_listen_fd = -1;
    pthread_mutex_unlock(&g_mu);
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
    if (g_started) {
        pthread_join(g_thread, NULL);
        g_started = 0;
    }
    pthread_mutex_lock(&g_mu);
    g_listening = 0;
    g_derive_ready = 0;
    g_port = 0;
    g_derive = NULL;
    pthread_mutex_unlock(&g_mu);
}

int vsm_key_helper_listening(void) {
    return g_listening;
}

int vsm_key_helper_derive_ready(void) {
    return g_derive_ready;
}

unsigned vsm_key_helper_port(void) {
    return g_listening ? g_port : 0;
}
