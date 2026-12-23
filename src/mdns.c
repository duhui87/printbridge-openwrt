// Minimal mDNS responder advertising the IPP service on the LAN.
// Answers PTR/SRV/TXT/A queries for _ipp._tcp.local and subtypes, and sends
// periodic unsolicited announcements. No external mDNS daemon is required.
#include "mdns.h"
#include "config.h"
#include "pb_common.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#define MDNS_ADDR "224.0.0.251"
#define MDNS_PORT 5353
#define DNS_TTL 120
#define ANN_INTERVAL 60

enum {
    TYPE_A = 1,
    TYPE_PTR = 12,
    TYPE_TXT = 16,
    TYPE_SRV = 33,
    TYPE_ANY = 255
};

typedef struct {
    uint8_t b[1500];
    size_t n;
    bool overflow;
} dbuf_t;

static int sock_fd = -1;
static char host_fqdn[128];
static char inst_name[96];
static char inst_fqdn[160];
static char ip_str[INET_ADDRSTRLEN];
static char uuid_str[64];

static void dput_u8(dbuf_t *d, uint8_t v)
{
    if (d->n + 1 > sizeof d->b) {
        d->overflow = true;
        return;
    }
    d->b[d->n++] = v;
}

static void dput_u16(dbuf_t *d, uint16_t v)
{
    dput_u8(d, (uint8_t)(v >> 8));
    dput_u8(d, (uint8_t)v);
}

static void dput_u32(dbuf_t *d, uint32_t v)
{
    dput_u16(d, (uint16_t)(v >> 16));
    dput_u16(d, (uint16_t)v);
}

static void dput_bytes(dbuf_t *d, const void *p, size_t n)
{
    if (d->overflow)
        return;
    if (d->n + n > sizeof d->b) {
        d->overflow = true;
        return;
    }
    memcpy(d->b + d->n, p, n);
    d->n += n;
}

static void dput_name(dbuf_t *d, const char *name)
{
    const char *p = name;
    while (*p) {
        const char *dot = strchr(p, '.');
        size_t len = dot ? (size_t)(dot - p) : strlen(p);
        if (len > 63)
            len = 63;
        if (len) {
            dput_u8(d, (uint8_t)len);
            dput_bytes(d, p, len);
        }
        if (!dot)
            break;
        p = dot + 1;
    }
    dput_u8(d, 0);
}

static size_t rr_begin(dbuf_t *d, const char *name, uint16_t type,
                       bool cache_flush)
{
    dput_name(d, name);
    dput_u16(d, type);
    /* mDNS unique records set the cache-flush bit in the class field. */
    dput_u16(d, cache_flush ? 0x8001 : 1);
    dput_u32(d, DNS_TTL);
    size_t lenpos = d->n;
    dput_u16(d, 0);
    return lenpos;
}

static void rr_end(dbuf_t *d, size_t lenpos)
{
    if (d->overflow)
        return;
    size_t rdlen = d->n - (lenpos + 2);
    d->b[lenpos] = (uint8_t)(rdlen >> 8);
    d->b[lenpos + 1] = (uint8_t)rdlen;
}

static uint16_t add_ptr(dbuf_t *d, const char *name, const char *target)
{
    size_t lp = rr_begin(d, name, TYPE_PTR, false);
    dput_name(d, target);
    rr_end(d, lp);
    return 1;
}

static uint16_t add_srv(dbuf_t *d, uint16_t port)
{
    size_t lp = rr_begin(d, inst_fqdn, TYPE_SRV, true);
    dput_u16(d, 0); /* priority */
    dput_u16(d, 0); /* weight */
    dput_u16(d, port);
    dput_name(d, host_fqdn);
    rr_end(d, lp);
    return 1;
}

static size_t txt_item(uint8_t *out, size_t cap, const char *s)
{
    size_t len = strlen(s);
    if (len > 255)
        len = 255;
    if (len + 1 > cap)
        return 0;
    out[0] = (uint8_t)len;
    memcpy(out + 1, s, len);
    return len + 1;
}

