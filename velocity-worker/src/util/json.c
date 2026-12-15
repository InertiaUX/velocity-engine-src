#include "velocity/json.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <float.h>
#include <errno.h>

#define MAX_ARRAY_ITEMS 64
#define MAX_OBJECT_KEYS 64
#define MAX_STRING_LEN 65536

typedef struct {
    const char *p;
    const char *end;
    int depth;
    char err[128];
} parser;

static int fail(parser *ps, const char *msg) {
    if (ps->err[0] == '\0') {
        snprintf(ps->err, sizeof(ps->err), "%s", msg);
    }
    return 0;
}

static void skip_ws(parser *ps) {
    while (ps->p < ps->end && (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r' || *ps->p == '\n')) {
        ps->p++;
    }
}

static vjson *new_value(vjson_type type) {
    vjson *v = (vjson *)calloc(1, sizeof(vjson));
    if (!v) return NULL;
    v->type = type;
    return v;
}

static void free_value(vjson *v) {
    if (!v) return;
    switch (v->type) {
        case VJ_STRING:
            free(v->as.string.data);
            break;
        case VJ_ARRAY:
            for (size_t i = 0; i < v->as.array.count; ++i) free_value(v->as.array.items[i]);
            free(v->as.array.items);
            break;
        case VJ_OBJECT:
            for (size_t i = 0; i < v->as.object.count; ++i) {
                free(v->as.object.keys[i]);
                free_value(v->as.object.values[i]);
            }
            free(v->as.object.keys);
            free(v->as.object.values);
            break;
        default:
            break;
    }
    free(v);
}

static vjson *parse_value(parser *ps);

static int parse_hex4(parser *ps, unsigned int *out) {
    if (ps->end - ps->p < 4) return fail(ps, "truncated \\u escape");
    unsigned int n = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned char c = (unsigned char)ps->p[i];
        n <<= 4;
        if (c >= '0' && c <= '9') n |= (unsigned int)(c - '0');
        else if (c >= 'a' && c <= 'f') n |= (unsigned int)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') n |= (unsigned int)(c - 'A' + 10);
        else return fail(ps, "invalid \\u escape");
    }
    ps->p += 4;
    *out = n;
    return 1;
}

