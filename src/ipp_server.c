// Driverless IPP endpoint (port 631 by default) for a trusted LAN.
// Adapted from the original ESP32 main/ipp.c, using POSIX sockets/pthreads
// and the ported printer queue.
#include "ipp_server.h"
#include "config.h"
#include "pb_common.h"
#include "printer.h"

#include <arpa/inet.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define A4 "iso_a4_210x297mm"
#define IPP_SYNC_TIMEOUT_MS 120000

typedef uint8_t U;
extern int raster(void *, int (*)(void *, U *, int), bool (*)(U *, size_t));

static char uuid[48] = "urn:uuid:6ed33d32-03bb-4a43-84ac-000000000000";
static pthread_mutex_t ipp_mutex = PTHREAD_MUTEX_INITIALIZER;
static int jid, js, created, done_at;
static bool busy;
static int listen_fd = -1;
static int last_net_ms, last_convert_ms, last_usb_ms;

static int now(void)
{
    return (int)(pb_monotonic_ms() / 1000);
}

static bool ready(void)
{
    int s = printer_status();
    return s == PRINTER_READY || s == PRINTER_SENT;
}

static bool emit(U *p, size_t n)
{
    int64_t t0 = pb_monotonic_ms();
    bool ok = printer_submit_sync(p, n, IPP_SYNC_TIMEOUT_MS);
    if (ok)
        last_usb_ms = (int)(pb_monotonic_ms() - t0);
    return ok;
}

typedef struct {
    int fd, at, end, len, used;
    bool chunk, first, eof, reuse;
    U in[4096], out[6144];
    int pos, op, id, copies;
    char uri[96], web[80], fmt[80], media[80], sides[64], compression[32];
} Conn;

static bool sendall(int fd, const void *buf, int n)
{
    const U *p = buf;
    while (n > 0) {
        ssize_t k = send(fd, p, (size_t)n, 0);
        if (k < 1)
            return false;
        p += k;
        n -= (int)k;
    }
    return true;
}

static bool take(Conn *c, void *buf, int n)
{
    U *p = buf;
    while (n > 0) {
        if (c->at == c->end) {
            c->at = 0;
            ssize_t r = recv(c->fd, c->in, sizeof c->in, 0);
            if (r <= 0)
                return false;
            c->end = (int)r;
        }
        int k = c->end - c->at;
        if (k > n)
            k = n;
        memcpy(p, c->in + c->at, (size_t)k);
        p += k;
        c->at += k;
        n -= k;
    }
    return true;
}

static bool getline_http(Conn *c, char *s, int cap)
{
    for (int i = 0; i < cap - 1; i++) {
        if (!take(c, s + i, 1))
            return false;
        if (!s[i])
            return false;
        if (s[i] == '\n') {
            s[i > 0 && s[i - 1] == '\r' ? i - 1 : i] = 0;
            return true;
        }
    }
    return false;
}

static int body(void *arg, U *p, int n)
{
    Conn *c = arg;
    int left = n;
    while (left) {
        if (!c->len && c->chunk && !c->eof) {
            char line[128], *end;
            if (!c->first &&
                (!getline_http(c, line, sizeof line) || *line))
                return -1;
            c->first = false;
            if (!getline_http(c, line, sizeof line))
                return -1;
            unsigned long z = strtoul(line, &end, 16);
            if (end == line || (*end && *end != ';') || z > 134217728UL)
                return -1;
            c->len = (int)z;
            if (!z) {
                c->eof = true;
                if (!getline_http(c, line, sizeof line) || *line)
                    return -1;
            }
        }
        if (!c->len)
            return left == n ? 0 : -1;
        int k = c->len < left ? c->len : left;
        if ((c->used += k) > 134217728 || !take(c, p, k))
            return -1;
        left -= k;
        c->len -= k;
        p += k;
    }
    return 1;
}

static int number(U *p)
{
    return (int)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
                 (uint32_t)p[2] << 8 | p[3]);
}

