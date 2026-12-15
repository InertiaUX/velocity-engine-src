#ifndef VELOCITY_CONFIG_H
#define VELOCITY_CONFIG_H

#include <stddef.h>

typedef struct {
    char work_dir[512];
    char output_dir[512];
    char log_level[16];
    int log_json;
    unsigned int default_timeout_seconds;
    size_t max_input_bytes;
    int allow_simulation;
} v_config;

void v_config_init_defaults(v_config *cfg);
int v_config_load_env(v_config *cfg);
int v_config_validate(const v_config *cfg, char *errbuf, size_t errbuf_sz);

#endif