static int append_utf8(char **buf, size_t *len, size_t *cap, unsigned int cp) {
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        tmp[n++] = (char)cp;
    } else if (cp <= 0x7FF) {
        tmp[n++] = (char)(0xC0 | (cp >> 6));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        tmp[n++] = (char)(0xE0 | (cp >> 12));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
        tmp[n++] = (char)(0xF0 | (cp >> 18));
        tmp[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[n++] = (char)(0x80 | (cp & 0x3F));
    }
    if (*len + n + 1 > *cap) {
        size_t newcap = *cap ? *cap * 2 : 32;
        while (newcap < *len + n + 1) newcap *= 2;
        char *nb = (char *)realloc(*buf, newcap);
        if (!nb) return 0;
        *buf = nb;
        *cap = newcap;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    (*buf)[*len] = '\0';
    return 1;
}

static int parse_string_into(parser *ps, char **out, size_t *out_len) {
    if (ps->p >= ps->end || *ps->p != '"') return fail(ps, "expected string");
    ps->p++;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (;;) {
        if (ps->p >= ps->end) { free(buf); return fail(ps, "unterminated string"); }
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '"') break;
        if (c < 0x20) { free(buf); return fail(ps, "control character in string"); }
        if (c == '\\') {
            if (ps->p >= ps->end) { free(buf); return fail(ps, "unterminated escape"); }
            unsigned char e = (unsigned char)*ps->p++;
            switch (e) {
                case '"': c = '"'; break;
                case '\\': c = '\\'; break;
                case '/': c = '/'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'u': {
                    unsigned int cp = 0;
                    if (!parse_hex4(ps, &cp)) { free(buf); return 0; }
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (ps->end - ps->p < 6 || ps->p[0] != '\\' || ps->p[1] != 'u') {
                            free(buf); return fail(ps, "invalid surrogate pair");
                        }
                        ps->p += 2;
                        unsigned int lo = 0;
                        if (!parse_hex4(ps, &lo) || lo < 0xDC00 || lo > 0xDFFF) {
                            free(buf); return fail(ps, "invalid surrogate pair");
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    if (!append_utf8(&buf, &len, &cap, cp)) { free(buf); return fail(ps, "out of memory"); }
                    continue;
                }
                default:
                    free(buf); return fail(ps, "invalid escape");
            }
        }
        if (len + 1 >= MAX_STRING_LEN) { free(buf); return fail(ps, "string too long"); }
        if (len + 1 >= cap) {
            size_t newcap = cap ? cap * 2 : 32;
            while (newcap < len + 2) newcap *= 2;
            char *nb = (char *)realloc(buf, newcap);
            if (!nb) { free(buf); return fail(ps, "out of memory"); }
            buf = nb; cap = newcap;
        }
        buf[len++] = (char)c;
        buf[len] = '\0';
    }
    if (!buf) {
        buf = (char *)malloc(1);
        if (!buf) return fail(ps, "out of memory");
        buf[0] = '\0';
    }
    *out = buf;
    *out_len = len;
    return 1;
}

static vjson *parse_string(parser *ps) {
    char *s = NULL;
    size_t len = 0;
    if (!parse_string_into(ps, &s, &len)) return NULL;
    vjson *v = new_value(VJ_STRING);
    if (!v) { free(s); fail(ps, "out of memory"); return NULL; }
    v->as.string.data = s;
    v->as.string.len = len;
    return v;
}

static vjson *parse_number(parser *ps) {
    const char *start = ps->p;
    if (ps->p < ps->end && *ps->p == '-') ps->p++;
    if (ps->p >= ps->end || !isdigit((unsigned char)*ps->p)) { fail(ps, "invalid number"); return NULL; }
    if (*ps->p == '0') ps->p++;
    else while (ps->p < ps->end && isdigit((unsigned char)*ps->p)) ps->p++;
    if (ps->p < ps->end && *ps->p == '.') {
        ps->p++;
        if (ps->p >= ps->end || !isdigit((unsigned char)*ps->p)) { fail(ps, "invalid number"); return NULL; }
        while (ps->p < ps->end && isdigit((unsigned char)*ps->p)) ps->p++;
    }
    if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
        ps->p++;
        if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-')) ps->p++;
        if (ps->p >= ps->end || !isdigit((unsigned char)*ps->p)) { fail(ps, "invalid number"); return NULL; }
        while (ps->p < ps->end && isdigit((unsigned char)*ps->p)) ps->p++;
    }
    char buf[128];
    size_t n = (size_t)(ps->p - start);
    if (n >= sizeof(buf)) { fail(ps, "number too long"); return NULL; }
    memcpy(buf, start, n);
    buf[n] = '\0';
    errno = 0;
    double d = strtod(buf, NULL);
    if (errno == ERANGE || d != d || d > DBL_MAX || d < -DBL_MAX) { fail(ps, "number out of range"); return NULL; }
    vjson *v = new_value(VJ_NUMBER);
    if (!v) { fail(ps, "out of memory"); return NULL; }
    v->as.number = d;
    return v;
}

static vjson *parse_literal(parser *ps, const char *word, vjson_type type, int bval) {
    size_t n = strlen(word);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, word, n) != 0) {
        fail(ps, "invalid literal"); return NULL;
    }
    ps->p += n;
    vjson *v = new_value(type);
    if (!v) { fail(ps, "out of memory"); return NULL; }
    if (type == VJ_BOOL) v->as.boolean = bval;
    return v;
}

