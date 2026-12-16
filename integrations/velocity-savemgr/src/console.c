#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/app.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/identity.h"
#include "velocity_savemgr/http.h"
#include "velocity_savemgr/key_helper.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/update_notice.h"
#include "velocity_savemgr/version.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static char g_instance[17];

const char *vsm_manager_build_id(void) {
    return VELOCITY_SAVEMGR_BUILD_ID;
}

void vsm_manager_identity_reset(void) {
    g_instance[0] = '\0';
}

const char *vsm_manager_instance_id(void) {
    unsigned char raw[8];
    int fd;
    size_t i;
    if (g_instance[0]) {
        return g_instance;
    }
    fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        if (read(fd, raw, sizeof(raw)) != (ssize_t)sizeof(raw)) {
            raw[0] = 0;
        }
        close(fd);
    } else {
        memset(raw, 0, sizeof(raw));
    }
    if (raw[0] == 0 && raw[1] == 0 && raw[2] == 0 && raw[3] == 0) {
        unsigned seed = (unsigned)time(NULL) ^ (unsigned)getpid();
        for (i = 0; i < sizeof(raw); i++) {
            seed = seed * 1664525u + 1013904223u;
            raw[i] = (unsigned char)(seed >> 24);
        }
    }
    for (i = 0; i < sizeof(raw); i++) {
        snprintf(g_instance + i * 2, 3, "%02x", raw[i]);
    }
    return g_instance;
}

#ifdef VELOCITY_PLATFORM_PS5_BUILD
typedef struct {
    char unused[45];
    char message[3075];
} vsm_notify_request;

int sceKernelSendNotificationRequest(int unused, vsm_notify_request *req, size_t size, int flags);
#endif

void vsm_console_notify(const char *message) {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    vsm_notify_request req;
    memset(&req, 0, sizeof(req));
    if (message && message[0]) {
        strncpy(req.message, message, sizeof(req.message) - 1);
        req.message[sizeof(req.message) - 1] = '\0';
    }
    (void)sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
#else
    (void)message;
#endif
}

static void console_notify(const char *message) {
    vsm_console_notify(message);
}

static int ensure_dir(const char *path) {
    if (!path || !path[0]) {
        return -1;
    }
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static void json_escape_write(FILE *out, const char *text) {
    fputc('"', out);
    if (text) {
        for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
            if (*p == '"' || *p == '\\') {
                fputc('\\', out);
                fputc((char)*p, out);
            } else if (*p < 0x20) {
                fprintf(out, "\\u%04x", *p);
            } else {
                fputc((char)*p, out);
            }
        }
    }
    fputc('"', out);
}

void vsm_manager_log(const char *line) {
    FILE *out;
    if (!vsm_process_is_console() || !line || !line[0]) {
        return;
    }
    out = fopen("/data/velocity/manager.log", "ab");
    if (!out) {
        return;
    }
    fprintf(out, "%s\n", line);
    fclose(out);
}