static bool parse(Conn *c)
{
    char key[256];
    U val[1025], b[2];
    int group = 0;
    while (c->used < 65536) {
        if (body(c, b, 1) != 1)
            return false;
        int tag = b[0];
        if (tag == 3)
            return group != 0;
        if (tag < 16) {
            group = tag;
            continue;
        }
        if (body(c, b, 2) != 1)
            return false;
        int n = b[0] * 256 + b[1];
        if (n > 255 || body(c, (U *)key, n) != 1)
            return false;
        key[n] = 0;
        if (body(c, b, 2) != 1)
            return false;
        n = b[0] * 256 + b[1];
        if (n > 1024 || body(c, val, n) != 1)
            return false;
        val[n] = 0;
        if (!strcmp(key, "job-id") && n == 4)
            c->id = number(val);
        if (!strcmp(key, "job-uri")) {
            char *s = strrchr((char *)val, '/');
            if (s)
                c->id = atoi(s + 1);
        }
        if (!strcmp(key, "copies") && n == 4)
            c->copies = number(val);
#define FIELD(k, f)                                                     \
    if (!strcmp(key, k)) {                                              \
        if (n >= (int)sizeof(c->f))                                     \
            return false;                                               \
        memcpy(c->f, val, (size_t)n + 1);                               \
    }
        FIELD("document-format", fmt)
        FIELD("sides", sides)
        FIELD("compression", compression)
        FIELD("media", media)
#undef FIELD
    }
    return false;
}

static void add(Conn *c, int tag, const char *name, const void *data, int n)
{
    int l = (int)strlen(name);
    if (c->pos + 6 + l + n > (int)sizeof c->out) {
        c->pos = (int)sizeof c->out;
        return;
    }
    U *p = c->out + c->pos;
    *p++ = (U)tag;
    *p++ = (U)(l >> 8);
    *p++ = (U)l;
    memcpy(p, name, (size_t)l);
    p += l;
    *p++ = (U)(n >> 8);
    *p++ = (U)n;
    memcpy(p, data, (size_t)n);
    c->pos += 5 + l + n;
}

static void num(Conn *c, int t, const char *k, int v)
{
    U b[] = {(U)(v >> 24), (U)(v >> 16), (U)(v >> 8), (U)v};
    add(c, t, k, b, 4);
}

static void str(Conn *c, int t, const char *k, const char *s)
{
    add(c, t, k, s, (int)strlen(s));
}

#define S(t, k, v) str(c, t, k, v)
#define K(k, v) S(0x44, k, v)
#define I(k, v) num(c, 0x21, k, v)
#define E(k, v) num(c, 0x23, k, v)
#define B(k, v) add(c, 0x22, k, (U[]){(U)(!!(v))}, 1)
#define MEMBER(v) S(0x4a, "", v)

static void sizecol(Conn *c, const char *k, bool full)
{
    S(0x34, k, "");
    if (full) {
        MEMBER("media-size");
        S(0x34, "", "");
    }
    MEMBER("x-dimension");
    I("", 21000);
    MEMBER("y-dimension");
    I("", 29700);
    S(0x37, "", "");
    if (full) {
        MEMBER("media-bottom-margin");
        I("", 500);
        MEMBER("media-left-margin");
        I("", 500);
        MEMBER("media-right-margin");
        I("", 500);
        MEMBER("media-top-margin");
        I("", 500);
        S(0x37, "", "");
    }
}

