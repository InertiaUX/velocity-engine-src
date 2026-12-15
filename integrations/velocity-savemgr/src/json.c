#include "velocity_savemgr/json.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *text;
    size_t len;
    size_t pos;
    char *err;
    size_t err_sz;
} parser;

static void set_err(parser *p, const char *msg) {
    if (p->err && p->err_sz) {
        snprintf(p->err, p->err_sz, "%s", msg);
    }
}

static void skip_ws(parser *p) {
    while (p->pos < p->len && isspace((unsigned char)p->text[p->pos])) {
        p->pos++;
    }
}

static vsm_json *new_value(vsm_json_type type) {
    vsm_json *value = calloc(1, sizeof(*value));
    if (value) {
        value->type = type;
    }
    return value;
}

static vsm_json *parse_value(parser *p, int depth);

static int parse_string_raw(parser *p, char **out, size_t *out_len) {
    size_t start;
    size_t cap = 0;
    size_t n = 0;
    char *buf;

    if (p->pos >= p->len || p->text[p->pos] != '"') {
        set_err(p, "expected string");
        return -1;
    }
    p->pos++;
    start = p->pos;
    buf = malloc(VSM_JSON_MAX_STRING + 1);
    if (!buf) {
        set_err(p, "out of memory");
        return -1;
    }
    cap = VSM_JSON_MAX_STRING + 1;
    (void)start;

    while (p->pos < p->len) {
        unsigned char ch = (unsigned char)p->text[p->pos++];
        if (ch == '"') {
            buf[n] = '\0';
            *out = buf;
            *out_len = n;
            return 0;
        }
        if (ch == '\\') {
            if (p->pos >= p->len) {
                free(buf);
                set_err(p, "unterminated escape");
                return -1;
            }
            ch = (unsigned char)p->text[p->pos++];
            switch (ch) {
            case '"':
            case '\\':
            case '/':
                break;
            case 'b':
                ch = '\b';
                break;
            case 'f':
                ch = '\f';
                break;
            case 'n':
                ch = '\n';
                break;
            case 'r':
                ch = '\r';
                break;
            case 't':
                ch = '\t';
                break;
            default:
                free(buf);
                set_err(p, "unsupported escape");
                return -1;
            }
        } else if (ch < 0x20) {
            free(buf);
            set_err(p, "control character in string");
            return -1;
        }
        if (n >= VSM_JSON_MAX_STRING) {
            free(buf);
            set_err(p, "string too long");
            return -1;
        }
        buf[n++] = (char)ch;
        (void)cap;
    }
    free(buf);
    set_err(p, "unterminated string");
    return -1;
}

static vsm_json *parse_string(parser *p) {
    vsm_json *value = new_value(VSM_JSON_STRING);
    if (!value) {
        set_err(p, "out of memory");
        return NULL;
    }
    if (parse_string_raw(p, &value->as.string.data, &value->as.string.len) != 0) {
        free(value);
        return NULL;
    }
    return value;
}

static vsm_json *parse_number(parser *p) {
    size_t start = p->pos;
    long sign = 1;
    long value = 0;
    int digits = 0;

    if (p->text[p->pos] == '-') {
        sign = -1;
        p->pos++;
    }
    while (p->pos < p->len && isdigit((unsigned char)p->text[p->pos])) {
        int digit = p->text[p->pos] - '0';
        if (value > (9223372036854775807L - digit) / 10) {
            set_err(p, "number overflow");
            return NULL;
        }
        value = value * 10 + digit;
        p->pos++;
        digits++;
    }
    if (!digits || (p->pos < p->len && (p->text[p->pos] == '.' || p->text[p->pos] == 'e' ||
                                        p->text[p->pos] == 'E'))) {
        p->pos = start;
        set_err(p, "only integer numbers are accepted");
        return NULL;
    }
    {
        vsm_json *node = new_value(VSM_JSON_NUMBER);
        if (!node) {
            set_err(p, "out of memory");
            return NULL;
        }
        node->as.number = sign * value;
        return node;
    }
}

