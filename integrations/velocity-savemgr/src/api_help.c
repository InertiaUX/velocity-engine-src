#include "velocity_savemgr/api_help.h"
#include "velocity_savemgr/backup.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/http_client.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/jobs.h"
#include "velocity_savemgr/key_helper.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__has_include)
#if __has_include("vsm_builtin_enroll.h")
#include "vsm_builtin_enroll.h"
#endif
#endif

extern int v_sha256_file_hex(const char *path, char out_hex[65], uint64_t *out_size);

static int sha_eq(const char *a, const char *b) {
    size_t i;
    if (!a || !b || strlen(a) != 64 || strlen(b) != 64) {
        return 0;
    }
    for (i = 0; i < 64; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) {
            return 0;
        }
    }
    return 1;
}

static int save_secret(const char *path, const char *value) {
    int fd;
    size_t len;
    if (!path || !path[0] || !value || !value[0]) {
        return -1;
    }
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        return -1;
    }
    len = strlen(value);
    if (write(fd, value, len) != (ssize_t)len || close(fd) != 0) {
        close(fd);
        return -1;
    }
    chmod(path, 0600);
    return 0;
}

static int save_token(const vsm_api_help *help) {
    if (!help) {
        return -1;
    }
    return save_secret(help->token_path, help->device_token);
}

static int token_ok(const char *token) {
    size_t i;
    size_t n;
    if (!token) {
        return 0;
    }
    n = strlen(token);
    if (n < 8 || n >= 80) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)token[i];
        if (!(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '+' || c == '/')) {
            return 0;
        }
    }
    return 1;
}

static int load_secret_file(const char *path, char *out, size_t out_sz) {
    FILE *f;
    char buf[80];
    size_t n;
    if (!path || !path[0] || !out || out_sz < 2) {
        return -1;
    }
    f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
        buf[--n] = '\0';
    }
    if (!buf[0] || n >= out_sz || !token_ok(buf)) {
        return -1;
    }
    snprintf(out, out_sz, "%s", buf);
    return 0;
}

void vsm_api_help_init(vsm_api_help *help, const char *work_root) {
    if (!help) {
        return;
    }
    memset(help, 0, sizeof(*help));
    if (work_root && work_root[0]) {
        snprintf(help->work_root, sizeof(help->work_root), "%s", work_root);
        snprintf(help->token_path, sizeof(help->token_path), "%s/device-token", work_root);
        snprintf(help->enroll_token_path, sizeof(help->enroll_token_path), "%s/enroll-token", work_root);
    }
}

int vsm_api_help_load_token(vsm_api_help *help) {
    if (!help || !help->token_path[0]) {
        return -1;
    }
    if (load_secret_file(help->token_path, help->device_token, sizeof(help->device_token)) < 0) {
        return -1;
    }
    if (help->enroll_token_path[0] &&
        load_secret_file(help->enroll_token_path, help->enroll_token, sizeof(help->enroll_token)) < 0) {
        help->enroll_token[0] = '\0';
        return -1;
    }
    return 0;
}

void vsm_api_help_apply_builtin_enroll(vsm_api_help *help) {
    if (!help || help->enroll_token[0]) {
        return;
    }
#ifdef VSM_BUILTIN_ENROLL_TOKEN
    if (!token_ok(VSM_BUILTIN_ENROLL_TOKEN)) {
        return;
    }
    snprintf(help->enroll_token, sizeof(help->enroll_token), "%s", VSM_BUILTIN_ENROLL_TOKEN);
#else
    (void)help;
#endif
}

int vsm_api_help_set_enroll_token(vsm_api_help *help, const char *token) {
    if (!help) {
        return -1;
    }
    if (!token || !token[0]) {
        return 0;
    }
    if (!token_ok(token) || !help->enroll_token_path[0]) {
        snprintf(help->last_error, sizeof(help->last_error), "Enroll token is invalid.");
        return -1;
    }
    if (save_secret(help->enroll_token_path, token) != 0) {
        snprintf(help->last_error, sizeof(help->last_error), "Enroll token could not be stored.");
        return -1;
    }
    snprintf(help->enroll_token, sizeof(help->enroll_token), "%s", token);
    return 0;
}