static uint16_t add_txt(dbuf_t *d)
{
    uint8_t txt[512];
    size_t tn = 0;
    char tmp[320];
    char name[96];
    snprintf(name, sizeof name, "%.70s", inst_name);
    const char *uuid = uuid_str;
    if (!strncmp(uuid, "urn:uuid:", 9))
        uuid += 9;

    struct {
        const char *k;
        const char *v;
    } items[] = {
        {"txtvers", "1"},
        {"qtotal", "1"},
        {"rp", "ipp/print"},
        {"ty", name},
        {"product", name},
        {"pdl", "image/urf,image/pwg-raster"},
        {"URF", "W8,RS300,DM1,IS1,OB9"},
        {"Color", "F"},
        {"Duplex", "F"},
        {"note", "OpenWrt LAN"},
    };
    for (size_t i = 0; i < sizeof items / sizeof items[0]; i++) {
        snprintf(tmp, sizeof tmp, "%s=%s", items[i].k, items[i].v);
        tn += txt_item(txt + tn, sizeof txt - tn, tmp);
    }
    snprintf(tmp, sizeof tmp, "UUID=%s", uuid);
    tn += txt_item(txt + tn, sizeof txt - tn, tmp);

    size_t lp = rr_begin(d, inst_fqdn, TYPE_TXT, true);
    dput_bytes(d, txt, tn);
    rr_end(d, lp);
    return 1;
}

static uint16_t add_a(dbuf_t *d)
{
    struct in_addr a;
    if (inet_pton(AF_INET, ip_str, &a) != 1)
        return 0;
    size_t lp = rr_begin(d, host_fqdn, TYPE_A, true);
    dput_bytes(d, &a.s_addr, 4);
    rr_end(d, lp);
    return 1;
}

static bool read_name(const uint8_t *p, size_t len, size_t *off,
                      char *out, size_t cap)
{
    size_t o = *off;
    size_t w = 0;
    int jumps = 0;
    bool jumped = false;
    size_t end_off = o;
    while (o < len && jumps++ < 32) {
        uint8_t c = p[o];
        if (c == 0) {
            if (!jumped)
                end_off = o + 1;
            break;
        }
        if ((c & 0xc0) == 0xc0) {
            if (o + 2 > len)
                return false;
            if (!jumped)
                end_off = o + 2;
            o = ((size_t)(c & 0x3f) << 8) | p[o + 1];
            jumped = true;
            continue;
        }
        if (c & 0xc0)
            return false;
        if (o + 1 + c > len)
            return false;
        if (w && w + 1 < cap)
            out[w++] = '.';
        for (size_t i = 0; i < c && w + 1 < cap; i++) {
            char ch = (char)p[o + 1 + i];
            out[w++] = (char)tolower((unsigned char)ch);
        }
        o += 1 + c;
    }
    if (cap == 0)
        return false;
    out[w < cap ? w : cap - 1] = 0;
    *off = end_off ? end_off : o;
    return true;
}

static void patch_counts(dbuf_t *d, uint16_t ancount, uint16_t arcount)
{
    d->b[6] = (uint8_t)(ancount >> 8);
    d->b[7] = (uint8_t)ancount;
    d->b[10] = (uint8_t)(arcount >> 8);
    d->b[11] = (uint8_t)arcount;
}

static size_t build_answer(uint8_t *out, size_t cap, uint16_t id,
                           const char *qname, uint16_t qtype, uint16_t qclass,
                           bool include_question)
{
    dbuf_t d;
    memset(&d, 0, sizeof d);
    dput_u16(&d, id);
    dput_u16(&d, 0x8400); /* QR + AA */
    dput_u16(&d, include_question ? 1 : 0);
    dput_u16(&d, 0); /* answers patched below */
    dput_u16(&d, 0); /* authority */
    dput_u16(&d, 0); /* additional patched below */
    if (include_question) {
        dput_name(&d, qname);
        dput_u16(&d, qtype);
        dput_u16(&d, qclass & 0x7fff);
    }

    uint16_t answers = 0;
    uint16_t additional = 0;
    bool is_any = qtype == TYPE_ANY;
    bool is_ptr = qtype == TYPE_PTR || is_any;

    const char *svc = NULL;
    if (!strcasecmp(qname, "_ipp._tcp.local"))
        svc = "_ipp._tcp.local";
    else if (!strcasecmp(qname, "_universal._sub._ipp._tcp.local"))
        svc = "_universal._sub._ipp._tcp.local";
    else if (!strcasecmp(qname, "_print._sub._ipp._tcp.local"))
        svc = "_print._sub._ipp._tcp.local";

    if (qname[0] && svc && is_ptr) {
        answers += add_ptr(&d, svc, inst_fqdn);
        additional += add_srv(&d, (uint16_t)g_cfg.ipp_port);
        additional += add_txt(&d);
        additional += add_a(&d);
    } else if (qname[0] && !strcasecmp(qname, "_services._dns-sd._udp.local") &&
               is_ptr) {
        answers += add_ptr(&d, "_services._dns-sd._udp.local", "_ipp._tcp.local");
    } else if (qname[0] && !strcasecmp(qname, inst_fqdn)) {
        if (!qtype || qtype == TYPE_SRV || is_any)
            answers += add_srv(&d, (uint16_t)g_cfg.ipp_port);
        if (!qtype || qtype == TYPE_TXT || is_any)
            answers += add_txt(&d);
        if (qtype == TYPE_SRV || is_any)
            additional += add_a(&d);
    } else if (qname[0] && !strcasecmp(qname, host_fqdn)) {
        if (!qtype || qtype == TYPE_A || is_any)
            answers += add_a(&d);
    }

    if (d.overflow || !answers || d.n > cap)
        return 0;
    patch_counts(&d, answers, additional);
    memcpy(out, d.b, d.n);
    return d.n;
}

