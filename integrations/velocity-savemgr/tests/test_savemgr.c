#include "velocity_savemgr/adapter.h"
#include "velocity_savemgr/backup.h"
#include "velocity_savemgr/api_help.h"
#include "velocity_savemgr/app.h"
#include "velocity_savemgr/discovery.h"
#include "velocity_savemgr/error.h"
#include "velocity_savemgr/http.h"
#include "velocity_savemgr/identity.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/http_client.h"
#include "velocity_savemgr/path.h"
#include "velocity_savemgr/update_notice.h"
#include "velocity_savemgr/version.h"

#include "velocity_savemgr/console.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static void request_init(vsm_request *req, const char *method, const char *path) {
    memset(req, 0, sizeof(*req));
    snprintf(req->method, sizeof(req->method), "%s", method);
    snprintf(req->path, sizeof(req->path), "%s", path);
}

static int body_has(const vsm_response *res, const char *needle) {
    return strstr(res->body, needle) != NULL;
}

static int bytes_has(const char *buf, size_t n, const char *needle) {
    size_t i;
    size_t len;
    if (!buf || !needle) {
        return 0;
    }
    len = strlen(needle);
    if (len == 0 || n < len) {
        return 0;
    }
    for (i = 0; i + len <= n; i++) {
        if (memcmp(buf + i, needle, len) == 0) {
            return 1;
        }
    }
    return 0;
}

static int file_has(const vsm_response *res, const char *needle) {
    FILE *f;
    char buf[4096];
    size_t n;
    if (!res || !res->file_path[0] || !needle) {
        return 0;
    }
    f = fopen(res->file_path, "rb");
    if (!f) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    return bytes_has(buf, n, needle);
}

typedef struct {
    vsm_app *app;
    unsigned port;
    int rc;
} serve_job;

static void *serve_thread(void *arg) {
    serve_job *job = (serve_job *)arg;
    job->rc = vsm_http_serve(job->app, "127.0.0.1", job->port);
    return NULL;
}