int vsm_api_help_enroll(vsm_api_help *help, const char *broker_url) {
    char url[320];
    char body[512];
    int status = 0;
    vsm_json *root;
    const char *token;
    char err[80];
    if (!help || !broker_url || !vsm_http_url_allowed(broker_url)) {
        if (help) {
            snprintf(help->last_error, sizeof(help->last_error), "Broker URL is not allowed.");
        }
        return -1;
    }
    snprintf(help->broker_url, sizeof(help->broker_url), "%s", broker_url);
    snprintf(url, sizeof(url), "%s/v1/workers/enroll", help->broker_url);
    if (vsm_http_json_request(url, "POST", help->enroll_token[0] ? help->enroll_token : NULL,
                              "{\"device_name\":\"velocity-manager\"}", body, sizeof(body), &status) != 0 ||
        status != 200) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker enroll failed.");
        return -1;
    }
    root = vsm_json_parse(body, strlen(body), err, sizeof(err));
    token = root ? vsm_json_string(vsm_json_get(root, "device_token")) : NULL;
    if (!token || !token[0] || strlen(token) >= sizeof(help->device_token)) {
        vsm_json_free(root);
        snprintf(help->last_error, sizeof(help->last_error), "Broker enroll token missing.");
        return -1;
    }
    snprintf(help->device_token, sizeof(help->device_token), "%s", token);
    vsm_json_free(root);
    if (save_token(help) != 0) {
        snprintf(help->last_error, sizeof(help->last_error), "Device token could not be stored.");
        return -1;
    }
    help->last_error[0] = '\0';
    return 0;
}

int vsm_api_help_set_enabled(vsm_api_help *help, int enabled) {
    if (!help) {
        return -1;
    }
    help->enabled = enabled ? 1 : 0;
    return 0;
}

static int ensure_dir(const char *path) {
    if (mkdir(path, 0700) != 0 && errno != EEXIST) {
        return -1;
    }
    return 0;
}

