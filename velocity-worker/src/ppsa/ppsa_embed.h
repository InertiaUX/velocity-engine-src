#ifndef VELOCITY_PPSA_EMBED_H
#define VELOCITY_PPSA_EMBED_H

#include <stddef.h>

int v_ppsa_embed_ready(void);
const unsigned char *v_ppsa_embed_eboot(size_t *len);
const unsigned char *v_ppsa_embed_param(size_t *len);
const unsigned char *v_ppsa_embed_param_system(size_t *len);
const unsigned char *v_ppsa_embed_icon(size_t *len);

#endif
