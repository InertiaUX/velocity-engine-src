#ifndef VELOCITY_JSON_H
#define VELOCITY_JSON_H

#include <stddef.h>
#include <stdio.h>

/* Minimal JSON value tree for reading/writing the versioned job contract.
 * Intended for untrusted input: bounded depth and bounded element counts. */

#define VJSON_MAX_DEPTH 16

typedef enum {
    VJ_NULL = 0,
    VJ_BOOL,
    VJ_NUMBER,
    VJ_STRING,
    VJ_ARRAY,
    VJ_OBJECT
} vjson_type;

typedef struct vjson vjson;

struct vjson {
    vjson_type type;
    union {
        int boolean;
        double number;
        struct { char *data; size_t len; } string;
        struct { vjson **items; size_t count; } array;
        struct { char **keys; vjson **values; size_t count; } object;
    } as;
};

/* Parse JSON text. Returns NULL on error; writes a short reason to err. */
vjson *vjson_parse(const char *text, size_t len, char *err, size_t err_sz);
void vjson_free(vjson *root);

/* Accessors. These do not allocate; returned pointers are owned by the tree. */
vjson *vjson_get(vjson *obj, const char *key);
const char *vjson_string(vjson *v);
int vjson_bool(vjson *v, int default_value);
long vjson_int(vjson *v, long default_value);
size_t vjson_array_len(vjson *v);
vjson *vjson_array_at(vjson *v, size_t index);

/* Escape a string into a JSON string body (without quotes). Returns written bytes. */
size_t vjson_escape(const char *in, char *out, size_t out_sz);

/* Write helpers for result JSON. */
void vjson_write_string(FILE *out, const char *s);

#endif
