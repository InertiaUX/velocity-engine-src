#include "velocity/log.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static v_log_level g_level = VLOG_INFO;
static int g_json = 0;

static const char *level_name(v_log_level level) {
    switch (level) {
        case VLOG_DEBUG: return "DEBUG";
        case VLOG_INFO: return "INFO";
        case VLOG_WARN: return "WARN";
        case VLOG_ERROR: return "ERROR";
        default: return "INFO";
    }
}

void v_log_set_level(v_log_level level) { g_level = level; }
v_log_level v_log_get_level(void) { return g_level; }
void v_log_set_json(int enabled) { g_json = enabled ? 1 : 0; }

static void utc_now(char *buf, size_t sz) {
    time_t t = time(NULL);
    struct tm tmv;
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    strftime(buf, sz, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

static void json_escape(const char *in, char *out, size_t out_sz) {
    size_t j = 0;
    if (!in) { if (out_sz) out[0] = '\0'; return; }
    for (size_t i = 0; in[i] && j + 2 < out_sz; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\') { out[j++]='\\'; out[j++]=(char)c; }
        else if (c == '\n') { out[j++]='\\'; out[j++]='n'; }
        else if (c == '\r') { out[j++]='\\'; out[j++]='r'; }
        else if (c == '\t') { out[j++]='\\'; out[j++]='t'; }
        else if (c < 0x20) { /* skip control */ }
        else out[j++] = (char)c;
    }
    out[j] = '\0';
}

void v_log(v_log_level level, const char *component, const char *event, const char *job_id,
           const char *message, const char *key1, const char *val1, const char *key2, const char *val2) {
    if (level < g_level) return;
    char ts[32];
    utc_now(ts, sizeof(ts));
    const char *comp = component ? component : "worker";
    const char *evt = event ? event : "event";
    const char *jid = job_id ? job_id : "-";
    const char *msg = message ? message : "";
    FILE *out = (level >= VLOG_ERROR) ? stderr : stdout;

    if (g_json) {
        char m[512]; char e1[256]; char v1[256]; char e2[256]; char v2[256];
        json_escape(msg, m, sizeof(m));
        json_escape(key1?key1:"", e1, sizeof(e1));
        json_escape(val1?val1:"", v1, sizeof(v1));
        json_escape(key2?key2:"", e2, sizeof(e2));
        json_escape(val2?val2:"", v2, sizeof(v2));
        fprintf(out, "{\"ts\":\"%s\",\"level\":\"%s\",\"component\":\"%s\",\"event\":\"%s\",\"job_id\":\"%s\",\"message\":\"%s\"",
                ts, level_name(level), comp, evt, jid, m);
        if (key1 && val1) fprintf(out, ",\"%s\":\"%s\"", e1, v1);
        if (key2 && val2) fprintf(out, ",\"%s\":\"%s\"", e2, v2);
        fprintf(out, "}\n");
    } else {
        fprintf(out, "%s %-5s [%s] %s job=%s %s", ts, level_name(level), comp, evt, jid, msg);
        if (key1 && val1) fprintf(out, " %s=%s", key1, val1);
        if (key2 && val2) fprintf(out, " %s=%s", key2, val2);
        fprintf(out, "\n");
    }
    fflush(out);
}
