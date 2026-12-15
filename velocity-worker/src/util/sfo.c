#include "velocity/sfo.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* PARAM.SFO / PSF index, little-endian:
 *
 *   header    20 bytes: magic(4) version(4) key_table_off(4) data_table_off(4) entries(4)
 *   index     entries * 16 bytes each:
 *               0..1   key offset (u16, relative to key_table_off)
 *               2..3   format (u16): 0x0004 binary/utf8 special, 0x0204 utf8, 0x0404 uint32
 *               4..7   data length (u32)
 *               8..11  max length (u32)
 *              12..15  data offset (u32, relative to data_table_off)
 *   key table null-terminated strings
 *   data table values
 *
 * Unsupported entry formats are skipped without failing the whole file.
 * An 8-byte ACCOUNT_ID stored as format 0x0004 is exposed as 16 hex characters
 * of the little-endian integer. */

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

const char *v_sfo_type_name(v_sfo_type type) {
    switch (type) {
        case V_SFO_TYPE_UTF8_SPECIAL: return "utf8_special";
        case V_SFO_TYPE_UTF8: return "utf8";
        case V_SFO_TYPE_UINT32: return "uint32";
        default: return "unknown";
    }
}

static int field_is_binary(const uint8_t *data, uint32_t data_len) {
    uint32_t i;
    for (i = 0; i < data_len; ++i) {
        if (data[i] == 0) break;
        if (data[i] < 0x20 || data[i] > 0x7e) return 1;
    }
    return 0;
}

static void format_le_hex(const uint8_t *data, uint32_t nbytes, char *out, size_t out_sz) {
    static const char hex[] = "0123456789abcdef";
    uint32_t i;
    size_t n = 0;
    if (out_sz == 0) return;
    for (i = nbytes; i > 0 && n + 2 < out_sz; --i) {
        out[n++] = hex[(data[i - 1] >> 4) & 0x0F];
        out[n++] = hex[data[i - 1] & 0x0F];
    }
    out[n] = '\0';
}

static int decode_utf8(const uint8_t *bytes, size_t len, uint32_t data_table_off,
                       uint32_t data_rel, uint32_t data_len, v_sfo_entry *entry,
                       v_sfo_type type) {
    uint64_t data_abs = (uint64_t)data_table_off + data_rel;
    size_t n;
    if (data_len == 0 || data_abs >= len || data_abs + data_len > len) return -1;
    if (data_len >= sizeof(entry->value)) return -1;
    memcpy(entry->value, bytes + data_abs, data_len);
    entry->value[data_len] = '\0';
    n = strnlen(entry->value, data_len);
    entry->value[n] = '\0';
    entry->type = type;
    return 0;
}

static int decode_special(const uint8_t *bytes, size_t len, uint32_t data_table_off,
                          uint32_t data_rel, uint32_t data_len, const char *key,
                          v_sfo_entry *entry) {
    uint64_t data_abs = (uint64_t)data_table_off + data_rel;
    if (data_len == 0 || data_abs >= len || data_abs + data_len > len) return -1;
    if (data_len == 8 && key && strcmp(key, "ACCOUNT_ID") == 0 &&
        field_is_binary(bytes + data_abs, data_len)) {
        format_le_hex(bytes + data_abs, data_len, entry->value, sizeof(entry->value));
        entry->type = V_SFO_TYPE_UTF8_SPECIAL;
        return 0;
    }
    /* SAVEDATA_BLOCKS / SYSTEM_BLOCKS are 4- or 8-byte little-endian counts.
     * They often look like short UTF-8 ("@") when the first byte is printable
     * and the rest is zero, so decode them as integers before the string path. */
    if (key && (strcmp(key, "SAVEDATA_BLOCKS") == 0 || strcmp(key, "SYSTEM_BLOCKS") == 0) &&
        (data_len == 4 || data_len == 8)) {
        uint64_t value = data_len >= 8
                             ? ((uint64_t)rd32(bytes + data_abs) |
                                ((uint64_t)rd32(bytes + data_abs + 4) << 32))
                             : (uint64_t)rd32(bytes + data_abs);
        snprintf(entry->value, sizeof(entry->value), "%llu", (unsigned long long)value);
        entry->type = V_SFO_TYPE_UINT32;
        return 0;
    }
    if (field_is_binary(bytes + data_abs, data_len)) {
        if ((size_t)data_len * 2 + 1 > sizeof(entry->value)) return -1;
        format_le_hex(bytes + data_abs, data_len, entry->value, sizeof(entry->value));
        entry->type = V_SFO_TYPE_UTF8_SPECIAL;
        return 0;
    }
    return decode_utf8(bytes, len, data_table_off, data_rel, data_len, entry, V_SFO_TYPE_UTF8_SPECIAL);
}

