#include "velocity_savemgr/tls_bearssl.h"

#include "bearssl.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define VSM_TLS_MAX_ANCHORS 4
#define VSM_TLS_MAX_DN 512
#define VSM_TLS_MAX_KEY 1024

extern const char vsm_tls_default_roots[];

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
} blob;

struct vsm_bearssl {
    br_ssl_client_context sc;
    br_x509_minimal_context xc;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
    br_sslio_context ioc;
    int fd;
};

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static br_x509_trust_anchor g_tas[VSM_TLS_MAX_ANCHORS];
static unsigned char g_dn[VSM_TLS_MAX_ANCHORS][VSM_TLS_MAX_DN];
static unsigned char g_key[VSM_TLS_MAX_ANCHORS][VSM_TLS_MAX_KEY];
static size_t g_ta_count;
static int g_ta_ready;

static int blob_append(blob *b, const void *src, size_t len) {
    unsigned char *grown;
    if (b->len + len > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 256;
        while (cap < b->len + len) {
            cap *= 2;
        }
        grown = (unsigned char *)realloc(b->data, cap);
        if (!grown) {
            return -1;
        }
        b->data = grown;
        b->cap = cap;
    }
    memcpy(b->data + b->len, src, len);
    b->len += len;
    return 0;
}

static void blob_free(blob *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static void append_dn(void *ctx, const void *buf, size_t len) {
    blob *dn = (blob *)ctx;
    (void)blob_append(dn, buf, len);
}

static void pem_append(void *ctx, const void *src, size_t len) {
    blob *der = (blob *)ctx;
    (void)blob_append(der, src, len);
}

static int decode_next_pem(const char **pem, blob *der) {
    br_pem_decoder_context pc;
    const unsigned char *p = (const unsigned char *)*pem;
    size_t left = strlen(*pem);
    int started = 0;
    memset(der, 0, sizeof(*der));
    if (!strstr(*pem, "BEGIN CERTIFICATE")) {
        return 0;
    }
    br_pem_decoder_init(&pc);
    while (left > 0) {
        size_t n = br_pem_decoder_push(&pc, p, left);
        int event;
        p += n;
        left -= n;
        event = br_pem_decoder_event(&pc);
        if (event == BR_PEM_BEGIN_OBJ) {
            started = 1;
            der->len = 0;
            br_pem_decoder_setdest(&pc, pem_append, der);
        } else if (event == BR_PEM_END_OBJ) {
            *pem = (const char *)p;
            return der->len > 0 ? 1 : -1;
        } else if (event == BR_PEM_ERROR) {
            return -1;
        } else if (n == 0 && event == 0 && !started) {
            break;
        }
    }
    return -1;
}

static int copy_pkey(br_x509_pkey *dst, unsigned char *store, size_t store_sz, const br_x509_pkey *src) {
    size_t need;
    memset(dst, 0, sizeof(*dst));
    dst->key_type = src->key_type;
    if (src->key_type == BR_KEYTYPE_RSA) {
        need = src->key.rsa.nlen + src->key.rsa.elen;
        if (need > store_sz) {
            return -1;
        }
        memcpy(store, src->key.rsa.n, src->key.rsa.nlen);
        memcpy(store + src->key.rsa.nlen, src->key.rsa.e, src->key.rsa.elen);
        dst->key.rsa.n = store;
        dst->key.rsa.nlen = src->key.rsa.nlen;
        dst->key.rsa.e = store + src->key.rsa.nlen;
        dst->key.rsa.elen = src->key.rsa.elen;
        return 0;
    }
    if (src->key_type == BR_KEYTYPE_EC) {
        need = src->key.ec.qlen;
        if (need > store_sz) {
            return -1;
        }
        memcpy(store, src->key.ec.q, src->key.ec.qlen);
        dst->key.ec.curve = src->key.ec.curve;
        dst->key.ec.q = store;
        dst->key.ec.qlen = src->key.ec.qlen;
        return 0;
    }
    return -1;
}

static int add_anchor_from_der(const unsigned char *der, size_t der_len) {
    blob dn;
    br_x509_decoder_context dc;
    br_x509_pkey *pkey;
    size_t slot;
    size_t dn_len;
    if (g_ta_count >= VSM_TLS_MAX_ANCHORS) {
        return -1;
    }
    memset(&dn, 0, sizeof(dn));
    br_x509_decoder_init(&dc, append_dn, &dn);
    br_x509_decoder_push(&dc, der, der_len);
    pkey = br_x509_decoder_get_pkey(&dc);
    if (!pkey || br_x509_decoder_last_error(&dc) != 0 || dn.len == 0 || dn.len > VSM_TLS_MAX_DN) {
        blob_free(&dn);
        return -1;
    }
    slot = g_ta_count;
    dn_len = dn.len;
    memcpy(g_dn[slot], dn.data, dn_len);
    blob_free(&dn);
    g_tas[slot].dn.data = g_dn[slot];
    g_tas[slot].dn.len = dn_len;
    g_tas[slot].flags = br_x509_decoder_isCA(&dc) ? BR_X509_TA_CA : 0;
    if (copy_pkey(&g_tas[slot].pkey, g_key[slot], sizeof(g_key[slot]), pkey) != 0) {
        return -1;
    }
    g_ta_count++;
    return 0;
}

static int load_pem_chain(const char *pem) {
    const char *cursor = pem;
    if (!pem) {
        return -1;
    }
    for (;;) {
        blob der;
        int rc = decode_next_pem(&cursor, &der);
        if (rc == 0) {
            blob_free(&der);
            return 0;
        }
        if (rc < 0 || add_anchor_from_der(der.data, der.len) != 0) {
            blob_free(&der);
            return -1;
        }
        blob_free(&der);
    }
}

static int load_ca_file(const char *path) {
    FILE *file;
    long size;
    char *pem;
    int rc;
    if (!path || !path[0]) {
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    size = ftell(file);
    if (size <= 0 || size > 65536 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return -1;
    }
    pem = (char *)malloc((size_t)size + 1);
    if (!pem) {
        fclose(file);
        return -1;
    }
    if (fread(pem, 1, (size_t)size, file) != (size_t)size) {
        free(pem);
        fclose(file);
        return -1;
    }
    fclose(file);
    pem[size] = '\0';
    rc = load_pem_chain(pem);
    free(pem);
    return rc;
}

static void load_anchors(void) {
    const char *ca = getenv("VELOCITY_API_CA");
    g_ta_count = 0;
    g_ta_ready = 0;
    if (load_pem_chain(vsm_tls_default_roots) != 0) {
        g_ta_count = 0;
        return;
    }
    if (ca && ca[0] && load_ca_file(ca) != 0) {
        g_ta_count = 0;
        return;
    }
    g_ta_ready = g_ta_count > 0;
}

static int seed_engine(br_ssl_engine_context *eng) {
    unsigned char seed[32];
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) {
        return -1;
    }
    if (read(fd, seed, sizeof(seed)) != (ssize_t)sizeof(seed)) {
        close(fd);
        return -1;
    }
    close(fd);
    br_ssl_engine_inject_entropy(eng, seed, sizeof(seed));
    return 0;
}

static int sock_read(void *ctx, unsigned char *buf, size_t len) {
    int fd = *(int *)ctx;
    for (;;) {
        ssize_t n = recv(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return n <= 0 ? -1 : (int)n;
    }
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len) {
    int fd = *(int *)ctx;
    for (;;) {
        ssize_t n = send(fd, buf, len, 0);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return n <= 0 ? -1 : (int)n;
    }
}

vsm_bearssl *vsm_bearssl_connect(int fd, const char *host) {
    vsm_bearssl *tls;
    time_t now;
    uint32_t days;
    uint32_t seconds;
    pthread_once(&g_once, load_anchors);
    if (!g_ta_ready || fd < 0 || !host || !host[0]) {
        return NULL;
    }
    tls = (vsm_bearssl *)calloc(1, sizeof(*tls));
    if (!tls) {
        return NULL;
    }
    tls->fd = fd;
    br_ssl_client_init_full(&tls->sc, &tls->xc, g_tas, g_ta_count);
    now = time(NULL);
    days = (uint32_t)(now / 86400) + 719528u;
    seconds = (uint32_t)(now % 86400);
    br_x509_minimal_set_time(&tls->xc, days, seconds);
    br_ssl_engine_set_versions(&tls->sc.eng, BR_TLS12, BR_TLS12);
    if (seed_engine(&tls->sc.eng) != 0) {
        free(tls);
        return NULL;
    }
    br_ssl_engine_set_buffer(&tls->sc.eng, tls->iobuf, sizeof(tls->iobuf), 1);
    if (!br_ssl_client_reset(&tls->sc, host, 0)) {
        free(tls);
        return NULL;
    }
    br_sslio_init(&tls->ioc, &tls->sc.eng, sock_read, &tls->fd, sock_write, &tls->fd);
    if (br_sslio_flush(&tls->ioc) != 0 || br_ssl_engine_last_error(&tls->sc.eng) != BR_ERR_OK) {
        free(tls);
        return NULL;
    }
    return tls;
}

ssize_t vsm_bearssl_read(vsm_bearssl *tls, void *buf, size_t len) {
    int n;
    if (!tls || !buf || len == 0) {
        return -1;
    }
    n = br_sslio_read(&tls->ioc, buf, len);
    return n < 0 ? -1 : (ssize_t)n;
}

int vsm_bearssl_write_all(vsm_bearssl *tls, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;
    if (!tls) {
        return -1;
    }
    while (sent < len) {
        int n = br_sslio_write(&tls->ioc, p + sent, len - sent);
        if (n <= 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return br_sslio_flush(&tls->ioc);
}

void vsm_bearssl_close(vsm_bearssl *tls) {
    if (!tls) {
        return;
    }
    (void)br_sslio_close(&tls->ioc);
    free(tls);
}