static vsm_json *parse_array(parser *p, int depth) {
    vsm_json *node = new_value(VSM_JSON_ARRAY);
    if (!node) {
        set_err(p, "out of memory");
        return NULL;
    }
    p->pos++;
    skip_ws(p);
    if (p->pos < p->len && p->text[p->pos] == ']') {
        p->pos++;
        return node;
    }
    while (p->pos < p->len) {
        vsm_json *item;
        vsm_json **grown;
        if (node->as.array.count >= VSM_JSON_MAX_ITEMS) {
            vsm_json_free(node);
            set_err(p, "too many array items");
            return NULL;
        }
        item = parse_value(p, depth + 1);
        if (!item) {
            vsm_json_free(node);
            return NULL;
        }
        grown = realloc(node->as.array.items, (node->as.array.count + 1) * sizeof(*grown));
        if (!grown) {
            vsm_json_free(item);
            vsm_json_free(node);
            set_err(p, "out of memory");
            return NULL;
        }
        node->as.array.items = grown;
        node->as.array.items[node->as.array.count++] = item;
        skip_ws(p);
        if (p->pos < p->len && p->text[p->pos] == ',') {
            p->pos++;
            skip_ws(p);
            continue;
        }
        if (p->pos < p->len && p->text[p->pos] == ']') {
            p->pos++;
            return node;
        }
        vsm_json_free(node);
        set_err(p, "expected comma or array end");
        return NULL;
    }
    vsm_json_free(node);
    set_err(p, "unterminated array");
    return NULL;
}

static vsm_json *parse_object(parser *p, int depth) {
    vsm_json *node = new_value(VSM_JSON_OBJECT);
    if (!node) {
        set_err(p, "out of memory");
        return NULL;
    }
    p->pos++;
    skip_ws(p);
    if (p->pos < p->len && p->text[p->pos] == '}') {
        p->pos++;
        return node;
    }
    while (p->pos < p->len) {
        char *key = NULL;
        size_t key_len = 0;
        vsm_json *value;
        char **keys;
        vsm_json **values;
        if (node->as.object.count >= VSM_JSON_MAX_KEYS) {
            vsm_json_free(node);
            set_err(p, "too many object keys");
            return NULL;
        }
        if (parse_string_raw(p, &key, &key_len) != 0) {
            vsm_json_free(node);
            return NULL;
        }
        (void)key_len;
        skip_ws(p);
        if (p->pos >= p->len || p->text[p->pos] != ':') {
            free(key);
            vsm_json_free(node);
            set_err(p, "expected colon");
            return NULL;
        }
        p->pos++;
        value = parse_value(p, depth + 1);
        if (!value) {
            free(key);
            vsm_json_free(node);
            return NULL;
        }
        keys = realloc(node->as.object.keys, (node->as.object.count + 1) * sizeof(*keys));
        values = realloc(node->as.object.values, (node->as.object.count + 1) * sizeof(*values));
        if (!keys || !values) {
            free(key);
            vsm_json_free(value);
            if (keys) {
                node->as.object.keys = keys;
            }
            if (values) {
                node->as.object.values = values;
            }
            vsm_json_free(node);
            set_err(p, "out of memory");
            return NULL;
        }
        node->as.object.keys = keys;
        node->as.object.values = values;
        node->as.object.keys[node->as.object.count] = key;
        node->as.object.values[node->as.object.count] = value;
        node->as.object.count++;
        skip_ws(p);
        if (p->pos < p->len && p->text[p->pos] == ',') {
            p->pos++;
            skip_ws(p);
            continue;
        }
        if (p->pos < p->len && p->text[p->pos] == '}') {
            p->pos++;
            return node;
        }
        vsm_json_free(node);
        set_err(p, "expected comma or object end");
        return NULL;
    }
    vsm_json_free(node);
    set_err(p, "unterminated object");
    return NULL;
}