static void attrs(Conn *c)
{
    c->out[c->pos++] = 4;
    S(0x45, "printer-uri-supported", c->uri);
    S(0x45, "printer-more-info", c->web);
    S(0x45, "printer-uuid", uuid);
    K("uri-authentication-supported", "none");
    K("uri-security-supported", "none");
    S(0x42, "printer-name", printer_name());
    S(0x41, "printer-info", printer_name());
    S(0x41, "printer-make-and-model", printer_name());
    S(0x41, "printer-location", "OpenWrt LAN");
    K("ipp-versions-supported", "1.1");
    K("", "2.0");
    int ops[] = {2, 4, 5, 6, 8, 9, 10, 11};
    for (int i = 0; i < 8; i++)
        E(i ? "" : "operations-supported", ops[i]);
    S(0x47, "charset-configured", "utf-8");
    S(0x47, "charset-supported", "utf-8");
    S(0x48, "natural-language-configured", "en");
    S(0x48, "generated-natural-language-supported", "en");
    bool active = busy || printer_status() == PRINTER_PRINT;
    E("printer-state", active ? 4 : ready() ? 3 : 5);
    K("printer-state-reasons", active || ready() ? "none" : "offline-report");
    B("printer-is-accepting-jobs", ready() || active);
    I("printer-up-time", now());
    I("printer-config-change-time", 1);
    I("printer-state-change-time", done_at);
    I("queued-job-count", active);
    B("color-supported", 0);
    B("multiple-document-jobs-supported", 0);
    I("multiple-operation-time-out", 120);
    K("multiple-operation-time-out-action", "abort-job");
    S(0x49, "document-format-default", "application/octet-stream");
    S(0x49, "document-format-supported", "image/urf");
    S(0x49, "", "image/pwg-raster");
    S(0x49, "", "application/octet-stream");
    K("compression-supported", "none");
    K("urf-supported", "W8");
    K("", "RS300");
    K("", "DM1");
    K("", "IS1");
    K("", "OB9");
    K("pwg-raster-document-type-supported", "sgray_8");
    K("", "black_1");
    K("pwg-raster-document-sheet-back", "normal");
    U dpi[] = {0, 0, 1, 44, 0, 0, 1, 44, 3};
    add(c, 0x32, "pwg-raster-document-resolution-supported", dpi, 9);
    add(c, 0x32, "printer-resolution-supported", dpi, 9);
    add(c, 0x32, "printer-resolution-default", dpi, 9);
    K("sides-supported", "one-sided");
    K("sides-default", "one-sided");
    K("print-color-mode-supported", "monochrome");
    K("print-color-mode-default", "monochrome");
    E("print-quality-supported", 4);
    E("print-quality-default", 4);
    I("copies-default", 1);
    add(c, 0x33, "copies-supported", "\0\0\0\1\0\0\0\1", 8);
    E("finishings-default", 3);
    E("finishings-supported", 3);
    E("orientation-requested-supported", 3);
    E("orientation-requested-default", 3);
    K("media-supported", A4);
    K("media-ready", A4);
    K("media-default", A4);
    K("media-col-supported", "media-size");
    K("", "media-left-margin");
    K("", "media-top-margin");
    K("", "media-right-margin");
    K("", "media-bottom-margin");
    I("media-left-margin-supported", 500);
    I("media-top-margin-supported", 500);
    I("media-right-margin-supported", 500);
    I("media-bottom-margin-supported", 500);
    sizecol(c, "media-size-supported", false);
    sizecol(c, "media-col-default", true);
    sizecol(c, "media-col-ready", true);
    sizecol(c, "media-col-database", true);
    K("job-creation-attributes-supported", "job-name");
    K("", "media");
    K("", "media-col");
    K("", "print-color-mode");
    K("", "copies");
    K("", "sides");
    K("", "printer-resolution");
    K("", "print-quality");
    K("job-sheets-default", "none");
    K("job-sheets-supported", "none");
    K("which-jobs-supported", "not-completed");
    K("", "completed");
    K("", "all");
}

static void job(Conn *c)
{
    char uri[128];
    snprintf(uri, sizeof uri, "%s/%d", c->uri, jid);
    c->out[c->pos++] = 2;
    S(0x45, "job-uri", uri);
    I("job-id", jid);
    E("job-state", js);
    K("job-state-reasons",
      js == 9 ? "job-completed-successfully"
              : js == 8 ? "aborted-by-system"
                        : js == 7 ? "job-canceled-by-user"
                                  : js == 3 ? "job-data-insufficient"
                                            : "job-printing");
    S(0x45, "job-printer-uri", c->uri);
    S(0x42, "job-name", "LAN print");
    S(0x42, "job-originating-user-name", "guest");
    I("time-at-creation", created);
    I("job-printer-up-time", now());
    if (js >= 7)
        I("time-at-completed", done_at);
}

