#ifndef VELOCITY_ADAPTER_H
#define VELOCITY_ADAPTER_H

#include <stddef.h>
#include "velocity/job.h"
#include "velocity/error.h"
#include "velocity/config.h"

typedef struct v_adapter v_adapter;
typedef struct v_op_spec v_op_spec;

struct v_op_spec {
    const char *name;
    const char *description;
    int implemented; /* 0 = declared but not implemented */
};

typedef struct {
    const v_op_spec *items;
    size_t count;
} v_op_list;

struct v_adapter {
    const char *name;     /* e.g. "ps5" */
    const char *kind;     /* "platform" or "simulation" */
    int simulation;       /* 1 if simulation */
    v_error (*probe)(v_adapter *self, char *details, size_t details_sz);
    v_op_list (*list_ops)(v_adapter *self);
    int (*supports)(v_adapter *self, const char *operation);
    v_error (*validate_job)(v_adapter *self, const v_job *job, const v_config *config);
    v_error (*execute)(v_adapter *self, v_job *job, const v_config *config);
    void *impl;
};

v_adapter *v_ps5_adapter_create(void);
v_adapter *v_sim_adapter_create(void);
void v_adapter_destroy(v_adapter *adapter);

#endif
