#include "velocity/registry.h"
#include <string.h>

void v_registry_init(v_registry *reg) {
    if (reg) memset(reg, 0, sizeof(*reg));
}

v_error v_registry_register(v_registry *reg, v_adapter *adapter) {
    v_error err; v_error_clear(&err);
    if (!reg || !adapter) { v_error_set(&err, VERR_INVALID_ARGUMENT, "registry/adapter is null", NULL); return err; }
    if (reg->count >= V_MAX_ADAPTERS) { v_error_set(&err, VERR_INTERNAL, "adapter registry full", NULL); return err; }
    if (v_registry_find(reg, adapter->name)) {
        v_error_set(&err, VERR_INVALID_ARGUMENT, "duplicate adapter name", adapter->name);
        return err;
    }
    reg->items[reg->count++] = adapter;
    return err;
}

v_adapter *v_registry_find(v_registry *reg, const char *platform) {
    if (!reg || !platform) return NULL;
    for (size_t i=0;i<reg->count;i++) {
        if (strcmp(reg->items[i]->name, platform) == 0) return reg->items[i];
    }
    return NULL;
}

void v_registry_destroy_all(v_registry *reg) {
    if (!reg) return;
    for (size_t i=0;i<reg->count;i++) v_adapter_destroy(reg->items[i]);
    reg->count = 0;
}
