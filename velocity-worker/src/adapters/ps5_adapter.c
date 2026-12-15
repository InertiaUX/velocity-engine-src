#include "velocity/adapter.h"
#include "velocity/inspect.h"
#include "velocity/validate.h"
#include "velocity/transform.h"
#include "velocity/savedata.h"
#include "velocity/ps5_image.h"
#include "velocity/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* PS5 adapter boundary. Host builds can inspect, validate, decrypt already-open
 * trees, resign, and reregion. Encrypted image decrypt/encrypt require the
 * console worker. Neither path claims a verified console load. */

typedef struct {
    int sdk_detected;
    int payload_detected;
} ps5_impl;

#ifdef VELOCITY_PLATFORM_PS5_BUILD
static const v_op_spec PS5_OPS[] = {
    { "inspect", "Payload read-only inspection of readable PS5 save inputs", 1 },
    { "validate", "Payload integrity checks of readable PS5 save inputs", 1 },
    { "decrypt", "Recover the PS5 save key, mount the image, and restore real param metadata", 1 },
    { "encrypt", "Rebuild a PS5 image from the original image, geometry, and open tree", 1 },
    { "resign", "Rewrite ACCOUNT_ID on a save tree or mounted image", 1 },
    { "reregion", "Rewrite TITLE_ID and optional keystone on a save", 1 }
};
#else
static const v_op_spec PS5_OPS[] = {
    { "inspect", "Host-side read-only metadata inspection of PS5 save inputs", 1 },
    { "validate", "Host-side integrity checks of PS5 save inputs", 1 },
    { "decrypt", "Copy already-open save trees; encrypted images need the console worker", 1 },
    { "encrypt", "Host encrypt is unavailable; use the console worker", 0 },
    { "resign", "Rewrite ACCOUNT_ID on a decrypted save tree", 1 },
    { "reregion", "Rewrite TITLE_ID on a decrypted save tree", 1 }
};
#endif

static int detect_sdk_toolchain(void) {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    return 1;
#else
    const char *root = getenv("PS5_PAYLOAD_SDK");
    if (!root || !root[0]) return 0;
    char compiler[1024];
    snprintf(compiler, sizeof(compiler), "%s/bin/prospero-clang", root);
    return access(compiler, X_OK) == 0;
#endif
}

static int path_readable(const char *path) {
    return path && path[0] && access(path, R_OK) == 0;
}

static int detect_payload_binary(void) {
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    return 1;
#else
    if (path_readable(getenv("VELOCITY_PS5_PAYLOAD"))) return 1;
    static const char *candidates[] = {
        "dist/velocity-engine.elf",
        "../dist/velocity-engine.elf",
        "build-ps5/velocity-engine.elf",
        "../build-ps5/velocity-engine.elf",
        "velocity-engine.elf",
        "./velocity-engine.elf",
        "build-ps5/velocity-worker-ps5.elf",
        "../build-ps5/velocity-worker-ps5.elf",
        "velocity-worker-ps5.elf",
        "./velocity-worker-ps5.elf"
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (path_readable(candidates[i])) return 1;
    }
    return 0;
#endif
}

static v_error ps5_probe(v_adapter *self, char *details, size_t details_sz) {
    v_error err; v_error_clear(&err);
    ps5_impl *impl = self ? (ps5_impl *)self->impl : NULL;
    int detected = detect_sdk_toolchain();
    int payload = detect_payload_binary();
    if (impl) {
        impl->sdk_detected = detected;
        impl->payload_detected = payload;
    }
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    snprintf(details, details_sz,
             "Velocity PS5 payload runtime. Inspect, validate, decrypt, encrypt, resign, and reregion are compiled in. "
             "Save mount uses console filesystem APIs when an image is supplied. "
             "Console hardware validation has not been recorded.");
    return err;
#else
    snprintf(details, details_sz,
             "PS5 adapter boundary present. PS5 SDK/toolchain detected: %s. "
             "Payload binary: %s. Host CLI is not a console payload. "
             "Console load is not verified. Host decrypt copies already-open trees. "
             "Encrypted image decrypt and encrypt need the console worker.",
             detected ? "yes" : "no",
             payload ? "yes" : "not present");
    if (!detected) {
        v_error_set(&err, VERR_NOT_IMPLEMENTED,
                    "PS5 SDK/toolchain not available",
                    "Host-side processing only; encrypted image transforms need the console worker");
    }
    return err;
#endif
}