static vjson *parse_array(parser *ps) {
    if (++ps->depth > VJSON_MAX_DEPTH) { ps->depth--; fail(ps, "maximum nesting depth exceeded"); return NULL; }
    ps->p++; /* '[' */
    vjson *v = new_value(VJ_ARRAY);
    if (!v) { ps->depth--; fail(ps, "out of memory"); return NULL; }
    size_t cap = 8;
    v->as.array.items = (vjson **)malloc(cap * sizeof(vjson *));
    if (!v->as.array.items) { free(v); ps->depth--; fail(ps, "out of memory"); return NULL; }
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') { ps->p++; ps->depth--; return v; }
    for (;;) {
        if (v->as.array.count >= MAX_ARRAY_ITEMS) { free_value(v); ps->depth--; fail(ps, "too many array items"); return NULL; }
        vjson *item = parse_value(ps);
        if (!item) { free_value(v); ps->depth--; return NULL; }
        if (v->as.array.count == cap) {
            cap *= 2;
            vjson **nb = (vjson **)realloc(v->as.array.items, cap * sizeof(vjson *));
            if (!nb) { free_value(item); free_value(v); ps->depth--; fail(ps, "out of memory"); return NULL; }
            v->as.array.items = nb;
        }
        v->as.array.items[v->as.array.count++] = item;
        skip_ws(ps);
        if (ps->p >= ps->end) { free_value(v); ps->depth--; fail(ps, "unterminated array"); return NULL; }
        if (*ps->p == ',') { ps->p++; skip_ws(ps); continue; }
        if (*ps->p == ']') { ps->p++; ps->depth--; return v; }
        free_value(v); ps->depth--; fail(ps, "expected ',' or ']'"); return NULL;
    }
}

static vjson *parse_object(parser *ps) {
    if (++ps->depth > VJSON_MAX_DEPTH) { ps->depth--; fail(ps, "maximum nesting depth exceeded"); return NULL; }
    ps->p++; /* '{' */
    vjson *v = new_value(VJ_OBJECT);
    if (!v) { ps->depth--; fail(ps, "out of memory"); return NULL; }
    size_t cap = 8;
    v->as.object.keys = (char **)malloc(cap * sizeof(char *));
    v->as.object.values = (vjson **)malloc(cap * sizeof(vjson *));
    if (!v->as.object.keys || !v->as.object.values) {
        free(v->as.object.keys); free(v->as.object.values); free(v);
        ps->depth--; fail(ps, "out of memory"); return NULL;
    }
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '}') { ps->p++; ps->depth--; return v; }
    for (;;) {
        if (v->as.object.count >= MAX_OBJECT_KEYS) { free_value(v); ps->depth--; fail(ps, "too many object keys"); return NULL; }
        char *key = NULL;
        size_t klen = 0;
        if (!parse_string_into(ps, &key, &klen)) { free_value(v); ps->depth--; return NULL; }
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') { free(key); free_value(v); ps->depth--; fail(ps, "expected ':'"); return NULL; }
        ps->p++;
        skip_ws(ps);
        vjson *val = parse_value(ps);
        if (!val) { free(key); free_value(v); ps->depth--; return NULL; }
        if (v->as.object.count == cap) {
            cap *= 2;
            char **nk = (char **)realloc(v->as.object.keys, cap * sizeof(char *));
            vjson **nv = (vjson **)realloc(v->as.object.values, cap * sizeof(vjson *));
            if (!nk || !nv) {
                if (nk) v->as.object.keys = nk;
                if (nv) v->as.object.values = nv;
                free(key); free_value(val); free_value(v); ps->depth--; fail(ps, "out of memory"); return NULL;
            }
            v->as.object.keys = nk;
            v->as.object.values = nv;
        }
        v->as.object.keys[v->as.object.count] = key;
        v->as.object.values[v->as.object.count] = val;
        v->as.object.count++;
        skip_ws(ps);
        if (ps->p >= ps->end) { free_value(v); ps->depth--; fail(ps, "unterminated object"); return NULL; }
        if (*ps->p == ',') { ps->p++; skip_ws(ps); continue; }
        if (*ps->p == '}') { ps->p++; ps->depth--; return v; }
        free_value(v); ps->depth--; fail(ps, "expected ',' or '}'"); return NULL;
    }
}

