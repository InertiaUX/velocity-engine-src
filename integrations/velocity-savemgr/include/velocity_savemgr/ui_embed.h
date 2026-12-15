#ifndef VELOCITY_SAVEMGR_UI_EMBED_H
#define VELOCITY_SAVEMGR_UI_EMBED_H

#include <stddef.h>

int vsm_ui_embed_find(const char *rel, const char **data, size_t *len, const char **content_type);

#endif
