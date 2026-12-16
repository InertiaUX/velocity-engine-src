#include "velocity_savemgr/http_client.h"
#include "velocity_savemgr/version.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef VSM_HAVE_OPENSSL
#include <openssl/opensslv.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#endif
#ifdef VSM_HAVE_BEARSSL
#include "velocity_savemgr/tls_bearssl.h"
#endif

extern int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);

typedef struct {
    int fd;
#ifdef VSM_HAVE_OPENSSL
    SSL_CTX *ctx;
    SSL *ssl;
#endif
#ifdef VSM_HAVE_BEARSSL
    vsm_bearssl *tls;
#endif
} vsm_conn;

static int host_is_loopback(const char *host) {
    return host && (strcmp(host, "127.0.0.1") == 0 || strcmp(host, "localhost") == 0 || strcmp(host, "::1") == 0);
}

static int host_is_ip(const char *host) {
    struct in_addr addr;
    return host && inet_pton(AF_INET, host, &addr) == 1;
}

static int parse_url(const char *url, int *https, char *host, size_t host_sz, char *port, size_t port_sz, char *path,
                     size_t path_sz) {
    const char *rest;
    const char *slash;
    const char *colon;
    if (!url) {
        return -1;
    }
    if (strncmp(url, "https://", 8) == 0) {
        *https = 1;
        rest = url + 8;
    } else if (strncmp(url, "http://", 7) == 0) {
        *https = 0;
        rest = url + 7;
    } else {
        return -1;
    }
    slash = strchr(rest, '/');
    colon = strchr(rest, ':');
    if (colon && (!slash || colon < slash)) {
        size_t host_len = (size_t)(colon - rest);
        size_t port_len = slash ? (size_t)(slash - colon - 1) : strlen(colon + 1);
        if (host_len == 0 || host_len >= host_sz || port_len == 0 || port_len >= port_sz) {
            return -1;
        }
        memcpy(host, rest, host_len);
        host[host_len] = '\0';
        memcpy(port, colon + 1, port_len);
        port[port_len] = '\0';
    } else {
        size_t host_len = slash ? (size_t)(slash - rest) : strlen(rest);
        if (host_len == 0 || host_len >= host_sz) {
            return -1;
        }
        memcpy(host, rest, host_len);
        host[host_len] = '\0';
        snprintf(port, port_sz, "%s", *https ? "443" : "80");
    }
    snprintf(path, path_sz, "%s", slash ? slash : "/");
    return 0;
}

int vsm_http_url_allowed(const char *url) {
    int https = 0;
    char host[128];
    char port[8];
    char path[256];
    if (parse_url(url, &https, host, sizeof(host), port, sizeof(port), path, sizeof(path)) != 0) {
        return 0;
    }
    if (https) {
#if defined(VSM_HAVE_OPENSSL) || defined(VSM_HAVE_BEARSSL)
        return 1;
#else
        return 0;
#endif
    }
    return host_is_loopback(host);
}

static void conn_close(vsm_conn *conn) {
#ifdef VSM_HAVE_OPENSSL
    if (conn->ssl) {
        SSL_shutdown(conn->ssl);
        SSL_free(conn->ssl);
        conn->ssl = NULL;
    }
    if (conn->ctx) {
        SSL_CTX_free(conn->ctx);
        conn->ctx = NULL;
    }
#endif
#ifdef VSM_HAVE_BEARSSL
    if (conn->tls) {
        vsm_bearssl_close(conn->tls);
        conn->tls = NULL;
    }
#endif
    if (conn->fd >= 0) {
        close(conn->fd);
        conn->fd = -1;
    }
}

static ssize_t conn_read(vsm_conn *conn, void *buf, size_t len) {
#ifdef VSM_HAVE_OPENSSL
    if (conn->ssl) {
        return SSL_read(conn->ssl, buf, (int)len);
    }
#endif
#ifdef VSM_HAVE_BEARSSL
    if (conn->tls) {
        return vsm_bearssl_read(conn->tls, buf, len);
    }
#endif
    return recv(conn->fd, buf, len, 0);
}

