#include "velocity/error.h"
#include <stdio.h>
#include <string.h>

const char *v_error_code_name(v_error_code code) {
    switch (code) {
        case VERR_OK: return "OK";
        case VERR_INVALID_ARGUMENT: return "INVALID_ARGUMENT";
        case VERR_INVALID_JOB: return "INVALID_JOB";
        case VERR_UNSUPPORTED_PLATFORM: return "UNSUPPORTED_PLATFORM";
        case VERR_UNSUPPORTED_OPERATION: return "UNSUPPORTED_OPERATION";
        case VERR_NOT_IMPLEMENTED: return "NOT_IMPLEMENTED";
        case VERR_IO: return "IO_ERROR";
        case VERR_NOT_FOUND: return "NOT_FOUND";
        case VERR_PERMISSION: return "PERMISSION_DENIED";
        case VERR_VALIDATION_FAILED: return "VALIDATION_FAILED";
        case VERR_CHECKSUM_MISMATCH: return "CHECKSUM_MISMATCH";
        case VERR_TIMEOUT: return "TIMEOUT";
        case VERR_CANCELLED: return "CANCELLED";
        case VERR_INTERNAL: return "INTERNAL_ERROR";
        default: return "UNKNOWN_ERROR";
    }
}

void v_error_set(v_error *err, v_error_code code, const char *message, const char *detail) {
    if (!err) return;
    err->code = code;
    snprintf(err->message, sizeof(err->message), "%s", message ? message : v_error_code_name(code));
    snprintf(err->detail, sizeof(err->detail), "%s", detail ? detail : "");
}

void v_error_clear(v_error *err) {
    if (!err) return;
    err->code = VERR_OK;
    err->message[0] = '\0';
    err->detail[0] = '\0';
}

int v_error_is_ok(const v_error *err) {
    return err == NULL || err->code == VERR_OK;
}