static int prepare_claimed_job(vsm_api_help *help, const char *job_id, const char *claim_json, char *job_json,
                               size_t job_json_sz) {
    vsm_json *root;
    vsm_json *inputs;
    char err[80];
    char dir[640];
    size_t i;
    size_t used;
    int used_artifacts = 0;
    if (!strstr(claim_json, "\"artifact_id\"")) {
        snprintf(job_json, job_json_sz, "%s", claim_json);
        return 0;
    }
    root = vsm_json_parse(claim_json, strlen(claim_json), err, sizeof(err));
    if (!root) {
        return -1;
    }
    inputs = vsm_json_get(root, "inputs");
    if (!inputs || inputs->type != VSM_JSON_ARRAY) {
        vsm_json_free(root);
        return -1;
    }
    snprintf(dir, sizeof(dir), "%s/api", help->work_root);
    if (ensure_dir(help->work_root) != 0 || ensure_dir(dir) != 0) {
        vsm_json_free(root);
        return -1;
    }
    snprintf(dir, sizeof(dir), "%s/api/%s", help->work_root, job_id);
    if (ensure_dir(dir) != 0) {
        vsm_json_free(root);
        return -1;
    }
    used = (size_t)snprintf(job_json, job_json_sz,
                            "{\"job_id\":\"%s\",\"platform\":\"%s\",\"operation\":\"%s\",\"inputs\":[", job_id,
                            vsm_json_string(vsm_json_get(root, "platform"))
                                ? vsm_json_string(vsm_json_get(root, "platform"))
                                : "ps5",
                            vsm_json_string(vsm_json_get(root, "operation"))
                                ? vsm_json_string(vsm_json_get(root, "operation"))
                                : "");
    for (i = 0; i < inputs->as.array.count; i++) {
        vsm_json *item = inputs->as.array.items[i];
        const char *artifact_id = vsm_json_string(vsm_json_get(item, "artifact_id"));
        const char *local_path = vsm_json_string(vsm_json_get(item, "local_path"));
        const char *name = vsm_json_string(vsm_json_get(item, "id"));
        char dest[768];
        char url[448];
        char header_sha[80];
        char file_sha[65];
        int status = 0;
        if (artifact_id && artifact_id[0]) {
            snprintf(dest, sizeof(dest), "%s/%s", dir, name && name[0] ? name : "input.bin");
            snprintf(url, sizeof(url), "%s/v1/workers/jobs/%s/artifacts/%s", help->broker_url, job_id, artifact_id);
            if (vsm_http_download(url, help->device_token, dest, &status, header_sha, sizeof(header_sha)) != 0 ||
                status != 200) {
                vsm_json_free(root);
                return -1;
            }
            if (!header_sha[0] || v_sha256_file_hex(dest, file_sha, NULL) != 0 || !sha_eq(header_sha, file_sha)) {
                unlink(dest);
                vsm_json_free(root);
                return -1;
            }
            local_path = dest;
            used_artifacts = 1;
        }
        if (!local_path || !local_path[0]) {
            vsm_json_free(root);
            return -1;
        }
        {
            int n = snprintf(job_json + used, job_json_sz - used, "%s{\"id\":\"%s\",\"local_path\":\"%s\"}",
                             i ? "," : "", name && name[0] ? name : "input", local_path);
            if (n < 0 || (size_t)n >= job_json_sz - used) {
                vsm_json_free(root);
                return -1;
            }
            used += (size_t)n;
        }
    }
    if (used + 3 >= job_json_sz) {
        vsm_json_free(root);
        return -1;
    }
    {
        vsm_json *options = vsm_json_get(root, "options");
        const char *account = options ? vsm_json_string(vsm_json_get(options, "account_id")) : NULL;
        const char *title = options ? vsm_json_string(vsm_json_get(options, "title_id")) : NULL;
        char account_esc[160];
        char title_esc[80];
        account_esc[0] = '\0';
        title_esc[0] = '\0';
        if (account && account[0]) {
            vsm_json_escape(account, account_esc, sizeof(account_esc));
        }
        if (title && title[0]) {
            vsm_json_escape(title, title_esc, sizeof(title_esc));
        }
        if (account_esc[0] || title_esc[0]) {
            int n = snprintf(job_json + used, job_json_sz - used,
                             "],\"options\":{\"account_id\":\"%s\",\"title_id\":\"%s\"}}", account_esc, title_esc);
            if (n < 0 || (size_t)n >= job_json_sz - used) {
                vsm_json_free(root);
                return -1;
            }
        } else {
            snprintf(job_json + used, job_json_sz - used, "]}");
        }
    }
    vsm_json_free(root);
    return used_artifacts ? 1 : 0;
}

static void json_escape_short(const char *in, char *out, size_t out_sz) {
    size_t used = 0;
    if (!out || out_sz == 0) {
        return;
    }
    while (in && *in && used + 2 < out_sz) {
        unsigned char ch = (unsigned char)*in++;
        if (ch < 0x20) {
            continue;
        }
        if ((ch == '"' || ch == '\\') && used + 3 >= out_sz) {
            break;
        }
        if (ch == '"' || ch == '\\') {
            out[used++] = '\\';
        }
        out[used++] = (char)ch;
    }
    out[used] = '\0';
}

static int upload_failed(vsm_api_help *help, const char *id, const char *why, int status) {
    if (status > 0) {
        snprintf(help->last_error, sizeof(help->last_error), "%s %s (%d)", id && id[0] ? id : "output", why, status);
    } else {
        snprintf(help->last_error, sizeof(help->last_error), "%s %s", id && id[0] ? id : "output", why);
    }
    return -1;
}