/* Called with ipp_mutex held; releases it while rasterizing, then reacquires. */
static int handle(Conn *c)
{
    int op = c->op;
    if (js == 3 && now() - created > 120) {
        js = 8;
        done_at = now();
        busy = false;
    }
    if (op == 11) {
        attrs(c);
        return 0;
    }
    if (op == 10) {
        if (busy)
            job(c);
        return 0;
    }
    if (op == 8 || op == 9 || op == 6) {
        if (!jid || c->id != jid)
            return 0x406;
        if (op == 9) {
            job(c);
            return 0;
        }
        if (op == 8) {
            if (js > 5)
                return 0x404;
            if (js == 3)
                busy = false;
            js = 7;
            done_at = now();
            return 0;
        }
        if (js != 3)
            return 0x404;
    } else if (op != 2 && op != 4 && op != 5) {
        return 0x501;
    }
    if (*c->fmt && strcmp(c->fmt, "application/octet-stream") &&
        strcmp(c->fmt, "image/urf") && strcmp(c->fmt, "image/pwg-raster"))
        return 0x40a;
    if (*c->compression && strcmp(c->compression, "none"))
        return 0x40f;
    if (c->copies != 1 || (*c->sides && strcmp(c->sides, "one-sided")) ||
        (*c->media && strcasecmp(c->media, "A4") && strcmp(c->media, A4)))
        return 0x40b;
    if (op == 4)
        return 0;
    if ((busy && op != 6) || !ready())
        return 0x507;
    if (op != 6) {
        jid++;
        created = now();
        busy = true;
    }
    if (op == 5) {
        js = 3;
        job(c);
        return 0;
    }
    js = 5;
    int64_t t0 = pb_monotonic_ms();
    pthread_mutex_unlock(&ipp_mutex);
    int result = raster(c, body, emit);
    pthread_mutex_lock(&ipp_mutex);
    if (result > 0) {
        int total = (int)(pb_monotonic_ms() - t0);
        int conv = total - (last_usb_ms > 0 ? last_usb_ms : 0);
        if (conv < 0)
            conv = 0;
        last_convert_ms = conv;
        last_net_ms = 0;
    }
    if (js != 7)
        js = result > 0 ? 9 : 8;
    done_at = now();
    busy = false;
    job(c);
    return js == 7 ? 0x508
                   : result < 0 ? (result == -1 ? 0x411 : 0x504) : 0;
}

