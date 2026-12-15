#ifndef VELOCITY_TITLE_SYSTEM_PARAM_H
#define VELOCITY_TITLE_SYSTEM_PARAM_H

/* Copy the package system param to dst_path, creating the parent directory.
 * package_dir is the staged title root. dst_path is the system param file.
 * Returns 0 on success and -1 on failure. Host tests can call this without
 * the console install libraries. */
int v_title_write_system_param(const char *package_dir, const char *dst_path);

#endif