void vsm_manager_status(const char *state, const char *detail) {
    FILE *out;
    if (!vsm_process_is_console()) {
        return;
    }
    out = fopen("/data/velocity/status.json", "wb");
    if (!out) {
        return;
    }
    fprintf(out, "{\n");
    fprintf(out, "  \"schema\": \"velocity.payload.v1\",\n");
    fprintf(out, "  \"runtime\": \"ps5-payload\",\n");
    fprintf(out, "  \"state\": ");
    json_escape_write(out, state ? state : "");
    fprintf(out, ",\n  \"detail\": ");
    json_escape_write(out, detail ? detail : "");
    fprintf(out, ",\n  \"manager_port\": %u,\n", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
    fprintf(out, "  \"worker_http\": false,\n");
    fprintf(out, "  \"hardware_verified\": false,\n");
    fprintf(out, "  \"console_load_verified\": false,\n");
    fprintf(out, "  \"instance_id\": ");
    json_escape_write(out, vsm_manager_instance_id());
    fprintf(out, ",\n  \"build_id\": ");
    json_escape_write(out, vsm_manager_build_id());
    fprintf(out, "\n");
    fprintf(out, "}\n");
    fclose(out);
}

static void crash_write(int sig) {
    static const char prefix[] = "signal ";
    char digits[8];
    int fd;
    int n = 0;
    int value = sig;
    int i;

    fd = open("/data/velocity/crash.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) {
        return;
    }
    (void)write(fd, prefix, sizeof(prefix) - 1);
    if (value < 0) {
        value = 0;
    }
    if (value == 0) {
        digits[n++] = '0';
    } else {
        char tmp[8];
        int t = 0;
        while (value > 0 && t < (int)sizeof(tmp)) {
            tmp[t++] = (char)('0' + (value % 10));
            value /= 10;
        }
        for (i = t - 1; i >= 0; --i) {
            digits[n++] = tmp[i];
        }
    }
    digits[n++] = '\n';
    (void)write(fd, digits, (size_t)n);
    close(fd);
}

static void crash_handler(int sig) {
    crash_write(sig);
    signal(sig, SIG_DFL);
    raise(sig);
}

void vsm_manager_install_crash_handlers(void) {
    if (!vsm_process_is_console()) {
        return;
    }
    signal(SIGSEGV, crash_handler);
    signal(SIGBUS, crash_handler);
    signal(SIGABRT, crash_handler);
}

int vsm_detect_lan_ip(char *out, size_t out_sz) {
    int fd;
    struct sockaddr_in remote;
    struct sockaddr_in local;
    socklen_t len = sizeof(local);
    if (!out || out_sz < 8) {
        return -1;
    }
    snprintf(out, out_sz, "127.0.0.1");
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -1;
    }
    memset(&remote, 0, sizeof(remote));
    remote.sin_family = AF_INET;
    remote.sin_port = htons(53);
    if (inet_pton(AF_INET, "1.1.1.1", &remote.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&remote, sizeof(remote)) != 0 ||
        getsockname(fd, (struct sockaddr *)&local, &len) != 0) {
        close(fd);
        return -1;
    }
    close(fd);
    if (!inet_ntop(AF_INET, &local.sin_addr, out, (socklen_t)out_sz)) {
        return -1;
    }
    return 0;
}

typedef struct {
    vsm_app *app;
    int rc;
} vsm_serve_job;

static void *serve_thread(void *arg) {
    vsm_serve_job *job = (vsm_serve_job *)arg;
    job->rc = vsm_http_serve(job->app, "0.0.0.0", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
    return NULL;
}

static int port_answers(const char *host, unsigned port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    int ok;
    if (fd < 0) {
        return 0;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        close(fd);
        return 0;
    }
    ok = connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0;
    close(fd);
    return ok;
}

/* One short HTTP exchange on the given port. Returns the HTTP status code, or
 * -1 when the port does not answer. body receives the response body. */
static int http_once(const char *host, unsigned port, const char *request, char *body, size_t body_sz) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    struct timeval tv;
    size_t sent = 0;
    size_t got = 0;
    char reply[4096];
    int status = -1;
    if (fd < 0) {
        return -1;
    }
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    while (request[sent]) {
        ssize_t n = send(fd, request + sent, strlen(request) - sent, 0);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }
    while (got + 1 < sizeof(reply)) {
        ssize_t n = recv(fd, reply + got, sizeof(reply) - 1 - got, 0);
        if (n <= 0) {
            break;
        }
        got += (size_t)n;
    }
    close(fd);
    reply[got] = '\0';
    if (strncmp(reply, "HTTP/1.1 ", 9) == 0) {
        status = atoi(reply + 9);
    }
    if (body && body_sz) {
        const char *start = strstr(reply, "\r\n\r\n");
        snprintf(body, body_sz, "%s", start ? start + 4 : "");
    }
    return status;
}

const char *vsm_manager_takeover_message(int rc) {
    switch (rc) {
    case -1:
        return "the manager port is held by another program";
    case -2:
        return "running Velocity manager is busy or cannot stop";
    case -3:
        return "running Velocity manager did not release the port";
    default:
        return "manager takeover finished";
    }
}

