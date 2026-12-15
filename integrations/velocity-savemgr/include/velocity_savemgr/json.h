#ifndef VELOCITY_SAVEMGR_JSON_H
#define VELOCITY_SAVEMGR_JSON_H

#include <stddef.h>

#define VSM_JSON_MAX_DEPTH 8
#define VSM_JSON_MAX_KEYS 32
#define VSM_JSON_MAX_ITEMS 64
#define VSM_JSON_MAX_STRING 4096

typedef enum {
    VSM_JSON_NULL = 0,
    VSM_JSON_BOOL,
    VSM_JSON_NUMBER,
    VSM_JSON_STRING,
    VSM_JSON_ARRAY,
    VSM_JSON_OBJECT
} vsm_json_type;

typedef struct vsm_json vsm_json;

struct vsm_json {
    vsm_json_type type;
    union {
        int boolean;
        long number;
        struct {
            char *data;
            size_t len;
        } string;
        struct {
            vsm_json **items;
            size_t count;
        } array;
        struct {
            char **keys;
            vsm_json **values;
            size_t count;
        } object;
    } as;
};

vsm_json *vsm_json_parse(const char *text, size_t len, char *err, size_t err_sz);
void vsm_json_free(vsm_json *root);
vsm_json *vsm_json_get(vsm_json *obj, const char *key);
const char *vsm_json_string(const vsm_json *value);
long vsm_json_number(const vsm_json *value, long fallback);
int vsm_json_bool(const vsm_json *value, int fallback);
size_t vsm_json_escape(const char *in, char *out, size_t out_sz);

#endif
