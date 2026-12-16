#include "velocity_savemgr/backup.h"
#include "velocity_savemgr/json.h"
#include "velocity_savemgr/layout.h"
#include "velocity_savemgr/path.h"
#include "velocity_savemgr/saves.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char name[256];
    unsigned crc;
    unsigned size;
    unsigned offset;
} zip_entry;

static unsigned crc32_update(unsigned crc, const unsigned char *buf, size_t n) {
    size_t i;
    crc = ~crc;
    for (i = 0; i < n; i++) {
        unsigned bit;
        crc ^= buf[i];
        for (bit = 0; bit < 8; bit++) {
            unsigned mask = (unsigned)-(int)(crc & 1u);
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }
    return ~crc;
}

static int zip_add_file(FILE *zip, zip_entry *entries, size_t *count, size_t max, const char *disk,
                        const char *name) {
    FILE *in;
    unsigned char buf[8192];
    size_t n;
    unsigned crc = 0;
    unsigned size = 0;
    long offset;
    unsigned name_len;
    unsigned char hdr[30];
    if (!zip || !entries || !count || *count >= max || !disk || !name || strlen(name) >= sizeof(entries[0].name)) {
        return -1;
    }
    in = fopen(disk, "rb");
    if (!in) {
        return -1;
    }
    offset = ftell(zip);
    if (offset < 0) {
        fclose(in);
        return -1;
    }
    name_len = (unsigned)strlen(name);
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'P';
    hdr[1] = 'K';
    hdr[2] = 3;
    hdr[3] = 4;
    hdr[4] = 20;
    hdr[26] = (unsigned char)(name_len & 0xff);
    hdr[27] = (unsigned char)((name_len >> 8) & 0xff);
    if (fwrite(hdr, 1, 30, zip) != 30 || fwrite(name, 1, name_len, zip) != name_len) {
        fclose(in);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        crc = crc32_update(crc, buf, n);
        size += (unsigned)n;
        if (fwrite(buf, 1, n, zip) != n) {
            fclose(in);
            return -1;
        }
    }
    fclose(in);
    entries[*count].crc = crc;
    entries[*count].size = size;
    entries[*count].offset = (unsigned)offset;
    snprintf(entries[*count].name, sizeof(entries[*count].name), "%s", name);
    (*count)++;
    fseek(zip, (long)offset + 14, SEEK_SET);
    {
        unsigned char meta[12];
        meta[0] = (unsigned char)(crc & 0xff);
        meta[1] = (unsigned char)((crc >> 8) & 0xff);
        meta[2] = (unsigned char)((crc >> 16) & 0xff);
        meta[3] = (unsigned char)((crc >> 24) & 0xff);
        meta[4] = (unsigned char)(size & 0xff);
        meta[5] = (unsigned char)((size >> 8) & 0xff);
        meta[6] = (unsigned char)((size >> 16) & 0xff);
        meta[7] = (unsigned char)((size >> 24) & 0xff);
        memcpy(meta + 8, meta + 4, 4);
        fwrite(meta, 1, 12, zip);
    }
    fseek(zip, 0, SEEK_END);
    return 0;
}

static int zip_finish(FILE *zip, zip_entry *entries, size_t count) {
    long cd_start = ftell(zip);
    size_t i;
    unsigned cd_size;
    if (cd_start < 0) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        unsigned name_len = (unsigned)strlen(entries[i].name);
        unsigned char hdr[46];
        memset(hdr, 0, sizeof(hdr));
        hdr[0] = 'P';
        hdr[1] = 'K';
        hdr[2] = 1;
        hdr[3] = 2;
        hdr[4] = 20;
        hdr[6] = 20;
        hdr[16] = (unsigned char)(entries[i].crc & 0xff);
        hdr[17] = (unsigned char)((entries[i].crc >> 8) & 0xff);
        hdr[18] = (unsigned char)((entries[i].crc >> 16) & 0xff);
        hdr[19] = (unsigned char)((entries[i].crc >> 24) & 0xff);
        hdr[20] = (unsigned char)(entries[i].size & 0xff);
        hdr[21] = (unsigned char)((entries[i].size >> 8) & 0xff);
        hdr[22] = (unsigned char)((entries[i].size >> 16) & 0xff);
        hdr[23] = (unsigned char)((entries[i].size >> 24) & 0xff);
        memcpy(hdr + 24, hdr + 20, 4);
        hdr[28] = (unsigned char)(name_len & 0xff);
        hdr[29] = (unsigned char)((name_len >> 8) & 0xff);
        hdr[42] = (unsigned char)(entries[i].offset & 0xff);
        hdr[43] = (unsigned char)((entries[i].offset >> 8) & 0xff);
        hdr[44] = (unsigned char)((entries[i].offset >> 16) & 0xff);
        hdr[45] = (unsigned char)((entries[i].offset >> 24) & 0xff);
        if (fwrite(hdr, 1, 46, zip) != 46 || fwrite(entries[i].name, 1, name_len, zip) != name_len) {
            return -1;
        }
    }
    cd_size = (unsigned)(ftell(zip) - cd_start);
    {
        unsigned char eocd[22];
        memset(eocd, 0, sizeof(eocd));
        eocd[0] = 'P';
        eocd[1] = 'K';
        eocd[2] = 5;
        eocd[3] = 6;
        eocd[8] = (unsigned char)(count & 0xff);
        eocd[9] = (unsigned char)((count >> 8) & 0xff);
        eocd[10] = eocd[8];
        eocd[11] = eocd[9];
        eocd[12] = (unsigned char)(cd_size & 0xff);
        eocd[13] = (unsigned char)((cd_size >> 8) & 0xff);
        eocd[14] = (unsigned char)((cd_size >> 16) & 0xff);
        eocd[15] = (unsigned char)((cd_size >> 24) & 0xff);
        eocd[16] = (unsigned char)((unsigned)cd_start & 0xff);
        eocd[17] = (unsigned char)(((unsigned)cd_start >> 8) & 0xff);
        eocd[18] = (unsigned char)(((unsigned)cd_start >> 16) & 0xff);
        eocd[19] = (unsigned char)(((unsigned)cd_start >> 24) & 0xff);
        if (fwrite(eocd, 1, 22, zip) != 22) {
            return -1;
        }
    }
    return 0;
}

