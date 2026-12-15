#include "velocity_savemgr/console.h"
#include "velocity_savemgr/discovery.h"
#include "velocity_savemgr/http.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/session.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define VSM_SEND_FLAGS MSG_NOSIGNAL
#else
#define VSM_SEND_FLAGS 0
#endif

#define VSM_CLIENT_TIMEOUT_SEC 10

static void parse_fail(vsm_parse_result *parse, int status, vsm_error_code code, const char *message) {
    parse->status = status;
    parse->code = code;
    snprintf(parse->message, sizeof(parse->message), "%s", message);
}

static const char *find_header_end(const char *raw, size_t raw_len) {
    size_t i;
    if (!raw || raw_len < 4) {
        return NULL;
    }
    for (i = 0; i + 3 < raw_len; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            return raw + i;
        }
    }
    return NULL;
}

int vsm_http_parse(const char *raw, size_t raw_len, vsm_request *req, vsm_parse_result *parse) {
    const char *header_end;
    const char *line_end;
    const char *path_start;
    const char *path_end;
    const char *query;
    size_t header_len;
    const char *auth;
    const char *cl;
    long content_length = 0;
    memset(req, 0, sizeof(*req));
    memset(parse, 0, sizeof(*parse));
    parse->status = 200;
    parse->code = VSM_OK;

    if (!raw || raw_len == 0) {
        parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request is empty.");
        return -1;
    }
    if (raw_len > (size_t)VSM_MAX_UPLOAD + 16384u) {
        parse_fail(parse, 413, VSM_PAYLOAD_TOO_LARGE, "Request is too large.");
        return -1;
    }
    header_end = find_header_end(raw, raw_len);
    if (!header_end) {
        if (raw_len > VSM_MAX_REQUEST) {
            parse_fail(parse, 413, VSM_PAYLOAD_TOO_LARGE, "Request is too large.");
        } else {
            parse_fail(parse, 400, VSM_INVALID_REQUEST, "Headers are incomplete.");
        }
        return -1;
    }
    header_len = (size_t)(header_end - raw);
    line_end = strstr(raw, "\r\n");
    if (!line_end || line_end > header_end) {
        parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request line is invalid.");
        return -1;
    }
    if (strncmp(raw, "GET ", 4) == 0) {
        snprintf(req->method, sizeof(req->method), "GET");
        path_start = raw + 4;
    } else if (strncmp(raw, "POST ", 5) == 0) {
        snprintf(req->method, sizeof(req->method), "POST");
        path_start = raw + 5;
    } else {
        parse_fail(parse, 405, VSM_METHOD_NOT_ALLOWED, "Only GET and POST are accepted.");
        return -1;
    }
    path_end = strchr(path_start, ' ');
    if (!path_end || path_end > line_end) {
        parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request path is invalid.");
        return -1;
    }
    query = memchr(path_start, '?', (size_t)(path_end - path_start));
    if (query) {
        size_t path_len = (size_t)(query - path_start);
        size_t query_len = (size_t)(path_end - query - 1);
        if (path_len >= sizeof(req->path) || query_len >= sizeof(req->query)) {
            parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request path is too long.");
            return -1;
        }
        memcpy(req->path, path_start, path_len);
        req->path[path_len] = '\0';
        memcpy(req->query, query + 1, query_len);
        req->query[query_len] = '\0';
    } else {
        size_t path_len = (size_t)(path_end - path_start);
        if (path_len >= sizeof(req->path)) {
            parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request path is too long.");
            return -1;
        }
        memcpy(req->path, path_start, path_len);
        req->path[path_len] = '\0';
    }

    auth = strstr(raw, "\r\nAuthorization:");
    if (!auth) {
        auth = strstr(raw, "\r\nauthorization:");
    }
    if (auth && auth < header_end) {
        const char *value = auth + 16;
        const char *end;
        while (*value == ' ') {
            value++;
        }
        end = strstr(value, "\r\n");
        if (end && (size_t)(end - value) < sizeof(req->authorization)) {
            memcpy(req->authorization, value, (size_t)(end - value));
            req->authorization[end - value] = '\0';
        }
    }
    {
        const char *name = strstr(raw, "\r\nX-Velocity-Confirm:");
        if (!name) {
            name = strstr(raw, "\r\nx-velocity-confirm:");
        }
        if (name && name < header_end) {
            const char *value = name + 21;
            const char *end;
            while (*value == ' ') {
                value++;
            }
            end = strstr(value, "\r\n");
            if (end && (size_t)(end - value) < sizeof(req->confirm)) {
                memcpy(req->confirm, value, (size_t)(end - value));
                req->confirm[end - value] = '\0';
            }
        }
    }
    {
        const char *name = strstr(raw, "\r\nX-Filename:");
        if (!name) {
            name = strstr(raw, "\r\nx-filename:");
        }
        if (name && name < header_end) {
            const char *value = name + 13;
            const char *end;
            while (*value == ' ') {
                value++;
            }
            end = strstr(value, "\r\n");
            if (end && (size_t)(end - value) < sizeof(req->filename)) {
                memcpy(req->filename, value, (size_t)(end - value));
                req->filename[end - value] = '\0';
            }
        }
    }
    {
        const char *name = strstr(raw, "\r\nX-Relative-Path:");
        if (!name) {
            name = strstr(raw, "\r\nx-relative-path:");
        }
        if (name && name < header_end) {
            const char *value = name + 18;
            const char *end;
            while (*value == ' ') {
                value++;
            }
            end = strstr(value, "\r\n");
            if (end && (size_t)(end - value) < sizeof(req->rel_path)) {
                memcpy(req->rel_path, value, (size_t)(end - value));
                req->rel_path[end - value] = '\0';
            }
        }
    }

    cl = strstr(raw, "\r\nContent-Length:");
    if (!cl) {
        cl = strstr(raw, "\r\ncontent-length:");
    }
    if (cl && cl < header_end) {
        content_length = strtol(cl + 17, NULL, 10);
        if (content_length < 0) {
            parse_fail(parse, 400, VSM_INVALID_REQUEST, "Content-Length is invalid.");
            return -1;
        }
    }
    if (header_len + 4 + (size_t)content_length > raw_len) {
        int large_ok = strcmp(req->path, "/v1/uploads") == 0 || strstr(req->path, "/files") != NULL;
        if (!(strcmp(req->method, "POST") == 0 && large_ok && (size_t)content_length > VSM_MAX_BODY &&
              header_len + 4 == raw_len)) {
            parse_fail(parse, 400, VSM_INVALID_REQUEST, "Request body is incomplete.");
            return -1;
        }
    }
    if (strcmp(req->path, "/v1/uploads") != 0 && strncmp(req->path, "/v1/saves/", 10) != 0 &&
        (raw_len > VSM_MAX_REQUEST || (size_t)content_length > VSM_MAX_BODY)) {
        parse_fail(parse, 413, VSM_PAYLOAD_TOO_LARGE, "Request body is too large.");
        return -1;
    }
    if ((size_t)content_length > VSM_MAX_BODY) {
        int large_ok = strcmp(req->path, "/v1/uploads") == 0 || strstr(req->path, "/files") != NULL;
        if (strcmp(req->method, "POST") != 0 || !large_ok || (size_t)content_length > VSM_MAX_UPLOAD) {
            parse_fail(parse, 413, VSM_PAYLOAD_TOO_LARGE, "Request body is too large.");
            return -1;
        }
        req->body[0] = '\0';
        req->body_len = (size_t)content_length;
        return 0;
    }
    memcpy(req->body, header_end + 4, (size_t)content_length);
    req->body[content_length] = '\0';
    req->body_len = (size_t)content_length;
    return 0;
}

