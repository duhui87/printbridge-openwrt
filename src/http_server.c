// LAN-only HTTP server: serves the browser UI and the JSON/form API used by
// the original PrintBridge frontend. Routes are protected by X-Print-Key.
#include "http_server.h"
#include "config.h"
#include "driver.h"
#include "pb_common.h"
#include "printer.h"
#include "ipp_server.h"
#include "storage.h"
#include "identity.h"
#include "drivers/known.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_BODY (6 * 1024 * 1024)
#define MAX_HEADER (16 * 1024)

static int listen_fd = -1;
static int64_t start_ms;

static bool send_all(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static const char *status_text(int code)
{
    switch (code) {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 403:
        return "Forbidden";
    case 404:
        return "Not Found";
    case 413:
        return "Payload Too Large";
    case 500:
        return "Internal Server Error";
    default:
        return "Error";
    }
}

static void reply_raw(int fd, int code, const char *ctype,
                      const char *extra_headers, const void *body, size_t len)
{
    char hdr[1200];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.1 %d %s\r\nContent-Type: %s\r\n"
                     "Content-Length: %zu\r\nConnection: close\r\n"
                     "Cache-Control: no-store\r\n%s\r\n",
                     code, status_text(code), ctype, len,
                     extra_headers ? extra_headers : "");
    if (n <= 0 || n >= (int)sizeof hdr)
        return;
    if (!send_all(fd, hdr, (size_t)n))
        return;
    if (len)
        send_all(fd, body, len);
}

static void reply_text(int fd, int code, const char *ctype, const char *text)
{
    reply_raw(fd, code, ctype, NULL, text, strlen(text));
}

static void reply_json(int fd, const char *json)
{
    reply_raw(fd, 200, "application/json; charset=utf-8", NULL, json,
              strlen(json));
}

/* ---- JSON builder helpers ---------------------------------------------- */

static void jcomma(strbuf_t *sb)
{
    size_t n = sb->len;
    while (n && isspace((unsigned char)sb->data[n - 1]))
        n--;
    if (n && sb->data[n - 1] != '{' && sb->data[n - 1] != '[')
        sb_append(sb, ",");
}

static void jkey(strbuf_t *sb, const char *key)
{
    jcomma(sb);
    sb_append_json_string(sb, key);
    sb_append(sb, ":");
}

static void jstr(strbuf_t *sb, const char *key, const char *val)
{
    jkey(sb, key);
    sb_append_json_string(sb, val ? val : "");
}

static void jbool(strbuf_t *sb, const char *key, bool val)
{
    jkey(sb, key);
    sb_append(sb, val ? "true" : "false");
}

static void jint(strbuf_t *sb, const char *key, int val)
{
    jkey(sb, key);
    sb_printf(sb, "%d", val);
}

static void jlong(strbuf_t *sb, const char *key, long long val)
{
    jkey(sb, key);
    sb_printf(sb, "%lld", val);
}

static long mem_available_kb(void)
{
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return 0;
    char line[256];
    long avail = 0;
    while (fgets(line, sizeof line, f)) {
        long v = 0;
        if (sscanf(line, "MemAvailable: %ld kB", &v) == 1) {
            avail = v;
            break;
        }
        if (sscanf(line, "MemFree: %ld kB", &v) == 1)
            avail = v;
    }
    fclose(f);
    return avail;
}

