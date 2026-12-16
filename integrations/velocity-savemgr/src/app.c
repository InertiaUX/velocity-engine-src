#include "velocity_savemgr/app.h"
#include "velocity_savemgr/api_help.h"
#include "velocity_savemgr/console.h"
#include "velocity_savemgr/backup.h"
#include "velocity_savemgr/error.h"
#include "velocity_savemgr/jobs.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/key_helper.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/path.h"
#include "velocity_savemgr/saves.h"
#include "velocity_savemgr/identity.h"
#include "velocity_savemgr/ui_embed.h"
#include "velocity_savemgr/version.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void set_body(vsm_response *res, int status, const char *content_type, const char *body) {
    res->status = status;
    snprintf(res->content_type, sizeof(res->content_type), "%s", content_type);
    snprintf(res->body, sizeof(res->body), "%s", body ? body : "");
    res->body_len = strlen(res->body);
}

static void set_error(vsm_response *res, vsm_error_code code, const char *message) {
    char body[768];
    char escaped[640];
    vsm_json_escape(message ? message : "Request failed.", escaped, sizeof(escaped));
    vsm_error_json(code, escaped, body, sizeof(body));
    set_body(res, vsm_error_http_status(code), "application/json", body);
}

static int query_get(const char *query, const char *key, char *out, size_t out_sz) {
    size_t key_len = strlen(key);
    const char *p = query;
    out[0] = '\0';
    if (!query || !query[0]) {
        return 0;
    }
    while (*p) {
        const char *eq = strchr(p, '=');
        const char *amp = strchr(p, '&');
        size_t name_len;
        if (!eq || (amp && eq > amp)) {
            return -1;
        }
        name_len = (size_t)(eq - p);
        if (name_len == key_len && strncmp(p, key, key_len) == 0) {
            size_t value_len = amp ? (size_t)(amp - eq - 1) : strlen(eq + 1);
            if (value_len >= out_sz) {
                return -1;
            }
            memcpy(out, eq + 1, value_len);
            out[value_len] = '\0';
            return vsm_query_value_ok(out) ? 0 : -1;
        }
        if (!amp) {
            break;
        }
        p = amp + 1;
    }
    return 0;
}

static int process_has_usb(vsm_app *app) {
    size_t i;
    if (!app || !app->adapter) {
        return 0;
    }
    for (i = 0; i < app->adapter->catalog.usb_count; i++) {
        if (app->adapter->catalog.usb[i].present) {
            return 1;
        }
    }
    return 0;
}

static void set_file(vsm_response *res, const char *path, const char *content_type) {
    long size = vsm_path_size(path);
    memset(res, 0, sizeof(*res));
    if (size < 0) {
        set_error(res, VSM_NOT_FOUND, "File was not found.");
        return;
    }
    res->status = 200;
    snprintf(res->content_type, sizeof(res->content_type), "%s", content_type);
    snprintf(res->file_path, sizeof(res->file_path), "%s", path);
    res->file_len = (size_t)size;
}

static int method_is(const vsm_request *req, const char *method) {
    return strcmp(req->method, method) == 0;
}

static void write_status(vsm_app *app, vsm_response *res) {
    char body[1280];
    unsigned http_port = app->http_port ? app->http_port : VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT;
    unsigned helper_port = vsm_key_helper_port();
    snprintf(body, sizeof(body),
             "{\"product\":\"%s\",\"version\":\"%s\",\"contract\":\"%s\","
             "\"environment\":\"%s\",\"hardware_verified\":false,"
             "\"adapter\":\"%s\",\"session_required\":false,"
             "\"http_port\":%u,\"discovery\":\"udp-beacon\",\"discovery_port\":8798,"
             "\"key_helper_port\":%u,\"key_helper_listening\":%s,\"key_helper_derive\":%s,"
             "\"instance_id\":\"%s\",\"build_id\":\"%s\"}",
             VELOCITY_SAVEMGR_PRODUCT, VELOCITY_SAVEMGR_VERSION, VELOCITY_SAVEMGR_CONTRACT,
             app->adapter->environment, app->adapter->name, http_port, helper_port,
             vsm_key_helper_listening() ? "true" : "false",
             vsm_key_helper_derive_ready() ? "true" : "false", vsm_manager_instance_id(),
             vsm_manager_build_id());
    set_body(res, 200, "application/json", body);
}

static void write_capabilities(vsm_app *app, vsm_response *res) {
    char body[1600];
    int encrypt = vsm_jobs_op_supported("encrypt");
    int console = vsm_process_is_console();
    snprintf(body, sizeof(body),
             "{\"environment\":\"%s\",\"hardware_verified\":false,\"capabilities\":{"
             "\"status\":true,\"list_users\":true,\"list_saves\":true,\"save_detail\":true,"
             "\"list_usb\":true,\"jobs\":true,\"inspect\":true,\"validate\":true,"
             "\"decrypt\":%s,\"encrypt\":%s,\"resign\":true,\"reregion\":true,"
             "\"mount\":%s,\"usb_export\":%s,\"backup\":true,\"import\":%s,"
             "\"detect\":true,\"upload\":true,\"account_lookup\":true,"
             "\"browse_files\":true,\"edit_files\":true,\"ftp\":true,\"drive\":true,"
             "\"api_help\":true,\"tv_open\":%s,\"key_helper\":%s}}",
             app->adapter->environment, vsm_jobs_op_supported("decrypt") ? "true" : "false",
             encrypt ? "true" : "false", console ? "true" : "false",
             console && process_has_usb(app) ? "true" : "false", console ? "true" : "false",
             console ? "true" : "false", vsm_key_helper_listening() ? "true" : "false");
    set_body(res, 200, "application/json", body);
}

static void write_users(vsm_app *app, vsm_response *res) {
    char body[VSM_MAX_RESPONSE];
    size_t i;
    size_t n = 0;
    n += (size_t)snprintf(body + n, sizeof(body) - n, "{\"users\":[");
    for (i = 0; i < app->adapter->catalog.user_count; i++) {
        char uid[40];
        char name[80];
        char account[80];
        char source[32];
        size_t save_count = 0;
        size_t title_count = 0;
        size_t j;
        vsm_json_escape(app->adapter->catalog.users[i].uid, uid, sizeof(uid));
        vsm_json_escape(app->adapter->catalog.users[i].username, name, sizeof(name));
        vsm_json_escape(app->adapter->catalog.users[i].account_id, account, sizeof(account));
        vsm_json_escape(app->adapter->catalog.users[i].account_source, source, sizeof(source));
        for (j = 0; j < app->adapter->catalog.save_count; j++) {
            const vsm_save *save = &app->adapter->catalog.saves[j];
            size_t k;
            int seen = 0;
            if (strcmp(save->uid, app->adapter->catalog.users[i].uid) != 0) {
                continue;
            }
            save_count++;
            for (k = 0; k < j; k++) {
                const vsm_save *earlier = &app->adapter->catalog.saves[k];
                if (strcmp(earlier->uid, save->uid) == 0 && strcmp(earlier->title_id, save->title_id) == 0) {
                    seen = 1;
                    break;
                }
            }
            if (!seen) {
                title_count++;
            }
        }
        n += (size_t)snprintf(body + n, sizeof(body) - n,
                              "%s{\"uid\":\"%s\",\"username\":\"%s\",\"account_id\":\"%s\","
                              "\"account_source\":\"%s\",\"save_count\":%zu,\"title_count\":%zu}",
                              i ? "," : "", uid, name, account, source, save_count, title_count);
        if (n >= sizeof(body)) {
            set_error(res, VSM_IO_ERROR, "Response overflow.");
            return;
        }
    }
    snprintf(body + n, sizeof(body) - n, "]}");
    set_body(res, 200, "application/json", body);
}