static int write_all(int fd, const char *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, buf + sent, len - sent, VSM_SEND_FLAGS);
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

static void prepare_client(int client) {
    struct timeval tv;
    int yes = 1;
    tv.tv_sec = VSM_CLIENT_TIMEOUT_SEC;
    tv.tv_usec = 0;
    (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#ifdef SO_NOSIGPIPE
    (void)setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#else
    (void)yes;
#endif
}

static int accept_is_recoverable(int err) {
    return err == EINTR || err == ECONNABORTED || err == EAGAIN || err == EWOULDBLOCK || err == EMFILE ||
           err == ENFILE || err == ENOBUFS || err == ENOMEM;
}

static void send_response(int fd, const vsm_response *res) {
    char header[256];
    size_t len = res->file_path[0] ? res->file_len : res->body_len;
    int n = snprintf(header, sizeof(header),
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Connection: close\r\nCache-Control: no-store\r\n\r\n",
                     res->status, res->status == 200 ? "OK" : "Error", res->content_type, len);
    if (n > 0) {
        write_all(fd, header, (size_t)n);
        if (res->file_path[0]) {
            FILE *f = fopen(res->file_path, "rb");
            unsigned char buf[8192];
            size_t got;
            if (f) {
                while ((got = fread(buf, 1, sizeof(buf), f)) > 0) {
                    if (write_all(fd, (const char *)buf, got) != 0) {
                        break;
                    }
                }
                fclose(f);
            }
        } else {
            write_all(fd, res->body, res->body_len);
        }
    }
}

static int is_large_post(const char *buf) {
    return strstr(buf, "POST /v1/uploads ") != NULL || strstr(buf, "POST /v1/uploads?") != NULL ||
           (strstr(buf, "POST /v1/saves/") != NULL && strstr(buf, "/files") != NULL);
}

static int write_body_file(int client, const char *already, size_t already_len, size_t content_length,
                           const char *path) {
    FILE *f = fopen(path, "wb");
    size_t written = 0;
    if (!f) {
        return -1;
    }
    if (already_len > content_length) {
        already_len = content_length;
    }
    if (already_len && fwrite(already, 1, already_len, f) != already_len) {
        fclose(f);
        unlink(path);
        return -1;
    }
    written = already_len;
    while (written < content_length) {
        char buf[8192];
        size_t want = content_length - written;
        ssize_t n;
        if (want > sizeof(buf)) {
            want = sizeof(buf);
        }
        n = recv(client, buf, want, 0);
        if (n <= 0) {
            fclose(f);
            unlink(path);
            return -1;
        }
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
            fclose(f);
            unlink(path);
            return -1;
        }
        written += (size_t)n;
    }
    if (fclose(f) != 0) {
        unlink(path);
        return -1;
    }
    return 0;
}