static int upload_result_outputs(vsm_api_help *help, const char *job_id, const char *result_json) {
    vsm_json *root;
    vsm_json *outputs;
    char err[80];
    size_t i;
    int rc = 0;
    if (!result_json || !strstr(result_json, "\"outputs\"")) {
        return 0;
    }
    root = vsm_json_parse(result_json, strlen(result_json), err, sizeof(err));
    if (!root) {
        snprintf(help->last_error, sizeof(help->last_error), "save result could not be read");
        return -1;
    }
    outputs = vsm_json_get(root, "outputs");
    if (!outputs || outputs->type != VSM_JSON_ARRAY) {
        vsm_json_free(root);
        snprintf(help->last_error, sizeof(help->last_error), "save result could not be read");
        return -1;
    }
    for (i = 0; i < outputs->as.array.count; i++) {
        vsm_json *item = outputs->as.array.items[i];
        const char *local_path = vsm_json_string(vsm_json_get(item, "local_path"));
        const char *id = vsm_json_string(vsm_json_get(item, "id"));
        char url[448];
        char body[256];
        struct stat st;
        int status = 0;
        const char *name = id && id[0] ? id : "output";
        if (!local_path || !local_path[0] || stat(local_path, &st) != 0) {
            rc = upload_failed(help, name, "was missing on the console", 0);
            break;
        }
        snprintf(url, sizeof(url), "%s/v1/workers/jobs/%s/artifacts", help->broker_url, job_id);
        if (S_ISDIR(st.st_mode)) {
            char zip_path[768];
            int wrote = snprintf(zip_path, sizeof(zip_path), "%s.zip", local_path);
            if (wrote < 0 || (size_t)wrote >= sizeof(zip_path) || vsm_zip_directory(local_path, zip_path) != 0) {
                rc = upload_failed(help, name, "could not be packed", 0);
                break;
            }
            if (vsm_http_upload(url, help->device_token, name, zip_path, body, sizeof(body), &status) != 0 ||
                status != 200) {
                unlink(zip_path);
                rc = upload_failed(help, name, "upload failed", status);
                break;
            }
            unlink(zip_path);
            continue;
        }
        if (vsm_http_upload(url, help->device_token, name, local_path, body, sizeof(body), &status) != 0 ||
            status != 200) {
            rc = upload_failed(help, name, "upload failed", status);
            break;
        }
    }
    vsm_json_free(root);
    return rc;
}

int vsm_api_help_claim_prepare(vsm_api_help *help, char *job_json, size_t job_json_sz, char *job_id, size_t job_id_sz,
                               int *used_artifacts) {
    char url[320];
    char body[VSM_JOB_JSON_MAX];
    char claim_body[256];
    int status = 0;
    vsm_json *root;
    vsm_json *job_obj;
    const char *claimed_id;
    char err[80];
    int prepared;
    if (used_artifacts) {
        *used_artifacts = 0;
    }
    if (!help || !help->enabled || !help->device_token[0] || !help->broker_url[0] || !job_json || !job_id) {
        return 0;
    }
    snprintf(url, sizeof(url), "%s/v1/workers/claim", help->broker_url);
#ifdef VELOCITY_PLATFORM_PS5_BUILD
    snprintf(claim_body, sizeof(claim_body),
             "{\"wait_ms\":250,\"capabilities\":[\"inspect\",\"validate\",\"decrypt\",\"encrypt\",\"resign\",\"reregion\"]}");
#else
    snprintf(claim_body, sizeof(claim_body),
             "{\"wait_ms\":250,\"capabilities\":[\"inspect\",\"validate\",\"decrypt\",\"resign\",\"reregion\"]}");
#endif
    if (vsm_http_json_request(url, "POST", help->device_token, claim_body, body, sizeof(body), &status) != 0) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker is unreachable.");
        return -1;
    }
    if (status != 200) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker claim failed.");
        return -1;
    }
    root = vsm_json_parse(body, strlen(body), err, sizeof(err));
    if (!root) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker claim JSON is invalid.");
        return -1;
    }
    job_obj = vsm_json_get(root, "job");
    if (job_obj && job_obj->type == VSM_JSON_NULL) {
        vsm_json_free(root);
        help->last_error[0] = '\0';
        return 0;
    }
    claimed_id = vsm_json_string(vsm_json_get(root, "job_id"));
    if (!claimed_id || !vsm_json_string(vsm_json_get(root, "platform"))) {
        vsm_json_free(root);
        snprintf(help->last_error, sizeof(help->last_error), "Broker job is incomplete.");
        return -1;
    }
    snprintf(job_id, job_id_sz, "%s", claimed_id);
    snprintf(help->last_job_id, sizeof(help->last_job_id), "%s", claimed_id);
    prepared = prepare_claimed_job(help, claimed_id, body, job_json, job_json_sz);
    vsm_json_free(root);
    if (prepared < 0) {
        snprintf(help->last_error, sizeof(help->last_error), "Claimed job artifacts could not be fetched.");
        return -1;
    }
    if (used_artifacts) {
        *used_artifacts = prepared > 0 ? 1 : 0;
    }
    help->last_error[0] = '\0';
    return 1;
}