static v_op_list ps5_list_ops(v_adapter *self) {
    (void)self;
    v_op_list list;
    list.items = PS5_OPS;
    list.count = sizeof(PS5_OPS) / sizeof(PS5_OPS[0]);
    return list;
}

static int ps5_supports(v_adapter *self, const char *operation) {
    (void)self;
    if (!operation) return 0;
    for (size_t i = 0; i < sizeof(PS5_OPS)/sizeof(PS5_OPS[0]); ++i) {
        if (strcmp(PS5_OPS[i].name, operation) == 0) return PS5_OPS[i].implemented;
    }
    return 0;
}

static v_error ps5_validate_job(v_adapter *self, const v_job *job, const v_config *config) {
    v_error err; v_error_clear(&err);
    if (!job || !config) { v_error_set(&err, VERR_INVALID_ARGUMENT, "job/config is null", NULL); return err; }
    if (strcmp(job->platform, "ps5") != 0) {
        v_error_set(&err, VERR_UNSUPPORTED_PLATFORM,
                    "PS5 adapter requires platform=ps5", job->platform);
        return err;
    }
    if (strcmp(job->operation, "encrypt") == 0 || strcmp(job->operation, "resign") == 0) {
        const char *account = v_job_get_option(job, "account_id");
        if (account && account[0] && !v_ps5_account_id_ok(account)) {
            v_error_set(&err, VERR_INVALID_JOB, "account_id must be 16 hex characters", account);
            return err;
        }
    }
    if (!ps5_supports(self, job->operation)) {
        char detail[160];
        snprintf(detail, sizeof(detail),
                 "operation '%s' is declared but not implemented for PS5", job->operation);
        v_error_set(&err, job->operation[0] ? VERR_NOT_IMPLEMENTED : VERR_INVALID_JOB,
                    "unsupported PS5 operation", detail);
        return err;
    }
    if (job->inputs.count == 0) {
        v_error_set(&err, VERR_VALIDATION_FAILED, "no input artifacts", job->job_id);
        return err;
    }
    for (size_t i = 0; i < job->inputs.count; ++i) {
        err = v_artifact_validate_local_input(&job->inputs.items[i], config->max_input_bytes);
        if (err.code != VERR_OK) return err;
    }
    return err;
}

static v_error ps5_execute(v_adapter *self, v_job *job, const v_config *config) {
    v_error err = ps5_validate_job(self, job, config);
    if (err.code != VERR_OK) return err;

    if (strcmp(job->operation, "inspect") == 0) {
        err = v_op_inspect(job, config);
    } else if (strcmp(job->operation, "validate") == 0) {
        err = v_op_validate(job, config);
    } else if (strcmp(job->operation, "decrypt") == 0) {
        err = v_op_decrypt(job, config);
    } else if (strcmp(job->operation, "encrypt") == 0) {
        err = v_op_encrypt(job, config);
    } else if (strcmp(job->operation, "resign") == 0) {
        err = v_op_resign(job, config);
    } else if (strcmp(job->operation, "reregion") == 0) {
        err = v_op_reregion(job, config);
    } else {
        v_error_set(&err, VERR_NOT_IMPLEMENTED,
                    "PS5 operation not implemented", job->operation);
        return err;
    }
    if (err.code != VERR_OK) return err;
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    v_job_add_diagnostic(job, "PS5 payload: console worker processing; hardware load is not recorded as verified");
    VLOGW("ps5", "payload_runtime", job->job_id,
          "PS5 payload processed a job; console hardware validation is not recorded");
#else
    v_job_add_diagnostic(job, "PS5 adapter: host-side processing only; encrypted image mount was not performed");
    VLOGW("ps5", "host_side_only", job->job_id,
          "PS5 adapter executed host-side processing without a verified console load");
#endif
    return err;
}

v_adapter *v_ps5_adapter_create(void) {
    v_adapter *a = (v_adapter *)calloc(1, sizeof(v_adapter));
    ps5_impl *impl = (ps5_impl *)calloc(1, sizeof(ps5_impl));
    if (!a || !impl) { free(a); free(impl); return NULL; }
    impl->sdk_detected = detect_sdk_toolchain();
    impl->payload_detected = detect_payload_binary();
    a->name = "ps5";
    a->kind = "platform";
    a->simulation = 0;
    a->probe = ps5_probe;
    a->list_ops = ps5_list_ops;
    a->supports = ps5_supports;
    a->validate_job = ps5_validate_job;
    a->execute = ps5_execute;
    a->impl = impl;
    return a;
}

void v_adapter_destroy(v_adapter *adapter) {
    if (!adapter) return;
    free(adapter->impl);
    free(adapter);
}
