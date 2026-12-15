#ifndef VELOCITY_REGISTRY_H
#define VELOCITY_REGISTRY_H

#include <stddef.h>
#include "velocity/adapter.h"
#include "velocity/error.h"

#define V_MAX_ADAPTERS 8

typedef struct {
    v_adapter *items[V_MAX_ADAPTERS];
    size_t count;
} v_registry;

void v_registry_init(v_registry *reg);
v_error v_registry_register(v_registry *reg, v_adapter *adapter);
v_adapter *v_registry_find(v_registry *reg, const char *platform);
void v_registry_destroy_all(v_registry *reg);

#endif