static int conn_write(vsm_conn *conn, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;
#ifdef VSM_HAVE_BEARSSL
    if (conn->tls) {
        return vsm_bearssl_write_all(conn->tls, buf, len);
    }
#endif
    while (sent < len) {
        int n;
#ifdef VSM_HAVE_OPENSSL
        if (conn->ssl) {
            n = SSL_write(conn->ssl, p + sent, (int)(len - sent));
        } else
#endif
        {
            n = (int)send(conn->fd, p + sent, len - sent, 0);
        }
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

#ifdef VSM_HAVE_OPENSSL
static int tls_handshake(vsm_conn *conn, const char *host) {
    const char *ca = getenv("VELOCITY_API_CA");
    conn->ctx = SSL_CTX_new(TLS_client_method());
    if (!conn->ctx) {
        return -1;
    }
    if (SSL_CTX_set_min_proto_version(conn->ctx, TLS1_2_VERSION) != 1) {
        return -1;
    }
    SSL_CTX_set_verify(conn->ctx, SSL_VERIFY_PEER, NULL);
    if (SSL_CTX_set_default_verify_paths(conn->ctx) != 1) {
        return -1;
    }
    if (ca && ca[0] && SSL_CTX_load_verify_locations(conn->ctx, ca, NULL) != 1) {
        return -1;
    }
    conn->ssl = SSL_new(conn->ctx);
    if (!conn->ssl || SSL_set_fd(conn->ssl, conn->fd) != 1) {
        return -1;
    }
    if (!host_is_ip(host)) {
        if (SSL_set_tlsext_host_name(conn->ssl, host) != 1) {
            return -1;
        }
#if OPENSSL_VERSION_NUMBER >= 0x40000000L
        if (SSL_set1_dnsname(conn->ssl, host) != 1) {
            return -1;
        }
#else
        if (SSL_set1_host(conn->ssl, host) != 1) {
            return -1;
        }
#endif
    } else {
#if OPENSSL_VERSION_NUMBER >= 0x40000000L
        if (SSL_set1_ipaddr(conn->ssl, host) != 1) {
            return -1;
        }
#else
        if (X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(conn->ssl), host) != 1) {
            return -1;
        }
#endif
    }
    if (SSL_connect(conn->ssl) != 1 || SSL_get_verify_result(conn->ssl) != X509_V_OK) {
        return -1;
    }
    return 0;
}
#endif

static int connect_url(const char *url, vsm_conn *conn, char *host, size_t host_sz, char *path, size_t path_sz) {
    int https = 0;
    char port[8];
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct timeval tv;
    int yes = 1;
    memset(conn, 0, sizeof(*conn));
    conn->fd = -1;
    if (parse_url(url, &https, host, host_sz, port, sizeof(port), path, path_sz) != 0 || !vsm_http_url_allowed(url)) {
        return -1;
    }
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        return -1;
    }
    conn->fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (conn->fd < 0) {
        freeaddrinfo(res);
        return -1;
    }
    setsockopt(conn->fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
    tv.tv_sec = 30;
    tv.tv_usec = 0;
    setsockopt(conn->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(conn->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    if (connect(conn->fd, res->ai_addr, res->ai_addrlen) != 0) {
        freeaddrinfo(res);
        conn_close(conn);
        return -1;
    }
    freeaddrinfo(res);
    if (https) {
#ifdef VSM_HAVE_OPENSSL
        if (tls_handshake(conn, host) != 0) {
            conn_close(conn);
            return -1;
        }
#elif defined(VSM_HAVE_BEARSSL)
        conn->tls = vsm_bearssl_connect(conn->fd, host);
        if (!conn->tls) {
            conn_close(conn);
            return -1;
        }
#else
        conn_close(conn);
        return -1;
#endif
    }
    return 0;
}

static void header_copy(const char *header, const char *name, char *out, size_t out_sz) {
    const char *line = header;
    size_t name_len = strlen(name);
    out[0] = '\0';
    while (line && *line) {
        const char *end = strstr(line, "\r\n");
        if (!end) {
            break;
        }
        if ((size_t)(end - line) > name_len && strncasecmp(line, name, name_len) == 0 && line[name_len] == ':') {
            const char *value = line + name_len + 1;
            size_t n = 0;
            while (*value == ' ') {
                value++;
            }
            while (value[n] && value + n < end && n + 1 < out_sz) {
                out[n] = value[n];
                n++;
            }
            out[n] = '\0';
            return;
        }
        line = end + 2;
    }
}

int vsm_http_json_request(const char *url, const char *method, const char *bearer, const char *body,
                          char *out, size_t out_sz, int *status_out) {
    char host[128];
    char path[256];
    char req[8192];
    char raw[65536];
    vsm_conn conn;
    int n;
    size_t got = 0;
    const char *body_text = body ? body : "";
    const char *header_end;
    if (status_out) {
        *status_out = 0;
    }
    if (out && out_sz) {
        out[0] = '\0';
    }
    if (connect_url(url, &conn, host, sizeof(host), path, sizeof(path)) != 0) {
        return -1;
    }
    if (bearer && bearer[0]) {
        n = snprintf(req, sizeof(req),
                     "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: velocity-engine/%s\r\n"
                     "Content-Type: application/json\r\n"
                     "Authorization: Bearer %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
                     method, path, host, VELOCITY_SAVEMGR_VERSION, bearer, strlen(body_text), body_text);
    } else {
        n = snprintf(req, sizeof(req),
                     "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: velocity-engine/%s\r\n"
                     "Content-Type: application/json\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                     method, path, host, VELOCITY_SAVEMGR_VERSION, strlen(body_text), body_text);
    }
    if (n < 0 || (size_t)n >= sizeof(req) || conn_write(&conn, req, (size_t)n) != 0) {
        conn_close(&conn);
        return -1;
    }
    while (got + 1 < sizeof(raw)) {
        ssize_t recvd = conn_read(&conn, raw + got, sizeof(raw) - 1 - got);
        if (recvd <= 0) {
            break;
        }
        got += (size_t)recvd;
    }
    conn_close(&conn);
    raw[got] = '\0';
    if (got < 12 || strncmp(raw, "HTTP/1.", 7) != 0) {
        return -1;
    }
    if (status_out) {
        *status_out = atoi(raw + 9);
    }
    header_end = strstr(raw, "\r\n\r\n");
    if (!header_end) {
        return -1;
    }
    if (out && out_sz) {
        snprintf(out, out_sz, "%s", header_end + 4);
    }
    return 0;
}

int vsm_http_download(const char *url, const char *bearer, const char *dest_path, int *status_out, char *sha256_out,
                      size_t sha_sz) {
    char host[128];
    char path[256];
    char req[1024];
    char header[4096];
    char buf[65536];
    vsm_conn conn;
    int n;
    size_t got = 0;
    const char *header_end;
    FILE *out;
    long content_length = -1;
    const char *cl;
    if (status_out) {
        *status_out = 0;
    }
    if (sha256_out && sha_sz) {
        sha256_out[0] = '\0';
    }
    if (connect_url(url, &conn, host, sizeof(host), path, sizeof(path)) != 0) {
        return -1;
    }
    n = snprintf(req, sizeof(req),
                 "GET %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\nConnection: close\r\n\r\n", path, host,
                 bearer ? bearer : "");
    if (n < 0 || (size_t)n >= sizeof(req) || conn_write(&conn, req, (size_t)n) != 0) {
        conn_close(&conn);
        return -1;
    }
    while (got + 1 < sizeof(header)) {
        ssize_t recvd = conn_read(&conn, header + got, sizeof(header) - 1 - got);
        if (recvd <= 0) {
            break;
        }
        got += (size_t)recvd;
        header[got] = '\0';
        if (strstr(header, "\r\n\r\n")) {
            break;
        }
    }
    header[got] = '\0';
    if (got < 12 || strncmp(header, "HTTP/1.", 7) != 0) {
        conn_close(&conn);
        return -1;
    }
    if (status_out) {
        *status_out = atoi(header + 9);
    }
    header_end = strstr(header, "\r\n\r\n");
    if (!header_end || (status_out && *status_out != 200)) {
        conn_close(&conn);
        return -1;
    }
    if (sha256_out && sha_sz) {
        header_copy(header, "X-Velocity-Sha256", sha256_out, sha_sz);
    }
    cl = strstr(header, "\r\nContent-Length:");
    if (!cl) {
        cl = strstr(header, "\r\ncontent-length:");
    }
    if (cl) {
        content_length = strtol(cl + 17, NULL, 10);
    }
    out = fopen(dest_path, "wb");
    if (!out) {
        conn_close(&conn);
        return -1;
    }
    {
        size_t header_bytes = (size_t)(header_end + 4 - header);
        size_t extra = got - header_bytes;
        long written = 0;
        if (extra && fwrite(header + header_bytes, 1, extra, out) != extra) {
            fclose(out);
            conn_close(&conn);
            return -1;
        }
        written += (long)extra;
        while (content_length < 0 || written < content_length) {
            ssize_t recvd = conn_read(&conn, buf, sizeof(buf));
            if (recvd <= 0) {
                break;
            }
            if (fwrite(buf, 1, (size_t)recvd, out) != (size_t)recvd) {
                fclose(out);
                conn_close(&conn);
                return -1;
            }
            written += recvd;
        }
        if (content_length >= 0 && written != content_length) {
            fclose(out);
            conn_close(&conn);
            unlink(dest_path);
            return -1;
        }
    }
    fclose(out);
    conn_close(&conn);
    return 0;
}

int vsm_http_upload(const char *url, const char *bearer, const char *name, const char *src_path, char *out,
                    size_t out_sz, int *status_out) {
    char host[128];
    char path[256];
    char req[1280];
    char raw[8192];
    char sha[65];
    struct stat st;
    FILE *in;
    char buf[65536];
    vsm_conn conn;
    int n;
    size_t got = 0;
    const char *header_end;
    if (status_out) {
        *status_out = 0;
    }
    if (out && out_sz) {
        out[0] = '\0';
    }
    if (!name || !src_path || stat(src_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    if (v_sha256_file_hex(src_path, sha, NULL) != 0) {
        return -1;
    }
    if (connect_url(url, &conn, host, sizeof(host), path, sizeof(path)) != 0) {
        return -1;
    }
    n = snprintf(req, sizeof(req),
                 "POST %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\n"
                 "Content-Type: application/octet-stream\r\nX-Velocity-Name: %s\r\n"
                 "X-Velocity-Sha256: %s\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
                 path, host, bearer ? bearer : "", name, sha, (long long)st.st_size);
    if (n < 0 || (size_t)n >= sizeof(req) || conn_write(&conn, req, (size_t)n) != 0) {
        conn_close(&conn);
        return -1;
    }
    in = fopen(src_path, "rb");
    if (!in) {
        conn_close(&conn);
        return -1;
    }
    while ((n = (int)fread(buf, 1, sizeof(buf), in)) > 0) {
        if (conn_write(&conn, buf, (size_t)n) != 0) {
            fclose(in);
            conn_close(&conn);
            return -1;
        }
    }
    fclose(in);
    while (got + 1 < sizeof(raw)) {
        ssize_t recvd = conn_read(&conn, raw + got, sizeof(raw) - 1 - got);
        if (recvd <= 0) {
            break;
        }
        got += (size_t)recvd;
    }
    conn_close(&conn);
    raw[got] = '\0';
    if (got < 12 || strncmp(raw, "HTTP/1.", 7) != 0) {
        return -1;
    }
    if (status_out) {
        *status_out = atoi(raw + 9);
    }
    header_end = strstr(raw, "\r\n\r\n");
    if (!header_end) {
        return -1;
    }
    if (out && out_sz) {
        snprintf(out, out_sz, "%s", header_end + 4);
    }
    return 0;
}