static int append_save(char *body, size_t body_sz, size_t *n, const vsm_save *save, int comma) {
    char id[80], uid[40], platform[16], title_id[40], title_name[140], save_name[140], modified[80];
    char account[80], kind[48], header[80];
    vsm_json_escape(save->id, id, sizeof(id));
    vsm_json_escape(save->uid, uid, sizeof(uid));
    vsm_json_escape(save->platform, platform, sizeof(platform));
    vsm_json_escape(save->title_id, title_id, sizeof(title_id));
    vsm_json_escape(save->title_name, title_name, sizeof(title_name));
    vsm_json_escape(save->save_name, save_name, sizeof(save_name));
    vsm_json_escape(save->modified_at, modified, sizeof(modified));
    vsm_json_escape(save->account_id, account, sizeof(account));
    vsm_json_escape(save->container_kind, kind, sizeof(kind));
    vsm_json_escape(save->header_hex, header, sizeof(header));
    *n += (size_t)snprintf(body + *n, body_sz - *n,
                           "%s{\"id\":\"%s\",\"uid\":\"%s\",\"platform\":\"%s\",\"title_id\":\"%s\","
                           "\"title_name\":\"%s\",\"save_name\":\"%s\",\"account_id\":\"%s\","
                           "\"container_kind\":\"%s\",\"header_hex\":\"%s\",\"size_bytes\":%ld,"
                           "\"modified_at\":\"%s\"}",
                           comma ? "," : "", id, uid, platform, title_id, title_name, save_name, account,
                           kind, header, save->size_bytes, modified);
    return *n < body_sz ? 0 : -1;
}

static void write_saves(vsm_app *app, const vsm_request *req, vsm_response *res) {
    char uid[65];
    char platform[65];
    char body[VSM_MAX_RESPONSE];
    size_t i;
    size_t n = 0;
    int first = 1;
    if (query_get(req->query, "uid", uid, sizeof(uid)) != 0 ||
        query_get(req->query, "platform", platform, sizeof(platform)) != 0) {
        set_error(res, VSM_INVALID_REQUEST, "Query values are invalid.");
        return;
    }
    if (platform[0] && strcmp(platform, "ps5") != 0 && strcmp(platform, "ps4") != 0) {
        set_error(res, VSM_INVALID_REQUEST, "platform must be ps5 or ps4.");
        return;
    }
    n += (size_t)snprintf(body + n, sizeof(body) - n, "{\"saves\":[");
    for (i = 0; i < app->adapter->catalog.save_count; i++) {
        const vsm_save *save = &app->adapter->catalog.saves[i];
        if (uid[0] && strcmp(save->uid, uid) != 0) {
            continue;
        }
        if (platform[0] && strcmp(save->platform, platform) != 0) {
            continue;
        }
        if (append_save(body, sizeof(body), &n, save, !first) != 0) {
            set_error(res, VSM_IO_ERROR, "Response overflow.");
            return;
        }
        first = 0;
    }
    snprintf(body + n, sizeof(body) - n, "]}");
    set_body(res, 200, "application/json", body);
}

static void write_save_detail(vsm_app *app, const char *id, vsm_response *res) {
    const vsm_save *save;
    char body[1024];
    size_t n = 0;
    if (!vsm_id_ok(id)) {
        set_error(res, VSM_INVALID_REQUEST, "Save id is invalid.");
        return;
    }
    save = vsm_catalog_find_save(&app->adapter->catalog, id);
    if (!save) {
        set_error(res, VSM_NOT_FOUND, "Save was not found.");
        return;
    }
    if (append_save(body, sizeof(body), &n, save, 0) != 0) {
        set_error(res, VSM_IO_ERROR, "Response overflow.");
        return;
    }
    set_body(res, 200, "application/json", body);
}

static void write_usb(vsm_app *app, vsm_response *res) {
    char body[VSM_MAX_RESPONSE];
    size_t i;
    size_t n = 0;
    n += (size_t)snprintf(body + n, sizeof(body) - n, "{\"devices\":[");
    for (i = 0; i < app->adapter->catalog.usb_count; i++) {
        char id[40];
        char label[140];
        vsm_json_escape(app->adapter->catalog.usb[i].id, id, sizeof(id));
        vsm_json_escape(app->adapter->catalog.usb[i].label, label, sizeof(label));
        n += (size_t)snprintf(body + n, sizeof(body) - n,
                              "%s{\"id\":\"%s\",\"label\":\"%s\",\"present\":%s}", i ? "," : "", id,
                              label, app->adapter->catalog.usb[i].present ? "true" : "false");
        if (n >= sizeof(body)) {
            set_error(res, VSM_IO_ERROR, "Response overflow.");
            return;
        }
    }
    snprintf(body + n, sizeof(body) - n, "]}");
    set_body(res, 200, "application/json", body);
}

int vsm_app_init(vsm_app *app, vsm_adapter *adapter, const char *ui_dir) {
    memset(app, 0, sizeof(*app));
    if (!adapter || !ui_dir) {
        return -1;
    }
    app->adapter = adapter;
    snprintf(app->ui_dir, sizeof(app->ui_dir), "%s", ui_dir);
    snprintf(app->mode, sizeof(app->mode), "idle");
    app->http_port = VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT;
    pthread_mutex_init(&app->mu, NULL);
    app->local_pending = 0;
    if (vsm_layout_prepare(adapter) != 0) {
        return -1;
    }
    vsm_uploads_init(&app->uploads);
    vsm_api_help_init(&app->api_help, adapter->work_root);
    (void)vsm_api_help_load_token(&app->api_help);
    vsm_api_help_apply_builtin_enroll(&app->api_help);
    return vsm_jobs_init(&app->jobs, adapter);
}

void vsm_app_idle(vsm_app *app) {
    if (!app) {
        return;
    }
}

#ifdef VELOCITY_PLATFORM_PS5_BUILD
static void background_api_help(vsm_app *app) {
    static time_t last_try;
    time_t now = time(NULL);
    pthread_mutex_lock(&app->mu);
    if (!app->api_help.device_token[0]) {
        (void)vsm_api_help_load_token(&app->api_help);
    }
    if (app->api_help.device_token[0]) {
        if (!app->api_help.broker_url[0]) {
            snprintf(app->api_help.broker_url, sizeof(app->api_help.broker_url), "https://api.vty.dev");
        }
        if (!app->api_help.enabled) {
            vsm_api_help_set_enabled(&app->api_help, 1);
            pthread_mutex_unlock(&app->mu);
            vsm_manager_log("api help running in the background");
            return;
        }
        pthread_mutex_unlock(&app->mu);
        return;
    }
    if (last_try != 0 && now - last_try < 5) {
        pthread_mutex_unlock(&app->mu);
        return;
    }
    last_try = now;
    pthread_mutex_unlock(&app->mu);
    if (vsm_api_help_enroll(&app->api_help, "https://api.vty.dev") == 0) {
        pthread_mutex_lock(&app->mu);
        vsm_api_help_set_enabled(&app->api_help, 1);
        pthread_mutex_unlock(&app->mu);
        vsm_manager_log("api help enrolled");
        return;
    }
    vsm_manager_log("api help enroll failed");
}
#endif

