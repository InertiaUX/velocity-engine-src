#ifndef VELOCITY_LOG_H
#define VELOCITY_LOG_H

#include <stddef.h>

typedef enum {
    VLOG_DEBUG = 10,
    VLOG_INFO = 20,
    VLOG_WARN = 30,
    VLOG_ERROR = 40
} v_log_level;

void v_log_set_level(v_log_level level);
v_log_level v_log_get_level(void);
void v_log_set_json(int enabled);
void v_log(v_log_level level, const char *component, const char *event, const char *job_id,
           const char *message, const char *key1, const char *val1, const char *key2, const char *val2);

#define VLOGI(component, event, job_id, msg) v_log(VLOG_INFO, component, event, job_id, msg, NULL, NULL, NULL, NULL)
#define VLOGW(component, event, job_id, msg) v_log(VLOG_WARN, component, event, job_id, msg, NULL, NULL, NULL, NULL)
#define VLOGE(component, event, job_id, msg) v_log(VLOG_ERROR, component, event, job_id, msg, NULL, NULL, NULL, NULL)

#endif