static vsm_json *parse_value(parser *p, int depth) {
    skip_ws(p);
    if (depth > VSM_JSON_MAX_DEPTH) {
        set_err(p, "JSON too deep");
        return NULL;
    }
    if (p->pos >= p->len) {
        set_err(p, "unexpected end of JSON");
        return NULL;
    }
    switch (p->text[p->pos]) {
    case '{':
        return parse_object(p, depth);
    case '[':
        return parse_array(p, depth);
    case '"':
        return parse_string(p);
    case 't':
        if (p->pos + 4 <= p->len && strncmp(p->text + p->pos, "true", 4) == 0) {
            vsm_json *node = new_value(VSM_JSON_BOOL);
            p->pos += 4;
            if (node) {
                node->as.boolean = 1;
            }
            return node;
        }
        break;
    case 'f':
        if (p->pos + 5 <= p->len && strncmp(p->text + p->pos, "false", 5) == 0) {
            vsm_json *node = new_value(VSM_JSON_BOOL);
            p->pos += 5;
            if (node) {
                node->as.boolean = 0;
            }
            return node;
        }
        break;
    case 'n':
        if (p->pos + 4 <= p->len && strncmp(p->text + p->pos, "null", 4) == 0) {
            p->pos += 4;
            return new_value(VSM_JSON_NULL);
        }
        break;
    default:
        if (p->text[p->pos] == '-' || isdigit((unsigned char)p->text[p->pos])) {
            return parse_number(p);
        }
        break;
    }
    set_err(p, "unexpected JSON token");
    return NULL;
}

vsm_json *vsm_json_parse(const char *text, size_t len, char *err, size_t err_sz) {
    parser p;
    vsm_json *root;
    p.text = text;
    p.len = len;
    p.pos = 0;
    p.err = err;
    p.err_sz = err_sz;
    if (err && err_sz) {
        err[0] = '\0';
    }
    root = parse_value(&p, 0);
    if (!root) {
        return NULL;
    }
    skip_ws(&p);
    if (p.pos != p.len) {
        vsm_json_free(root);
        set_err(&p, "trailing JSON data");
        return NULL;
    }
    return root;
}

void vsm_json_free(vsm_json *root) {
    size_t i;
    if (!root) {
        return;
    }
    switch (root->type) {
    case VSM_JSON_STRING:
        free(root->as.string.data);
        break;
    case VSM_JSON_ARRAY:
        for (i = 0; i < root->as.array.count; i++) {
            vsm_json_free(root->as.array.items[i]);
        }
        free(root->as.array.items);
        break;
    case VSM_JSON_OBJECT:
        for (i = 0; i < root->as.object.count; i++) {
            free(root->as.object.keys[i]);
            vsm_json_free(root->as.object.values[i]);
        }
        free(root->as.object.keys);
        free(root->as.object.values);
        break;
    default:
        break;
    }
    free(root);
}

vsm_json *vsm_json_get(vsm_json *obj, const char *key) {
    size_t i;
    if (!obj || obj->type != VSM_JSON_OBJECT || !key) {
        return NULL;
    }
    for (i = 0; i < obj->as.object.count; i++) {
        if (strcmp(obj->as.object.keys[i], key) == 0) {
            return obj->as.object.values[i];
        }
    }
    return NULL;
}

const char *vsm_json_string(const vsm_json *value) {
    if (!value || value->type != VSM_JSON_STRING) {
        return NULL;
    }
    return value->as.string.data;
}

long vsm_json_number(const vsm_json *value, long fallback) {
    if (!value || value->type != VSM_JSON_NUMBER) {
        return fallback;
    }
    return value->as.number;
}

int vsm_json_bool(const vsm_json *value, int fallback) {
    if (!value || value->type != VSM_JSON_BOOL) {
        return fallback;
    }
    return value->as.boolean;
}

size_t vsm_json_escape(const char *in, char *out, size_t out_sz) {
    size_t n = 0;
    if (!out || out_sz == 0) {
        return 0;
    }
    if (!in) {
        out[0] = '\0';
        return 0;
    }
    while (*in && n + 2 < out_sz) {
        unsigned char ch = (unsigned char)*in++;
        if (ch == '"' || ch == '\\') {
            if (n + 3 >= out_sz) {
                break;
            }
            out[n++] = '\\';
            out[n++] = (char)ch;
        } else if (ch < 0x20) {
            out[n++] = ' ';
        } else {
            out[n++] = (char)ch;
        }
    }
    out[n] = '\0';
    return n;
}