static size_t build_announce(uint8_t *out, size_t cap)
{
    dbuf_t d;
    memset(&d, 0, sizeof d);
    dput_u16(&d, 0);
    dput_u16(&d, 0x8400);
    dput_u16(&d, 0); /* QDCOUNT */
    dput_u16(&d, 0); /* ANCOUNT patched below */
    dput_u16(&d, 0);
    dput_u16(&d, 0);
    uint16_t answers = 0;
    answers += add_ptr(&d, "_ipp._tcp.local", inst_fqdn);
    answers += add_ptr(&d, "_universal._sub._ipp._tcp.local", inst_fqdn);
    answers += add_ptr(&d, "_print._sub._ipp._tcp.local", inst_fqdn);
    answers += add_srv(&d, (uint16_t)g_cfg.ipp_port);
    answers += add_txt(&d);
    answers += add_a(&d);
    if (d.overflow || d.n > cap)
        return 0;
    patch_counts(&d, answers, 0);
    memcpy(out, d.b, d.n);
    return d.n;
}

static void send_multicast(const uint8_t *buf, size_t len)
{
    if (!buf || !len)
        return;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof dst);
    dst.sin_family = AF_INET;
    dst.sin_port = htons(MDNS_PORT);
    inet_pton(AF_INET, MDNS_ADDR, &dst.sin_addr);
    sendto(sock_fd, buf, len, 0, (struct sockaddr *)&dst, sizeof dst);
}

static void announce(void)
{
    uint8_t out[1400];
    size_t n = build_announce(out, sizeof out);
    if (n)
        send_multicast(out, n);
}

static void handle_query(const uint8_t *pkt, size_t len,
                         const struct sockaddr_in *from)
{
    if (len < 12)
        return;
    uint16_t flags = (uint16_t)((pkt[2] << 8) | pkt[3]);
    if (flags & 0x8000) /* response, ignore */
        return;
    uint16_t qd = (uint16_t)((pkt[4] << 8) | pkt[5]);
    size_t off = 12;
    uint8_t out[1400];

    for (uint16_t qi = 0; qi < qd && qi < 16; qi++) {
        char qname[160] = {0};
        if (!read_name(pkt, len, &off, qname, sizeof qname))
            break;
        if (off + 4 > len)
            break;
        uint16_t qtype = (uint16_t)((pkt[off] << 8) | pkt[off + 1]);
        uint16_t qclass = (uint16_t)((pkt[off + 2] << 8) | pkt[off + 3]);
        off += 4;
        if ((qclass & 0x7fff) != 1)
            continue;

        bool legacy = ntohs(from->sin_port) != MDNS_PORT;
        bool unicast_asked = (qclass & 0x8000) != 0;
        bool unicast_reply = legacy || unicast_asked;
        uint16_t id = legacy ? (uint16_t)((pkt[0] << 8) | pkt[1]) : 0;

        size_t n = build_answer(out, sizeof out, id, qname, qtype, qclass,
                                legacy);
        if (!n)
            continue;
        if (unicast_reply) {
            sendto(sock_fd, out, n, 0, (const struct sockaddr *)from,
                   sizeof *from);
        } else {
            send_multicast(out, n);
        }
    }
}

