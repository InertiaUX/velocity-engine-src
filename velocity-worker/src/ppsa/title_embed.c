#include "ppsa_embed.h"
#include "title_install.h"
#include "title_present.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int ensure_dir(const char *path) {
    if (mkdir(path, 0755) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int write_blob(const char *path, const unsigned char *data, size_t len) {
    FILE *out;
    if (!path || !data || len == 0) {
        return -1;
    }
    out = fopen(path, "wb");
    if (!out) {
        return -1;
    }
    if (fwrite(data, 1, len, out) != len) {
        fclose(out);
        return -1;
    }
    return fclose(out) == 0 ? 0 : -1;
}

int v_title_install_embedded(char *detail, size_t detail_sz) {
    const char *stage = "/data/velocity/app/PPSA11011";
    size_t eboot_len = 0;
    size_t param_len = 0;
    size_t param_system_len = 0;
    size_t icon_len = 0;
    const unsigned char *eboot;
    const unsigned char *param;
    const unsigned char *param_system;
    const unsigned char *icon;

    if (v_title_is_installed()) {
        if (detail && detail_sz) {
            snprintf(detail, detail_sz, "title already installed");
        }
        return v_title_install_from_dir(NULL, detail, detail_sz);
    }
    if (!v_ppsa_embed_ready()) {
        if (detail && detail_sz) {
            snprintf(detail, detail_sz, "embedded title package is missing");
        }
        return V_TITLE_FAILED;
    }
    eboot = v_ppsa_embed_eboot(&eboot_len);
    param = v_ppsa_embed_param(&param_len);
    param_system = v_ppsa_embed_param_system(&param_system_len);
    icon = v_ppsa_embed_icon(&icon_len);
    if (ensure_dir("/data/velocity") != 0 || ensure_dir("/data/velocity/app") != 0 ||
        ensure_dir(stage) != 0 || ensure_dir("/data/velocity/app/PPSA11011/sce_sys") != 0 ||
        write_blob("/data/velocity/app/PPSA11011/eboot.bin", eboot, eboot_len) != 0 ||
        write_blob("/data/velocity/app/PPSA11011/sce_sys/param.json", param, param_len) != 0 ||
        write_blob("/data/velocity/app/PPSA11011/sce_sys/param.json.system", param_system, param_system_len) != 0 ||
        write_blob("/data/velocity/app/PPSA11011/sce_sys/icon0.png", icon, icon_len) != 0) {
        if (detail && detail_sz) {
            snprintf(detail, detail_sz, "embedded title package could not be written");
        }
        return V_TITLE_FAILED;
    }
    return v_title_install_from_dir(stage, detail, detail_sz);
}