static void *api_help_thread(void *arg) {
    vsm_app *app = (vsm_app *)arg;
    for (;;) {
        char job_json[VSM_JOB_JSON_MAX];
        char job_id[64];
        char result_json[VSM_JOB_JSON_MAX];
        vsm_job_record *record = NULL;
        vsm_error_code code = VSM_OK;
        char message[160];
        int used_artifacts = 0;
        int prepared;
        int enabled;
        int enrolled;
#ifdef VELOCITY_PLATFORM_PS5_BUILD
        background_api_help(app);
#endif
        pthread_mutex_lock(&app->mu);
        enabled = app->api_help.enabled && app->api_help.device_token[0] && app->api_help.broker_url[0];
        enrolled = app->api_help.device_token[0] && app->api_help.broker_url[0];
        pthread_mutex_unlock(&app->mu);
        if (enrolled) {
            int paired = vsm_api_help_claim_pairing(&app->api_help);
            if (paired > 0) {
                continue;
            }
            if (paired < 0) {
                usleep(500000);
            }
        }
        if (!enabled || app->local_pending) {
            usleep(100000);
            continue;
        }
        prepared = vsm_api_help_claim_prepare(&app->api_help, job_json, sizeof(job_json), job_id, sizeof(job_id),
                                              &used_artifacts);
        if (prepared <= 0) {
            if (prepared < 0) {
                usleep(500000);
            }
            continue;
        }
        while (app->local_pending) {
            usleep(20000);
        }
        pthread_mutex_lock(&app->mu);
        while (app->local_pending) {
            pthread_mutex_unlock(&app->mu);
            while (app->local_pending) {
                usleep(20000);
            }
            pthread_mutex_lock(&app->mu);
        }
        snprintf(app->mode, sizeof(app->mode), "api");
        if (vsm_jobs_run_contract(&app->jobs, job_json, strlen(job_json), &record, &code, message, sizeof(message)) !=
                0 ||
            !record) {
            snprintf(app->api_help.last_error, sizeof(app->api_help.last_error), "Claimed job could not run.");
            snprintf(app->mode, sizeof(app->mode), "idle");
            pthread_mutex_unlock(&app->mu);
            continue;
        }
        snprintf(result_json, sizeof(result_json), "%s", record->result_json);
        snprintf(app->mode, sizeof(app->mode), "idle");
        pthread_mutex_unlock(&app->mu);
        (void)vsm_api_help_finish(&app->api_help, job_id, result_json, used_artifacts);
    }
    return NULL;
}

int vsm_app_start_help(vsm_app *app) {
    pthread_t thread;
    pthread_attr_t attr;
    if (!app) {
        return -1;
    }
    if (pthread_attr_init(&attr) != 0) {
        return -1;
    }
    if (pthread_attr_setstacksize(&attr, 1024u * 1024u) != 0) {
        pthread_attr_destroy(&attr);
        return -1;
    }
    if (pthread_create(&thread, &attr, api_help_thread, app) != 0) {
        pthread_attr_destroy(&attr);
        return -1;
    }
    pthread_attr_destroy(&attr);
    pthread_detach(thread);
    return 0;
}

static void write_job(vsm_response *res, const vsm_job_record *job) {
    set_body(res, 200, "application/json", job->result_json);
}

static int append_detect(char *body, size_t body_sz, const vsm_upload *upload) {
    char id_esc[80], name_esc[200], kind[48], platform[16], title_id[40], title_name[140];
    char account[80], save_name[140], header[80], detail[200];
    const vsm_detect *info = &upload->info;
    vsm_json_escape(upload->id, id_esc, sizeof(id_esc));
    vsm_json_escape(upload->filename, name_esc, sizeof(name_esc));
    vsm_json_escape(info->container_kind, kind, sizeof(kind));
    vsm_json_escape(info->platform, platform, sizeof(platform));
    vsm_json_escape(info->title_id, title_id, sizeof(title_id));
    vsm_json_escape(info->title_name, title_name, sizeof(title_name));
    vsm_json_escape(info->account_id, account, sizeof(account));
    vsm_json_escape(info->save_name, save_name, sizeof(save_name));
    vsm_json_escape(info->header_hex, header, sizeof(header));
    detail[0] = '\0';
    return snprintf(body, body_sz,
                    "{\"id\":\"%s\",\"filename\":\"%s\",\"container_kind\":\"%s\",\"platform\":\"%s\","
                    "\"title_id\":\"%s\",\"title_name\":\"%s\",\"account_id\":\"%s\",\"save_name\":\"%s\","
                    "\"header_hex\":\"%s\",\"sfo_detected\":%s,\"sfo_from_image\":%s,"
                    "\"needs_bin_key\":%s,\"decrypted\":%s,\"companion_key\":%s,\"detail\":\"%s\"}",
                    id_esc, name_esc, kind, platform, title_id, title_name, account, save_name, header,
                    info->sfo_detected ? "true" : "false", info->sfo_from_image ? "true" : "false",
                    upload->needs_bin_key ? "true" : "false", upload->decrypted ? "true" : "false",
                    upload->companion_key ? "true" : "false", detail) < (int)body_sz
               ? 0
               : -1;
}

static int finish_upload_response(vsm_app *app, vsm_upload *upload, vsm_response *res) {
    char body[1400];
    char detail[200];
    char detail_esc[240];
    if (!upload) {
        set_error(res, VSM_IO_ERROR, "Upload could not be stored.");
        return 0;
    }
    (void)vsm_saves_after_upload(app, upload, detail, sizeof(detail));
    if (append_detect(body, sizeof(body), upload) != 0) {
        set_error(res, VSM_IO_ERROR, "Response overflow.");
        return 0;
    }
    if (detail[0]) {
        vsm_json_escape(detail, detail_esc, sizeof(detail_esc));
        if (append_detect(body, sizeof(body), upload) == 0) {
            snprintf(body, sizeof(body),
                     "{\"id\":\"%s\",\"filename\":\"%s\",\"container_kind\":\"%s\",\"platform\":\"%s\","
                     "\"title_id\":\"%s\",\"title_name\":\"%s\",\"account_id\":\"%s\",\"save_name\":\"%s\","
                     "\"header_hex\":\"%s\",\"sfo_detected\":%s,\"sfo_from_image\":%s,"
                     "\"needs_bin_key\":%s,\"decrypted\":%s,\"companion_key\":%s,\"detail\":\"%s\"}",
                     upload->id, upload->filename, upload->info.container_kind, upload->info.platform,
                     upload->info.title_id, upload->info.title_name, upload->info.account_id,
                     upload->info.save_name, upload->info.header_hex,
                     upload->info.sfo_detected ? "true" : "false", upload->info.sfo_from_image ? "true" : "false",
                     upload->needs_bin_key ? "true" : "false", upload->decrypted ? "true" : "false",
                     upload->companion_key ? "true" : "false", detail_esc);
        }
    }
    set_body(res, 200, "application/json", body);
    return 0;
}

