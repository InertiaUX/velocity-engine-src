#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/detect.h"
#include "velocity_savemgr/layout.h"

#include <stdio.h>
#include <string.h>

static int host_load(vsm_adapter *adapter, const char *fixtures_dir, char *err, size_t err_sz) {
    char path[512];
    int n;
    memset(&adapter->catalog, 0, sizeof(adapter->catalog));
    snprintf(adapter->work_root, sizeof(adapter->work_root), "/tmp/velocity-savemgr");
    if (!fixtures_dir || !fixtures_dir[0]) {
        snprintf(adapter->data_root, sizeof(adapter->data_root), "%s", adapter->work_root);
        (void)vsm_layout_prepare(adapter);
        return 0;
    }
    n = snprintf(path, sizeof(path), "%s/catalog.json", fixtures_dir);
    if (n < 0 || (size_t)n >= sizeof(path)) {
        snprintf(err, err_sz, "fixtures path too long");
        return -1;
    }
    if (vsm_catalog_load(path, &adapter->catalog, err, err_sz) != 0) {
        return -1;
    }
    snprintf(adapter->data_root, sizeof(adapter->data_root), "%s", fixtures_dir);
    (void)vsm_layout_prepare(adapter);
    (void)vsm_catalog_enrich(adapter);
    return 0;
}

vsm_adapter *vsm_host_fixture_adapter(void) {
    static vsm_adapter adapter;
    memset(&adapter, 0, sizeof(adapter));
    adapter.name = "host-fixture";
    adapter.environment = "host-preview";
    adapter.hardware_verified = 0;
    adapter.load = host_load;
    return &adapter;
}
