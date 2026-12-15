#ifndef VELOCITY_SAVEMGR_ERROR_H
#define VELOCITY_SAVEMGR_ERROR_H

#include <stddef.h>

typedef enum {
    VSM_OK = 0,
    VSM_INVALID_REQUEST,
    VSM_UNAUTHENTICATED,
    VSM_NOT_FOUND,
    VSM_METHOD_NOT_ALLOWED,
    VSM_PAYLOAD_TOO_LARGE,
    VSM_NOT_IMPLEMENTED,
    VSM_IO_ERROR,
    VSM_CONFLICT
} vsm_error_code;

const char *vsm_error_code_name(vsm_error_code code);
int vsm_error_http_status(vsm_error_code code);
void vsm_error_json(vsm_error_code code, const char *message, char *out, size_t out_sz);

#endif