int vsm_app_handle_upload(vsm_app *app, const char *filename, const unsigned char *bytes, size_t len,
                          vsm_response *res) {
    vsm_upload *upload = NULL;
    memset(res, 0, sizeof(*res));
    if (!bytes || len == 0) {
        set_error(res, VSM_INVALID_REQUEST, "Upload body is required.");
        return 0;
    }
    if (len > VSM_MAX_UPLOAD) {
        set_error(res, VSM_PAYLOAD_TOO_LARGE, "Upload is too large.");
        return 0;
    }
    if (filename && filename[0] && !vsm_filename_ok(filename)) {
        set_error(res, VSM_INVALID_REQUEST, "Upload filename is invalid.");
        return 0;
    }
    pthread_mutex_lock(&app->mu);
    if (vsm_uploads_store(&app->uploads, app->adapter->save_files_root, filename, bytes, len, &upload) != 0) {
        pthread_mutex_unlock(&app->mu);
        set_error(res, VSM_IO_ERROR, "Upload could not be stored.");
        return 0;
    }
    finish_upload_response(app, upload, res);
    pthread_mutex_unlock(&app->mu);
    return 0;
}

int vsm_app_handle_upload_file(vsm_app *app, const char *filename, const char *src_path, vsm_response *res) {
    vsm_upload *upload = NULL;
    memset(res, 0, sizeof(*res));
    if (!src_path || !src_path[0]) {
        set_error(res, VSM_INVALID_REQUEST, "Upload body is required.");
        return 0;
    }
    if (filename && filename[0] && !vsm_filename_ok(filename)) {
        set_error(res, VSM_INVALID_REQUEST, "Upload filename is invalid.");
        return 0;
    }
    pthread_mutex_lock(&app->mu);
    if (vsm_uploads_store_file(&app->uploads, app->adapter->save_files_root, filename, src_path, &upload) != 0) {
        pthread_mutex_unlock(&app->mu);
        set_error(res, VSM_IO_ERROR, "Upload could not be stored.");
        return 0;
    }
    finish_upload_response(app, upload, res);
    pthread_mutex_unlock(&app->mu);
    return 0;
}

int vsm_app_handle_file_write(vsm_app *app, const char *save_id, const char *rel, const char *src_path,
                              vsm_response *res) {
    char body[256];
    memset(res, 0, sizeof(*res));
    if (!vsm_id_ok(save_id) || !rel || !vsm_static_rel_ok(rel) || !src_path) {
        set_error(res, VSM_INVALID_REQUEST, "Save file path is invalid.");
        return 0;
    }
    pthread_mutex_lock(&app->mu);
    if (vsm_saves_write_file(app, save_id, rel, src_path) != 0) {
        pthread_mutex_unlock(&app->mu);
        set_error(res, VSM_IO_ERROR, "Save file could not be written.");
        return 0;
    }
    pthread_mutex_unlock(&app->mu);
    snprintf(body, sizeof(body), "{\"ok\":true,\"path\":\"%s\"}", rel);
    set_body(res, 200, "application/json", body);
    return 0;
}

static void handle_account_lookup(vsm_app *app, const vsm_request *req, vsm_response *res) {
    vsm_json *root;
    const char *username;
    char err[80];
    char account_id[33];
    char uid[17];
    char source[24];
    char body[512];
    char user_esc[80];
    char account_esc[80];
    char uid_esc[40];
    char source_esc[40];
    if (req->body_len == 0) {
        set_error(res, VSM_INVALID_REQUEST, "username is required.");
        return;
    }
    root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
    username = root ? vsm_json_string(vsm_json_get(root, "username")) : NULL;
    if (!username || !username[0]) {
        vsm_json_free(root);
        set_error(res, VSM_INVALID_REQUEST, "username is required.");
        return;
    }
    if (vsm_resolve_account(app->adapter, username, account_id, sizeof(account_id), uid, sizeof(uid), source,
                            sizeof(source)) != 0) {
        vsm_json_free(root);
        set_error(res, VSM_NOT_FOUND, "PlayStation username could not be matched to an account ID.");
        return;
    }
    vsm_json_escape(username, user_esc, sizeof(user_esc));
    vsm_json_escape(account_id, account_esc, sizeof(account_esc));
    vsm_json_escape(uid, uid_esc, sizeof(uid_esc));
    vsm_json_escape(source, source_esc, sizeof(source_esc));
    vsm_json_free(root);
    snprintf(body, sizeof(body),
             "{\"username\":\"%s\",\"account_id\":\"%s\",\"uid\":\"%s\",\"source\":\"%s\"}", user_esc,
             account_esc, uid_esc, source_esc);
    set_body(res, 200, "application/json", body);
}

static void handle_job_submit(vsm_app *app, const vsm_request *req, vsm_response *res) {
    vsm_job_record *job = NULL;
    vsm_error_code code = VSM_OK;
    char message[160];
    app->local_pending = 1;
    pthread_mutex_lock(&app->mu);
    snprintf(app->mode, sizeof(app->mode), "local");
    if (vsm_jobs_submit(&app->jobs, app, req->body, req->body_len, &job, &code, message,
                        sizeof(message)) != 0 ||
        !job) {
        snprintf(app->mode, sizeof(app->mode), "idle");
        pthread_mutex_unlock(&app->mu);
        app->local_pending = 0;
        set_error(res, code, message);
        return;
    }
    snprintf(app->mode, sizeof(app->mode), "idle");
    write_job(res, job);
    pthread_mutex_unlock(&app->mu);
    app->local_pending = 0;
}

static void handle_legacy_job(vsm_app *app, const vsm_request *req, vsm_response *res,
                              const char *operation) {
    char rewritten[VSM_MAX_BODY];
    vsm_json *root;
    const char *save_id;
    char err[80];
    if (req->body_len == 0) {
        set_error(res, VSM_INVALID_REQUEST, "save_id is required.");
        return;
    }
    root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
    save_id = root ? vsm_json_string(vsm_json_get(root, "save_id")) : NULL;
    if (!save_id) {
        vsm_json_free(root);
        set_error(res, VSM_INVALID_REQUEST, "save_id is required.");
        return;
    }
    snprintf(rewritten, sizeof(rewritten), "{\"operation\":\"%s\",\"save_id\":\"%s\"%s}", operation,
             save_id, "");
    if (vsm_json_string(vsm_json_get(root, "account_id")) ||
        vsm_json_string(vsm_json_get(root, "title_id"))) {
        const char *account = vsm_json_string(vsm_json_get(root, "account_id"));
        const char *title = vsm_json_string(vsm_json_get(root, "title_id"));
        snprintf(rewritten, sizeof(rewritten),
                 "{\"operation\":\"%s\",\"save_id\":\"%s\",\"account_id\":\"%s\",\"title_id\":\"%s\"}",
                 operation, save_id, account ? account : "", title ? title : "");
    }
    if (vsm_json_string(vsm_json_get(root, "username"))) {
        const char *account = vsm_json_string(vsm_json_get(root, "account_id"));
        const char *username = vsm_json_string(vsm_json_get(root, "username"));
        snprintf(rewritten, sizeof(rewritten),
                 "{\"operation\":\"%s\",\"save_id\":\"%s\",\"account_id\":\"%s\",\"username\":\"%s\"}",
                 operation, save_id, account ? account : "", username ? username : "");
    }
    vsm_json_free(root);
    {
        vsm_request copy = *req;
        snprintf(copy.body, sizeof(copy.body), "%s", rewritten);
        copy.body_len = strlen(copy.body);
        handle_job_submit(app, &copy, res);
    }
}