static void serve(Conn *c, bool again)
{
    char s[1024];
    if (!getline_http(c, s, sizeof s) ||
        (strncmp(s, "POST /ipp/print ", 16) && strncmp(s, "POST / ", 7)))
        return;
    if (!strstr(s, " HTTP/1.1"))
        again = false;
    bool expect = false, ipp = false;
    c->first = true;
    c->copies = 1;
    for (int i = 0;; i++) {
        if (i > 80 || !getline_http(c, s, sizeof s))
            return;
        if (!*s)
            break;
        char *v = strchr(s, ':');
        if (!v)
            return;
        *v++ = 0;
        while (*v == ' ' || *v == '\t')
            v++;
        if (!strcasecmp(s, "Connection") && strcasecmp(v, "keep-alive"))
            again = false;
        if (!strcasecmp(s, "Content-Length")) {
            unsigned long l = strtoul(v, NULL, 10);
            if (l > 134217728UL)
                return;
            c->len = (int)l;
        }
        if (!strcasecmp(s, "Transfer-Encoding") && !strcasecmp(v, "chunked"))
            c->chunk = true;
        if (!strcasecmp(s, "Expect") && !strcasecmp(v, "100-continue"))
            expect = true;
        if (!strcasecmp(s, "Content-Type") &&
            !strncasecmp(v, "application/ipp", 15))
            ipp = true;
    }
    if (!ipp || (c->chunk && c->len))
        return;
    if (expect && !sendall(c->fd, "HTTP/1.1 100 Continue\r\n\r\n", 25))
        return;
    if (body(c, c->out, 8) != 1)
        return;
    c->op = 256 * c->out[2] + c->out[3];
    c->pos = 8;
    c->out[c->pos++] = 1;
    S(0x47, "attributes-charset", "utf-8");
    S(0x48, "attributes-natural-language", "en");
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    socklen_t len = sizeof sa;
    getsockname(c->fd, (struct sockaddr *)&sa, &len);
    char ip[32];
    inet_ntop(AF_INET, &sa.sin_addr, ip, sizeof ip);
    snprintf(c->uri, sizeof c->uri, "ipp://%s:%d/ipp/print", ip, g_cfg.ipp_port);
    snprintf(c->web, sizeof c->web, "http://%s/", ip);
    int rc = 0x400;
    if (parse(c)) {
        if (pthread_mutex_trylock(&ipp_mutex) != 0)
            rc = 0x507;
        else {
            rc = handle(c);
            pthread_mutex_unlock(&ipp_mutex);
        }
    }
    if (c->pos >= (int)sizeof c->out)
        return;
    c->out[2] = (U)(rc >> 8);
    c->out[3] = (U)rc;
    c->out[c->pos++] = 3;
    if (!rc && again && c->chunk && !c->eof && !c->len) {
        U extra;
        if (body(c, &extra, 1) != 0)
            again = false;
    }
    c->reuse = again && !rc && !c->len && (!c->chunk || c->eof) &&
               c->at == c->end && (c->op == 2 || c->op == 5 || c->op == 6);
    int n = snprintf(s, sizeof s,
                     "HTTP/1.1 200 OK\r\nContent-Type: application/ipp\r\n"
                     "Content-Length: %d\r\nConnection: %s\r\n\r\n",
                     c->pos, c->reuse ? "keep-alive" : "close");
    if (n <= 0 || n >= (int)sizeof s ||
        !sendall(c->fd, s, n) || !sendall(c->fd, c->out, c->pos)) {
        c->reuse = false;
        return;
    }
    if (rc && (c->len || (c->chunk && !c->eof))) {
        shutdown(c->fd, SHUT_WR);
        struct timeval tv = {.tv_sec = 0, .tv_usec = 200000};
        setsockopt(c->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        for (int i = 0; i < 32 && recv(c->fd, c->in, sizeof c->in, 0) > 0;
             i++) {
        }
    }
}

static void *conn_worker(void *arg)
{
    int sock = (int)(intptr_t)arg;
    struct timeval tv = {.tv_sec = 45, .tv_usec = 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    Conn *c = calloc(1, sizeof *c);
    if (c) {
        for (int requests = 0; requests < 4; requests++) {
            memset(c, 0, sizeof *c);
            c->fd = sock;
            serve(c, requests < 3);
            if (!c->reuse)
                break;
            fd_set ready_set;
            FD_ZERO(&ready_set);
            FD_SET(sock, &ready_set);
            struct timeval wait = {.tv_sec = 2, .tv_usec = 0};
            if (select(sock + 1, &ready_set, NULL, NULL, &wait) <= 0)
                break;
        }
        free(c);
    }
    close(sock);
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

bool ipp_init(void)
{
    snprintf(uuid, sizeof uuid, "%s", pb_uuid());
    return true;
}

bool ipp_start(void)
{
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)g_cfg.ipp_port);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(fd, 8) != 0) {
        LOGE("IPP 监听 %d 失败: %s", g_cfg.ipp_port, strerror(errno));
        close(fd);
        return false;
    }
    listen_fd = fd;
    pthread_t tid;
    if (pthread_create(&tid, NULL, accept_worker, NULL) != 0) {
        LOGE("无法创建 IPP 监听线程");
        close(fd);
        listen_fd = -1;
        return false;
    }
    pthread_detach(tid);
    LOGI("IPP 服务已监听 0.0.0.0:%d (/ipp/print)", g_cfg.ipp_port);
    return true;
}

void ipp_metrics(int out[4])
{
    pthread_mutex_lock(&ipp_mutex);
    int s = printer_status();
    out[0] = last_net_ms;
    out[1] = last_convert_ms;
    out[2] = last_usb_ms;
    out[3] = (busy || s == PRINTER_PRINT || s == PRINTER_START) ? 1 : 0;
    pthread_mutex_unlock(&ipp_mutex);
}

bool ipp_active(void)
{
    return busy || printer_status() == PRINTER_PRINT;
}