int vsm_api_help_finish(vsm_api_help *help, const char *job_id, const char *result_json, int used_artifacts) {
    char result_url[384];
    char body[VSM_JOB_JSON_MAX];
    int status = 0;
    if (!help || !job_id || !result_json) {
        return -1;
    }
    if (used_artifacts && upload_result_outputs(help, job_id, result_json) != 0) {
        char escaped[180];
        char failed[512];
        json_escape_short(help->last_error[0] ? help->last_error : "save result upload failed", escaped, sizeof(escaped));
        snprintf(failed, sizeof(failed),
                 "{\"job_id\":\"%s\",\"state\":\"failed\",\"error\":{\"message\":\"%s\"}}", job_id, escaped);
        snprintf(result_url, sizeof(result_url), "%s/v1/workers/jobs/%s/result", help->broker_url, job_id);
        if (vsm_http_json_request(result_url, "POST", help->device_token, failed, body, sizeof(body), &status) != 0 ||
            status != 200) {
            snprintf(help->last_error, sizeof(help->last_error), "Broker result post failed.");
            return -1;
        }
        return 0;
    }
    snprintf(result_url, sizeof(result_url), "%s/v1/workers/jobs/%s/result", help->broker_url, job_id);
    if (vsm_http_json_request(result_url, "POST", help->device_token, result_json, body, sizeof(body), &status) != 0 ||
        status != 200) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker result post failed.");
        return -1;
    }
    help->last_error[0] = '\0';
    return 0;
}

static int hex_nibble(char ch) {
    if (ch >= '0' && ch <= '9') {
        return ch - '0';
    }
    if (ch >= 'a' && ch <= 'f') {
        return ch - 'a' + 10;
    }
    if (ch >= 'A' && ch <= 'F') {
        return ch - 'A' + 10;
    }
    return -1;
}