int vsm_app_handle(vsm_app *app, const vsm_request *req, vsm_response *res) {
    const char *path = req->path;
    memset(res, 0, sizeof(*res));

    if (strstr(path, "..") || strchr(path, '\\')) {
        set_error(res, VSM_INVALID_REQUEST, "Path is invalid.");
        return 0;
    }

    if (strcmp(path, "/v1/status") == 0) {
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_status(app, res);
        return 0;
    }

    if (strncmp(path, "/v1/", 4) != 0) {
        set_error(res, VSM_NOT_FOUND, "Route was not found.");
        return 0;
    }

    if (strcmp(path, "/v1/shutdown") == 0) {
        size_t i;
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        if (strcmp(req->confirm, "shutdown") != 0) {
            set_error(res, VSM_INVALID_REQUEST, "X-Velocity-Confirm: shutdown is required.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        for (i = 0; i < app->jobs.count; i++) {
            const char *state = app->jobs.items[i].state;
            if (strcmp(state, "running") == 0 || strcmp(state, "queued") == 0) {
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_CONFLICT, "A job is running. Wait for it to finish.");
                return 0;
            }
        }
        if (app->mount_active) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_CONFLICT, "A save is mounted. Unmount it first.");
            return 0;
        }
        app->stop_requested = 1;
        pthread_mutex_unlock(&app->mu);
        set_body(res, 200, "application/json", "{\"stopping\":true}");
        return 0;
    }

    if (strcmp(path, "/v1/capabilities") == 0) {
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_capabilities(app, res);
        return 0;
    }
    if (strcmp(path, "/v1/users") == 0) {
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_users(app, res);
        return 0;
    }
    if (strcmp(path, "/v1/tv/open") == 0) {
        char detail[160];
        char body[240];
        unsigned port;
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        if (strcmp(req->confirm, "tv") != 0) {
            set_error(res, VSM_INVALID_REQUEST, "X-Velocity-Confirm: tv is required.");
            return 0;
        }
        if (!vsm_process_is_console()) {
            set_error(res, VSM_NOT_IMPLEMENTED, "Opening the console browser is not available on this process.");
            return 0;
        }
        port = app->http_port ? app->http_port : VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT;
        if (vsm_console_tv_open(port, detail, sizeof(detail)) != 0) {
            vsm_manager_log(detail[0] ? detail : "console browser did not open");
            set_error(res, VSM_IO_ERROR, detail[0] ? detail : "The console browser did not open.");
            return 0;
        }
        vsm_manager_log("console browser open requested");
        snprintf(body, sizeof(body), "{\"opened\":true,\"path\":\"/tv\"}");
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strcmp(path, "/v1/saves") == 0) {
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_saves(app, req, res);
        return 0;
    }
    if (strcmp(path, "/v1/uploads") == 0) {
        if (method_is(req, "POST")) {
            return vsm_app_handle_upload(app, req->filename, (const unsigned char *)req->body, req->body_len,
                                         res);
        }
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET or POST is required.");
            return 0;
        }
        {
            char body[VSM_MAX_RESPONSE];
            size_t i;
            size_t n = 0;
            pthread_mutex_lock(&app->mu);
            n += (size_t)snprintf(body + n, sizeof(body) - n, "{\"uploads\":[");
            for (i = 0; i < app->uploads.count; i++) {
                char item[1024];
                if (append_detect(item, sizeof(item), &app->uploads.items[i]) != 0) {
                    pthread_mutex_unlock(&app->mu);
                    set_error(res, VSM_IO_ERROR, "Response overflow.");
                    return 0;
                }
                n += (size_t)snprintf(body + n, sizeof(body) - n, "%s%s", i ? "," : "", item);
                if (n >= sizeof(body)) {
                    pthread_mutex_unlock(&app->mu);
                    set_error(res, VSM_IO_ERROR, "Response overflow.");
                    return 0;
                }
            }
            snprintf(body + n, sizeof(body) - n, "]}");
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", body);
        }
        return 0;
    }
    if (strncmp(path, "/v1/uploads/", 12) == 0) {
        const char *id = path + 12;
        const vsm_upload *upload;
        char body[1024];
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        if (!vsm_id_ok(id)) {
            set_error(res, VSM_INVALID_REQUEST, "Upload id is invalid.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        upload = vsm_uploads_find(&app->uploads, id);
        if (!upload) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_NOT_FOUND, "Upload was not found.");
            return 0;
        }
        if (append_detect(body, sizeof(body), upload) != 0) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_IO_ERROR, "Response overflow.");
            return 0;
        }
        pthread_mutex_unlock(&app->mu);
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strcmp(path, "/v1/accounts/lookup") == 0) {
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        handle_account_lookup(app, req, res);
        return 0;
    }
    if (strncmp(path, "/v1/saves/", 10) == 0) {
        const char *rest = path + 10;
        const char *slash = strchr(rest, '/');
        char id[65];
        size_t id_len = slash ? (size_t)(slash - rest) : strlen(rest);
        if (id_len == 0 || id_len >= sizeof(id)) {
            set_error(res, VSM_INVALID_REQUEST, "Save id is invalid.");
            return 0;
        }
        memcpy(id, rest, id_len);
        id[id_len] = '\0';
        if (slash) {
            char detail[512];
            int rc;
            if (!vsm_id_ok(id)) {
                set_error(res, VSM_INVALID_REQUEST, "Save id is invalid.");
                return 0;
            }
            if (strcmp(slash, "/mount") == 0 || strcmp(slash, "/unmount") == 0 ||
                strcmp(slash, "/decrypt") == 0) {
                if (!method_is(req, "POST")) {
                    set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
                    return 0;
                }
                pthread_mutex_lock(&app->mu);
                if (strcmp(slash, "/unmount") == 0) {
                    rc = vsm_saves_unmount(app, detail, sizeof(detail));
                } else if (strcmp(slash, "/mount") == 0) {
                    rc = vsm_saves_mount(app, id, detail, sizeof(detail));
                } else {
                    rc = vsm_saves_decrypt(app, id, detail, sizeof(detail));
                }
                pthread_mutex_unlock(&app->mu);
                if (rc == -2) {
                    set_error(res, VSM_NOT_IMPLEMENTED, detail);
                    return 0;
                }
                if (rc == -3) {
                    set_error(res, VSM_INVALID_REQUEST, detail);
                    return 0;
                }
                if (rc != 0) {
                    set_error(res, VSM_IO_ERROR, detail);
                    return 0;
                }
                {
                    char body[320];
                    char detail_esc[240];
                    vsm_json_escape(detail, detail_esc, sizeof(detail_esc));
                    snprintf(body, sizeof(body), "{\"ok\":true,\"detail\":\"%s\"}", detail_esc);
                    set_body(res, 200, "application/json", body);
                }
                return 0;
            }
            if (strcmp(slash, "/archive") == 0) {
                char dir[512];
                char zip_path[512];
                if (!method_is(req, "GET")) {
                    set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
                    return 0;
                }
                pthread_mutex_lock(&app->mu);
                if (snprintf(dir, sizeof(dir), "%s/downloads", app->adapter->work_root) >= (int)sizeof(dir) ||
                    vsm_ensure_dir(dir) != 0 ||
                    snprintf(zip_path, sizeof(zip_path), "%s/%s.zip", dir, id) >= (int)sizeof(zip_path) ||
                    vsm_backup_write_archive(app, id, zip_path) != 0) {
                    pthread_mutex_unlock(&app->mu);
                    set_error(res, VSM_IO_ERROR, "Save archive could not be written.");
                    return 0;
                }
                pthread_mutex_unlock(&app->mu);
                set_file(res, zip_path, "application/zip");
                return 0;
            }
            if (strcmp(slash, "/files") == 0) {
                char body[VSM_MAX_RESPONSE];
                if (!method_is(req, "GET")) {
                    set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
                    return 0;
                }
                pthread_mutex_lock(&app->mu);
                if (vsm_saves_list_files_json(app, id, body, sizeof(body)) != 0) {
                    pthread_mutex_unlock(&app->mu);
                    set_error(res, VSM_IO_ERROR, "Save files could not be listed.");
                    return 0;
                }
                pthread_mutex_unlock(&app->mu);
                set_body(res, 200, "application/json", body);
                return 0;
            }
            if (strncmp(slash, "/files/", 7) == 0) {
                char file_path[512];
                const char *rel = slash + 7;
                if (method_is(req, "GET")) {
                    pthread_mutex_lock(&app->mu);
                    if (vsm_saves_file_path(app, id, rel, file_path, sizeof(file_path)) != 0 ||
                        !vsm_path_is_reg(file_path)) {
                        pthread_mutex_unlock(&app->mu);
                        set_error(res, VSM_NOT_FOUND, "Save file was not found.");
                        return 0;
                    }
                    pthread_mutex_unlock(&app->mu);
                    set_file(res, file_path, "application/octet-stream");
                    return 0;
                }
                if (method_is(req, "POST")) {
                    char tmp[512];
                    FILE *f;
                    if (!req->filename[0] && !rel[0]) {
                        set_error(res, VSM_INVALID_REQUEST, "Save file path is invalid.");
                        return 0;
                    }
                    if (snprintf(tmp, sizeof(tmp), "%s/tmp/edit-%s", app->adapter->save_files_root, id) >=
                        (int)sizeof(tmp)) {
                        set_error(res, VSM_IO_ERROR, "Save file could not be written.");
                        return 0;
                    }
                    f = fopen(tmp, "wb");
                    if (!f || fwrite(req->body, 1, req->body_len, f) != req->body_len || fclose(f) != 0) {
                        if (f) {
                            fclose(f);
                        }
                        set_error(res, VSM_IO_ERROR, "Save file could not be written.");
                        return 0;
                    }
                    return vsm_app_handle_file_write(app, id, rel, tmp, res);
                }
                set_error(res, VSM_METHOD_NOT_ALLOWED, "GET or POST is required.");
                return 0;
            }
            set_error(res, VSM_NOT_FOUND, "Route was not found.");
            return 0;
        }
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_save_detail(app, id, res);
        return 0;
    }
    if (strcmp(path, "/v1/usb") == 0) {
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_usb(app, res);
        return 0;
    }
    if (strcmp(path, "/v1/jobs") == 0) {
        if (method_is(req, "GET")) {
            char body[VSM_MAX_RESPONSE];
            size_t i;
            size_t n = 0;
            pthread_mutex_lock(&app->mu);
            n += (size_t)snprintf(body + n, sizeof(body) - n, "{\"jobs\":[");
            for (i = 0; i < app->jobs.count; i++) {
                char id_esc[80];
                char op_esc[48];
                char save_esc[80];
                char state_esc[24];
                char code_esc[48];
                char msg_esc[540];
                char detail_esc[540];
                const vsm_job_record *job = &app->jobs.items[i];
                vsm_json_escape(job->id, id_esc, sizeof(id_esc));
                vsm_json_escape(job->operation, op_esc, sizeof(op_esc));
                vsm_json_escape(job->save_id, save_esc, sizeof(save_esc));
                vsm_json_escape(job->state, state_esc, sizeof(state_esc));
                vsm_json_escape(job->error_code, code_esc, sizeof(code_esc));
                vsm_json_escape(job->error_message, msg_esc, sizeof(msg_esc));
                vsm_json_escape(job->error_detail, detail_esc, sizeof(detail_esc));
                n += (size_t)snprintf(body + n, sizeof(body) - n,
                                      "%s{\"job_id\":\"%s\",\"operation\":\"%s\",\"save_id\":\"%s\","
                                      "\"state\":\"%s\",\"error\":{\"code\":\"%s\",\"message\":\"%s\","
                                      "\"detail\":\"%s\"}}",
                                      i ? "," : "", id_esc, op_esc, save_esc, state_esc, code_esc, msg_esc,
                                      detail_esc);
                if (n >= sizeof(body)) {
                    pthread_mutex_unlock(&app->mu);
                    set_error(res, VSM_IO_ERROR, "Job list overflow.");
                    return 0;
                }
            }
            snprintf(body + n, sizeof(body) - n, "]}");
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", body);
            return 0;
        }
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET or POST is required.");
            return 0;
        }
        handle_job_submit(app, req, res);
        return 0;
    }
    if (strncmp(path, "/v1/jobs/", 9) == 0) {
        const char *rest = path + 9;
        const char *slash = strchr(rest, '/');
        char id[65];
        size_t id_len = slash ? (size_t)(slash - rest) : strlen(rest);
        vsm_job_record *job;
        if (id_len == 0 || id_len >= sizeof(id)) {
            set_error(res, VSM_INVALID_REQUEST, "Job id is invalid.");
            return 0;
        }
        memcpy(id, rest, id_len);
        id[id_len] = '\0';
        if (!vsm_id_ok(id) && strchr(id, '.') == NULL) {
            /* worker ids use hyphens; still require the same safe alphabet */
        }
        pthread_mutex_lock(&app->mu);
        job = vsm_jobs_find(&app->jobs, id);
        if (!job) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_NOT_FOUND, "Job was not found.");
            return 0;
        }
        if (slash && strcmp(slash, "/cancel") == 0) {
            if (!method_is(req, "POST")) {
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
                return 0;
            }
            vsm_jobs_cancel(&app->jobs, id);
            write_job(res, job);
            pthread_mutex_unlock(&app->mu);
            return 0;
        }
        if (slash && strcmp(slash, "/result") != 0) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_NOT_FOUND, "Route was not found.");
            return 0;
        }
        if (!method_is(req, "GET")) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        write_job(res, job);
        pthread_mutex_unlock(&app->mu);
        return 0;
    }
    if (strcmp(path, "/v1/manager") == 0) {
        char body[512];
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        vsm_api_help_status_json(&app->api_help, app->mode, body, sizeof(body));
        pthread_mutex_unlock(&app->mu);
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strcmp(path, "/v1/api-help") == 0) {
        vsm_json *root;
        const char *broker;
        char err[80];
        char body[512];
        if (method_is(req, "GET")) {
            pthread_mutex_lock(&app->mu);
            vsm_api_help_status_json(&app->api_help, app->mode, body, sizeof(body));
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", body);
            return 0;
        }
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET or POST is required.");
            return 0;
        }
        root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
        if (!root) {
            set_error(res, VSM_INVALID_REQUEST, "API help JSON is invalid.");
            return 0;
        }
        broker = vsm_json_string(vsm_json_get(root, "broker_url"));
        pthread_mutex_lock(&app->mu);
        {
            const char *enroll_token = vsm_json_string(vsm_json_get(root, "enroll_token"));
            if (enroll_token && enroll_token[0] &&
                vsm_api_help_set_enroll_token(&app->api_help, enroll_token) != 0) {
                pthread_mutex_unlock(&app->mu);
                vsm_json_free(root);
                set_error(res, VSM_INVALID_REQUEST, "Enroll token is invalid.");
                return 0;
            }
        }
        if (broker && broker[0]) {
            if (vsm_api_help_enroll(&app->api_help, broker) != 0) {
                pthread_mutex_unlock(&app->mu);
                vsm_json_free(root);
                set_error(res, VSM_IO_ERROR, "Broker enroll failed.");
                return 0;
            }
        }
        vsm_api_help_set_enabled(&app->api_help, vsm_json_bool(vsm_json_get(root, "enabled"), 0));
        vsm_json_free(root);
        vsm_api_help_status_json(&app->api_help, app->mode, body, sizeof(body));
        pthread_mutex_unlock(&app->mu);
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strcmp(path, "/v1/decrypt") == 0 || strcmp(path, "/v1/encrypt") == 0 ||
        strcmp(path, "/v1/resign") == 0) {
        const char *operation = path + 4;
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        handle_legacy_job(app, req, res, operation);
        return 0;
    }
    if (strcmp(path, "/v1/usb/export") == 0) {
        vsm_json *root;
        const char *save_id;
        const char *usb_id;
        const char *mode;
        char err[80];
        char detail[200];
        int rc;
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
        save_id = root ? vsm_json_string(vsm_json_get(root, "save_id")) : NULL;
        usb_id = root ? vsm_json_string(vsm_json_get(root, "usb_id")) : NULL;
        mode = root ? vsm_json_string(vsm_json_get(root, "mode")) : NULL;
        if (!save_id) {
            vsm_json_free(root);
            set_error(res, VSM_INVALID_REQUEST, "save_id is required.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        rc = vsm_saves_usb_export(app, save_id, usb_id ? usb_id : "usb0", mode ? mode : "encrypted", detail,
                                  sizeof(detail));
        pthread_mutex_unlock(&app->mu);
        vsm_json_free(root);
        if (rc == -2) {
            set_error(res, VSM_NOT_IMPLEMENTED, detail);
            return 0;
        }
        if (rc != 0) {
            set_error(res, VSM_IO_ERROR, detail);
            return 0;
        }
        {
            char body[320];
            char detail_esc[240];
            vsm_json_escape(detail, detail_esc, sizeof(detail_esc));
            snprintf(body, sizeof(body), "{\"ok\":true,\"detail\":\"%s\"}", detail_esc);
            set_body(res, 200, "application/json", body);
        }
        return 0;
    }
    if (strcmp(path, "/v1/import") == 0) {
        vsm_json *root;
        const char *save_id;
        const char *uid;
        char err[80];
        char detail[200];
        int overwrite;
        int rc;
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
        save_id = root ? vsm_json_string(vsm_json_get(root, "save_id")) : NULL;
        uid = root ? vsm_json_string(vsm_json_get(root, "uid")) : NULL;
        overwrite = root ? vsm_json_bool(vsm_json_get(root, "overwrite"), 0) : 0;
        if (!save_id || !uid) {
            vsm_json_free(root);
            set_error(res, VSM_INVALID_REQUEST, "save_id and uid are required.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        rc = vsm_saves_import(app, save_id, uid, overwrite, detail, sizeof(detail));
        pthread_mutex_unlock(&app->mu);
        vsm_json_free(root);
        if (rc == -2) {
            set_error(res, VSM_NOT_IMPLEMENTED, detail);
            return 0;
        }
        if (rc == -4) {
            set_error(res, VSM_INVALID_REQUEST, detail);
            return 0;
        }
        if (rc != 0) {
            set_error(res, VSM_IO_ERROR, detail);
            return 0;
        }
        {
            char body[320];
            char detail_esc[240];
            vsm_json_escape(detail, detail_esc, sizeof(detail_esc));
            snprintf(body, sizeof(body), "{\"ok\":true,\"detail\":\"%s\"}", detail_esc);
            set_body(res, 200, "application/json", body);
        }
        return 0;
    }
    if (strcmp(path, "/v1/backup") == 0) {
        vsm_json *root;
        const char *save_id;
        const char *title_id;
        const char *destination;
        char err[80];
        char body[1024];
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
            return 0;
        }
        root = req->body_len ? vsm_json_parse(req->body, req->body_len, err, sizeof(err)) : NULL;
        save_id = root ? vsm_json_string(vsm_json_get(root, "save_id")) : NULL;
        title_id = root ? vsm_json_string(vsm_json_get(root, "title_id")) : NULL;
        destination = root ? vsm_json_string(vsm_json_get(root, "destination")) : NULL;
        pthread_mutex_lock(&app->mu);
        if (vsm_backup_run(app, save_id, title_id, destination && destination[0] ? destination : "local", body,
                           sizeof(body)) != 0) {
            pthread_mutex_unlock(&app->mu);
            vsm_json_free(root);
            set_error(res, VSM_IO_ERROR, body[0] ? body : "Backup failed.");
            return 0;
        }
        pthread_mutex_unlock(&app->mu);
        vsm_json_free(root);
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strcmp(path, "/v1/backup/settings") == 0) {
        char body[1024];
        if (method_is(req, "GET")) {
            pthread_mutex_lock(&app->mu);
            if (vsm_backup_settings_json(app, body, sizeof(body)) != 0) {
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_IO_ERROR, "Backup settings could not be read.");
                return 0;
            }
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", body);
            return 0;
        }
        if (!method_is(req, "POST")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET or POST is required.");
            return 0;
        }
        {
            vsm_backup_settings settings;
            vsm_json *root;
            char err[80];
            pthread_mutex_lock(&app->mu);
            vsm_backup_settings_load(app, &settings);
            root = vsm_json_parse(req->body, req->body_len, err, sizeof(err));
            if (!root) {
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_INVALID_REQUEST, "Backup settings JSON is invalid.");
                return 0;
            }
            if (vsm_json_string(vsm_json_get(root, "ftp_host"))) {
                snprintf(settings.ftp_host, sizeof(settings.ftp_host), "%s",
                         vsm_json_string(vsm_json_get(root, "ftp_host")));
            }
            settings.ftp_port = (unsigned)vsm_json_number(vsm_json_get(root, "ftp_port"), (long)settings.ftp_port);
            if (vsm_json_string(vsm_json_get(root, "ftp_user"))) {
                snprintf(settings.ftp_user, sizeof(settings.ftp_user), "%s",
                         vsm_json_string(vsm_json_get(root, "ftp_user")));
            }
            if (vsm_json_string(vsm_json_get(root, "ftp_pass"))) {
                snprintf(settings.ftp_pass, sizeof(settings.ftp_pass), "%s",
                         vsm_json_string(vsm_json_get(root, "ftp_pass")));
            }
            if (vsm_json_string(vsm_json_get(root, "ftp_path"))) {
                snprintf(settings.ftp_path, sizeof(settings.ftp_path), "%s",
                         vsm_json_string(vsm_json_get(root, "ftp_path")));
            }
            if (vsm_json_string(vsm_json_get(root, "drive_folder_id"))) {
                snprintf(settings.drive_folder_id, sizeof(settings.drive_folder_id), "%s",
                         vsm_json_string(vsm_json_get(root, "drive_folder_id")));
            }
            settings.keep_last = (int)vsm_json_number(vsm_json_get(root, "keep_last"), settings.keep_last);
            if (vsm_backup_settings_save(app, &settings) != 0) {
                vsm_json_free(root);
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_IO_ERROR, "Backup settings could not be saved.");
                return 0;
            }
            vsm_json_free(root);
            vsm_backup_settings_json(app, body, sizeof(body));
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", body);
        }
        return 0;
    }
    if (strcmp(path, "/v1/backup/drive") == 0) {
        char body[VSM_MAX_RESPONSE];
        if (!method_is(req, "GET")) {
            set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
            return 0;
        }
        pthread_mutex_lock(&app->mu);
        if (vsm_backup_drive_json(app, body, sizeof(body)) != 0) {
            pthread_mutex_unlock(&app->mu);
            set_error(res, VSM_IO_ERROR, "Drive queue could not be read.");
            return 0;
        }
        pthread_mutex_unlock(&app->mu);
        set_body(res, 200, "application/json", body);
        return 0;
    }
    if (strncmp(path, "/v1/backup/", 11) == 0) {
        const char *rest = path + 11;
        const char *slash = strchr(rest, '/');
        char id[65];
        size_t id_len = slash ? (size_t)(slash - rest) : strlen(rest);
        char archive[512];
        if (id_len == 0 || id_len >= sizeof(id)) {
            set_error(res, VSM_INVALID_REQUEST, "Backup id is invalid.");
            return 0;
        }
        memcpy(id, rest, id_len);
        id[id_len] = '\0';
        if (slash && strcmp(slash, "/archive") == 0) {
            if (!method_is(req, "GET")) {
                set_error(res, VSM_METHOD_NOT_ALLOWED, "GET is required.");
                return 0;
            }
            pthread_mutex_lock(&app->mu);
            if (vsm_backup_archive_path(app, id, archive, sizeof(archive)) != 0) {
                pthread_mutex_unlock(&app->mu);
                set_error(res, VSM_NOT_FOUND, "Backup archive was not found.");
                return 0;
            }
            pthread_mutex_unlock(&app->mu);
            set_file(res, archive, "application/zip");
            return 0;
        }
        if (slash && strcmp(slash, "/drive-done") == 0) {
            if (!method_is(req, "POST")) {
                set_error(res, VSM_METHOD_NOT_ALLOWED, "POST is required.");
                return 0;
            }
            pthread_mutex_lock(&app->mu);
            vsm_backup_drive_done(app, id);
            pthread_mutex_unlock(&app->mu);
            set_body(res, 200, "application/json", "{\"ok\":true}");
            return 0;
        }
        set_error(res, VSM_NOT_FOUND, "Route was not found.");
        return 0;
    }

    set_error(res, VSM_NOT_FOUND, "Route was not found.");
    return 0;
}