int vsm_manager_takeover(const char *host, unsigned port) {
    char body[2048];
    int status;
    int i;
    if (!port_answers(host, port)) {
        return 0;
    }
    status = http_once(host, port, "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n",
                       body, sizeof(body));
    if (status != 200 || strstr(body, "\"product\":\"velocity-savemgr\"") == NULL) {
        return -1;
    }
    status = http_once(host, port,
                       "POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                       "X-Velocity-Confirm: shutdown\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                       body, sizeof(body));
    if (status != 200) {
        return -2;
    }
    for (i = 0; i < 50; i++) {
        if (!port_answers(host, port)) {
            return 0;
        }
        usleep(100000);
    }
    return -3;
}

int vsm_console_run(void) {
    vsm_adapter *adapter = vsm_ps5_adapter();
    vsm_app app;
    char err[160];
    char ip[64];
    char toast[256];
    pthread_t thread;
    pthread_attr_t attr;
    vsm_serve_job job;
    int rc;

    vsm_manager_install_crash_handlers();
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    vsm_set_account_lookup(vsm_console_account_lookup);
#endif
    {
        int takeover = vsm_manager_takeover("127.0.0.1", VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
        if (takeover != 0) {
            char toast[160];
            vsm_manager_log(vsm_manager_takeover_message(takeover));
            snprintf(toast, sizeof(toast), "Velocity: %s", vsm_manager_takeover_message(takeover));
            console_notify(toast);
            return 2;
        }
    }
    if (ensure_dir("/data/velocity") != 0 || ensure_dir("/data/save_files") != 0 ||
        ensure_dir("/data/mount_sd") != 0) {
        console_notify("Velocity: cannot create manager data folders");
        return 2;
    }
    vsm_manager_log("manager starting");
    if (adapter->load(adapter, "", err, sizeof(err)) != 0) {
        console_notify("Velocity: manager catalog failed");
        vsm_manager_log("manager catalog failed");
        vsm_manager_status("stopped", "manager catalog failed");
        return 2;
    }
    if (vsm_app_init(&app, adapter, "/data/velocity/ui") != 0) {
        console_notify("Velocity: manager start failed");
        vsm_manager_log("manager start failed");
        vsm_manager_status("stopped", "manager start failed");
        return 2;
    }
    if (vsm_detect_lan_ip(ip, sizeof(ip)) != 0) {
        snprintf(ip, sizeof(ip), "ps5-ip");
    }
    snprintf(toast, sizeof(toast), "Open http://%s:%u on your computer", ip,
             VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
    console_notify(toast);
    printf("Velocity manager %s\n", VELOCITY_SAVEMGR_VERSION);
    printf("Open http://%s:%u on your computer\n", ip, VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT);
    printf("Hardware verified: no\n");
    fflush(stdout);

    job.app = &app;
    job.rc = -1;
    if (pthread_attr_init(&attr) != 0 || pthread_attr_setstacksize(&attr, 2u * 1024u * 1024u) != 0) {
        vsm_manager_log("manager thread stack could not be set");
        vsm_manager_status("stopped", "manager thread stack could not be set");
        console_notify("Velocity: manager stopped");
        return 2;
    }
    if (pthread_create(&thread, &attr, serve_thread, &job) != 0) {
        pthread_attr_destroy(&attr);
        vsm_manager_log("manager thread failed");
        vsm_manager_status("stopped", "manager thread failed");
        console_notify("Velocity: manager listen failed");
        return 2;
    }
    pthread_attr_destroy(&attr);
    vsm_update_notice_start();
    if (vsm_key_helper_start() != 0) {
        vsm_manager_log("key helper listen failed");
    } else {
        vsm_manager_log("key helper listening");
    }
    pthread_join(thread, NULL);
    vsm_key_helper_stop();
    rc = job.rc;
    if (rc == 0 && app.stop_requested) {
        vsm_manager_status("stopped", "manager stopped by request");
        vsm_manager_log("manager stopped by request");
        console_notify("Velocity: manager stopped");
        return 0;
    }
    vsm_manager_status("stopped", rc == 0 ? "manager HTTP server stopped" : "manager listen failed");
    vsm_manager_log(rc == 0 ? "manager stopped" : "manager listen failed");
    console_notify(rc == 0 ? "Velocity: manager stopped" : "Velocity: manager listen failed");
    return rc == 0 ? 0 : 2;
}
