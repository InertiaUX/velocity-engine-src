#include "velocity_savemgr/error.h"

#include <stdio.h>
#include <string.h>

const char *vsm_error_code_name(vsm_error_code code) {
    switch (code) {
    case VSM_OK:
        return "OK";
    case VSM_INVALID_REQUEST:
        return "INVALID_REQUEST";
    case VSM_UNAUTHENTICATED:
        return "UNAUTHENTICATED";
    case VSM_NOT_FOUND:
        return "NOT_FOUND";
    case VSM_METHOD_NOT_ALLOWED:
        return "METHOD_NOT_ALLOWED";
    case VSM_PAYLOAD_TOO_LARGE:
        return "PAYLOAD_TOO_LARGE";
    case VSM_NOT_IMPLEMENTED:
        return "NOT_IMPLEMENTED";
    case VSM_IO_ERROR:
        return "IO_ERROR";
    case VSM_CONFLICT:
        return "CONFLICT";
    }
    return "IO_ERROR";
}

int vsm_error_http_status(vsm_error_code code) {
    switch (code) {
    case VSM_OK:
        return 200;
    case VSM_INVALID_REQUEST:
        return 400;
    case VSM_UNAUTHENTICATED:
        return 401;
    case VSM_NOT_FOUND:
        return 404;
    case VSM_METHOD_NOT_ALLOWED:
        return 405;
    case VSM_PAYLOAD_TOO_LARGE:
        return 413;
    case VSM_NOT_IMPLEMENTED:
        return 501;
    case VSM_IO_ERROR:
        return 500;
    case VSM_CONFLICT:
        return 409;
    }
    return 500;
}

void vsm_error_json(vsm_error_code code, const char *message, char *out, size_t out_sz) {
    const char *safe = message ? message : "Request failed.";
    snprintf(out, out_sz,
             "{\"error\":{\"code\":\"%s\",\"message\":\"%s\"}}",
             vsm_error_code_name(code), safe);
}