static int hex_decode(const char *hex, uint8_t *out, size_t out_len) {
    size_t i;
    if (!hex || !out || strlen(hex) != out_len * 2) {
        return -1;
    }
    for (i = 0; i < out_len; i++) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

static void hex_encode(const uint8_t *bytes, size_t len, char *out) {
    size_t i;
    for (i = 0; i < len; i++) {
        snprintf(out + (i * 2), 3, "%02x", bytes[i]);
    }
}

int vsm_api_help_claim_pairing(vsm_api_help *help) {
    char url[320];
    char body[VSM_JOB_JSON_MAX];
    char claim_body[192];
    char address[64];
    char job_id[64];
    char result[512];
    char keys_hex[81];
    uint8_t client[16];
    uint8_t server[16];
    uint8_t keys[VSM_KEY_HELPER_KEYS];
    char why[96];
    int status = 0;
    vsm_json *root;
    vsm_json *job_obj;
    const char *claimed_id;
    const char *operation;
    const char *client_hex;
    const char *server_hex;
    char err[80];
    if (!help || !help->device_token[0] || !help->broker_url[0]) {
        return 0;
    }
    address[0] = '\0';
    if (vsm_detect_lan_ip(address, sizeof(address)) != 0) {
        return 0;
    }
    snprintf(url, sizeof(url), "%s/v1/workers/claim", help->broker_url);
    snprintf(claim_body, sizeof(claim_body),
             "{\"wait_ms\":250,\"address\":\"%s\",\"capabilities\":[\"pairing-keys\"]}", address);
    if (vsm_http_json_request(url, "POST", help->device_token, claim_body, body, sizeof(body), &status) != 0 ||
        status != 200) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker pairing claim failed.");
        return -1;
    }
    root = vsm_json_parse(body, strlen(body), err, sizeof(err));
    if (!root) {
        snprintf(help->last_error, sizeof(help->last_error), "Broker pairing claim JSON is invalid.");
        return -1;
    }
    job_obj = vsm_json_get(root, "job");
    if (job_obj && job_obj->type == VSM_JSON_NULL) {
        vsm_json_free(root);
        return 0;
    }
    claimed_id = vsm_json_string(vsm_json_get(root, "job_id"));
    operation = vsm_json_string(vsm_json_get(root, "operation"));
    client_hex = vsm_json_string(vsm_json_get(root, "client_value"));
    server_hex = vsm_json_string(vsm_json_get(root, "server_value"));
    if (!claimed_id || !operation || strcmp(operation, "pairing-keys") != 0 || !client_hex || !server_hex ||
        hex_decode(client_hex, client, sizeof(client)) != 0 || hex_decode(server_hex, server, sizeof(server)) != 0) {
        vsm_json_free(root);
        snprintf(help->last_error, sizeof(help->last_error), "Broker pairing job is incomplete.");
        return -1;
    }
    snprintf(job_id, sizeof(job_id), "%s", claimed_id);
    snprintf(help->last_job_id, sizeof(help->last_job_id), "%s", claimed_id);
    vsm_json_free(root);
    memset(keys, 0, sizeof(keys));
    why[0] = '\0';
    if (vsm_console_derive_keys(client, server, keys, why, sizeof(why)) != 0) {
        memset(keys, 0, sizeof(keys));
        snprintf(result, sizeof(result),
                 "{\"job_id\":\"%s\",\"platform\":\"ps5\",\"operation\":\"pairing-keys\",\"state\":\"failed\","
                 "\"error\":{\"code\":\"IO_ERROR\",\"message\":\"Session keys were not derived.\",\"detail\":null}}",
                 job_id);
        (void)vsm_api_help_finish(help, job_id, result, 0);
        snprintf(help->last_error, sizeof(help->last_error), "Pairing keys were not derived.");
        return 1;
    }
    hex_encode(keys, sizeof(keys), keys_hex);
    memset(keys, 0, sizeof(keys));
    snprintf(result, sizeof(result),
             "{\"job_id\":\"%s\",\"platform\":\"ps5\",\"operation\":\"pairing-keys\",\"state\":\"completed\","
             "\"keys\":\"%s\"}",
             job_id, keys_hex);
    memset(keys_hex, 0, sizeof(keys_hex));
    if (vsm_api_help_finish(help, job_id, result, 0) != 0) {
        memset(result, 0, sizeof(result));
        return -1;
    }
    memset(result, 0, sizeof(result));
    help->last_error[0] = '\0';
    return 1;
}

int vsm_api_help_claim_once(vsm_api_help *help, vsm_jobs *jobs) {
    char job_json[VSM_JOB_JSON_MAX];
    char job_id[64];
    vsm_job_record *record = NULL;
    vsm_error_code code = VSM_OK;
    char message[160];
    int used_artifacts = 0;
    int prepared;
    if (!jobs) {
        return 0;
    }
    prepared = vsm_api_help_claim_prepare(help, job_json, sizeof(job_json), job_id, sizeof(job_id), &used_artifacts);
    if (prepared <= 0) {
        return prepared;
    }
    if (vsm_jobs_run_contract(jobs, job_json, strlen(job_json), &record, &code, message, sizeof(message)) != 0 ||
        !record) {
        snprintf(help->last_error, sizeof(help->last_error), "Claimed job could not run.");
        return -1;
    }
    if (vsm_api_help_finish(help, job_id, record->result_json, used_artifacts) != 0) {
        return -1;
    }
    return 1;
}

void vsm_api_help_status_json(const vsm_api_help *help, const char *mode, char *out, size_t out_sz) {
    snprintf(out, out_sz,
             "{\"mode\":\"%s\",\"api_help_enabled\":%s,\"broker_url\":\"%s\",\"enrolled\":%s,"
             "\"enroll_token_set\":%s,\"last_job_id\":\"%s\",\"last_error\":\"%s\"}",
             mode ? mode : "idle", help && help->enabled ? "true" : "false",
             help ? help->broker_url : "", help && help->device_token[0] ? "true" : "false",
             help && help->enroll_token[0] ? "true" : "false",
             help ? help->last_job_id : "", help ? help->last_error : "");
}
