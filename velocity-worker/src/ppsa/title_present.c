#include "title_present.h"

#include <sys/stat.h>

int v_title_file_present(const char *path) {
    struct stat st;
    if (!path || !path[0]) {
        return 0;
    }
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int v_title_installed_at(const char *eboot_path, const char *param_path) {
    return v_title_file_present(eboot_path) && v_title_file_present(param_path);
}

int v_title_is_installed(void) {
    return v_title_installed_at(VELOCITY_TITLE_EBOOT, VELOCITY_TITLE_PARAM);
}
