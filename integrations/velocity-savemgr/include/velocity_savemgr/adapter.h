#ifndef VELOCITY_SAVEMGR_ADAPTER_H
#define VELOCITY_SAVEMGR_ADAPTER_H

#include "velocity_savemgr/catalog.h"
#include <stddef.h>

typedef struct vsm_adapter {
    const char *name;
    const char *environment;
    int hardware_verified;
    vsm_catalog catalog;
    char data_root[512];
    char work_root[512];
    char save_files_root[512];
    char mount_root[512];
    int (*load)(struct vsm_adapter *adapter, const char *fixtures_dir, char *err, size_t err_sz);
} vsm_adapter;

vsm_adapter *vsm_host_fixture_adapter(void);
vsm_adapter *vsm_ps5_adapter(void);

#endif