static void build_state_json(strbuf_t *sb)
{
    char ip[INET_ADDRSTRLEN] = "0.0.0.0";
    char ifname[IFNAMSIZ] = "";
    bool online = pb_primary_ip(ip, sizeof ip, ifname, sizeof ifname) == 0;
    if (!online)
        snprintf(ip, sizeof ip, "0.0.0.0");
    const char *phase = online ? "online" : "idle";

    usb_report_t rep;
    printer_get_report(&rep);
    int t[4] = {0, 0, 0, 0};
    ipp_metrics(t);
    int uptime = (int)((pb_monotonic_ms() - start_ms) / 1000);
    char pair[16] = "";
    if (rep.vendor || rep.product)
        snprintf(pair, sizeof pair, "%04X:%04X", rep.vendor, rep.product);
    driver_id_t did = driver_for(rep.vendor, rep.product);
    const driver_entry_t *de = driver_lookup(did);
    const known_model_t *km = known_match(rep.vendor, rep.product,
                                          rep.id.make, rep.id.model);
    const char *support = "";
    if (km) {
        if (km->status == MODEL_SUPPORTED && !de)
            support = "疑似匹配，USB ID 未适配";
        else if (de && de->id != DRIVER_HP1020)
            support = "实验性支持";
        else
            support = known_status_text(km->status);
    } else if (rep.vendor || rep.product) {
        support = "未收录";
    }
    driver_report_t dr;
    driver_get_report(&dr);

    sb_init(sb);
    sb_append(sb, "{");
    jint(sb, "state", printer_status());
    jlong(sb, "jobs", (long long)printer_jobs());
    jkey(sb, "webResults");
    sb_append(sb, "[");
    bool first = true;
    for (unsigned i = 0; i < 8; i++) {
        int r = printer_web_result(i);
        if (!r)
            continue;
        if (!first)
            sb_append(sb, ",");
        sb_printf(sb, "%d", r);
        first = false;
    }
    sb_append(sb, "]");
    jint(sb, "net_ms", t[0]);
    jint(sb, "convert_ms", t[1]);
    jint(sb, "usb_ms", t[2]);
    jbool(sb, "native_busy", t[3] != 0);
    jbool(sb, "ap", false);
    jbool(sb, "wifiRecovered", false);
    jstr(sb, "ip", ip);
    jstr(sb, "ssid", online ? ifname : "");
    jstr(sb, "apname", g_cfg.hostname);
    jstr(sb, "phase", phase);

    jkey(sb, "drivers");
    sb_append(sb, "[");
    for (unsigned i = 0; i < DRIVER_COUNT; i++) {
        const driver_entry_t *d = &driver_table[i];
        if (i)
            sb_append(sb, ",");
        sb_append(sb, "{");
        jstr(sb, "key", d->key);
        jstr(sb, "brand", d->brand);
        jstr(sb, "model", d->model);
        jstr(sb, "usb", d->usb);
        jbool(sb, "download", d->needs_fw);
        if (d->needs_fw) {
            jstr(sb, "file", d->fw_name);
            jlong(sb, "bytes", (long long)d->fw_bytes);
        }
        sb_append(sb, "}");
    }
    sb_append(sb, "]");

    jkey(sb, "diagnostics");
    sb_append(sb, "{");
    jstr(sb, "version", PB_VERSION);
    jstr(sb, "reset", "系统启动");
    jint(sb, "resetCode", 0);
    jint(sb, "uptime", uptime);
    jlong(sb, "internalMinKB", (long long)mem_available_kb());
    jint(sb, "psramKB", 0);
    jstr(sb, "network", phase);
    jint(sb, "wifiReason", 0);
    jstr(sb, "stage", rep.stage ? rep.stage : "等待 USB 服务启动");
    jstr(sb, "usb", pair);
    jstr(sb, "manufacturer", rep.id.make);
    jstr(sb, "model", rep.id.model);
    jstr(sb, "commands", rep.id.commands);
    jint(sb, "interface", rep.iface);
    jint(sb, "usbProtocol", rep.proto);
    jint(sb, "bulkOut", rep.out);
    jint(sb, "bulkIn", rep.in);
    jbool(sb, "driverMatch", did != DRIVER_NONE);
    jstr(sb, "driver", de ? de->key : "");
    jstr(sb, "installed", hp_installed_key());
    jstr(sb, "knownBrand", km ? km->brand : "");
    jstr(sb, "knownModel", km ? km->model : "");
    jstr(sb, "printLanguage", km ? km->proto
                                  : known_proto_from_cmd(rep.id.commands));
    jstr(sb, "support", support);
    jbool(sb, "runtimeStored",
          de && de->needs_fw && hp_installed(de->id));
    jbool(sb, "fwver", rep.id.started);
    jint(sb, "wifiLosses", 0);
    jint(sb, "dhcpRetries", 0);
    jstr(sb, "partition", "OpenWrt");
    jbool(sb, "bootConfirmed", true);
    jbool(sb, "portalDns", false);
    jkey(sb, "ota");
    sb_append(sb, "{");
    jbool(sb, "busy", false);
    jint(sb, "stage", 0);
    jstr(sb, "version", PB_VERSION);
    jint(sb, "total", 0);
    jint(sb, "done", 0);
    jstr(sb, "msg", "");
    sb_append(sb, "}");
    jstr(sb, "autoDriver", dr.state);
    jstr(sb, "autoKey", dr.key);
    jstr(sb, "autoMsg", dr.msg);
    sb_printf(sb, ",\"autoGeneration\":%u", dr.generation);
    sb_append(sb, "}");
    jint(sb, "elapsed", uptime);
    jint(sb, "reason", 0);
    sb_append(sb, "}");
}

