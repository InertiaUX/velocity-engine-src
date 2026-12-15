#ifndef VELOCITY_ERROR_H
#define VELOCITY_ERROR_H

#include <stddef.h>

typedef enum {
    VERR_OK = 0,
    VERR_INVALID_ARGUMENT,
    VERR_INVALID_JOB,
    VERR_UNSUPPORTED_PLATFORM,
    VERR_UNSUPPORTED_OPERATION,
    VERR_NOT_IMPLEMENTED,
    VERR_IO,
    VERR_NOT_FOUND,
    VERR_PERMISSION,
    VERR_VALIDATION_FAILED,
    VERR_CHECKSUM_MISMATCH,
    VERR_TIMEOUT,
    VERR_CANCELLED,
    VERR_INTERNAL
} v_error_code;

typedef struct {
    v_error_code code;
    char message[256];
    char detail[256];
} v_error;

const char *v_error_code_name(v_error_code code);
void v_error_set(v_error *err, v_error_code code, const char *message, const char *detail);
void v_error_clear(v_error *err);
int v_error_is_ok(const v_error *err);

#endif