static int zip_walk(FILE *zip, zip_entry *entries, size_t *count, size_t max, const char *root, const char *rel,
                    int depth) {
    DIR *dir;
    struct dirent *de;
    if (depth > 8) {
        return 0;
    }
    dir = opendir(root);
    if (!dir) {
        return -1;
    }
    while ((de = readdir(dir)) != NULL) {
        char child[512];
        char next[256];
        struct stat st;
        if (de->d_name[0] == '.') {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", root, de->d_name) >= (int)sizeof(child) ||
            lstat(child, &st) != 0 || S_ISLNK(st.st_mode)) {
            continue;
        }
        if (rel && rel[0]) {
            snprintf(next, sizeof(next), "%s/%s", rel, de->d_name);
        } else {
            snprintf(next, sizeof(next), "%s", de->d_name);
        }
        if (S_ISDIR(st.st_mode)) {
            if (zip_walk(zip, entries, count, max, child, next, depth + 1) != 0) {
                closedir(dir);
                return -1;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (zip_add_file(zip, entries, count, max, child, next) != 0) {
                closedir(dir);
                return -1;
            }
        }
    }
    closedir(dir);
    return 0;
}

int vsm_zip_directory(const char *dir, const char *zip_path) {
    FILE *zip;
    zip_entry *entries;
    size_t count = 0;
    const size_t max = 256;
    struct stat st;
    int rc = -1;
    if (!dir || !zip_path || lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        return -1;
    }
    entries = (zip_entry *)calloc(max, sizeof(*entries));
    if (!entries) {
        return -1;
    }
    zip = fopen(zip_path, "wb");
    if (!zip) {
        free(entries);
        return -1;
    }
    if (zip_walk(zip, entries, &count, max, dir, "", 0) == 0 && count > 0 &&
        zip_finish(zip, entries, count) == 0) {
        rc = 0;
    }
    fclose(zip);
    free(entries);
    if (rc != 0) {
        unlink(zip_path);
    }
    return rc;
}

int vsm_backup_write_archive(vsm_app *app, const char *save_id, const char *zip_path) {
    FILE *zip;
    zip_entry entries[64];
    size_t count = 0;
    char source[512];
    char tree[512];
    char bin[512];
    const vsm_save *save = vsm_catalog_find_save(&app->adapter->catalog, save_id);
    const vsm_upload *upload = vsm_uploads_find(&app->uploads, save_id);
    memset(entries, 0, sizeof(entries));
    zip = fopen(zip_path, "wb");
    if (!zip) {
        return -1;
    }
    if (vsm_saves_source_path(app, save_id, source, sizeof(source)) != 0) {
        fclose(zip);
        return -1;
    }
    if (vsm_path_is_reg(source)) {
        const char *name = strrchr(source, '/');
        name = name ? name + 1 : source;
        if (zip_add_file(zip, entries, &count, 64, source, name) != 0) {
            fclose(zip);
            return -1;
        }
        if (((save && strcmp(save->platform, "ps4") == 0) ||
             (upload && strcmp(upload->info.platform, "ps4") == 0)) &&
            vsm_saves_find_bin(app, save_id, bin, sizeof(bin)) == 0) {
            char bin_name[128];
            snprintf(bin_name, sizeof(bin_name), "%s.bin", name);
            (void)zip_add_file(zip, entries, &count, 64, bin, bin_name);
        }
    } else if (vsm_path_is_dir(source)) {
        if (zip_walk(zip, entries, &count, 64, source, "", 0) != 0) {
            fclose(zip);
            return -1;
        }
    } else if (vsm_saves_tree_path(app, save_id, tree, sizeof(tree)) == 0) {
        if (zip_walk(zip, entries, &count, 64, tree, "", 0) != 0) {
            fclose(zip);
            return -1;
        }
    }
    if (count == 0 || zip_finish(zip, entries, count) != 0) {
        fclose(zip);
        unlink(zip_path);
        return -1;
    }
    fclose(zip);
    return 0;
}

static void settings_defaults(vsm_app *app, vsm_backup_settings *settings) {
    memset(settings, 0, sizeof(*settings));
    snprintf(settings->local_dir, sizeof(settings->local_dir), "%s/backups", app->adapter->work_root);
    snprintf(settings->usb_dir, sizeof(settings->usb_dir), "/mnt/usb0/velocity-backups");
    settings->ftp_port = 21;
    settings->keep_last = 8;
}

int vsm_backup_settings_load(vsm_app *app, vsm_backup_settings *settings) {
    char path[512];
    FILE *f;
    char buf[2048];
    size_t n;
    vsm_json *root;
    char err[80];
    if (!app || !settings) {
        return -1;
    }
    settings_defaults(app, settings);
    if (snprintf(path, sizeof(path), "%s/backup.json", app->adapter->work_root) >= (int)sizeof(path)) {
        return 0;
    }
    f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    root = vsm_json_parse(buf, n, err, sizeof(err));
    if (!root) {
        return 0;
    }
    if (vsm_json_string(vsm_json_get(root, "local_dir"))) {
        snprintf(settings->local_dir, sizeof(settings->local_dir), "%s",
                 vsm_json_string(vsm_json_get(root, "local_dir")));
    }
    if (vsm_json_string(vsm_json_get(root, "usb_dir"))) {
        snprintf(settings->usb_dir, sizeof(settings->usb_dir), "%s", vsm_json_string(vsm_json_get(root, "usb_dir")));
    }
    if (vsm_json_string(vsm_json_get(root, "ftp_host"))) {
        snprintf(settings->ftp_host, sizeof(settings->ftp_host), "%s",
                 vsm_json_string(vsm_json_get(root, "ftp_host")));
    }
    settings->ftp_port = (unsigned)vsm_json_number(vsm_json_get(root, "ftp_port"), 21);
    if (vsm_json_string(vsm_json_get(root, "ftp_user"))) {
        snprintf(settings->ftp_user, sizeof(settings->ftp_user), "%s",
                 vsm_json_string(vsm_json_get(root, "ftp_user")));
    }
    if (vsm_json_string(vsm_json_get(root, "ftp_pass"))) {
        snprintf(settings->ftp_pass, sizeof(settings->ftp_pass), "%s",
                 vsm_json_string(vsm_json_get(root, "ftp_pass")));
    }
    if (vsm_json_string(vsm_json_get(root, "ftp_path"))) {
        snprintf(settings->ftp_path, sizeof(settings->ftp_path), "%s",
                 vsm_json_string(vsm_json_get(root, "ftp_path")));
    }
    if (vsm_json_string(vsm_json_get(root, "drive_folder_id"))) {
        snprintf(settings->drive_folder_id, sizeof(settings->drive_folder_id), "%s",
                 vsm_json_string(vsm_json_get(root, "drive_folder_id")));
    }
    settings->keep_last = (int)vsm_json_number(vsm_json_get(root, "keep_last"), 8);
    vsm_json_free(root);
    return 0;
}

int vsm_backup_settings_save(vsm_app *app, const vsm_backup_settings *settings) {
    char path[512];
    FILE *f;
    char host[160], user[80], pass[80], ftp_path[300], local[560], usb[560], folder[160];
    if (!app || !settings) {
        return -1;
    }
    if (snprintf(path, sizeof(path), "%s/backup.json", app->adapter->work_root) >= (int)sizeof(path)) {
        return -1;
    }
    f = fopen(path, "wb");
    if (!f) {
        return -1;
    }
    vsm_json_escape(settings->ftp_host, host, sizeof(host));
    vsm_json_escape(settings->ftp_user, user, sizeof(user));
    vsm_json_escape(settings->ftp_pass, pass, sizeof(pass));
    vsm_json_escape(settings->ftp_path, ftp_path, sizeof(ftp_path));
    vsm_json_escape(settings->local_dir, local, sizeof(local));
    vsm_json_escape(settings->usb_dir, usb, sizeof(usb));
    vsm_json_escape(settings->drive_folder_id, folder, sizeof(folder));
    fprintf(f,
            "{\"local_dir\":\"%s\",\"usb_dir\":\"%s\",\"ftp_host\":\"%s\",\"ftp_port\":%u,"
            "\"ftp_user\":\"%s\",\"ftp_pass\":\"%s\",\"ftp_path\":\"%s\",\"drive_folder_id\":\"%s\","
            "\"keep_last\":%d}\n",
            local, usb, host, settings->ftp_port, user, pass, ftp_path, folder, settings->keep_last);
    return fclose(f) == 0 ? 0 : -1;
}

int vsm_backup_settings_json(vsm_app *app, char *out, size_t out_sz) {
    vsm_backup_settings settings;
    char host[160], user[80], ftp_path[300], local[560], usb[560], folder[160];
    if (vsm_backup_settings_load(app, &settings) != 0) {
        return -1;
    }
    vsm_json_escape(settings.ftp_host, host, sizeof(host));
    vsm_json_escape(settings.ftp_user, user, sizeof(user));
    vsm_json_escape(settings.ftp_path, ftp_path, sizeof(ftp_path));
    vsm_json_escape(settings.local_dir, local, sizeof(local));
    vsm_json_escape(settings.usb_dir, usb, sizeof(usb));
    vsm_json_escape(settings.drive_folder_id, folder, sizeof(folder));
    return snprintf(out, out_sz,
                    "{\"local_dir\":\"%s\",\"usb_dir\":\"%s\",\"ftp_host\":\"%s\",\"ftp_port\":%u,"
                    "\"ftp_user\":\"%s\",\"ftp_path\":\"%s\",\"ftp_password_set\":%s,"
                    "\"drive_folder_id\":\"%s\",\"keep_last\":%d}",
                    local, usb, host, settings.ftp_port, user, ftp_path, settings.ftp_pass[0] ? "true" : "false",
                    folder, settings.keep_last) < (int)out_sz
               ? 0
               : -1;
}

static int prune_zips(const char *dir, int keep_last) {
    struct {
        char path[512];
        time_t mtime;
    } items[64];
    size_t count = 0;
    DIR *d;
    struct dirent *de;
    size_t i;
    if (keep_last < 1) {
        keep_last = 1;
    }
    d = opendir(dir);
    if (!d) {
        return 0;
    }
    while ((de = readdir(d)) != NULL && count < 64) {
        size_t n = strlen(de->d_name);
        struct stat st;
        if (n < 5 || strcmp(de->d_name + n - 4, ".zip") != 0) {
            continue;
        }
        if (snprintf(items[count].path, sizeof(items[count].path), "%s/%s", dir, de->d_name) >=
            (int)sizeof(items[count].path)) {
            continue;
        }
        if (stat(items[count].path, &st) != 0) {
            continue;
        }
        items[count].mtime = st.st_mtime;
        count++;
    }
    closedir(d);
    while (count > (size_t)keep_last) {
        size_t oldest = 0;
        for (i = 1; i < count; i++) {
            if (items[i].mtime < items[oldest].mtime) {
                oldest = i;
            }
        }
        unlink(items[oldest].path);
        items[oldest] = items[count - 1];
        count--;
    }
    return 0;
}

static int ftp_read_line(int fd, char *out, size_t out_sz) {
    size_t n = 0;
    while (n + 1 < out_sz) {
        char ch;
        ssize_t got = recv(fd, &ch, 1, 0);
        if (got <= 0) {
            return -1;
        }
        out[n++] = ch;
        if (ch == '\n') {
            break;
        }
    }
    out[n] = '\0';
    return 0;
}

static int ftp_cmd(int fd, const char *cmd) {
    char line[256];
    if (send(fd, cmd, strlen(cmd), 0) < 0) {
        return -1;
    }
    do {
        if (ftp_read_line(fd, line, sizeof(line)) != 0) {
            return -1;
        }
    } while (line[3] == '-');
    return line[0] == '2' || line[0] == '3' || line[0] == '1' ? 0 : -1;
}

static int ftp_upload(const vsm_backup_settings *settings, const char *zip_path, const char *name) {
    int fd;
    int data_fd;
    struct sockaddr_in addr;
    struct hostent *host;
    char line[256];
    char cmd[320];
    char pasv[256];
    int p1 = 0;
    int p2 = 0;
    FILE *f;
    unsigned char buf[8192];
    size_t n;
    if (!settings->ftp_host[0]) {
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)(settings->ftp_port ? settings->ftp_port : 21));
    if (inet_pton(AF_INET, settings->ftp_host, &addr.sin_addr) != 1) {
        host = gethostbyname(settings->ftp_host);
        if (!host || !host->h_addr_list[0]) {
            close(fd);
            return -1;
        }
        memcpy(&addr.sin_addr, host->h_addr_list[0], sizeof(addr.sin_addr));
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    if (ftp_read_line(fd, line, sizeof(line)) != 0) {
        close(fd);
        return -1;
    }
    snprintf(cmd, sizeof(cmd), "USER %s\r\n", settings->ftp_user[0] ? settings->ftp_user : "anonymous");
    if (ftp_cmd(fd, cmd) != 0) {
        close(fd);
        return -1;
    }
    snprintf(cmd, sizeof(cmd), "PASS %s\r\n", settings->ftp_pass[0] ? settings->ftp_pass : "velocity");
    if (ftp_cmd(fd, cmd) != 0) {
        close(fd);
        return -1;
    }
    if (settings->ftp_path[0]) {
        snprintf(cmd, sizeof(cmd), "CWD %s\r\n", settings->ftp_path);
        (void)ftp_cmd(fd, cmd);
    }
    if (send(fd, "PASV\r\n", 6, 0) < 0 || ftp_read_line(fd, pasv, sizeof(pasv)) != 0) {
        close(fd);
        return -1;
    }
    {
        const char *p = strrchr(pasv, '(');
        int a, b, c, d;
        if (!p || sscanf(p, "(%d,%d,%d,%d,%d,%d)", &a, &b, &c, &d, &p1, &p2) != 6) {
            close(fd);
            return -1;
        }
        (void)a;
        (void)b;
        (void)c;
        (void)d;
    }
    data_fd = socket(AF_INET, SOCK_STREAM, 0);
    addr.sin_port = htons((uint16_t)(p1 * 256 + p2));
    if (data_fd < 0 || connect(data_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        if (data_fd >= 0) {
            close(data_fd);
        }
        close(fd);
        return -1;
    }
    snprintf(cmd, sizeof(cmd), "STOR %s\r\n", name);
    if (send(fd, cmd, strlen(cmd), 0) < 0 || ftp_read_line(fd, line, sizeof(line)) != 0) {
        close(data_fd);
        close(fd);
        return -1;
    }
    f = fopen(zip_path, "rb");
    if (!f) {
        close(data_fd);
        close(fd);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        if (send(data_fd, buf, n, 0) < 0) {
            fclose(f);
            close(data_fd);
            close(fd);
            return -1;
        }
    }
    fclose(f);
    close(data_fd);
    (void)ftp_cmd(fd, "QUIT\r\n");
    close(fd);
    return 0;
}

static int queue_drive(vsm_app *app, const char *id, const char *zip_path) {
    char dir[512];
    char dest[512];
    char idx[512];
    FILE *f;
    if (snprintf(dir, sizeof(dir), "%s/drive-queue", app->adapter->work_root) >= (int)sizeof(dir) ||
        vsm_ensure_dir(dir) != 0 ||
        snprintf(dest, sizeof(dest), "%s/%s.zip", dir, id) >= (int)sizeof(dest) ||
        vsm_copy_file(zip_path, dest) != 0) {
        return -1;
    }
    if (snprintf(idx, sizeof(idx), "%s/index.txt", dir) >= (int)sizeof(idx)) {
        return -1;
    }
    f = fopen(idx, "ab");
    if (!f) {
        return -1;
    }
    fprintf(f, "%s\n", id);
    fclose(f);
    return 0;
}

int vsm_backup_run(vsm_app *app, const char *save_id, const char *title_id, const char *destination, char *out,
                   size_t out_sz) {
    vsm_backup_settings settings;
    char ids[64][65];
    size_t id_count = 0;
    size_t i;
    char last_zip[512];
    char last_id[80];
    if (!app || !out || !destination) {
        return -1;
    }
    last_zip[0] = '\0';
    last_id[0] = '\0';
    vsm_backup_settings_load(app, &settings);
    if (save_id && save_id[0]) {
        snprintf(ids[id_count++], sizeof(ids[0]), "%s", save_id);
    } else if (title_id && title_id[0]) {
        for (i = 0; i < app->adapter->catalog.save_count && id_count < 64; i++) {
            if (strcmp(app->adapter->catalog.saves[i].title_id, title_id) == 0) {
                snprintf(ids[id_count++], sizeof(ids[0]), "%s", app->adapter->catalog.saves[i].id);
            }
        }
    }
    if (id_count == 0) {
        snprintf(out, out_sz, "No saves matched the backup request.");
        return -1;
    }
    for (i = 0; i < id_count; i++) {
        char zip_path[512];
        char dest_dir[512];
        char id[80];
        time_t now = time(NULL);
        snprintf(id, sizeof(id), "bak-%ld-%s", (long)now, ids[i]);
        if (strcmp(destination, "usb") == 0) {
            snprintf(dest_dir, sizeof(dest_dir), "%s", settings.usb_dir);
        } else {
            snprintf(dest_dir, sizeof(dest_dir), "%s", settings.local_dir);
        }
        if (vsm_ensure_dir(dest_dir) != 0 ||
            snprintf(zip_path, sizeof(zip_path), "%s/%s.zip", dest_dir, id) >= (int)sizeof(zip_path) ||
            vsm_backup_write_archive(app, ids[i], zip_path) != 0) {
            snprintf(out, out_sz, "Backup package could not be written.");
            return -1;
        }
        if (strcmp(destination, "ftp") == 0) {
            char name[96];
            snprintf(name, sizeof(name), "%s.zip", id);
            if (ftp_upload(&settings, zip_path, name) != 0) {
                snprintf(out, out_sz, "FTP upload failed.");
                return -1;
            }
        } else if (strcmp(destination, "drive") == 0) {
            if (queue_drive(app, id, zip_path) != 0) {
                snprintf(out, out_sz, "Drive backup could not be staged.");
                return -1;
            }
        }
        if (strcmp(destination, "local") == 0 || strcmp(destination, "usb") == 0 || destination[0] == '\0') {
            prune_zips(dest_dir, settings.keep_last);
        }
        snprintf(last_zip, sizeof(last_zip), "%s", zip_path);
        snprintf(last_id, sizeof(last_id), "%s", id);
    }
    snprintf(out, out_sz,
             "{\"ok\":true,\"count\":%zu,\"id\":\"%s\",\"archive\":\"%s\",\"destination\":\"%s\","
             "\"drive_upload\":%s}",
             id_count, last_id, last_zip, destination,
             strcmp(destination, "drive") == 0 ? "true" : "false");
    return 0;
}

int vsm_backup_drive_json(vsm_app *app, char *out, size_t out_sz) {
    char dir[512];
    char idx[512];
    FILE *f;
    char line[96];
    size_t n = 0;
    int first = 1;
    if (!app || !out) {
        return -1;
    }
    n += (size_t)snprintf(out + n, out_sz - n, "{\"items\":[");
    if (snprintf(dir, sizeof(dir), "%s/drive-queue", app->adapter->work_root) < (int)sizeof(dir) &&
        snprintf(idx, sizeof(idx), "%s/index.txt", dir) < (int)sizeof(idx)) {
        f = fopen(idx, "rb");
        if (f) {
            while (fgets(line, sizeof(line), f)) {
                char id[80];
                size_t len = strlen(line);
                while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
                    line[--len] = '\0';
                }
                if (!vsm_id_ok(line)) {
                    continue;
                }
                snprintf(id, sizeof(id), "%s", line);
                n += (size_t)snprintf(out + n, out_sz - n, "%s{\"id\":\"%s\"}", first ? "" : ",", id);
                first = 0;
                if (n >= out_sz) {
                    fclose(f);
                    return -1;
                }
            }
            fclose(f);
        }
    }
    snprintf(out + n, out_sz - n, "]}");
    return 0;
}

int vsm_backup_archive_path(vsm_app *app, const char *id, char *out, size_t out_sz) {
    if (!app || !id || !vsm_id_ok(id)) {
        return -1;
    }
    return snprintf(out, out_sz, "%s/drive-queue/%s.zip", app->adapter->work_root, id) < (int)out_sz &&
                   vsm_path_is_reg(out)
               ? 0
               : -1;
}

int vsm_backup_drive_done(vsm_app *app, const char *id) {
    char path[512];
    if (vsm_backup_archive_path(app, id, path, sizeof(path)) != 0) {
        return -1;
    }
    unlink(path);
    return 0;
}
