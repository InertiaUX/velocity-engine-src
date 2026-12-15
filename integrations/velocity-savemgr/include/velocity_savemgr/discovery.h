#ifndef VELOCITY_SAVEMGR_DISCOVERY_H
#define VELOCITY_SAVEMGR_DISCOVERY_H

#include "velocity_savemgr/app.h"
#include <stddef.h>

#define VSM_DISCOVERY_PORT 8798
#define VSM_DISCOVERY_INTERVAL_SEC 2

int vsm_discovery_format_beacon(const vsm_app *app, unsigned http_port, char *out, size_t out_sz);
int vsm_discovery_start(vsm_app *app, const char *bind_addr, unsigned http_port);
/* Test helper: lets a later vsm_discovery_start run again in the same process. */
void vsm_discovery_reset(void);

#endif