static void trim_inplace(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                 s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
}

static bool serve_static(int fd, const char *path)
{
    char rel[160];
    const char *ctype = NULL;
    const char *extra = NULL;
    if (!strcmp(path, "/") || !strcmp(path, "/index.html")) {
        snprintf(rel, sizeof rel, "index.html");
        ctype = "text/html; charset=utf-8";
        extra = "X-Frame-Options: DENY\r\n";
    } else if (!strcmp(path, "/pdf.mjs")) {
        snprintf(rel, sizeof rel, "pdf.gz");
        ctype = "text/javascript";
        extra = "Content-Encoding: gzip\r\nX-Frame-Options: DENY\r\n";
    } else if (!strcmp(path, "/worker.mjs")) {
        snprintf(rel, sizeof rel, "worker.gz");
        ctype = "text/javascript";
        extra = "Content-Encoding: gzip\r\nX-Frame-Options: DENY\r\n";
    } else if (!strcmp(path, "/bingo-wechat.jpg")) {
        snprintf(rel, sizeof rel, "assets/bingo-wechat.jpg");
        ctype = "image/jpeg";
        extra = NULL;
    } else {
        reply_text(fd, 404, "text/plain; charset=utf-8", "not found");
        return false;
    }

    char full[512];
    snprintf(full, sizeof full, "%s/%s", g_cfg.web_root, rel);
    size_t len = 0;
    char *buf = pb_read_file(full, &len, 4 * 1024 * 1024);
    if (!buf) {
        LOGW("缺少网页资源: %s", full);
        reply_text(fd, 404, "text/plain; charset=utf-8", "not found");
        return false;
    }
    /* Custom Cache-Control is already included in `extra` for assets; for
     * index keep the default no-store header from reply_raw. */
    reply_raw(fd, 200, ctype, extra, buf, len);
    free(buf);
    return true;
}