static void *mdns_worker(void *arg)
{
    (void)arg;
    uint8_t buf[1500];
    int64_t start = pb_monotonic_ms();
    int64_t last = start;
    int burst = 0;
    for (;;) {
        int64_t now = pb_monotonic_ms();
        if (burst < 3) {
            if (now - start >= (int64_t)burst * 1000LL) {
                announce();
                last = now;
                burst++;
            }
        } else if (now - last >= ANN_INTERVAL * 1000LL) {
            announce();
            last = now;
        }

        struct pollfd pfd = {.fd = sock_fd, .events = POLLIN};
        int rc = poll(&pfd, 1, 200);
        if (rc > 0 && (pfd.revents & POLLIN)) {
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            ssize_t n = recvfrom(sock_fd, buf, sizeof buf, 0,
                                 (struct sockaddr *)&from, &fl);
            if (n > 0)
                handle_query(buf, (size_t)n, &from);
        }
    }
    return NULL;
}

bool mdns_start(void)
{
    char ip[INET_ADDRSTRLEN] = "";
    char ifname[IFNAMSIZ] = "";
    if (pb_primary_ip(ip, sizeof ip, ifname, sizeof ifname) != 0) {
        LOGW("mDNS 未启动：尚未获取局域网 IPv4 地址");
        return false;
    }
    snprintf(ip_str, sizeof ip_str, "%s", ip);
    snprintf(uuid_str, sizeof uuid_str, "%s", pb_uuid());

    char host[32];
    size_t hw = 0;
    for (const char *p = g_cfg.hostname; *p && hw + 1 < sizeof host; p++) {
        char c = (char)tolower((unsigned char)*p);
        if (isalnum((unsigned char)c) || c == '-')
            host[hw++] = c;
        else
            host[hw++] = '-';
    }
    host[hw] = 0;
    if (!host[0])
        snprintf(host, sizeof host, "printbridge");
    snprintf(host_fqdn, sizeof host_fqdn, "%s.local", host);

    snprintf(inst_name, sizeof inst_name, "%.60s",
             g_cfg.instance[0] ? g_cfg.instance : "PrintBridge USB Printer");
    snprintf(inst_fqdn, sizeof inst_fqdn, "%s._ipp._tcp.local", inst_name);

    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        LOGW("mDNS 套接字创建失败: %s", strerror(errno));
        return false;
    }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    int ttl = 255;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &one, sizeof one);

    /* On a router the default route is usually WAN; pin mDNS egress to the
       selected LAN interface so announcements and multicast replies do not
       leave through WAN instead of reaching LAN/Wi-Fi clients. */
    struct in_addr ifaddr;
    memset(&ifaddr, 0, sizeof ifaddr);
    inet_pton(AF_INET, ip, &ifaddr);
    if (setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ifaddr, sizeof ifaddr) != 0)
        LOGW("mDNS 设置组播出口接口失败: %s", strerror(errno));
#ifdef SO_BINDTODEVICE
    if (ifname[0] &&
        setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, ifname,
                   strlen(ifname) + 1) != 0)
        LOGW("mDNS 绑定接口 %s 失败: %s", ifname, strerror(errno));
#endif

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(MDNS_PORT);
    sa.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        LOGW("mDNS 绑定 5353 失败（可能已有 mDNS 服务）: %s", strerror(errno));
        close(fd);
        return false;
    }
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof mreq);
    inet_pton(AF_INET, MDNS_ADDR, &mreq.imr_multiaddr);
    mreq.imr_interface = ifaddr;
    if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof mreq) != 0) {
        LOGW("mDNS 在 %s 加入组播组失败: %s", ifname, strerror(errno));
        memset(&mreq.imr_interface, 0, sizeof mreq.imr_interface);
        if (setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                       sizeof mreq) != 0) {
            LOGW("mDNS 无法加入组播组: %s", strerror(errno));
            close(fd);
            return false;
        }
    }
    sock_fd = fd;
    pthread_t tid;
    if (pthread_create(&tid, NULL, mdns_worker, NULL) != 0) {
        LOGW("mDNS 线程创建失败");
        close(fd);
        sock_fd = -1;
        return false;
    }
    pthread_detach(tid);
    LOGI("mDNS 已发布 %s 端口 %d（%s，接口 %s）", inst_fqdn, g_cfg.ipp_port,
         ip, ifname);
    return true;
}
