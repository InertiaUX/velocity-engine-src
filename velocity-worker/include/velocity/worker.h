#ifndef VELOCITY_WORKER_H
#define VELOCITY_WORKER_H

#include "velocity/config.h"
#include "velocity/registry.h"

typedef struct {
    char bind_addr[64];
    unsigned short port;
    char token[128];
} v_worker_listen;

void v_worker_listen_defaults(v_worker_listen *spec, int console_runtime);
int v_worker_serve(const v_worker_listen *spec, v_registry *registry, const v_config *cfg);

#endif
