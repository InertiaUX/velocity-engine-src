#include "velocity/config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static void copy_str(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, dst_sz, "%s", src);
}

void v_config_init_defaults(v_config *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    copy_str(cfg->work_dir, sizeof(cfg->work_dir), "/data/velocity/work");
    copy_str(cfg->output_dir, sizeof(cfg->output_dir), "/data/velocity/out");
    cfg->allow_simulation = 0;
#else
    copy_str(cfg->work_dir, sizeof(cfg->work_dir), "/tmp/velocity-worker");
    copy_str(cfg->output_dir, sizeof(cfg->output_dir), "/tmp/velocity-worker-output");
    cfg->allow_simulation = 1;
#endif
    copy_str(cfg->log_level, sizeof(cfg->log_level), "info");
    cfg->log_json = 0;
    cfg->default_timeout_seconds = 120;
    cfg->max_input_bytes = 2ull * 1024ull * 1024ull * 1024ull; /* 2GB default guard */
}

static int parse_bool(const char *s, int def) {
    if (!s) return def;
    if (strcmp(s, "1")==0 || strcmp(s,"true")==0 || strcmp(s,"TRUE")==0 || strcmp(s,"yes")==0) return 1;
    if (strcmp(s, "0")==0 || strcmp(s,"false")==0 || strcmp(s,"FALSE")==0 || strcmp(s,"no")==0) return 0;
    return def;
}

int v_config_load_env(v_config *cfg) {
    if (!cfg) return -1;
    const char *v;
    v = getenv("VELOCITY_WORK_DIR"); if (v && *v) copy_str(cfg->work_dir, sizeof(cfg->work_dir), v);
    v = getenv("VELOCITY_OUTPUT_DIR"); if (v && *v) copy_str(cfg->output_dir, sizeof(cfg->output_dir), v);
    v = getenv("VELOCITY_LOG_LEVEL"); if (v && *v) copy_str(cfg->log_level, sizeof(cfg->log_level), v);
    v = getenv("VELOCITY_LOG_JSON"); if (v && *v) cfg->log_json = parse_bool(v, cfg->log_json);
    v = getenv("VELOCITY_TIMEOUT_SECONDS");
    if (v && *v) {
        long n = strtol(v, NULL, 10);
        if (n > 0 && n < 86400) cfg->default_timeout_seconds = (unsigned int)n;
    }
    v = getenv("VELOCITY_MAX_INPUT_BYTES");
    if (v && *v) {
        unsigned long long n = strtoull(v, NULL, 10);
        if (n > 0) cfg->max_input_bytes = (size_t)n;
    }
    v = getenv("VELOCITY_ALLOW_SIMULATION"); if (v && *v) cfg->allow_simulation = parse_bool(v, cfg->allow_simulation);
    return 0;
}

int v_config_validate(const v_config *cfg, char *errbuf, size_t errbuf_sz) {
    if (!cfg) { snprintf(errbuf, errbuf_sz, "config is null"); return -1; }
    if (cfg->work_dir[0] == '\0') { snprintf(errbuf, errbuf_sz, "work_dir is empty"); return -1; }
    if (cfg->work_dir[0] != '/') { snprintf(errbuf, errbuf_sz, "work_dir must be an absolute path"); return -1; }
    if (cfg->output_dir[0] == '\0') { snprintf(errbuf, errbuf_sz, "output_dir is empty"); return -1; }
    if (cfg->output_dir[0] != '/') { snprintf(errbuf, errbuf_sz, "output_dir must be an absolute path"); return -1; }
    if (cfg->default_timeout_seconds == 0) { snprintf(errbuf, errbuf_sz, "default_timeout_seconds must be > 0"); return -1; }
    if (cfg->max_input_bytes == 0) { snprintf(errbuf, errbuf_sz, "max_input_bytes must be > 0"); return -1; }
    return 0;
}
