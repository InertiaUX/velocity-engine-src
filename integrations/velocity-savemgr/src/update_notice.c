#include "velocity_savemgr/update_notice.h"

#include "velocity_savemgr/console.h"
#include "velocity_savemgr/http_client.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/version.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_version(const char *text, unsigned *major, unsigned *minor, unsigned *patch) {
    const char *p = text;
    char *end = NULL;
    unsigned long major_v;
    unsigned long minor_v;
    unsigned long patch_v;
    if (!text || !text[0] || !major || !minor || !patch) {
        return -1;
    }
    if (*p == 'v' || *p == 'V') {
        p++;
    }
    if (*p < '0' || *p > '9') {
        return -1;
    }
    major_v = strtoul(p, &end, 10);
    if (end == p || *end != '.' || major_v > 9999ul) {
        return -1;
    }
    p = end + 1;
    minor_v = strtoul(p, &end, 10);
    if (end == p || *end != '.' || minor_v > 9999ul) {
        return -1;
    }
    p = end + 1;
    patch_v = strtoul(p, &end, 10);
    if (end == p || *end != '\0' || patch_v > 9999ul) {
        return -1;
    }
    *major = (unsigned)major_v;
    *minor = (unsigned)minor_v;
    *patch = (unsigned)patch_v;
    return 0;
}

int vsm_update_version_newer(const char *remote, const char *local) {
    unsigned remote_major = 0;
    unsigned remote_minor = 0;
    unsigned remote_patch = 0;
    unsigned local_major = 0;
    unsigned local_minor = 0;
    unsigned local_patch = 0;
    if (parse_version(remote, &remote_major, &remote_minor, &remote_patch) != 0 ||
        parse_version(local, &local_major, &local_minor, &local_patch) != 0) {
        return 0;
    }
    if (remote_major != local_major) {
        return remote_major > local_major ? 1 : 0;
    }
    if (remote_minor != local_minor) {
        return remote_minor > local_minor ? 1 : 0;
    }
    return remote_patch > local_patch ? 1 : 0;
}

int vsm_update_tag_from_body(const char *body, char *out, size_t out_sz) {
    const char *key;
    const char *value;
    size_t n = 0;
    if (!out || out_sz < 2) {
        return -1;
    }
    out[0] = '\0';
    if (!body) {
        return -1;
    }
    key = strstr(body, "\"tag_name\"");
    if (!key) {
        return -1;
    }
    value = key + (sizeof("\"tag_name\"") - 1);
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') {
        value++;
    }
    if (*value != ':') {
        return -1;
    }
    value++;
    while (*value == ' ' || *value == '\t' || *value == '\n' || *value == '\r') {
        value++;
    }
    if (*value != '"') {
        return -1;
    }
    value++;
    while (value[n] && value[n] != '"' && n + 1 < out_sz && n < 31) {
        if ((unsigned char)value[n] < 0x20 || value[n] == '\\') {
            out[0] = '\0';
            return -1;
        }
        out[n] = value[n];
        n++;
    }
    if (value[n] != '"' || n == 0) {
        out[0] = '\0';
        return -1;
    }
    out[n] = '\0';
    return 0;
}

int vsm_update_tag_seen(const char *path, const char *tag) {
    FILE *in;
    char line[64];
    size_t n;
    if (!path || !path[0] || !tag || !tag[0]) {
        return 0;
    }
    in = fopen(path, "rb");
    if (!in) {
        return 0;
    }
    if (!fgets(line, (int)sizeof(line), in)) {
        fclose(in);
        return 0;
    }
    fclose(in);
    n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' ')) {
        n--;
        line[n] = '\0';
    }
    return strcmp(line, tag) == 0 ? 1 : 0;
}

int vsm_update_remember_tag(const char *path, const char *tag) {
    FILE *out;
    if (!path || !path[0] || !tag || !tag[0] || strlen(tag) > 31) {
        return -1;
    }
    out = fopen(path, "wb");
    if (!out) {
        return -1;
    }
    if (fprintf(out, "%s\n", tag) < 0) {
        fclose(out);
        return -1;
    }
    if (fclose(out) != 0) {
        return -1;
    }
    return 0;
}

int vsm_update_notice_decide(const char *body, int status, const char *local_version, const char *seen_path,
                             char *message, size_t message_sz) {
    char tag[32];
    const char *shown;
    int wrote;
    if (message && message_sz) {
        message[0] = '\0';
    }
    if (status != 200 || vsm_update_tag_from_body(body, tag, sizeof(tag)) != 0) {
        return -1;
    }
    if (!vsm_update_version_newer(tag, local_version) || vsm_update_tag_seen(seen_path, tag)) {
        return 0;
    }
    if (!message || message_sz < 8) {
        return -1;
    }
    shown = tag;
    if (shown[0] == 'v' || shown[0] == 'V') {
        shown++;
    }
    wrote = snprintf(message, message_sz, "Velocity %s is available. Send the new payload to the loader.", shown);
    if (wrote < 0 || (size_t)wrote >= message_sz) {
        message[0] = '\0';
        return -1;
    }
    return 1;
}

int vsm_update_notice_check(const char *seen_path) {
    char body[8192];
    char message[192];
    char tag[32];
    int status = 0;
    int decision;
    body[0] = '\0';
    if (vsm_http_json_request(VSM_UPDATE_NOTICE_URL, "GET", NULL, "", body, sizeof(body), &status) != 0) {
        vsm_manager_log("update check failed");
        return -1;
    }
    decision = vsm_update_notice_decide(body, status, VELOCITY_SAVEMGR_VERSION, seen_path, message, sizeof(message));
    if (decision < 0) {
        vsm_manager_log("update check failed");
        return -1;
    }
    if (decision == 0) {
        return 0;
    }
    vsm_console_notify(message);
    if (vsm_update_tag_from_body(body, tag, sizeof(tag)) == 0) {
        (void)vsm_update_remember_tag(seen_path, tag);
    }
    return 0;
}

static void *update_thread(void *arg) {
    int waited;
    (void)arg;
    for (waited = 0; waited < 30; waited++) {
        sleep(1);
    }
    for (;;) {
        (void)vsm_update_notice_check(VSM_UPDATE_NOTICE_PATH);
        for (waited = 0; waited < 6 * 60 * 60; waited++) {
            sleep(1);
        }
    }
    return NULL;
}

void vsm_update_notice_start(void) {
    pthread_t thread;
    pthread_attr_t attr;
    if (!vsm_process_is_console()) {
        return;
    }
    if (pthread_attr_init(&attr) != 0) {
        vsm_manager_log("update check failed");
        return;
    }
    if (pthread_attr_setstacksize(&attr, 1024u * 1024u) != 0 || pthread_create(&thread, &attr, update_thread, NULL) != 0) {
        pthread_attr_destroy(&attr);
        vsm_manager_log("update check failed");
        return;
    }
    pthread_attr_destroy(&attr);
    pthread_detach(thread);
}