int v_sfo_parse(const uint8_t *bytes, size_t len, v_sfo_document *doc) {
    if (!bytes || !doc || len < 20) return -1;
    memset(doc, 0, sizeof(*doc));
    if (memcmp(bytes, "\x00PSF", 4) != 0) return -1;
    uint32_t key_table_off = rd32(bytes + 8);
    uint32_t data_table_off = rd32(bytes + 12);
    uint32_t entries = rd32(bytes + 16);
    if (entries > V_MAX_SFO_KEYS) return -1;
    if (key_table_off < 20 || data_table_off < key_table_off) return -1;
    if ((uint64_t)20 + (uint64_t)entries * 16 > len) return -1;
    if (key_table_off > len || data_table_off > len) return -1;

    for (uint32_t i = 0; i < entries; ++i) {
        const uint8_t *idx = bytes + 20 + i * 16;
        uint16_t key_rel = rd16(idx);
        uint16_t format = rd16(idx + 2);
        uint32_t data_len = rd32(idx + 4);
        uint32_t data_rel = rd32(idx + 12);
        uint64_t key_abs = (uint64_t)key_table_off + key_rel;
        if (key_abs >= len) { doc->skipped++; continue; }
        const char *key = (const char *)(bytes + key_abs);
        size_t key_remain = len - (size_t)key_abs;
        size_t klen = strnlen(key, key_remain);
        if (klen == 0 || klen >= V_MAX_SFO_KEY) {
            doc->skipped++;
            continue;
        }

        v_sfo_entry tmp;
        memset(&tmp, 0, sizeof(tmp));
        memcpy(tmp.key, key, klen);
        tmp.key[klen] = '\0';

        int decoded = 0;
        uint64_t data_abs = (uint64_t)data_table_off + data_rel;
        int in_bounds = data_len > 0 && data_abs < len && data_abs + data_len <= len;
        int too_large = data_len >= sizeof(tmp.value) ||
                        (format == 0x0004 && (size_t)data_len * 2 + 1 > sizeof(tmp.value));
        if (format == 0x0204) {
            decoded = decode_utf8(bytes, len, data_table_off, data_rel, data_len, &tmp, V_SFO_TYPE_UTF8) == 0;
            if (!decoded) {
                if (in_bounds && too_large) {
                    doc->skipped++;
                    continue;
                }
                return -1;
            }
        } else if (format == 0x0004) {
            decoded = decode_special(bytes, len, data_table_off, data_rel, data_len, tmp.key, &tmp) == 0;
            if (!decoded) {
                if (in_bounds && too_large) {
                    doc->skipped++;
                    continue;
                }
                return -1;
            }
        } else if (format == 0x0404) {
            if (data_len < 4) return -1;
            uint64_t data_abs = (uint64_t)data_table_off + data_rel;
            if (data_abs >= len || data_abs + 4 > len) return -1;
            snprintf(tmp.value, sizeof(tmp.value), "%u", (unsigned int)rd32(bytes + data_abs));
            tmp.type = V_SFO_TYPE_UINT32;
            decoded = 1;
        } else {
            doc->skipped++;
            continue;
        }

        if (decoded) {
            doc->items[doc->count++] = tmp;
        }
        if (doc->count >= V_MAX_SFO_KEYS) break;
    }
    return 0;
}

const v_sfo_entry *v_sfo_get(const v_sfo_document *doc, const char *key) {
    if (!doc || !key) return NULL;
    for (size_t i = 0; i < doc->count; ++i) {
        if (strcmp(doc->items[i].key, key) == 0) return &doc->items[i];
    }
    return NULL;
}

int v_sfo_parse_embedded(const uint8_t *bytes, size_t len, v_sfo_document *doc) {
    if (!bytes || !doc || len < 20) return -1;
    for (size_t i = 0; i + 20 <= len; ++i) {
        if (memcmp(bytes + i, "\x00PSF", 4) == 0) {
            if (v_sfo_parse(bytes + i, len - i, doc) == 0) return 0;
        }
    }
    return -1;
}

