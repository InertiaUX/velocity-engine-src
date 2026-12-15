#ifndef VELOCITY_TITLE_INSTALL_H
#define VELOCITY_TITLE_INSTALL_H

#include <stddef.h>

enum {
    V_TITLE_SKIPPED = 0,
    V_TITLE_INSTALLED = 1,
    V_TITLE_FAILED = -1
};

int v_title_install_from_dir(const char *src, char *detail, size_t detail_sz);
int v_title_install_embedded(char *detail, size_t detail_sz);

#endif