static int connect_port(unsigned port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    if (fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1 ||
        connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int http_exchange(unsigned port, const char *request, size_t request_len, char *out, size_t out_sz) {
    int fd = connect_port(port);
    size_t got = 0;
    if (fd < 0) {
        return -1;
    }
    if (request_len) {
        size_t sent = 0;
        while (sent < request_len) {
            ssize_t n = send(fd, request + sent, request_len - sent, 0);
            if (n <= 0) {
                break;
            }
            sent += (size_t)n;
        }
    }
    if (out && out_sz) {
        out[0] = '\0';
        while (got + 1 < out_sz) {
            ssize_t n = recv(fd, out + got, out_sz - got - 1, 0);
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
        }
        out[got] = '\0';
    }
    close(fd);
    return got > 0 ? 0 : -1;
}

typedef struct {
    unsigned port;
    int listen_fd;
    volatile int ready;
    char got[2048];
} agent_capture;

static void *agent_server(void *arg) {
    agent_capture *job = (agent_capture *)arg;
    struct sockaddr_in addr;
    int yes = 1;
    int client;
    size_t got = 0;
    const char *body = "{\"tag_name\":\"v9.9.9\"}";
    char response[256];
    int response_len;
    job->listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (job->listen_fd < 0) {
        job->ready = -1;
        return NULL;
    }
    setsockopt(job->listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    if (bind(job->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(job->listen_fd, 1) != 0) {
        close(job->listen_fd);
        job->listen_fd = -1;
        job->ready = -1;
        return NULL;
    }
    {
        struct sockaddr_in bound;
        socklen_t bound_len = sizeof(bound);
        if (getsockname(job->listen_fd, (struct sockaddr *)&bound, &bound_len) != 0) {
            close(job->listen_fd);
            job->listen_fd = -1;
            job->ready = -1;
            return NULL;
        }
        job->port = ntohs(bound.sin_port);
    }
    job->ready = 1;
    client = accept(job->listen_fd, NULL, NULL);
    if (client >= 0) {
        while (got + 1 < sizeof(job->got)) {
            ssize_t n = recv(client, job->got + got, sizeof(job->got) - 1 - got, 0);
            if (n <= 0) {
                break;
            }
            got += (size_t)n;
            job->got[got] = '\0';
            if (strstr(job->got, "\r\n\r\n")) {
                break;
            }
        }
        job->got[got] = '\0';
        response_len = snprintf(response, sizeof(response),
                                "HTTP/1.1 200 OK\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s", strlen(body),
                                body);
        if (response_len > 0) {
            (void)send(client, response, (size_t)response_len, 0);
        }
        close(client);
    }
    close(job->listen_fd);
    job->listen_fd = -1;
    return NULL;
}

static unsigned pick_port(void) {
    unsigned port;
    for (port = 18991; port < 19020; port++) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in addr;
        int yes = 1;
        if (fd < 0) {
            continue;
        }
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
            close(fd);
            return port;
        }
        close(fd);
    }
    return 0;
}

static size_t read_fixture(const char *rel, unsigned char *out, size_t out_sz) {
    char path[512];
    FILE *f;
    size_t n;
    snprintf(path, sizeof(path), "%s/%s", VELOCITY_SAVEMGR_DEFAULT_FIXTURES, rel);
    f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    n = fread(out, 1, out_sz, f);
    fclose(f);
    return n;
}

static void test_zip_directory(void) {
    char dir[128];
    char nested[160];
    char file[180];
    char zip[160];
    char buf[512];
    FILE *out;
    size_t n;
    snprintf(dir, sizeof(dir), "/tmp/velocity-zip-%d", (int)getpid());
    snprintf(nested, sizeof(nested), "%s/sce_sys", dir);
    snprintf(file, sizeof(file), "%s/param.sfo", nested);
    snprintf(zip, sizeof(zip), "%s.zip", dir);
    unlink(zip);
    unlink(file);
    rmdir(nested);
    rmdir(dir);
    CHECK(mkdir(dir, 0700) == 0, "zip dir");
    CHECK(mkdir(nested, 0700) == 0, "zip nested dir");
    out = fopen(file, "wb");
    CHECK(out != NULL, "zip source file");
    if (out) {
        fwrite("\0PSF", 1, 4, out);
        fclose(out);
    }
    CHECK(vsm_zip_directory(dir, zip) == 0, "directory becomes a zip");
    out = fopen(zip, "rb");
    CHECK(out != NULL, "zip opens");
    if (out) {
        n = fread(buf, 1, sizeof(buf), out);
        fclose(out);
        CHECK(n >= 4 && memcmp(buf, "PK\x03\x04", 4) == 0, "zip starts with a local header");
        CHECK(n > 9 && memmem(buf, n, "param.sfo", 9) != NULL, "zip keeps the save file name");
    }
    unlink(file);
    rmdir(nested);
    rmdir(dir);
    unlink(zip);
}

int main(void) {
    test_zip_directory();
    vsm_adapter *adapter = vsm_host_fixture_adapter();
    vsm_adapter *ps5 = vsm_ps5_adapter();
    vsm_app app;
    vsm_request req;
    vsm_response res;
    vsm_parse_result parse;
    char err[128];

    CHECK(vsm_id_ok("sav-ps5-alpha-1"), "valid save id");
    CHECK(!vsm_id_ok("../etc"), "reject traversal id");
    CHECK(!vsm_id_ok("sav/ps5"), "reject slash id");
    CHECK(vsm_static_rel_ok("index.html"), "safe static path");
    {
        unsigned char padded[17];
        unsigned char bad[4] = { 'A', 0x01, 'B', 0 };
        unsigned char empty[4] = { 0, 0, 0, 0 };
        unsigned char huge[65];
        char name[33];
        memset(padded, 0, sizeof(padded));
        memcpy(padded, "PlayerOne", 9);
        CHECK(vsm_username_from_dat(padded, sizeof(padded), name, sizeof(name)) == 0, "padded username accepted");
        CHECK(strcmp(name, "PlayerOne") == 0, "padded username text");
        CHECK(vsm_username_from_dat(empty, sizeof(empty), name, sizeof(name)) != 0, "empty username rejected");
        CHECK(vsm_username_from_dat(bad, sizeof(bad), name, sizeof(name)) != 0, "non-printable username rejected");
        memset(huge, 'A', sizeof(huge));
        CHECK(vsm_username_from_dat(huge, sizeof(huge), name, sizeof(name)) != 0, "oversize username rejected");
    }
    {
        const char *small =
            "{\"localizedParameters\":{\"defaultLanguage\":\"en-US\",\"en-US\":{\"titleName\":\"Fixture Game\"}}}";
        char title[65];
        char big[900];
        CHECK(vsm_title_name_from_param(small, strlen(small), title, sizeof(title)) == 0, "title name parsed");
        CHECK(strcmp(title, "Fixture Game") == 0, "title name text");
        snprintf(big, sizeof(big),
                 "{\"ageLevel\":{");
        {
            size_t n = strlen(big);
            int i;
            for (i = 0; i < 40; i++) {
                n += (size_t)snprintf(big + n, sizeof(big) - n, "%s\"k%d\":1", i ? "," : "", i);
            }
            snprintf(big + n, sizeof(big) - n,
                     "},\"localizedParameters\":{\"defaultLanguage\":\"en-US\",\"en-US\":{\"titleName\":\"Wide Game\"}}}");
        }
        CHECK(vsm_json_parse(big, strlen(big), err, sizeof(err)) == NULL, "wide param json exceeds request parser");
        CHECK(vsm_title_name_from_param(big, strlen(big), title, sizeof(title)) == 0,
              "title name still read from a wide param file");
        CHECK(strcmp(title, "Wide Game") == 0, "wide param title text");
        CHECK(vsm_title_name_from_param("{}", 2, title, sizeof(title)) != 0, "missing title name rejected");
    }
    CHECK(!vsm_static_rel_ok("../secret"), "reject static traversal");
    CHECK(!vsm_static_rel_ok("%2e%2e"), "reject encoded traversal");

    CHECK(adapter->load(adapter, VELOCITY_SAVEMGR_DEFAULT_FIXTURES, err, sizeof(err)) == 0,
          "fixture catalog loads");
    CHECK(adapter->catalog.user_count == 2, "two fixture users");
    CHECK(adapter->catalog.save_count == 3, "three fixture saves");
    CHECK(ps5->load(ps5, VELOCITY_SAVEMGR_DEFAULT_FIXTURES, err, sizeof(err)) == 0,
          "ps5 adapter load stays honest and does not crash on host");
    CHECK(ps5->hardware_verified == 0, "ps5 adapter is not hardware verified");

    unlink("/tmp/velocity-savemgr/enroll-token");
    unlink("/tmp/velocity-savemgr/device-token");
    CHECK(vsm_app_init(&app, adapter, VELOCITY_SAVEMGR_DEFAULT_UI) == 0, "app init");
    CHECK(strcmp(adapter->work_root, "/tmp/velocity-savemgr") == 0, "host work root");
    CHECK(strstr(adapter->save_files_root, "/save_files") != NULL, "host save files root");
    CHECK(strstr(adapter->mount_root, "/mount_sd") != NULL, "host mount root");

    request_init(&req, "GET", "/v1/status");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "status without session");
    CHECK(body_has(&res, "\"hardware_verified\":false"), "status is honest about hardware");
    CHECK(body_has(&res, "host-preview"), "status environment");
    CHECK(body_has(&res, "\"discovery\":\"udp-beacon\""), "status names discovery");
    CHECK(body_has(&res, "\"discovery_port\":8798"), "status discovery port");
    CHECK(body_has(&res, "\"key_helper_listening\":false"), "host preview does not listen for keys");
    CHECK(body_has(&res, "\"key_helper_derive\":false"), "host preview does not derive keys");
    CHECK(body_has(&res, "\"hardware_verified\":false"), "key helper does not claim hardware");
    CHECK(body_has(&res, "\"session_required\":false"), "status does not require a session");
    CHECK(body_has(&res, "\"instance_id\":\""), "status has an instance id");
    CHECK(body_has(&res, "\"build_id\":\""), "status has a build id");
    {
        char first[17];
        char second[17];
        snprintf(first, sizeof(first), "%s", vsm_manager_instance_id());
        CHECK(strlen(first) == 16, "instance id is 16 hex chars");
        vsm_manager_identity_reset();
        snprintf(second, sizeof(second), "%s", vsm_manager_instance_id());
        CHECK(strcmp(first, second) != 0, "a new start gets a different instance id");
    }

    request_init(&req, "GET", "/v1/shutdown");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 405, "shutdown GET is not allowed");

    request_init(&req, "POST", "/v1/shutdown");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "shutdown without the confirm header is refused");
    CHECK(app.stop_requested == 0, "refused shutdown does not stop the manager");

    request_init(&req, "POST", "/v1/shutdown");
    snprintf(req.confirm, sizeof(req.confirm), "shutdown");
    app.jobs.count = 1;
    snprintf(app.jobs.items[0].state, sizeof(app.jobs.items[0].state), "running");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 409, "shutdown is refused while a job is running");
    CHECK(app.stop_requested == 0, "busy shutdown does not stop the manager");
    app.jobs.count = 0;

    app.mount_active = 1;
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 409, "shutdown is refused while a save is mounted");
    app.mount_active = 0;

    {
        char raw[256];
        snprintf(raw, sizeof(raw),
                 "POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                 "X-Velocity-Confirm: shutdown\r\nContent-Length: 0\r\n\r\n");
        CHECK(vsm_http_parse(raw, strlen(raw), &req, &parse) == 0, "shutdown request parses");
        CHECK(strcmp(req.confirm, "shutdown") == 0, "confirm header is kept");
    }
    {
        char beacon[384];
        CHECK(vsm_discovery_format_beacon(&app, VELOCITY_SAVEMGR_DEFAULT_HTTP_PORT, beacon, sizeof(beacon)) == 0, "beacon formats");
        CHECK(strstr(beacon, "\"service\":\"velocity-savemgr\"") != NULL, "beacon service");
        CHECK(strstr(beacon, "\"http_port\":8888") != NULL, "beacon http port");
        CHECK(strstr(beacon, "pairing") == NULL, "beacon omits pairing");
        CHECK(strstr(beacon, "TESTCODE") == NULL, "beacon omits pairing code");
        CHECK(strstr(beacon, "token") == NULL, "beacon omits token");
    }

    request_init(&req, "GET", "/v1/capabilities");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "capabilities without session");
    CHECK(body_has(&res, "\"mount\":false"), "mount capability false");
    CHECK(body_has(&res, "\"decrypt\":true"), "host decrypt capability true");
    CHECK(body_has(&res, "\"encrypt\":false"), "host encrypt capability false");
    CHECK(body_has(&res, "\"resign\":true"), "host resign capability true");
    CHECK(body_has(&res, "\"jobs\":true"), "jobs capability true");
    CHECK(body_has(&res, "\"import\":false"), "import capability false");
    CHECK(body_has(&res, "\"usb_export\":false"), "usb export capability false");
    CHECK(body_has(&res, "\"backup\":true"), "host backup capability true");
    CHECK(body_has(&res, "\"list_saves\":true"), "list saves capability true");
    CHECK(body_has(&res, "\"detect\":true"), "detect capability true");
    CHECK(body_has(&res, "\"upload\":true"), "upload capability true");
    CHECK(body_has(&res, "\"key_helper\":false"), "host key helper capability false");
    CHECK(body_has(&res, "\"account_lookup\":true"), "account lookup capability true");
    CHECK(body_has(&res, "\"tv_open\":false"), "tv open capability false on host");

    request_init(&req, "GET", "/v1/users");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "users list");
    CHECK(body_has(&res, "preview-a"), "fixture user present");
    CHECK(body_has(&res, "0123456789abcdef"), "user account id detected from save");
    CHECK(body_has(&res, "\"account_source\":\"save\""), "user account source from save");
    CHECK(body_has(&res, "\"save_count\":"), "user save count");
    CHECK(body_has(&res, "\"title_count\":"), "user title count");

    request_init(&req, "GET", "/v1/saves");
    snprintf(req.query, sizeof(req.query), "uid=10000001&platform=ps5");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "filtered saves");
    CHECK(body_has(&res, "sav-ps5-alpha-1"), "ps5 fixture save listed");
    CHECK(body_has(&res, "0123456789abcdef"), "listed save includes detected account");
    CHECK(body_has(&res, "00505346"), "listed save includes detected SFO header");
    CHECK(!body_has(&res, "sav-ps4-beta-1"), "ps4 save filtered out");

    request_init(&req, "GET", "/v1/saves/sav-ps5-alpha-1");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "save detail");
    CHECK(body_has(&res, "Fixture Title Alpha"), "save detail title");
    CHECK(body_has(&res, "\"title_id\":\"PPSA00001\""), "save detail title id");
    CHECK(body_has(&res, "\"account_id\":\"0123456789abcdef\""), "save detail account id");
    CHECK(body_has(&res, "\"container_kind\":\"save_tree\""), "save detail container");

    request_init(&req, "GET", "/v1/saves/../secret");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "save path traversal rejected");

    request_init(&req, "GET", "/v1/usb");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "usb list");
    CHECK(body_has(&res, "Fixture USB 0"), "fixture usb present");

    request_init(&req, "POST", "/v1/saves/sav-ps5-alpha-1/mount");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "mount gated");
    CHECK(body_has(&res, "NOT_IMPLEMENTED"), "mount not implemented");

    request_init(&req, "GET", "/v1/saves/sav-ps5-alpha-1/files");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "fixture tree files listed");
    CHECK(body_has(&res, "PARAM.SFO") || body_has(&res, "param"), "fixture file list includes SFO");

    request_init(&req, "POST", "/v1/decrypt");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "decrypt requires save_id");

    request_init(&req, "POST", "/v1/encrypt");
    snprintf(req.body, sizeof(req.body), "{\"save_id\":\"sav-ps5-alpha-1\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "host encrypt gated");

    request_init(&req, "POST", "/v1/resign");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "resign requires save_id");

    request_init(&req, "POST", "/v1/jobs");
    snprintf(req.body, sizeof(req.body),
             "{\"operation\":\"inspect\",\"save_id\":\"sav-ps5-alpha-1\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "inspect job accepted");
    CHECK(body_has(&res, "\"state\": \"completed\"") || body_has(&res, "\"state\":\"completed\""),
          "inspect job completed");

    request_init(&req, "POST", "/v1/jobs");
    snprintf(req.body, sizeof(req.body),
             "{\"operation\":\"validate\",\"save_id\":\"sav-ps5-alpha-1\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "validate job accepted");

    request_init(&req, "GET", "/v1/jobs");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "job list");
    CHECK(body_has(&res, "inspect"), "job list includes inspect");
    CHECK(body_has(&res, "sav-ps5-alpha-1"), "job list keeps save id");

    request_init(&req, "POST", "/v1/saves/sav-ps5-alpha-1/decrypt");
    snprintf(req.body, sizeof(req.body), "{}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "host decrypt copies the open fixture tree");

    request_init(&req, "POST", "/v1/jobs");
    snprintf(req.body, sizeof(req.body),
             "{\"operation\":\"reregion\",\"save_id\":\"sav-ps5-alpha-1\",\"title_id\":\"PPSA99999\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "host reregion job accepted");
    CHECK(body_has(&res, "\"state\": \"completed\"") || body_has(&res, "\"state\":\"completed\""),
          "host reregion completed");
    CHECK(body_has(&res, "/staged/sav-ps5-alpha-1/save"), "reregion used the staged tree");
    request_init(&req, "GET", "/v1/saves/sav-ps5-alpha-1/files/PARAM.SFO");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "staged PARAM.SFO is readable after reregion");
    CHECK(file_has(&res, "PPSA99999"), "staged TITLE_ID updated after reregion");
    {
        FILE *orig = fopen(VELOCITY_SAVEMGR_DEFAULT_FIXTURES "/saves/sav-ps5-alpha-1/PARAM.SFO", "rb");
        char buf[256];
        size_t n = orig ? fread(buf, 1, sizeof(buf) - 1, orig) : 0;
        if (orig) {
            fclose(orig);
        }
        CHECK(orig != NULL, "fixture PARAM.SFO still exists");
        CHECK(bytes_has(buf, n, "PPSA00001"), "catalog fixture TITLE_ID stayed PPSA00001");
        CHECK(!bytes_has(buf, n, "PPSA99999"), "catalog fixture was not reregioned");
    }

    request_init(&req, "POST", "/v1/jobs");
    snprintf(req.body, sizeof(req.body),
             "{\"operation\":\"encrypt\",\"save_id\":\"sav-ps5-alpha-1\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "host encrypt stays gated after staged reregion");
    CHECK(body_has(&res, "NOT_IMPLEMENTED"), "host encrypt job reports not implemented");

    request_init(&req, "POST", "/v1/jobs");
    snprintf(req.body, sizeof(req.body),
             "{\"operation\":\"resign\",\"save_id\":\"sav-ps5-alpha-1\",\"account_id\":\"aaaaaaaaaaaaaaaa\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "host resign job accepted");
    CHECK(body_has(&res, "\"state\": \"completed\"") || body_has(&res, "\"state\":\"completed\""),
          "host resign completed");
    CHECK(body_has(&res, "/staged/sav-ps5-alpha-1/save"), "resign used the staged tree");
    request_init(&req, "GET", "/v1/saves/sav-ps5-alpha-1/files/PARAM.SFO");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "staged PARAM.SFO is readable after resign");
    CHECK(file_has(&res, "aaaaaaaaaaaaaaaa"), "staged ACCOUNT_ID updated after resign");
    CHECK(file_has(&res, "PPSA99999"), "resign kept the staged TITLE_ID");

    request_init(&req, "GET", "/v1/manager");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "manager state");
    CHECK(body_has(&res, "\"api_help_enabled\":false"), "api help off by default");
    CHECK(body_has(&res, "\"enroll_token_set\":false"), "enroll token starts unset");
    {
        vsm_api_help bare;
        vsm_api_help_init(&bare, "/tmp/velocity-savemgr");
        vsm_api_help_apply_builtin_enroll(&bare);
        CHECK(bare.enroll_token[0] == '\0', "host build has no built-in enroll token");
    }

    request_init(&req, "POST", "/v1/api-help");
    snprintf(req.body, sizeof(req.body),
             "{\"enabled\":false,\"enroll_token\":\"submit-token-value\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "enroll token accepted");
    CHECK(body_has(&res, "\"enroll_token_set\":true"), "enroll token stored");
    CHECK(!body_has(&res, "submit-token-value"), "enroll token is not returned");

    request_init(&req, "GET", "/v1/api-help");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "api help status");
    CHECK(body_has(&res, "\"enroll_token_set\":true"), "stored enroll token stays set");
    CHECK(!body_has(&res, "submit-token-value"), "api help get hides enroll token");

    request_init(&req, "POST", "/v1/api-help");
    snprintf(req.body, sizeof(req.body), "{\"enabled\":false,\"enroll_token\":\"bad token\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "invalid enroll token rejected");

    request_init(&req, "POST", "/v1/accounts/lookup");
    snprintf(req.body, sizeof(req.body), "{\"username\":\"preview-a\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "username lookup");
    CHECK(body_has(&res, "\"account_id\":\"0123456789abcdef\""), "username resolved to account id");
    CHECK(body_has(&res, "\"source\":\"local-user\""), "lookup source is local user");

    request_init(&req, "POST", "/v1/accounts/lookup");
    snprintf(req.body, sizeof(req.body), "{\"username\":\"missing-user\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 404, "unknown username is not found");

    request_init(&req, "POST", "/v1/accounts/lookup");
    snprintf(req.body, sizeof(req.body), "{\"username\":\"fedcba9876543210\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "hex account id accepted");
    CHECK(body_has(&res, "\"source\":\"account-id\""), "hex input treated as account id");

    {
        unsigned char sfo[512];
        size_t sfo_len = read_fixture("saves/sav-ps5-alpha-1/PARAM.SFO", sfo, sizeof(sfo));
        char upload_id[80];
        CHECK(sfo_len > 0, "fixture SFO readable");

        request_init(&req, "POST", "/v1/uploads");
        snprintf(req.filename, sizeof(req.filename), "../PARAM.SFO");
        memcpy(req.body, sfo, sfo_len);
        req.body_len = sfo_len;
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 400, "unsafe upload filename rejected");

        request_init(&req, "POST", "/v1/uploads");
        snprintf(req.filename, sizeof(req.filename), "PARAM.SFO");
        memcpy(req.body, sfo, sfo_len);
        req.body_len = sfo_len;
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "SFO upload accepted");
        CHECK(body_has(&res, "\"title_id\":\"PPSA00001\""), "upload detected PPSA");
        CHECK(body_has(&res, "\"account_id\":\"0123456789abcdef\""), "upload detected account");
        CHECK(body_has(&res, "\"title_name\":\"Fixture Title Alpha\""), "upload detected title");
        CHECK(body_has(&res, "\"sfo_detected\":true"), "upload SFO detected");
        CHECK(body_has(&res, "\"header_hex\":\"0050534601010000\""), "upload detected header");
        {
            vsm_json *root = vsm_json_parse(res.body, res.body_len, err, sizeof(err));
            const char *value = root ? vsm_json_string(vsm_json_get(root, "id")) : NULL;
            CHECK(value && strncmp(value, "upl-", 4) == 0, "upload id assigned");
            snprintf(upload_id, sizeof(upload_id), "%s", value ? value : "");
            vsm_json_free(root);
        }

        request_init(&req, "GET", "/v1/uploads");
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "upload list");
        CHECK(body_has(&res, upload_id), "uploaded save listed");

        {
            char upload_path[96];
            snprintf(upload_path, sizeof(upload_path), "/v1/uploads/%s", upload_id);
            request_init(&req, "GET", upload_path);
        }
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "upload detail");
        CHECK(body_has(&res, "PPSA00001"), "upload detail keeps title id");

        request_init(&req, "POST", "/v1/jobs");
        snprintf(req.body, sizeof(req.body), "{\"operation\":\"inspect\",\"save_id\":\"%s\"}", upload_id);
        req.body_len = strlen(req.body);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "inspect uploaded save");
        CHECK(body_has(&res, "\"state\": \"completed\"") || body_has(&res, "\"state\":\"completed\""),
              "inspect uploaded save completed");

        request_init(&req, "POST", "/v1/jobs");
        snprintf(req.body, sizeof(req.body),
                 "{\"operation\":\"resign\",\"save_id\":\"%s\",\"username\":\"preview-b\"}", upload_id);
        req.body_len = strlen(req.body);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "resign uploaded save by username");
        CHECK(body_has(&res, "\"state\": \"completed\"") || body_has(&res, "\"state\":\"completed\""),
              "resign by username completed");
    }

    {
        unsigned char image[4096];
        memset(image, 0, sizeof(image));
        image[0] = 0x01;
        request_init(&req, "POST", "/v1/uploads");
        snprintf(req.filename, sizeof(req.filename), "ps4save.binimg");
        memcpy(req.body, image, sizeof(image));
        req.body_len = sizeof(image);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "ps4 image upload accepted");
        CHECK(body_has(&res, "\"container_kind\":\"ps4_image\""), "ps4 image detected");
        CHECK(body_has(&res, "\"needs_bin_key\":true"), "ps4 image without bin fails closed");
    }

    {
        unsigned char image[4096];
        char upload_id[80];
        char job_path[96];
        memset(image, 0, sizeof(image));
        image[0] = 0x02;
        request_init(&req, "POST", "/v1/uploads");
        snprintf(req.filename, sizeof(req.filename), "sdimg_hostcheck");
        memcpy(req.body, image, sizeof(image));
        req.body_len = sizeof(image);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "ps5 image upload accepted");
        CHECK(body_has(&res, "\"container_kind\":\"ps5_image\""), "ps5 image detected");
        {
            vsm_json *root = vsm_json_parse(res.body, res.body_len, err, sizeof(err));
            const char *value = root ? vsm_json_string(vsm_json_get(root, "id")) : NULL;
            snprintf(upload_id, sizeof(upload_id), "%s", value ? value : "");
            vsm_json_free(root);
        }
        request_init(&req, "POST", "/v1/jobs");
        snprintf(req.body, sizeof(req.body), "{\"operation\":\"decrypt\",\"save_id\":\"%s\"}", upload_id);
        req.body_len = strlen(req.body);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "host image decrypt job returns a body");
        CHECK(res.body_len > 0, "host image decrypt job body is not empty");
        CHECK(body_has(&res, "\"state\": \"failed\"") || body_has(&res, "\"state\":\"failed\""),
              "host image decrypt job failed closed");
        CHECK(body_has(&res, "NOT_IMPLEMENTED"), "host image decrypt error code is present");
        CHECK(body_has(&res, "encrypted save images require the console worker"),
              "host image decrypt keeps the worker message");
        {
            vsm_json *root = vsm_json_parse(res.body, res.body_len, err, sizeof(err));
            const char *job_id = root ? vsm_json_string(vsm_json_get(root, "job_id")) : NULL;
            snprintf(job_path, sizeof(job_path), "/v1/jobs/%s", job_id ? job_id : "");
            vsm_json_free(root);
        }
        request_init(&req, "GET", job_path);
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "failed job detail");
        CHECK(res.body_len > 0, "failed job detail body is not empty");
        CHECK(body_has(&res, "NOT_IMPLEMENTED"), "failed job detail keeps error code");
        request_init(&req, "GET", "/v1/jobs");
        vsm_app_handle(&app, &req, &res);
        CHECK(res.status == 200, "job list after failed decrypt");
        CHECK(body_has(&res, "\"code\":\"NOT_IMPLEMENTED\""), "job list includes error code");
        CHECK(body_has(&res, "encrypted save images require the console worker"),
              "job list includes worker error message");
        CHECK(body_has(&res, "\"detail\":"), "job list includes error detail");
    }

    request_init(&req, "POST", "/v1/import");
    snprintf(req.body, sizeof(req.body), "{\"save_id\":\"sav-ps5-alpha-1\",\"uid\":\"10000001\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "import gated");

    request_init(&req, "POST", "/v1/usb/export");
    snprintf(req.body, sizeof(req.body), "{\"save_id\":\"sav-ps5-alpha-1\",\"usb_id\":\"usb0\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "usb export gated on host");

    request_init(&req, "POST", "/v1/backup");
    snprintf(req.body, sizeof(req.body), "{\"save_id\":\"sav-ps5-alpha-1\",\"destination\":\"local\"}");
    req.body_len = strlen(req.body);
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "host local backup accepted");
    CHECK(body_has(&res, "\"ok\":true"), "backup reports ok");

    request_init(&req, "GET", "/v1/saves/sav-ps5-alpha-1/archive");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "save archive downloads");
    CHECK(strcmp(res.content_type, "application/zip") == 0, "save archive is a zip");
    CHECK(file_has(&res, "PK"), "save archive starts as a zip");
    CHECK(file_has(&res, "PARAM.SFO"), "save archive includes PARAM.SFO");

    request_init(&req, "GET", "/v1/backup/settings");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 200, "backup settings readable");
    CHECK(body_has(&res, "keep_last"), "backup settings include keep_last");

    {
        char raw[128];
        snprintf(raw, sizeof(raw), "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        CHECK(vsm_http_parse(raw, strlen(raw), &req, &parse) == 0, "parse status request");
        CHECK(strcmp(req.path, "/v1/status") == 0, "parsed path");
    }
    {
        char raw[256];
        snprintf(raw, sizeof(raw),
                 "POST /v1/uploads HTTP/1.1\r\nX-Filename: PARAM.SFO\r\nContent-Length: 4\r\n\r\nPSF!");
        CHECK(vsm_http_parse(raw, strlen(raw), &req, &parse) == 0, "parse upload request");
        CHECK(strcmp(req.filename, "PARAM.SFO") == 0, "parsed upload filename");
        CHECK(req.body_len == 4, "parsed upload body length");
    }
    {
        const size_t body_len = 40000;
        size_t raw_len;
        char *raw;
        char header[160];
        int header_len = snprintf(header, sizeof(header),
                                  "POST /v1/uploads HTTP/1.1\r\nX-Filename: save.bin\r\nContent-Length: %zu\r\n\r\n",
                                  body_len);
        CHECK(header_len > 0, "large upload header");
        raw_len = (size_t)header_len + body_len;
        raw = (char *)malloc(raw_len + 1);
        CHECK(raw != NULL, "large upload buffer");
        if (raw) {
            memcpy(raw, header, (size_t)header_len);
            memset(raw + header_len, 'A', body_len);
            raw[raw_len] = '\0';
            CHECK(vsm_http_parse(raw, raw_len, &req, &parse) == 0, "large upload accepted");
            CHECK(req.body_len == body_len, "large upload length kept");
            free(raw);
        }
    }
    {
        char *raw = (char *)malloc(VSM_MAX_REQUEST + 2);
        CHECK(raw != NULL, "oversized request buffer");
        if (raw) {
            memset(raw, 'A', VSM_MAX_REQUEST + 1);
            raw[VSM_MAX_REQUEST + 1] = '\0';
            CHECK(vsm_http_parse(raw, VSM_MAX_REQUEST + 1, &req, &parse) != 0, "oversized request rejected");
            CHECK(parse.code == VSM_PAYLOAD_TOO_LARGE, "oversized request code");
            free(raw);
        }
    }
    {
        char err_json[64];
        vsm_json *bad = vsm_json_parse("{\"pairing_code\":", 16, err_json, sizeof(err_json));
        CHECK(bad == NULL, "truncated JSON rejected");
    }
    {
        char huge[4200];
        memset(huge, 'a', 4100);
        huge[0] = '"';
        huge[4099] = '"';
        huge[4100] = '\0';
        CHECK(vsm_json_parse(huge, 4100, err, sizeof(err)) == NULL, "oversized JSON string rejected");
    }

    vsm_app_serve_static(&app, "/../CMakeLists.txt", &res);
    CHECK(res.status == 400, "static traversal rejected");
    vsm_app_serve_static(&app, "/", &res);
    CHECK(res.status == 200, "index served");
    CHECK(body_has(&res, "Velocity"), "index content");
    vsm_app_serve_static(&app, "/tv", &res);
    CHECK(res.status == 200, "tv page served");
    CHECK(body_has(&res, "Velocity on TV"), "tv page content");
    vsm_app_serve_static(&app, "/tv.js", &res);
    CHECK(res.status == 200, "tv script served");

    request_init(&req, "POST", "/v1/tv/open");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 400, "tv open without confirm rejected");
    request_init(&req, "POST", "/v1/tv/open");
    snprintf(req.confirm, sizeof(req.confirm), "tv");
    vsm_app_handle(&app, &req, &res);
    CHECK(res.status == 501, "tv open unavailable on host");
    CHECK(body_has(&res, "NOT_IMPLEMENTED"), "tv open host result is not implemented");

    {
        serve_job job;
        pthread_t thread;
        unsigned port = pick_port();
        int i;
        int ready = 0;
        char reply[1024];
        char *huge;
        (void)signal(SIGPIPE, SIG_IGN);
        CHECK(port != 0, "found a free test port");
        job.app = &app;
        job.port = port;
        job.rc = -1;
        CHECK(port != 0 && pthread_create(&thread, NULL, serve_thread, &job) == 0, "server thread started");
        for (i = 0; i < 50; i++) {
            int fd = connect_port(port);
            if (fd >= 0) {
                close(fd);
                ready = 1;
                break;
            }
            usleep(20000);
        }
        CHECK(ready, "server accepted a probe connection");
        for (i = 0; i < 3; i++) {
            int fd = connect_port(port);
            CHECK(fd >= 0, "bare connect");
            if (fd >= 0) {
                close(fd);
            }
        }
        CHECK(http_exchange(port,
                            "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
                            strlen("GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"), reply,
                            sizeof(reply)) == 0,
              "status after bare connects");
        CHECK(strstr(reply, "HTTP/1.1 200") != NULL, "status stayed up after bare connects");

        {
            int fd = connect_port(port);
            const char *half = "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n";
            CHECK(fd >= 0, "half request connect");
            if (fd >= 0) {
                (void)send(fd, half, strlen(half), 0);
                close(fd);
            }
        }
        CHECK(http_exchange(port,
                            "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
                            strlen("GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"), reply,
                            sizeof(reply)) == 0,
              "status after half request");
        CHECK(strstr(reply, "HTTP/1.1 200") != NULL, "status stayed up after half request");

        huge = (char *)malloc(70001);
        CHECK(huge != NULL, "oversized header buffer");
        if (huge) {
            memset(huge, 'A', 70000);
            huge[70000] = '\0';
            CHECK(http_exchange(port, huge, 70000, reply, sizeof(reply)) == 0, "oversized header rejected");
            CHECK(strstr(reply, "HTTP/1.1 413") != NULL || strstr(reply, "HTTP/1.1 400") != NULL,
                  "oversized header got an error response");
            free(huge);
        }
        CHECK(http_exchange(port,
                            "GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n",
                            strlen("GET /v1/status HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n"), reply,
                            sizeof(reply)) == 0,
              "status after oversized header");
        CHECK(strstr(reply, "HTTP/1.1 200") != NULL, "status stayed up after oversized header");

        CHECK(http_exchange(port,
                            "POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n",
                            strlen("POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Length: 0\r\n\r\n"),
                            reply, sizeof(reply)) == 0,
              "shutdown without header reaches the server");
        CHECK(strstr(reply, "HTTP/1.1 400") != NULL, "server refuses shutdown without the header");
        CHECK(connect_port(port) >= 0, "manager still listening after a refused shutdown");

        CHECK(http_exchange(port,
                            "POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "X-Velocity-Confirm: shutdown\r\nContent-Length: 0\r\n\r\n",
                            strlen("POST /v1/shutdown HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                                   "X-Velocity-Confirm: shutdown\r\nContent-Length: 0\r\n\r\n"),
                            reply, sizeof(reply)) == 0,
              "confirmed shutdown reaches the server");
        CHECK(strstr(reply, "HTTP/1.1 200") != NULL, "confirmed shutdown is accepted");
        CHECK(strstr(reply, "\"stopping\":true") != NULL, "shutdown reply says stopping");
        pthread_join(thread, NULL);
        CHECK(job.rc == 0, "serve loop exits after shutdown");
        {
            int fd = connect_port(port);
            CHECK(fd < 0, "port is closed after shutdown");
            if (fd >= 0) {
                close(fd);
            }
        }
    }

    {
        serve_job job;
        pthread_t thread;
        unsigned port = pick_port();
        int i;
        int ready = 0;
        vsm_discovery_reset();
        app.stop_requested = 0;
        CHECK(port != 0, "found a port for the takeover test");
        job.app = &app;
        job.port = port;
        job.rc = -1;
        CHECK(pthread_create(&thread, NULL, serve_thread, &job) == 0, "takeover server started");
        for (i = 0; i < 50; i++) {
            int fd = connect_port(port);
            if (fd >= 0) {
                close(fd);
                ready = 1;
                break;
            }
            usleep(20000);
        }
        CHECK(ready, "takeover server accepted a probe");
        CHECK(vsm_manager_takeover("127.0.0.1", port) == 0, "takeover stops a running manager");
        pthread_join(thread, NULL);
        CHECK(job.rc == 0, "taken-over manager exits cleanly");
        CHECK(vsm_manager_takeover("127.0.0.1", port) == 0, "takeover on a free port proceeds");
    }

    {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in addr;
        unsigned port = pick_port();
        int yes = 1;
        CHECK(fd >= 0 && port != 0, "non-Velocity listener socket");
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((uint16_t)port);
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        CHECK(bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(fd, 4) == 0,
              "non-Velocity listener bound");
        CHECK(vsm_manager_takeover("127.0.0.1", port) == -1, "takeover leaves another program alone");
        close(fd);
    }

    {
        char tag[32];
        char message[192];
        char seen_path[] = "/tmp/velocity-update-notice-XXXXXX";
        int seen_fd = mkstemp(seen_path);
        const char *sample = "{\"url\":\"https://example.test\",\"tag_name\":\"v0.4.3\",\"name\":\"velocity-engine\"}";
        CHECK(vsm_update_version_newer("v0.4.3", "0.4.2") == 1, "0.4.2 is older than 0.4.3");
        CHECK(vsm_update_version_newer("v0.4.3", "v0.4.3") == 0, "equal versions do not notify");
        CHECK(vsm_update_version_newer("v0.4.2", "0.4.3") == 0, "older remote does not notify");
        CHECK(vsm_update_version_newer("v0.4.3-rc1", "0.4.2") == 0, "non release tag does not notify");
        CHECK(vsm_update_tag_from_body(sample, tag, sizeof(tag)) == 0, "tag parsed");
        CHECK(strcmp(tag, "v0.4.3") == 0, "tag text");
        CHECK(vsm_update_tag_from_body("{\"name\":\"velocity-engine\"}", tag, sizeof(tag)) != 0,
              "missing tag does not notify");
        CHECK(seen_fd >= 0, "seen file created");
        if (seen_fd >= 0) {
            close(seen_fd);
            CHECK(vsm_update_notice_decide(sample, 200, "0.4.2", seen_path, message, sizeof(message)) == 1,
                  "newer tag asks for a toast");
            CHECK(strcmp(message, "Velocity 0.4.3 is available. Send the new payload to the loader.") == 0,
                  "toast text");
            CHECK(vsm_update_remember_tag(seen_path, "v0.4.3") == 0, "remember tag");
            CHECK(vsm_update_tag_seen(seen_path, "v0.4.3") == 1, "seen tag recorded");
            CHECK(vsm_update_notice_decide(sample, 200, "0.4.2", seen_path, message, sizeof(message)) == 0,
                  "seen tag suppresses a second toast");
            unlink(seen_path);
        }
    }

    {
        agent_capture capture;
        pthread_t thread;
        char url[64];
        char body[256];
        char tag[32];
        int status = 0;
        int spins = 0;
        memset(&capture, 0, sizeof(capture));
        capture.listen_fd = -1;
        CHECK(pthread_create(&thread, NULL, agent_server, &capture) == 0, "user agent server started");
        while (capture.ready == 0 && spins < 50) {
            usleep(20000);
            spins++;
        }
        CHECK(capture.ready == 1 && capture.port != 0, "user agent server listening");
        snprintf(url, sizeof(url), "http://127.0.0.1:%u/latest", capture.port);
        CHECK(vsm_http_json_request(url, "GET", NULL, "", body, sizeof(body), &status) == 0, "local release body read");
        pthread_join(thread, NULL);
        CHECK(status == 200, "local release status");
        CHECK(strstr(capture.got, "User-Agent: velocity-engine/") != NULL, "user agent header sent");
        CHECK(vsm_update_tag_from_body(body, tag, sizeof(tag)) == 0 && strcmp(tag, "v9.9.9") == 0,
              "local release tag read");
    }

    {
        char body[8192];
        char tag[32];
        int status = 0;
        if (vsm_http_json_request(VSM_UPDATE_NOTICE_URL, "GET", NULL, "", body, sizeof(body), &status) != 0 ||
            status != 200) {
            printf("skip live update notice fetch\n");
        } else {
            CHECK(vsm_update_tag_from_body(body, tag, sizeof(tag)) == 0, "live release has a tag");
            CHECK(tag[0] == 'v' && vsm_update_version_newer(tag, "0.0.0") == 1, "live tag is vX.Y.Z");
            CHECK(vsm_update_version_newer(tag, tag) == 0, "live tag is not newer than itself");
        }
    }

    if (failures) {
        fprintf(stderr, "%d/%d checks failed\n", failures, checks);
        return 1;
    }
    printf("%d checks passed\n", checks);
    return 0;
}