static int find_entry(uint8_t *bytes, size_t len, const char *key, uint8_t **idx_out,
                      uint16_t *format_out, uint32_t *data_len_out, uint32_t *max_len_out,
                      uint64_t *data_abs_out) {
    uint32_t key_table_off;
    uint32_t data_table_off;
    uint32_t entries;
    uint32_t i;
    if (!bytes || !key || len < 20) return -1;
    if (memcmp(bytes, "\x00PSF", 4) != 0) return -1;
    key_table_off = rd32(bytes + 8);
    data_table_off = rd32(bytes + 12);
    entries = rd32(bytes + 16);
    if (entries > V_MAX_SFO_KEYS) return -1;
    if ((uint64_t)20 + (uint64_t)entries * 16 > len) return -1;
    for (i = 0; i < entries; ++i) {
        uint8_t *idx = bytes + 20 + i * 16;
        uint16_t key_rel = rd16(idx);
        uint32_t data_rel = rd32(idx + 12);
        uint64_t key_abs = (uint64_t)key_table_off + key_rel;
        uint64_t data_abs;
        const char *found;
        if (key_abs >= len) continue;
        found = (const char *)(bytes + key_abs);
        if (strcmp(found, key) != 0) continue;
        data_abs = (uint64_t)data_table_off + data_rel;
        *idx_out = idx;
        *format_out = rd16(idx + 2);
        *data_len_out = rd32(idx + 4);
        *max_len_out = rd32(idx + 8);
        *data_abs_out = data_abs;
        return 0;
    }
    return -1;
}

static uint32_t field_capacity(uint32_t data_len, uint32_t max_len) {
    return max_len > data_len ? max_len : data_len;
}

int v_sfo_patch_value(uint8_t *bytes, size_t len, const char *key, const char *value) {
    uint8_t *idx = NULL;
    uint16_t format = 0;
    uint32_t data_len = 0;
    uint32_t max_len = 0;
    uint64_t data_abs = 0;
    uint32_t cap;
    if (!value) return -1;
    if (find_entry(bytes, len, key, &idx, &format, &data_len, &max_len, &data_abs) != 0) return -1;
    cap = field_capacity(data_len, max_len);
    if (data_abs >= len || data_abs + cap > len) return -1;
    if (format == 0x0404) {
        if (data_len < 4) return -1;
        wr32(bytes + data_abs, (uint32_t)strtoul(value, NULL, 0));
        return 0;
    }
    if (format == 0x0204 || format == 0x0004) {
        size_t n = strlen(value);
        /* Text writes must fit the field. A 16-character hex account id does
         * not fit an 8-byte ACCOUNT_ID field. */
        if (n + 1 > cap) return -1;
        memset(bytes + data_abs, 0, cap);
        memcpy(bytes + data_abs, value, n);
        if (n + 1 > data_len) wr32(idx + 4, (uint32_t)(n + 1));
        return 0;
    }
    return -1;
}

static int decode_account_le(const char *account_id, uint8_t out[8]) {
    size_t i;
    if (!account_id || strlen(account_id) != 16) return -1;
    for (i = 0; i < 8; ++i) {
        int hi = hex_nibble(account_id[(7 - i) * 2]);
        int lo = hex_nibble(account_id[(7 - i) * 2 + 1]);
        if (hi < 0 || lo < 0) return -1;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

int v_sfo_patch_account_id(uint8_t *bytes, size_t len, const char *account_id) {
    uint8_t *idx = NULL;
    uint16_t format = 0;
    uint32_t data_len = 0;
    uint32_t max_len = 0;
    uint64_t data_abs = 0;
    uint8_t raw[8];
    uint32_t cap;
    if (!account_id) return -1;
    if (find_entry(bytes, len, "ACCOUNT_ID", &idx, &format, &data_len, &max_len, &data_abs) != 0) {
        return -1;
    }
    cap = field_capacity(data_len, max_len);
    if (data_abs >= len || data_abs + cap > len) return -1;
    if (format == 0x0004 && cap >= 8 && decode_account_le(account_id, raw) == 0) {
        memset(bytes + data_abs, 0, cap);
        memcpy(bytes + data_abs, raw, 8);
        if (data_len < 8) wr32(idx + 4, 8);
        return 0;
    }
    return v_sfo_patch_value(bytes, len, "ACCOUNT_ID", account_id);
}
