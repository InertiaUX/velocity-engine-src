#ifndef VELOCITY_SFO_H
#define VELOCITY_SFO_H

#include <stddef.h>
#include <stdint.h>

#define V_MAX_SFO_KEYS 64
#define V_MAX_SFO_KEY 64
#define V_MAX_SFO_VALUE 256

typedef enum {
    V_SFO_TYPE_UTF8_SPECIAL = 1,
    V_SFO_TYPE_UTF8 = 2,
    V_SFO_TYPE_UINT32 = 3
} v_sfo_type;

typedef struct {
    char key[V_MAX_SFO_KEY];
    v_sfo_type type;
    char value[V_MAX_SFO_VALUE];
} v_sfo_entry;

typedef struct {
    v_sfo_entry items[V_MAX_SFO_KEYS];
    size_t count;
    size_t skipped;
} v_sfo_document;

const char *v_sfo_type_name(v_sfo_type type);

/* Safe parse of untrusted SFO bytes. Returns 0 on success, -1 on invalid. */
int v_sfo_parse(const uint8_t *bytes, size_t len, v_sfo_document *doc);
const v_sfo_entry *v_sfo_get(const v_sfo_document *doc, const char *key);

/* Search a bounded buffer for an SFO magic and parse the first match. */
int v_sfo_parse_embedded(const uint8_t *bytes, size_t len, v_sfo_document *doc);

/* Patch an existing key in place. New values must fit the original field. */
int v_sfo_patch_value(uint8_t *bytes, size_t len, const char *key, const char *value);

/* Write ACCOUNT_ID. An 8-byte format 0x0004 field stores the 16-hex id as
 * little-endian bytes. A UTF-8 field stores the hex text when it fits. */
int v_sfo_patch_account_id(uint8_t *bytes, size_t len, const char *account_id);

#endif
