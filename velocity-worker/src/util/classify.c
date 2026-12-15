#include "velocity/classify.h"
#include <string.h>
#include <strings.h>

const char *v_container_kind_name(v_container_kind kind) {
    switch (kind) {
        case V_CONTAINER_SFO: return "sfo";
        case V_CONTAINER_ZIP: return "zip";
        case V_CONTAINER_GZIP: return "gzip";
        case V_CONTAINER_PS4_IMAGE: return "ps4_image";
        case V_CONTAINER_PS5_IMAGE: return "ps5_image";
        case V_CONTAINER_SAVE_TREE: return "save_tree";
        case V_CONTAINER_DIRECTORY: return "directory";
        default: return "unknown";
    }
}

const char *v_container_platform_hint(v_container_kind kind) {
    switch (kind) {
        case V_CONTAINER_PS4_IMAGE: return "ps4";
        case V_CONTAINER_PS5_IMAGE: return "ps5";
        default: return "unknown";
    }
}

static int basename_is(const char *path, const char *name) {
    if (!path || !name) return 0;
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    return strcasecmp(base, name) == 0;
}

v_container_kind v_classify_file_header(const char *path, const uint8_t *head,
                                        size_t head_len, uint64_t size) {
    if (head && head_len >= 4 && memcmp(head, "\x00PSF", 4) == 0) return V_CONTAINER_SFO;
    if (head && head_len >= 4 && (memcmp(head, "PK\x03\x04", 4) == 0 ||
                                  memcmp(head, "PK\x05\x06", 4) == 0 ||
                                  memcmp(head, "PK\x07\x08", 4) == 0)) {
        return V_CONTAINER_ZIP;
    }
    if (head && head_len >= 2 && head[0] == 0x1f && head[1] == 0x8b) return V_CONTAINER_GZIP;

    /* Image header byte 0 is a public heuristic: 0x01 PS4, 0x02 PS5.
     * Require a minimum size so tiny files are not mislabeled. */
    if (head && head_len >= 1 && size >= 2048) {
        if (head[0] == 0x01) return V_CONTAINER_PS4_IMAGE;
        if (head[0] == 0x02) return V_CONTAINER_PS5_IMAGE;
    }
    if (path && basename_is(path, "PARAM.SFO")) return V_CONTAINER_SFO;
    return V_CONTAINER_UNKNOWN;
}

v_container_kind v_classify_directory(int has_param_sfo, int has_sce_sys, int has_sdimg) {
    if (has_param_sfo || has_sce_sys) return V_CONTAINER_SAVE_TREE;
    if (has_sdimg) return V_CONTAINER_DIRECTORY;
    return V_CONTAINER_DIRECTORY;
}
