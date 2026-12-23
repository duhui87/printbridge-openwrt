#include "pb_common.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

void pb_log(const char *level, const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    char tbuf[32];
    strftime(tbuf, sizeof tbuf, "%Y-%m-%d %H:%M:%S", &tm);

    pthread_mutex_lock(&log_lock);
    fprintf(stderr, "%s [%s] %s\n", tbuf, level, msg);
    fflush(stderr);
    pthread_mutex_unlock(&log_lock);
}

int64_t pb_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

int64_t pb_now_ms(void) { return pb_now_us() / 1000; }

int64_t pb_monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

char *pb_read_file(const char *path, size_t *len_out, size_t max_len)
{
    if (len_out)
        *len_out = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (size_t)st.st_size > max_len) {
        close(fd);
        return NULL;
    }
    size_t size = (size_t)st.st_size;
    char *buf = malloc(size + 1);
    if (!buf) {
        close(fd);
        return NULL;
    }
    size_t got = 0;
    while (got < size) {
        ssize_t n = read(fd, buf + got, size - got);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return NULL;
        }
        if (n == 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    buf[got] = 0;
    if (len_out)
        *len_out = got;
    return buf;
}

int pb_write_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

bool pb_write_file_atomic(const char *path, const void *data, size_t len)
{
    char tmp[512];
    int n = snprintf(tmp, sizeof tmp, "%s.tmp.XXXXXX", path);
    if (n <= 0 || (size_t)n >= sizeof tmp)
        return false;
    int fd = mkstemp(tmp);
    if (fd < 0)
        return false;
    bool ok = pb_write_all(fd, data, len) == 0;
    if (ok && fsync(fd) != 0)
        ok = false;
    if (close(fd) != 0)
        ok = false;
    if (ok && rename(tmp, path) != 0)
        ok = false;
    if (!ok)
        unlink(tmp);
    return ok;
}

bool pb_file_exists(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0;
}

int pb_parse_int(const char *s, int def)
{
    if (!s || !*s)
        return def;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || *end)
        return def;
    return (int)v;
}

int pb_primary_ip(char *ip, size_t ip_cap, char *ifname, size_t if_cap)
{
    if (ip && ip_cap)
        ip[0] = 0;
    if (ifname && if_cap)
        ifname[0] = 0;

    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) != 0)
        return -1;

    char best_ip[INET_ADDRSTRLEN] = "";
    char best_name[IFNAMSIZ] = "";
    int best_score = -1;

    for (struct ifaddrs *ifa = ifs; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (!(ifa->ifa_flags & IFF_UP))
            continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
        if (sin->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
            continue;
        int score = 0;
        if (!(ifa->ifa_flags & IFF_LOOPBACK))
            score += 10;
        if (strcmp(ifa->ifa_name, "br-lan") == 0)
            score += 50;
        else if (strncmp(ifa->ifa_name, "br-", 3) == 0)
            score += 30;
        else if (strncmp(ifa->ifa_name, "eth", 3) == 0 ||
                 strncmp(ifa->ifa_name, "lan", 3) == 0)
            score += 20;
        if (score > best_score) {
            best_score = score;
            inet_ntop(AF_INET, &sin->sin_addr, best_ip, sizeof best_ip);
            snprintf(best_name, sizeof best_name, "%s", ifa->ifa_name);
        }
    }
    freeifaddrs(ifs);
    if (best_score < 0)
        return -1;
    if (ip && ip_cap)
        snprintf(ip, ip_cap, "%s", best_ip);
    if (ifname && if_cap)
        snprintf(ifname, if_cap, "%s", best_name);
    return 0;
}

static char pb_uuid_buf[64];

static void make_uuid(void)
{
    char ifname[IFNAMSIZ] = "";
    char ip[INET_ADDRSTRLEN] = "";
    pb_primary_ip(ip, sizeof ip, ifname, sizeof ifname);
    unsigned char mac[6] = {0};
    char path[128];
    if (ifname[0]) {
        snprintf(path, sizeof path, "/sys/class/net/%s/address", ifname);
        /* sysfs reports st_size=4096 for these pseudo-files, so read directly. */
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            char buf[64];
            ssize_t n = read(fd, buf, sizeof buf - 1);
            close(fd);
            if (n > 0) {
                buf[n] = 0;
                unsigned a, b, c, d, e, f;
                if (sscanf(buf, "%x:%x:%x:%x:%x:%x", &a, &b, &c, &d, &e, &f) == 6) {
                    mac[0] = (unsigned char)a;
                    mac[1] = (unsigned char)b;
                    mac[2] = (unsigned char)c;
                    mac[3] = (unsigned char)d;
                    mac[4] = (unsigned char)e;
                    mac[5] = (unsigned char)f;
                }
            }
        }
    }
    snprintf(pb_uuid_buf, sizeof pb_uuid_buf,
             "urn:uuid:6ed33d32-03bb-4a43-84ac-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

const char *pb_uuid(void)
{
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, make_uuid);
    return pb_uuid_buf;
}

void sb_init(strbuf_t *sb)
{
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

void sb_free(strbuf_t *sb)
{
    free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

static bool sb_reserve(strbuf_t *sb, size_t extra)
{
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap)
        return true;
    size_t cap = sb->cap ? sb->cap * 2 : 512;
    while (cap < need)
        cap *= 2;
    char *p = realloc(sb->data, cap);
    if (!p)
        return false;
    sb->data = p;
    sb->cap = cap;
    return true;
}

bool sb_appendn(strbuf_t *sb, const char *s, size_t n)
{
    if (!sb_reserve(sb, n))
        return false;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = 0;
    return true;
}

bool sb_append(strbuf_t *sb, const char *s)
{
    return sb_appendn(sb, s, strlen(s));
}

bool sb_printf(strbuf_t *sb, const char *fmt, ...)
{
    va_list ap, aq;
    va_start(ap, fmt);
    va_copy(aq, ap);
    int n = vsnprintf(NULL, 0, fmt, aq);
    va_end(aq);
    if (n < 0) {
        va_end(ap);
        return false;
    }
    if (!sb_reserve(sb, (size_t)n)) {
        va_end(ap);
        return false;
    }
    vsnprintf(sb->data + sb->len, sb->cap - sb->len, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
    return true;
}

bool sb_append_json_string(strbuf_t *sb, const char *s)
{
    if (!sb_append(sb, "\""))
        return false;
    if (!s)
        s = "";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"':
            if (!sb_append(sb, "\\\""))
                return false;
            break;
        case '\\':
            if (!sb_append(sb, "\\\\"))
                return false;
            break;
        case '\n':
            if (!sb_append(sb, "\\n"))
                return false;
            break;
        case '\r':
            if (!sb_append(sb, "\\r"))
                return false;
            break;
        case '\t':
            if (!sb_append(sb, "\\t"))
                return false;
            break;
        default:
            if (*p < 0x20) {
                if (!sb_printf(sb, "\\u%04x", *p))
                    return false;
            } else if (!sb_appendn(sb, (const char *)p, 1)) {
                return false;
            }
        }
    }
    return sb_append(sb, "\"");
}

void pb_hex(const uint8_t *in, size_t n, char *out)
{
    static const char h[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        out[i * 2] = h[in[i] >> 4];
        out[i * 2 + 1] = h[in[i] & 15];
    }
    out[n * 2] = 0;
}