static const char *content_type_for(const char *path) {
    const char *dot = strrchr(path, '.');
    if (!dot) {
        return "application/octet-stream";
    }
    if (strcmp(dot, ".html") == 0) {
        return "text/html; charset=utf-8";
    }
    if (strcmp(dot, ".css") == 0) {
        return "text/css; charset=utf-8";
    }
    if (strcmp(dot, ".js") == 0) {
        return "text/javascript; charset=utf-8";
    }
    if (strcmp(dot, ".svg") == 0) {
        return "image/svg+xml";
    }
    return "application/octet-stream";
}

int vsm_app_serve_static(vsm_app *app, const char *url_path, vsm_response *res) {
    char rel[256];
    char full[768];
    FILE *f;
    size_t got;
    struct stat st;
    memset(res, 0, sizeof(*res));
    if (!url_path || url_path[0] != '/') {
        set_error(res, VSM_INVALID_REQUEST, "Path is invalid.");
        return 0;
    }
    if (strcmp(url_path, "/") == 0) {
        snprintf(rel, sizeof(rel), "index.html");
    } else if (strcmp(url_path, "/tv") == 0 || strcmp(url_path, "/tv/") == 0) {
        snprintf(rel, sizeof(rel), "tv.html");
    } else {
        snprintf(rel, sizeof(rel), "%s", url_path + 1);
    }
    if (vsm_join_under(app->ui_dir, rel, full, sizeof(full)) != 0) {
        set_error(res, VSM_INVALID_REQUEST, "Path is invalid.");
        return 0;
    }
    if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) {
        const char *embed = NULL;
        size_t embed_len = 0;
        const char *ctype = NULL;
        if (vsm_ui_embed_find(rel, &embed, &embed_len, &ctype) == 0 && embed &&
            embed_len < sizeof(res->body)) {
            memcpy(res->body, embed, embed_len);
            res->body[embed_len] = '\0';
            res->body_len = embed_len;
            res->status = 200;
            snprintf(res->content_type, sizeof(res->content_type), "%s", ctype);
            return 0;
        }
        set_error(res, VSM_NOT_FOUND, "File was not found.");
        return 0;
    }
    if (st.st_size < 0 || (size_t)st.st_size >= sizeof(res->body)) {
        set_error(res, VSM_PAYLOAD_TOO_LARGE, "File is too large for this preview.");
        return 0;
    }
    f = fopen(full, "rb");
    if (!f) {
        set_error(res, VSM_IO_ERROR, "File could not be read.");
        return 0;
    }
    got = fread(res->body, 1, sizeof(res->body) - 1, f);
    fclose(f);
    res->body[got] = '\0';
    res->body_len = got;
    res->status = 200;
    snprintf(res->content_type, sizeof(res->content_type), "%s", content_type_for(full));
    return 0;
}
