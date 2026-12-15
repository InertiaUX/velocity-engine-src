#ifndef VELOCITY_FSUTIL_H
#define VELOCITY_FSUTIL_H

#include <stddef.h>
#include "velocity/config.h"

int v_make_workspace(const v_config *cfg, const char *job_id, char *out, size_t out_sz);
int v_cleanup_workspace(const char *path);
int v_path_is_symlink(const char *path);
int v_copy_path(const char *src, const char *dst, int *skipped_symlinks);
int v_id_is_safe(const char *id);

#endif
