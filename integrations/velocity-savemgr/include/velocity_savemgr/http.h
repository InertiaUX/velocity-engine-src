#ifndef VELOCITY_SAVEMGR_HTTP_H
#define VELOCITY_SAVEMGR_HTTP_H

#include "velocity_savemgr/app.h"
#include "velocity_savemgr/error.h"

typedef struct {
    int status;
    vsm_error_code code;
    char message[128];
} vsm_parse_result;

int vsm_http_parse(const char *raw, size_t raw_len, vsm_request *req, vsm_parse_result *parse);
int vsm_http_serve(vsm_app *app, const char *bind_addr, unsigned port);

#endif
