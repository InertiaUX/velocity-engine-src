#include "velocity_savemgr/discovery.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/version.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static vsm_app *g_app;
static unsigned g_http_port;
static int g_lan_announce;
static volatile int g_started;

static const char *beacon_product(const vsm_app *app) {
    if (app && app->adapter && app->adapter->environment &&
        strcmp(app->adapter->environment, "ps5-unverified") == 0) {
        return "velocity-engine";
    }
    return VELOCITY_SAVEMGR_PRODUCT;
}

static const char *beacon_payload(const vsm_app *app) {
    if (app && app->adapter && app->adapter->environment &&
        strcmp(app->adapter->environment, "ps5-unverified") == 0) {
        return "velocity-engine";
    }
    return "host-preview";
}

int vsm_discovery_format_beacon(const vsm_app *app, unsigned http_port, char *out, size_t out_sz) {
    const char *environment = "unknown";
    int n;
    if (!app || !out || out_sz < 64) {
        return -1;
    }
    if (app->adapter && app->adapter->environment) {
        environment = app->adapter->environment;
    }
    n = snprintf(out, out_sz,
                 "{\"product\":\"%s\",\"service\":\"%s\",\"payload\":\"%s\","
                 "\"version\":\"%s\",\"contract\":\"%s\",\"environment\":\"%s\","
                 "\"http_port\":%u,\"discovery_port\":%u,\"hardware_verified\":false}",
                 beacon_product(app), VELOCITY_SAVEMGR_PRODUCT, beacon_payload(app),
                 VELOCITY_SAVEMGR_VERSION, VELOCITY_SAVEMGR_CONTRACT, environment, http_port,
                 (unsigned)VSM_DISCOVERY_PORT);
    if (n < 0 || (size_t)n >= out_sz) {
        return -1;
    }
    return 0;
}

static void send_beacon(int fd, const struct sockaddr_in *dest, const char *beacon, size_t beacon_len) {
    (void)sendto(fd, beacon, beacon_len, 0, (const struct sockaddr *)dest, sizeof(*dest));
}

static void fill_dest(struct sockaddr_in *dest, const char *ip) {
    memset(dest, 0, sizeof(*dest));
    dest->sin_family = AF_INET;
    dest->sin_port = htons((uint16_t)VSM_DISCOVERY_PORT);
    if (inet_pton(AF_INET, ip, &dest->sin_addr) != 1) {
        dest->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
}

static void subnet_broadcast(const char *ip, char *out, size_t out_sz) {
    unsigned a = 0;
    unsigned b = 0;
    unsigned c = 0;
    unsigned d = 0;
    out[0] = '\0';
    if (!ip || sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
        return;
    }
    if (a > 255 || b > 255 || c > 255 || d > 255) {
        return;
    }
    if (a == 127) {
        return;
    }
    snprintf(out, out_sz, "%u.%u.%u.255", a, b, c);
}

static void *announce_thread(void *arg) {
    int fd;
    int yes = 1;
    char beacon[384];
    char lan_ip[64];
    char subnet[32];
    struct sockaddr_in loopback;
    struct sockaddr_in broadcast;
    struct sockaddr_in subnet_dest;
    (void)arg;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return NULL;
    }
    (void)setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    fill_dest(&loopback, "127.0.0.1");
    fill_dest(&broadcast, "255.255.255.255");

    for (;;) {
        size_t beacon_len;
        if (!g_app || vsm_discovery_format_beacon(g_app, g_http_port, beacon, sizeof(beacon)) != 0) {
            sleep(VSM_DISCOVERY_INTERVAL_SEC);
            continue;
        }
        beacon_len = strlen(beacon);
        send_beacon(fd, &loopback, beacon, beacon_len);
        if (g_lan_announce) {
            send_beacon(fd, &broadcast, beacon, beacon_len);
            if (vsm_detect_lan_ip(lan_ip, sizeof(lan_ip)) == 0) {
                subnet_broadcast(lan_ip, subnet, sizeof(subnet));
                if (subnet[0]) {
                    fill_dest(&subnet_dest, subnet);
                    send_beacon(fd, &subnet_dest, beacon, beacon_len);
                }
            }
        }
        sleep(VSM_DISCOVERY_INTERVAL_SEC);
    }
}

static int bind_is_loopback(const char *bind_addr) {
    return bind_addr && (strcmp(bind_addr, "127.0.0.1") == 0 || strcmp(bind_addr, "localhost") == 0);
}

int vsm_discovery_start(vsm_app *app, const char *bind_addr, unsigned http_port) {
    pthread_t thread;
    if (!app) {
        return -1;
    }
    if (g_started) {
        return 0;
    }
    g_app = app;
    g_http_port = http_port ? http_port : VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT;
    g_lan_announce = bind_is_loopback(bind_addr) ? 0 : 1;
    if (pthread_create(&thread, NULL, announce_thread, NULL) != 0) {
        return -1;
    }
    pthread_detach(thread);
    g_started = 1;
    return 0;
}

void vsm_discovery_reset(void) {
    g_started = 0;
}