static vjson *parse_value(parser *ps) {
    skip_ws(ps);
    if (ps->p >= ps->end) { fail(ps, "unexpected end of input"); return NULL; }
    char c = *ps->p;
    if (c == '"') return parse_string(ps);
    if (c == '{') return parse_object(ps);
    if (c == '[') return parse_array(ps);
    if (c == 't') return parse_literal(ps, "true", VJ_BOOL, 1);
    if (c == 'f') return parse_literal(ps, "false", VJ_BOOL, 0);
    if (c == 'n') return parse_literal(ps, "null", VJ_NULL, 0);
    if (c == '-' || isdigit((unsigned char)c)) return parse_number(ps);
    fail(ps, "unexpected character");
    return NULL;
}

vjson *vjson_parse(const char *text, size_t len, char *err, size_t err_sz) {
    parser ps;
    memset(&ps, 0, sizeof(ps));
    ps.p = text;
    ps.end = text + len;
    if (err && err_sz) err[0] = '\0';
    vjson *v = parse_value(&ps);
    if (!v) {
        if (err && err_sz) snprintf(err, err_sz, "%s", ps.err[0] ? ps.err : "parse error");
        return NULL;
    }
    skip_ws(&ps);
    if (ps.p != ps.end) {
        if (err && err_sz) snprintf(err, err_sz, "trailing data after JSON value");
        vjson_free(v);
        return NULL;
    }
    return v;
}

void vjson_free(vjson *root) { free_value(root); }

vjson *vjson_get(vjson *obj, const char *key) {
    if (!obj || obj->type != VJ_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->as.object.count; ++i) {
        if (strcmp(obj->as.object.keys[i], key) == 0) return obj->as.object.values[i];
    }
    return NULL;
}

const char *vjson_string(vjson *v) {
    return (v && v->type == VJ_STRING) ? v->as.string.data : NULL;
}

int vjson_bool(vjson *v, int default_value) {
    if (!v) return default_value;
    if (v->type == VJ_BOOL) return v->as.boolean;
    if (v->type == VJ_NUMBER) return v->as.number != 0.0;
    return default_value;
}

long vjson_int(vjson *v, long default_value) {
    if (!v || v->type != VJ_NUMBER) return default_value;
    return (long)v->as.number;
}

size_t vjson_array_len(vjson *v) {
    return (v && v->type == VJ_ARRAY) ? v->as.array.count : 0;
}

vjson *vjson_array_at(vjson *v, size_t index) {
    if (!v || v->type != VJ_ARRAY || index >= v->as.array.count) return NULL;
    return v->as.array.items[index];
}

size_t vjson_escape(const char *in, char *out, size_t out_sz) {
    static const char *hex = "0123456789abcdef";
    size_t j = 0;
    if (!in) { if (out_sz) out[0] = '\0'; return 0; }
    for (size_t i = 0; in[i] && j + 6 < out_sz; ++i) {
        unsigned char c = (unsigned char)in[i];
        switch (c) {
            case '"': out[j++] = '\\'; out[j++] = '"'; break;
            case '\\': out[j++] = '\\'; out[j++] = '\\'; break;
            case '\b': out[j++] = '\\'; out[j++] = 'b'; break;
            case '\f': out[j++] = '\\'; out[j++] = 'f'; break;
            case '\n': out[j++] = '\\'; out[j++] = 'n'; break;
            case '\r': out[j++] = '\\'; out[j++] = 'r'; break;
            case '\t': out[j++] = '\\'; out[j++] = 't'; break;
            default:
                if (c < 0x20) {
                    out[j++] = '\\'; out[j++] = 'u'; out[j++] = '0'; out[j++] = '0';
                    out[j++] = hex[(c >> 4) & 0xF]; out[j++] = hex[c & 0xF];
                } else {
                    out[j++] = (char)c;
                }
                break;
        }
    }
    out[j] = '\0';
    return j;
}

void vjson_write_string(FILE *out, const char *s) {
    if (!out) return;
    if (!s) { fputs("null", out); return; }
    char buf[4096];
    vjson_escape(s, buf, sizeof(buf));
    fputc('"', out);
    fputs(buf, out);
    fputc('"', out);
}
