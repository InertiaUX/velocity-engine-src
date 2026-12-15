#include "velocity/worker.h"
#include "velocity/job.h"
#include "velocity/job_io.h"
#include "velocity/runner.h"
#include "velocity/version.h"
#include "velocity/log.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define WORKER_REQ_MAX (1024 * 1024)
#define WORKER_HDR_MAX 8192

static int str_ieq_prefix(const char *s, const char *prefix) {
    if (!s || !prefix) return 0;
    while (*prefix) {
        unsigned char a = (unsigned char)*s++;
        unsigned char b = (unsigned char)*prefix++;
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static const char *header_value(const char *headers, const char *name) {
    const char *line = headers;
    size_t nlen = strlen(name);
    while (line && *line) {
        if (str_ieq_prefix(line, name) && line[nlen] == ':') {
            const char *v = line + nlen + 1;
            while (*v == ' ' || *v == '\t') v++;
            return v;
        }
        line = strstr(line, "\r\n");
        if (!line) break;
        line += 2;
    }
    return NULL;
}

static int content_length(const char *headers) {
    const char *v = header_value(headers, "Content-Length");
    if (!v) return 0;
    long n = strtol(v, NULL, 10);
    if (n < 0 || n > WORKER_REQ_MAX) return -1;
    return (int)n;
}

static int token_ok(const v_worker_listen *spec, const char *headers) {
    if (!spec->token[0]) return 1;
    const char *v = header_value(headers, "Authorization");
    if (!v) return 0;
    if (!str_ieq_prefix(v, "Bearer ")) return 0;
    const char *got = v + 7;
    size_t n = strcspn(got, "\r\n");
    return n == strlen(spec->token) && strncmp(got, spec->token, n) == 0;
}

static void send_response(int fd, int status, const char *reason, const char *body) {
    char hdr[256];
    size_t blen = body ? strlen(body) : 0;
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     status, reason, blen);
    if (n > 0) {
        (void)send(fd, hdr, (size_t)n, 0);
    }
    if (body && blen) (void)send(fd, body, blen, 0);
}

static void capabilities_json(v_registry *registry, char *out, size_t out_sz) {
    size_t used = 0;
    int n = snprintf(out, out_sz, "{\"worker_version\":\"%s\",\"job_contract\":\"%s\",\"platforms\":[",
                     VELOCITY_VERSION, VELOCITY_JOB_CONTRACT_VERSION);
    if (n < 0) { out[0] = '\0'; return; }
    used = (size_t)n;
    for (size_t i = 0; i < registry->count && used + 8 < out_sz; ++i) {
        v_adapter *a = registry->items[i];
        n = snprintf(out + used, out_sz - used, "%s{\"name\":\"%s\",\"ops\":[",
                     i ? "," : "", a->name);
        if (n < 0) break;
        used += (size_t)n;
        v_op_list ops = a->list_ops(a);
        for (size_t j = 0; j < ops.count && used + 8 < out_sz; ++j) {
            n = snprintf(out + used, out_sz - used,
                         "%s{\"name\":\"%s\",\"implemented\":%s}",
                         j ? "," : "", ops.items[j].name,
                         ops.items[j].implemented ? "true" : "false");
            if (n < 0) break;
            used += (size_t)n;
        }
        n = snprintf(out + used, out_sz - used, "]}");
        if (n < 0) break;
        used += (size_t)n;
    }
    snprintf(out + used, out_sz - used, "]}");
}

static int read_request(int fd, char *buf, size_t cap, size_t *out_len) {
    size_t got = 0;
    while (got + 1 < cap) {
        ssize_t n = recv(fd, buf + got, cap - 1 - got, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) break;
        got += (size_t)n;
        buf[got] = '\0';
        char *split = strstr(buf, "\r\n\r\n");
        if (!split) {
            if (got >= WORKER_HDR_MAX) return -1;
            continue;
        }
        int need = content_length(buf);
        if (need < 0) return -1;
        size_t have = got - (size_t)(split + 4 - buf);
        if ((int)have >= need) {
            *out_len = got;
            return 0;
        }
    }
    buf[got] = '\0';
    *out_len = got;
    return strstr(buf, "\r\n\r\n") ? 0 : -1;
}

static void handle_client(int fd, const v_worker_listen *spec, v_registry *registry,
                          const v_config *cfg) {
    char *buf = (char *)malloc(WORKER_REQ_MAX + 1);
    if (!buf) {
        send_response(fd, 500, "Internal Server Error", "{\"error\":\"out of memory\"}");
        return;
    }
    size_t len = 0;
    if (read_request(fd, buf, WORKER_REQ_MAX + 1, &len) != 0) {
        send_response(fd, 400, "Bad Request", "{\"error\":\"invalid HTTP request\"}");
        free(buf);
        return;
    }
    char method[8] = {0};
    char path[128] = {0};
    if (sscanf(buf, "%7s %127s", method, path) != 2) {
        send_response(fd, 400, "Bad Request", "{\"error\":\"invalid request line\"}");
        free(buf);
        return;
    }
    if (!token_ok(spec, buf) && strcmp(path, "/v1/health") != 0) {
        send_response(fd, 401, "Unauthorized", "{\"error\":\"missing or invalid worker token\"}");
        free(buf);
        return;
    }

    if (strcmp(method, "GET") == 0 && strcmp(path, "/v1/health") == 0) {
        char body[256];
        snprintf(body, sizeof(body),
                 "{\"ok\":true,\"worker_version\":\"%s\",\"job_contract\":\"%s\"}",
                 VELOCITY_VERSION, VELOCITY_JOB_CONTRACT_VERSION);
        send_response(fd, 200, "OK", body);
        free(buf);
        return;
    }
    if (strcmp(method, "GET") == 0 && strcmp(path, "/v1/capabilities") == 0) {
        char body[4096];
        capabilities_json(registry, body, sizeof(body));
        send_response(fd, 200, "OK", body);
        free(buf);
        return;
    }
    if (strcmp(method, "POST") == 0 && strcmp(path, "/v1/jobs") == 0) {
        char *split = strstr(buf, "\r\n\r\n");
        const char *body = split ? split + 4 : "";
        v_job job;
        char parse_err[256];
        v_error err = v_job_from_json(body, strlen(body), &job, parse_err, sizeof(parse_err));
        if (err.code != VERR_OK) {
            send_response(fd, 400, "Bad Request", "{\"error\":\"invalid job JSON\"}");
            free(buf);
            return;
        }
        v_runner runner = { registry, cfg };
        err = v_runner_run(&runner, &job);
        char result_path[640];
        snprintf(result_path, sizeof(result_path), "%s/worker-last-result.json", cfg->work_dir);
        FILE *mem = fopen(result_path, "wb+");
        if (!mem) {
            send_response(fd, 500, "Internal Server Error", "{\"error\":\"result buffer failed\"}");
            free(buf);
            return;
        }
        v_job_to_json(mem, &job);
        if (fflush(mem) != 0) {
            fclose(mem);
            send_response(fd, 500, "Internal Server Error", "{\"error\":\"result buffer failed\"}");
            free(buf);
            return;
        }
        long sz = ftell(mem);
        if (sz < 0) sz = 0;
        rewind(mem);
        char *json = (char *)malloc((size_t)sz + 1);
        if (!json) {
            fclose(mem);
            send_response(fd, 500, "Internal Server Error", "{\"error\":\"result buffer failed\"}");
            free(buf);
            return;
        }
        size_t got = fread(json, 1, (size_t)sz, mem);
        json[got] = '\0';
        fclose(mem);
        send_response(fd, err.code == VERR_OK ? 200 : 409, err.code == VERR_OK ? "OK" : "Conflict", json);
        free(json);
        free(buf);
        return;
    }
    send_response(fd, 404, "Not Found", "{\"error\":\"unknown worker route\"}");
    free(buf);
}

void v_worker_listen_defaults(v_worker_listen *spec, int console_runtime) {
    if (!spec) return;
    memset(spec, 0, sizeof(*spec));
    snprintf(spec->bind_addr, sizeof(spec->bind_addr), "%s",
             console_runtime ? "0.0.0.0" : "127.0.0.1");
    spec->port = 8090;
    const char *bind = getenv("VELOCITY_WORKER_BIND");
    const char *port = getenv("VELOCITY_WORKER_PORT");
    const char *token = getenv("VELOCITY_WORKER_TOKEN");
    if (bind && bind[0]) snprintf(spec->bind_addr, sizeof(spec->bind_addr), "%s", bind);
    if (port && port[0]) {
        long n = strtol(port, NULL, 10);
        if (n > 0 && n < 65536) spec->port = (unsigned short)n;
    }
    if (token && token[0]) snprintf(spec->token, sizeof(spec->token), "%s", token);
}

int v_worker_serve(const v_worker_listen *spec, v_registry *registry, const v_config *cfg) {
    if (!spec || !registry || !cfg) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(spec->port);
    if (inet_pton(AF_INET, spec->bind_addr, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 8) != 0) {
        close(fd);
        return -1;
    }
    if (mkdir(cfg->work_dir, 0700) != 0 && errno != EEXIST) {
        close(fd);
        return -1;
    }
    if (mkdir(cfg->output_dir, 0700) != 0 && errno != EEXIST) {
        close(fd);
        return -1;
    }
    VLOGI("worker", "listen", "", "worker HTTP server started");
    for (;;) {
        int client = accept(fd, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        handle_client(client, spec, registry, cfg);
        close(client);
    }
}
