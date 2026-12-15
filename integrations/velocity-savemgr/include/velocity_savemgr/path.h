#ifndef VELOCITY_SAVEMGR_PATH_H
#define VELOCITY_SAVEMGR_PATH_H

#include <stddef.h>

int vsm_id_ok(const char *id);
int vsm_query_value_ok(const char *value);
int vsm_join_under(const char *root, const char *rel, char *out, size_t out_sz);
int vsm_static_rel_ok(const char *rel);

#endif