static void handle_post(int fd, const char *path, const char *print_key,
                        const char *model_key, char *body, size_t len)
{
    if (strcmp(print_key, g_cfg.pin) != 0) {
        reply_text(fd, 403, "text/plain; charset=utf-8", "PIN");
        return;
    }

    if (!strcmp(path, "/state")) {
        strbuf_t sb;
        build_state_json(&sb);
        reply_json(fd, sb.data ? sb.data : "{}");
        sb_free(&sb);
        return;
    }

    if (!strcmp(path, "/print")) {
        const char *pjl = "\033%-12345X@PJL JOB";
        const char *uel = "\033%-12345X";
        if (len > 320 && !memcmp(body, pjl, 17) &&
            !memcmp(body + len - 9, uel, 9)) {
            uint8_t *copy = malloc(len);
            unsigned ticket = 0;
            if (copy) {
                memcpy(copy, body, len);
                ticket = printer_submit_web(copy, len);
                if (!ticket)
                    free(copy);
            }
            if (ticket) {
                char receipt[96];
                snprintf(receipt, sizeof receipt,
                         "已提交 #%u，请等候 USB 传输完成", ticket);
                reply_text(fd, 200, "text/plain; charset=utf-8", receipt);
                return;
            }
        }
        reply_text(fd, 200, "text/plain; charset=utf-8",
                   "未提交，请检查打印机是否就绪或文件格式是否正确");
        return;
    }

    if (!strcmp(path, "/runtime")) {
        const driver_entry_t *m = driver_from_key(model_key);
        if (!m || !m->needs_fw || len != m->fw_bytes || hp_installed(m->id)) {
            reply_text(fd, 400, "text/plain; charset=utf-8",
                       "unknown model / invalid size / already stored");
            return;
        }
        bool saved = hp_store(m->id, (const uint8_t *)body, len);
        if (saved) {
            driver_set_auto(NULL, NULL);
            char msg[220];
            snprintf(msg, sizeof msg,
                     "%s %s 官方驱动校验通过并已保存", m->brand, m->model);
            reply_text(fd, 200, "text/plain; charset=utf-8", msg);
        } else {
            reply_text(fd, 200, "text/plain; charset=utf-8",
                       "校验或写入失败，请检查所选型号的驱动文件");
        }
        return;
    }

    if (!strcmp(path, "/driver")) {
        char key[64];
        size_t klen = len < sizeof key - 1 ? len : sizeof key - 1;
        memcpy(key, body, klen);
        key[klen] = 0;
        trim_inplace(key);
        const driver_entry_t *d = driver_from_key(key);
        bool ok = false;
        unsigned generation = 0;
        char msg[180] = {0};
        if (!d) {
            snprintf(msg, sizeof msg, "请先选择要下载驱动的打印机品牌和型号");
        } else if (!d->needs_fw) {
            ok = true;
            snprintf(msg, sizeof msg, "该型号无需下载");
        } else {
            ok = driver_set_auto(d->key, &generation);
            if (ok)
                snprintf(msg, sizeof msg, "已加入下载队列");
            else
                snprintf(msg, sizeof msg, "无法保存下载任务");
        }
        strbuf_t sb;
        sb_init(&sb);
        sb_append(&sb, "{");
        jbool(&sb, "ok", ok);
        jstr(&sb, "msg", msg);
        jkey(&sb, "generation");
        sb_printf(&sb, "%u", generation);
        jstr(&sb, "key", d ? d->key : "");
        sb_append(&sb, "}");
        reply_json(fd, sb.data ? sb.data : "{}");
        sb_free(&sb);
        return;
    }

    if (!strcmp(path, "/driver_cancel")) {
        bool canceled = driver_cancel();
        reply_text(fd, 200, "text/plain; charset=utf-8",
                   canceled ? "已取消待下载任务" : "未能取消，请重试");
        return;
    }

    if (!strcmp(path, "/ota_online")) {
        reply_json(fd, "{\"ok\":false,\"msg\":\"OpenWrt 版本请通过系统 "
                       "sysupgrade 或 LuCI 升级固件\"}");
        return;
    }
    if (!strcmp(path, "/update")) {
        reply_text(fd, 200, "text/plain; charset=utf-8",
                   "OpenWrt 版本请通过系统 sysupgrade 或 LuCI 升级固件");
        return;
    }
    if (!strcmp(path, "/scan")) {
        reply_text(fd, 200, "application/json; charset=utf-8", "[]");
        return;
    }
    if (!strcmp(path, "/wifi")) {
        reply_text(fd, 200, "text/plain; charset=utf-8",
                   "OpenWrt 版本请在系统网络设置中修改网络");
        return;
    }

    reply_text(fd, 404, "text/plain; charset=utf-8", "not found");
}

static void route_request(int fd, const char *method, const char *path,
                          const char *print_key, const char *model_key,
                          char *body, size_t len)
{
    if (!strcmp(method, "GET")) {
        serve_static(fd, path);
        return;
    }
    if (!strcmp(method, "POST")) {
        handle_post(fd, path, print_key, model_key, body, len);
        return;
    }
    reply_text(fd, 404, "text/plain; charset=utf-8", "not found");
}