int vsm_http_serve(vsm_app *app, const char *bind_addr, unsigned port) {
    int fd;
    int yes = 1;
    int rc = -1;
    struct sockaddr_in addr;
    char *raw = NULL;
    vsm_request *req = NULL;
    vsm_response *res = NULL;
    char detail[96];

    (void)signal(SIGPIPE, SIG_IGN);
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        vsm_manager_log("listen socket failed");
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        vsm_manager_log("bind address is invalid");
        close(fd);
        return -1;
    }
    /* A manager that just stopped may still be closing its socket. Retry for
     * about 3 seconds before giving up. */
    {
        int bound = 0;
        int attempt;
        for (attempt = 0; attempt < 16; attempt++) {
            if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
                bound = 1;
                break;
            }
            if (errno != EADDRINUSE) {
                break;
            }
            usleep(200000);
        }
        if (!bound || listen(fd, 16) < 0) {
            vsm_manager_log("bind or listen failed");
            close(fd);
            return -1;
        }
    }
    snprintf(detail, sizeof(detail), "manager HTTP server listening on %u", port);
    vsm_manager_log(detail);
    vsm_manager_status("listening", detail);
    app->http_port = port;
    (void)vsm_discovery_start(app, bind_addr, port);
    if (vsm_app_start_help(app) != 0) {
        vsm_manager_log("api help thread failed");
        close(fd);
        return -1;
    }
    raw = (char *)malloc(VSM_MAX_REQUEST + 1);
    req = (vsm_request *)malloc(sizeof(*req));
    res = (vsm_response *)malloc(sizeof(*res));
    if (!raw || !req || !res) {
        vsm_manager_log("request buffers could not be allocated");
        free(raw);
        free(req);
        free(res);
        close(fd);
        return -1;
    }
    for (;;) {
        fd_set rfds;
        struct timeval tv;
        int ready;
        int client;
        char *heap = NULL;
        size_t got = 0;
        size_t cap = VSM_MAX_REQUEST;
        vsm_parse_result parse;
        char upload_tmp[512];
        int streamed = 0;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        tv.tv_sec = 0;
        tv.tv_usec = 250000;
        if (app->stop_requested) {
            vsm_manager_log("manager stop requested");
            rc = 0;
            break;
        }
        ready = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (ready == 0) {
            vsm_app_idle(app);
            continue;
        }
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            vsm_manager_log("listen socket select failed");
            rc = -1;
            break;
        }
        client = accept(fd, NULL, NULL);
        if (client < 0) {
            int err = errno;
            if (accept_is_recoverable(err)) {
                if (err == EMFILE || err == ENFILE || err == ENOBUFS || err == ENOMEM) {
                    vsm_manager_log("accept paused for a resource limit");
                    usleep(50000);
                }
                continue;
            }
            vsm_manager_log("accept failed");
            rc = -1;
            break;
        }
        prepare_client(client);
        while (got < cap) {
            char *buf = heap ? heap : raw;
            ssize_t n = recv(client, buf + got, cap - got, 0);
            const char *header_end;
            long content_length = 0;
            const char *cl;
            int is_upload = 0;
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
            buf[got] = '\0';
            header_end = strstr(buf, "\r\n\r\n");
            if (!header_end) {
                continue;
            }
            is_upload = is_large_post(buf);
            cl = strstr(buf, "\r\nContent-Length:");
            if (!cl) {
                cl = strstr(buf, "\r\ncontent-length:");
            }
            if (cl && cl < header_end) {
                content_length = strtol(cl + 17, NULL, 10);
            }
            if (content_length < 0) {
                break;
            }
            if (is_upload && (size_t)content_length > VSM_MAX_BODY) {
                char hex[17];
                size_t header_bytes = (size_t)(header_end + 4 - buf);
                size_t already = got > header_bytes ? got - header_bytes : 0;
                if ((size_t)content_length > VSM_MAX_UPLOAD) {
                    break;
                }
                if (vsm_random_hex(hex, 8) != 0 ||
                    snprintf(upload_tmp, sizeof(upload_tmp), "%s/tmp/up-%s.bin", app->adapter->save_files_root,
                             hex) >= (int)sizeof(upload_tmp) ||
                    write_body_file(client, buf + header_bytes, already, (size_t)content_length, upload_tmp) !=
                        0) {
                    break;
                }
                streamed = 1;
                break;
            }
            if ((size_t)(header_end + 4 - buf) + (size_t)content_length <= got) {
                break;
            }
        }
        if (got == 0) {
            close(client);
            free(heap);
            continue;
        }
        {
            char *buf = heap ? heap : raw;
            const char *header_end;
            buf[got] = '\0';
            memset(req, 0, sizeof(*req));
            memset(res, 0, sizeof(*res));
            if (streamed) {
                header_end = strstr(buf, "\r\n\r\n");
                if (!header_end ||
                    vsm_http_parse(buf, (size_t)(header_end + 4 - buf), req, &parse) != 0) {
                    vsm_error_json(parse.code, parse.message[0] ? parse.message : "Request is invalid.", res->body,
                                   sizeof(res->body));
                    res->status = parse.status ? parse.status : 400;
                    snprintf(res->content_type, sizeof(res->content_type), "application/json");
                    res->body_len = strlen(res->body);
                    send_response(client, res);
                    close(client);
                    unlink(upload_tmp);
                    continue;
                }
                if (strcmp(req->path, "/v1/uploads") == 0) {
                    vsm_app_handle_upload_file(app, req->filename, upload_tmp, res);
                } else {
                    const char *files = strstr(req->path, "/files/");
                    char save_id[65];
                    const char *id_start = req->path + 10;
                    size_t id_len;
                    if (!files || strncmp(req->path, "/v1/saves/", 10) != 0) {
                        vsm_error_json(VSM_INVALID_REQUEST, "Save file path is invalid.", res->body, sizeof(res->body));
                        res->status = 400;
                        snprintf(res->content_type, sizeof(res->content_type), "application/json");
                        res->body_len = strlen(res->body);
                    } else {
                        id_len = (size_t)(files - id_start);
                        if (id_len == 0 || id_len >= sizeof(save_id)) {
                            vsm_error_json(VSM_INVALID_REQUEST, "Save id is invalid.", res->body, sizeof(res->body));
                            res->status = 400;
                            snprintf(res->content_type, sizeof(res->content_type), "application/json");
                            res->body_len = strlen(res->body);
                        } else {
                            memcpy(save_id, id_start, id_len);
                            save_id[id_len] = '\0';
                            vsm_app_handle_file_write(app, save_id, files + 7, upload_tmp, res);
                        }
                    }
                }
                unlink(upload_tmp);
            } else if (vsm_http_parse(buf, got, req, &parse) != 0) {
                vsm_error_json(parse.code, parse.message, res->body, sizeof(res->body));
                res->status = parse.status;
                snprintf(res->content_type, sizeof(res->content_type), "application/json");
                res->body_len = strlen(res->body);
                send_response(client, res);
                close(client);
                free(heap);
                continue;
            } else {
                header_end = strstr(buf, "\r\n\r\n");
                if (strcmp(req->path, "/v1/uploads") == 0 && strcmp(req->method, "POST") == 0 && header_end) {
                    vsm_app_handle_upload(app, req->filename, (const unsigned char *)(header_end + 4), req->body_len,
                                          res);
                } else if (strncmp(req->path, "/v1/", 4) == 0 || strcmp(req->path, "/v1") == 0) {
                    vsm_app_handle(app, req, res);
                } else if (strcmp(req->method, "GET") == 0) {
                    vsm_app_serve_static(app, req->path, res);
                } else {
                    vsm_error_json(VSM_METHOD_NOT_ALLOWED, "Only GET is accepted for UI files.", res->body,
                                   sizeof(res->body));
                    res->status = 405;
                    snprintf(res->content_type, sizeof(res->content_type), "application/json");
                    res->body_len = strlen(res->body);
                }
            }
            send_response(client, res);
            close(client);
            free(heap);
            if (app->stop_requested) {
                vsm_manager_log("manager stop requested");
                rc = 0;
                break;
            }
        }
    }
    free(raw);
    free(req);
    free(res);
    close(fd);
    return rc;
}
