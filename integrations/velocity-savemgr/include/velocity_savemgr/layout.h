#ifndef VELOCITY_SAVEMGR_LAYOUT_H
#define VELOCITY_SAVEMGR_LAYOUT_H

#include "velocity_savemgr/adapter.h"
#include <stddef.h>

int vsm_process_is_console(void);
int vsm_layout_prepare(vsm_adapter *adapter);
int vsm_ensure_dir(const char *path);
int vsm_copy_file(const char *src, const char *dst);
int vsm_path_is_dir(const char *path);
int vsm_path_is_reg(const char *path);
long vsm_path_size(const char *path);

#endif