static void *conn_worker(void *arg)
{
    int fd = (int)(intptr_t)arg;
    struct timeval tv = {.tv_sec = 20, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);

    char *hdr = malloc(MAX_HEADER + 1);
    if (!hdr)
        goto done;
    size_t got = 0;
    bool have_headers = false;
    char *hend = NULL;
    while (got < MAX_HEADER) {
        ssize_t n = recv(fd, hdr + got, MAX_HEADER - got, 0);
        if (n <= 0)
            break;
        got += (size_t)n;
        hdr[got] = 0;
        hend = strstr(hdr, "\r\n\r\n");
        if (hend) {
            have_headers = true;
            break;
        }
    }
    if (!have_headers) {
        reply_text(fd, 400, "text/plain; charset=utf-8", "bad request");
        goto done;
    }

    char method[16] = "", path[512] = "", ver[16] = "";
    char *line_end = strstr(hdr, "\r\n");
    if (!line_end) {
        reply_text(fd, 400, "text/plain; charset=utf-8", "bad request");
        goto done;
    }
    *line_end = 0;
    if (sscanf(hdr, "%15s %511s %15s", method, path, ver) != 3) {
        reply_text(fd, 400, "text/plain; charset=utf-8", "bad request");
        goto done;
    }
    char *qmark = strchr(path, '?');
    if (qmark)
        *qmark = 0;

    char print_key[64] = "";
    char model_key[64] = "";
    long long content_length = 0;
    bool cl_seen = false;
    bool bad = false;
    char *p = line_end + 2;
    char *header_end = hend + 4;
    while (p < header_end - 2) {
        char *le = strstr(p, "\r\n");
        if (!le || le == p)
            break;
        *le = 0;
        char *colon = strchr(p, ':');
        if (colon) {
            *colon = 0;
            char *v = colon + 1;
            while (*v == ' ' || *v == '\t')
                v++;
            size_t vl = strlen(v);
            while (vl && (v[vl - 1] == ' ' || v[vl - 1] == '\t'))
                v[--vl] = 0;
            if (!strcasecmp(p, "Content-Length")) {
                char *endp = NULL;
                errno = 0;
                long long cl = strtoll(v, &endp, 10);
                if (errno || endp == v || *endp || cl < 0) {
                    bad = true;
                } else {
                    content_length = cl;
                    cl_seen = true;
                }
            } else if (!strcasecmp(p, "X-Print-Key")) {
                snprintf(print_key, sizeof print_key, "%s", v);
            } else if (!strcasecmp(p, "X-Print-Model")) {
                snprintf(model_key, sizeof model_key, "%s", v);
            }
        }
        p = le + 2;
    }
    if (bad || content_length > MAX_BODY) {
        reply_text(fd, content_length > MAX_BODY ? 413 : 400,
                   "text/plain; charset=utf-8", "bad request");
        goto done;
    }
    (void)cl_seen;

    size_t header_len = (size_t)(header_end - hdr);
    size_t body_have = got - header_len;
    char *body = NULL;
    if (content_length > 0) {
        body = malloc((size_t)content_length + 1);
        if (!body) {
            reply_text(fd, 500, "text/plain; charset=utf-8", "memory");
            goto done;
        }
        size_t copy = body_have;
        if (copy > (size_t)content_length)
            copy = (size_t)content_length;
        if (copy)
            memcpy(body, header_end, copy);
        size_t have = copy;
        while (have < (size_t)content_length) {
            ssize_t n = recv(fd, body + have, (size_t)content_length - have, 0);
            if (n <= 0) {
                free(body);
                body = NULL;
                goto done;
            }
            have += (size_t)n;
        }
        body[content_length] = 0;
    } else {
        body = malloc(1);
        if (body)
            body[0] = 0;
    }

    route_request(fd, method, path, print_key, model_key, body,
                  (size_t)content_length);
    free(body);
done:
    free(hdr);
    close(fd);
    return NULL;
}

static void *accept_worker(void *arg)
{
    (void)arg;
    for (;;) {
        int sock = accept(listen_fd, NULL, NULL);
        if (sock < 0) {
            if (errno == EINTR)
                continue;
            usleep(50000);
            continue;
        }
        pthread_t tid;
        if (pthread_create(&tid, NULL, conn_worker,
                           (void *)(intptr_t)sock) == 0) {
            pthread_detach(tid);
        } else {
            close(sock);
        }
    }
    return NULL;
}

bool http_start(void)
{
    start_ms = pb_monotonic_ms();
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        LOGE("HTTP 套接字创建失败: %s", strerror(errno));
        return false;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)g_cfg.http_port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(fd, 16) != 0) {
        LOGE("HTTP 监听 %d 失败: %s", g_cfg.http_port, strerror(errno));
        close(fd);
        return false;
    }
    listen_fd = fd;
    pthread_t tid;
    if (pthread_create(&tid, NULL, accept_worker, NULL) != 0) {
        LOGE("无法创建 HTTP 监听线程");
        close(fd);
        listen_fd = -1;
        return false;
    }
    pthread_detach(tid);
    LOGI("网页服务已监听 0.0.0.0:%d", g_cfg.http_port);
    return true;
}
