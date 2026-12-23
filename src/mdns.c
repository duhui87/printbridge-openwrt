// Minimal mDNS responder advertising the IPP service on the LAN.
// Answers PTR/SRV/TXT/A queries for _ipp._tcp.local and subtypes, and sends
// periodic unsolicited announcements. No external mDNS daemon is required.
#include "mdns.h"
#include "config.h"
#include "pb_common.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define MDNS_ADDR "224.0.0.251"
#define MDNS_PORT 5353
#define DNS_TTL 120
#define ANN_INTERVAL 60
#define RESCAN_INTERVAL_MS 3000
#define ANN_BURST_COUNT 3
#define ANN_BURST_GAP_MS 1000
#define MDNS_MAX_IF 8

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

typedef struct {
    char name[IFNAMSIZ];
    unsigned int ifindex;
    struct in_addr addr;
    uint8_t mac[6];
    bool mac_valid;
    bool joined;
} mdns_if_t;

typedef struct {
    bool active;
    int count;
    char names[MDNS_MAX_IF][IFNAMSIZ];
} relay_info_t;

typedef struct {
    char name[IFNAMSIZ];
    unsigned int ifindex;
    struct in_addr addr;
    uint8_t mac[6];
    bool mac_valid;
} target_if_t;

static int sock_fd = -1;
static int raw_fd = -1;
static uint16_t raw_ip_id;
static char host_fqdn[128];
static char inst_name[96];
static char inst_fqdn[160];
static char ip_str[INET_ADDRSTRLEN];
static char uuid_str[64];
static char adv_ifname[IFNAMSIZ];
static struct in_addr adv_addr;
static bool relay_mode;
static struct sockaddr_in mdns_dst_addr;

/* Interfaces currently joined by the mDNS worker thread. */
static mdns_if_t active_ifs[MDNS_MAX_IF];
static int active_if_count;

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!cap)
        return;
    size_t n = src ? strlen(src) : 0;
    if (n >= cap)
        n = cap - 1;
    if (n)
        memcpy(dst, src, n);
    dst[n] = 0;
}

static const char *addr_to_str(const struct in_addr *a, char *buf, size_t cap)
{
    if (!inet_ntop(AF_INET, a, buf, (socklen_t)cap))
        copy_str(buf, cap, "?");
    return buf;
}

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

static const mdns_if_t *active_if_by_index(int ifindex)
{
    if (ifindex <= 0)
        return NULL;
    for (int i = 0; i < active_if_count; i++) {
        if ((int)active_ifs[i].ifindex == ifindex)
            return &active_ifs[i];
    }
    return NULL;
}

static bool send_pkt(const struct in_addr *src, unsigned int ifindex,
                     const void *buf, size_t len,
                     const struct sockaddr_in *dst)
{
    if (!buf || !len || sock_fd < 0)
        return false;
    struct iovec iov = {.iov_base = (void *)buf, .iov_len = len};
    struct msghdr msg;
    memset(&msg, 0, sizeof msg);
    msg.msg_name = (void *)dst;
    msg.msg_namelen = sizeof *dst;
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    char cbuf[CMSG_SPACE(sizeof(struct in_pktinfo))];
    memset(cbuf, 0, sizeof cbuf);
    if (ifindex || (src && src->s_addr)) {
        msg.msg_control = cbuf;
        msg.msg_controllen = sizeof cbuf;
        struct cmsghdr *cm = CMSG_FIRSTHDR(&msg);
        cm->cmsg_level = IPPROTO_IP;
        cm->cmsg_type = IP_PKTINFO;
        cm->cmsg_len = CMSG_LEN(sizeof(struct in_pktinfo));
        struct in_pktinfo pi;
        memset(&pi, 0, sizeof pi);
        pi.ipi_ifindex = (int)ifindex;
        if (src)
            pi.ipi_spec_dst = *src;
        memcpy(CMSG_DATA(cm), &pi, sizeof pi);
    }
    return sendmsg(sock_fd, &msg, 0) >= 0;
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static uint32_t csum_add(uint32_t sum, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len > 1) {
        sum += (uint16_t)((p[0] << 8) | p[1]);
        p += 2;
        len -= 2;
    }
    if (len)
        sum += (uint16_t)(p[0] << 8);
    return sum;
}

static uint16_t csum_fold(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    return (uint16_t)~sum;
}

/* Send an mDNS multicast frame directly through the named interface.
 * Regular UDP multicast from the IP stack does not leave OpenWrt bridge
 * interfaces reliably when relayd policy routing is active, while raw
 * Ethernet frames do. The advertised A record address is used as the IP
 * source so the response matches the host record. */
static bool send_raw_mcast(const mdns_if_t *mi, const struct in_addr *src,
                           const void *buf, size_t len)
{
    if (raw_fd < 0 || !mi || !mi->mac_valid || !buf || !len || len > 1472)
        return false;
    static const uint8_t dmac[6] = {0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb};
    static const uint8_t daddr[4] = {224, 0, 0, 251};
    uint8_t frame[ETH_HLEN + 20 + 8 + 1472];
    uint8_t *eth = frame;
    uint8_t *ip = frame + ETH_HLEN;
    uint8_t *udp = ip + 20;
    uint8_t *pl = udp + 8;

    memcpy(eth, dmac, 6);
    memcpy(eth + 6, mi->mac, 6);
    put_be16(eth + 12, ETH_P_IP);

    size_t udplen = 8 + len;
    size_t iplen = 20 + udplen;
    memset(ip, 0, 20);
    ip[0] = 0x45;
    put_be16(ip + 2, (uint16_t)iplen);
    put_be16(ip + 4, ++raw_ip_id);
    ip[8] = 255;
    ip[9] = 17; /* UDP */
    memcpy(ip + 12, &src->s_addr, 4);
    memcpy(ip + 16, daddr, 4);
    put_be16(ip + 10, csum_fold(csum_add(0, ip, 20)));

    put_be16(udp, MDNS_PORT);
    put_be16(udp + 2, MDNS_PORT);
    put_be16(udp + 4, (uint16_t)udplen);
    put_be16(udp + 6, 0);
    memcpy(pl, buf, len);

    uint32_t sum = 0;
    sum = csum_add(sum, ip + 12, 8);
    sum += 17; /* protocol */
    sum += (uint32_t)udplen;
    sum = csum_add(sum, udp, udplen);
    uint16_t ucsum = csum_fold(sum);
    put_be16(udp + 6, ucsum ? ucsum : 0xffff);

    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof sll);
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_IP);
    sll.sll_ifindex = (int)mi->ifindex;
    sll.sll_halen = 6;
    memcpy(sll.sll_addr, dmac, 6);
    ssize_t rc = sendto(raw_fd, frame, (size_t)(ETH_HLEN + iplen), 0,
                        (struct sockaddr *)&sll, sizeof sll);
    return rc == (ssize_t)(ETH_HLEN + iplen);
}

static void send_mcast_on_if(const mdns_if_t *mi, const uint8_t *buf,
                             size_t len)
{
    if (!mi || !buf || !len)
        return;
    const struct in_addr *src = adv_addr.s_addr ? &adv_addr : &mi->addr;
    if (send_raw_mcast(mi, src, buf, len))
        return;
    /* Fallback for non-root hosts where AF_PACKET is unavailable. */
    send_pkt(&mi->addr, mi->ifindex, buf, len, &mdns_dst_addr);
}

static void send_multicast_all(const uint8_t *buf, size_t len)
{
    if (!buf || !len)
        return;
    for (int i = 0; i < active_if_count; i++)
        send_mcast_on_if(&active_ifs[i], buf, len);
}

static void send_multicast_reply(const uint8_t *buf, size_t len,
                                 int in_ifindex)
{
    const mdns_if_t *mi = active_if_by_index(in_ifindex);
    if (!mi) {
        send_multicast_all(buf, len);
        return;
    }
    send_mcast_on_if(mi, buf, len);
}

static void send_unicast_reply(const uint8_t *buf, size_t len,
                               const struct sockaddr_in *to, int in_ifindex)
{
    if (!buf || !len || !to)
        return;
    unsigned int oif = 0;
    if (active_if_by_index(in_ifindex))
        oif = (unsigned int)in_ifindex;
    const struct in_addr *src = adv_addr.s_addr ? &adv_addr : NULL;
    if (oif && send_pkt(src, oif, buf, len, to))
        return;
    /* Fall back to the kernel's policy routing (relayd local table / main). */
    (void)send_pkt(src, 0, buf, len, to);
}

static void announce_all(void)
{
    uint8_t out[1400];
    size_t n = build_announce(out, sizeof out);
    if (n)
        send_multicast_all(out, n);
}

static void handle_query(const uint8_t *pkt, size_t len,
                         const struct sockaddr_in *from, int in_ifindex)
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
        if (unicast_reply)
            send_unicast_reply(out, n, from, in_ifindex);
        else
            send_multicast_reply(out, n, in_ifindex);
    }
}

static size_t read_proc_file(const char *path, char *buf, size_t cap)
{
    if (!cap)
        return 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        buf[0] = 0;
        return 0;
    }
    size_t total = 0;
    while (total + 1 < cap) {
        ssize_t n = read(fd, buf + total, cap - 1 - total);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        total += (size_t)n;
    }
    close(fd);
    buf[total] = 0;
    return total;
}

static size_t bounded_len(const char *s, size_t max)
{
    size_t n = 0;
    while (n < max && s[n])
        n++;
    return n;
}

static void relay_add_if(relay_info_t *ri, const char *arg)
{
    if (!arg || !*arg || strlen(arg) >= IFNAMSIZ || strchr(arg, '/') ||
        strchr(arg, ' '))
        return;
    for (int i = 0; i < ri->count; i++) {
        if (!strcmp(ri->names[i], arg))
            return;
    }
    if (ri->count >= MDNS_MAX_IF)
        return;
    copy_str(ri->names[ri->count], IFNAMSIZ, arg);
    ri->count++;
    ri->active = true;
}

/* Find a running relayd and collect the interfaces passed with -I. */
static void scan_relayd(relay_info_t *ri)
{
    memset(ri, 0, sizeof *ri);
    DIR *dir = opendir("/proc");
    if (!dir)
        return;
    struct dirent *de;
    while ((de = readdir(dir))) {
        char *end = NULL;
        unsigned long pid = strtoul(de->d_name, &end, 10);
        if (!de->d_name[0] || !end || *end || !pid)
            continue;
        char path[64];
        snprintf(path, sizeof path, "/proc/%lu/cmdline", pid);
        char buf[4096];
        size_t n = read_proc_file(path, buf, sizeof buf);
        if (n < 2)
            continue;

        char *args[64];
        int argc = 0;
        for (size_t off = 0; off < n && argc < 64;) {
            args[argc++] = buf + off;
            size_t alen = bounded_len(buf + off, n - off);
            if (alen >= n - off)
                break;
            off += alen + 1;
        }
        if (!argc)
            continue;
        const char *base = strrchr(args[0], '/');
        base = base ? base + 1 : args[0];
        if (strcmp(base, "relayd") != 0)
            continue;

        for (int i = 1; i < argc; i++) {
            const char *a = args[i];
            if (!strcmp(a, "-I")) {
                if (i + 1 < argc)
                    relay_add_if(ri, args[++i]);
            } else if (!strncmp(a, "-I", 2) && a[2]) {
                relay_add_if(ri, a + 2);
            }
        }
    }
    closedir(dir);
}

static bool iface_carrier_up(const char *name)
{
    char path[128];
    snprintf(path, sizeof path, "/sys/class/net/%.15s/carrier", name);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return true;
    char c = 0;
    ssize_t n = read(fd, &c, 1);
    close(fd);
    if (n <= 0)
        return true;
    return c != '0';
}

static bool lookup_ipv4(const char *name, struct in_addr *addr)
{
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) != 0)
        return false;
    bool found = false;
    for (struct ifaddrs *ifa = ifs; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
            continue;
        if (strcmp(ifa->ifa_name, name) != 0)
            continue;
        if (!(ifa->ifa_flags & IFF_UP))
            continue;
        if (ifa->ifa_flags & IFF_LOOPBACK)
            continue;
        struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
        if (sin->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
            continue;
        *addr = sin->sin_addr;
        found = true;
        break;
    }
    freeifaddrs(ifs);
    return found;
}

static bool lookup_mac(const char *name, uint8_t mac[6])
{
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return false;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    copy_str(ifr.ifr_name, IFNAMSIZ, name);
    bool ok = ioctl(fd, SIOCGIFHWADDR, &ifr) == 0;
    close(fd);
    if (!ok)
        return false;
    memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
    return true;
}

static bool default_route_if(char *out, size_t cap)
{
    FILE *f = fopen("/proc/net/route", "r");
    if (!f)
        return false;
    char line[256];
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return false;
    }
    bool have = false;
    unsigned long best_metric = 0;
    while (fgets(line, sizeof line, f)) {
        char iface[32];
        unsigned long dest, gw, flags, refcnt, use, metric, mask;
        if (sscanf(line, "%31s %lx %lx %lx %lu %lu %lu %lx", iface, &dest,
                   &gw, &flags, &refcnt, &use, &metric, &mask) < 8)
            continue;
        if (dest != 0 || mask != 0 || !(flags & 0x1))
            continue;
        if (!have || metric < best_metric) {
            copy_str(out, cap, iface);
            best_metric = metric;
            have = true;
        }
    }
    fclose(f);
    return have;
}

static int collect_targets(const relay_info_t *ri, target_if_t *targets,
                           int max, int *adv_idx)
{
    int n = 0;
    *adv_idx = -1;
    if (ri->active) {
        for (int i = 0; i < ri->count && n < max; i++) {
            struct in_addr a;
            const char *name = ri->names[i];
            if (!iface_carrier_up(name))
                continue;
            if (!lookup_ipv4(name, &a))
                continue;
            unsigned int idx = if_nametoindex(name);
            if (!idx)
                continue;
            copy_str(targets[n].name, sizeof targets[n].name, name);
            targets[n].ifindex = idx;
            targets[n].addr = a;
            targets[n].mac_valid = lookup_mac(name, targets[n].mac);
            n++;
        }
        if (n > 0) {
            char defif[32] = "";
            if (default_route_if(defif, sizeof defif)) {
                for (int i = 0; i < n; i++) {
                    if (!strcmp(targets[i].name, defif)) {
                        *adv_idx = i;
                        break;
                    }
                }
            }
            if (*adv_idx < 0) {
                for (int i = 0; i < n; i++) {
                    if (strncmp(targets[i].name, "br-", 3) != 0) {
                        *adv_idx = i;
                        break;
                    }
                }
            }
            if (*adv_idx < 0)
                *adv_idx = 0;
        }
    } else {
        char ip[INET_ADDRSTRLEN] = "";
        char ifname[IFNAMSIZ] = "";
        if (pb_primary_ip(ip, sizeof ip, ifname, sizeof ifname) != 0)
            return 0;
        struct in_addr a;
        if (inet_pton(AF_INET, ip, &a) != 1)
            return 0;
        unsigned int idx = if_nametoindex(ifname);
        if (!idx)
            return 0;
        copy_str(targets[0].name, IFNAMSIZ, ifname);
        targets[0].ifindex = idx;
        targets[0].addr = a;
        targets[0].mac_valid = lookup_mac(ifname, targets[0].mac);
        n = 1;
        *adv_idx = 0;
    }
    return n;
}

static bool join_group(const mdns_if_t *mi, char *fail_name, size_t fail_cap,
                       struct in_addr *fail_addr)
{
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof mreq);
    inet_pton(AF_INET, MDNS_ADDR, &mreq.imr_multiaddr);
    mreq.imr_interface = mi->addr;
    if (setsockopt(sock_fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                   sizeof mreq) != 0) {
        if (strcmp(fail_name, mi->name) != 0 ||
            fail_addr->s_addr != mi->addr.s_addr) {
            char ab[INET_ADDRSTRLEN];
            LOGW("mDNS 在接口 %s（%s）加入组播组失败: %s", mi->name,
                 addr_to_str(&mi->addr, ab, sizeof ab), strerror(errno));
            copy_str(fail_name, fail_cap, mi->name);
            *fail_addr = mi->addr;
        }
        return false;
    }
    char ab[INET_ADDRSTRLEN];
    LOGI("mDNS 在接口 %s（%s）加入组播组", mi->name,
         addr_to_str(&mi->addr, ab, sizeof ab));
    fail_name[0] = 0;
    fail_addr->s_addr = 0;
    return true;
}

static void leave_group(const mdns_if_t *mi)
{
    struct ip_mreq mreq;
    memset(&mreq, 0, sizeof mreq);
    inet_pton(AF_INET, MDNS_ADDR, &mreq.imr_multiaddr);
    mreq.imr_interface = mi->addr;
    (void)setsockopt(sock_fd, IPPROTO_IP, IP_DROP_MEMBERSHIP, &mreq,
                     sizeof mreq);
}

static bool sync_interfaces(const target_if_t *targets, int n,
                            char *fail_name, size_t fail_cap,
                            struct in_addr *fail_addr)
{
    bool changed = false;

    for (int i = 0; i < active_if_count;) {
        mdns_if_t *cur = &active_ifs[i];
        bool want = false;
        for (int k = 0; k < n; k++) {
            if (targets[k].ifindex == cur->ifindex &&
                targets[k].addr.s_addr == cur->addr.s_addr) {
                want = true;
                break;
            }
        }
        if (want) {
            i++;
            continue;
        }
        if (cur->joined)
            leave_group(cur);
        char ab[INET_ADDRSTRLEN];
        LOGI("mDNS 接口 %s（%s）已移除", cur->name,
             addr_to_str(&cur->addr, ab, sizeof ab));
        active_ifs[i] = active_ifs[active_if_count - 1];
        active_if_count--;
        changed = true;
    }

    for (int k = 0; k < n; k++) {
        bool found = false;
        for (int i = 0; i < active_if_count; i++) {
            if (active_ifs[i].ifindex == targets[k].ifindex &&
                active_ifs[i].addr.s_addr == targets[k].addr.s_addr) {
                found = true;
                break;
            }
        }
        if (found)
            continue;
        if (active_if_count >= MDNS_MAX_IF) {
            LOGW("mDNS 接口数量超过上限，忽略 %s", targets[k].name);
            continue;
        }
        mdns_if_t ni;
        memset(&ni, 0, sizeof ni);
        copy_str(ni.name, sizeof ni.name, targets[k].name);
        ni.ifindex = targets[k].ifindex;
        ni.addr = targets[k].addr;
        ni.mac_valid = targets[k].mac_valid;
        if (ni.mac_valid)
            memcpy(ni.mac, targets[k].mac, 6);
        if (!join_group(&ni, fail_name, fail_cap, fail_addr))
            continue;
        ni.joined = true;
        active_ifs[active_if_count++] = ni;
        changed = true;
    }
    return changed;
}

static void *mdns_worker(void *arg)
{
    (void)arg;
    uint8_t buf[1500];
    int64_t start = pb_monotonic_ms();
    int64_t next_scan = start;
    int64_t next_burst = 0;
    int64_t next_periodic = start + ANN_INTERVAL * 1000LL;
    int burst_left = 0;
    char last_adv[INET_ADDRSTRLEN] = "";
    char last_adv_if[IFNAMSIZ] = "";
    char fail_name[IFNAMSIZ] = "";
    struct in_addr fail_addr;
    memset(&fail_addr, 0, sizeof fail_addr);
    bool published = false;

    for (;;) {
        int64_t now = pb_monotonic_ms();
        if (now >= next_scan) {
            next_scan = now + RESCAN_INTERVAL_MS;
            relay_info_t ri;
            scan_relayd(&ri);
            target_if_t targets[MDNS_MAX_IF];
            int adv_idx = -1;
            int nt = collect_targets(&ri, targets, MDNS_MAX_IF, &adv_idx);

            bool changed = sync_interfaces(targets, nt, fail_name,
                                           sizeof fail_name, &fail_addr);
            char adv_str[INET_ADDRSTRLEN] = "";
            char adv_if[IFNAMSIZ] = "";
            struct in_addr new_adv;
            memset(&new_adv, 0, sizeof new_adv);
            if (nt > 0 && adv_idx >= 0 && adv_idx < nt) {
                new_adv = targets[adv_idx].addr;
                addr_to_str(&new_adv, adv_str, sizeof adv_str);
                copy_str(adv_if, sizeof adv_if, targets[adv_idx].name);
            }

            bool adv_changed = false;
            if (adv_str[0] &&
                (strcmp(adv_str, last_adv) != 0 ||
                 strcmp(adv_if, last_adv_if) != 0)) {
                copy_str(last_adv, sizeof last_adv, adv_str);
                copy_str(last_adv_if, sizeof last_adv_if, adv_if);
                copy_str(ip_str, sizeof ip_str, adv_str);
                adv_addr = new_adv;
                copy_str(adv_ifname, sizeof adv_ifname, adv_if);
                adv_changed = true;
                changed = true;
            }
            bool mode_changed = relay_mode != ri.active;
            relay_mode = ri.active;

            if (adv_changed) {
                if (!published) {
                    LOGI("mDNS 已发布 %s 端口 %d（%s，接口 %s，%s）",
                         inst_fqdn, g_cfg.ipp_port, ip_str, adv_ifname,
                         relay_mode ? "relayd 多接口模式" : "单接口模式");
                    published = true;
                } else {
                    LOGI("mDNS 更新发布地址为 %s（接口 %s，%s）", ip_str,
                         adv_ifname,
                         relay_mode ? "relayd 多接口模式" : "单接口模式");
                }
            } else if (mode_changed && published) {
                LOGI("mDNS 模式切换为：%s",
                     relay_mode ? "relayd 多接口模式" : "单接口模式");
            }
            if (changed && active_if_count > 0 && ip_str[0]) {
                burst_left = ANN_BURST_COUNT;
                next_burst = now;
            }
        }

        int64_t now2 = pb_monotonic_ms();
        if (burst_left > 0 && now2 >= next_burst) {
            if (active_if_count > 0 && ip_str[0])
                announce_all();
            burst_left--;
            next_burst = now2 + ANN_BURST_GAP_MS;
            if (burst_left == 0)
                next_periodic = now2 + ANN_INTERVAL * 1000LL;
        } else if (active_if_count > 0 && ip_str[0] &&
                   now2 >= next_periodic) {
            announce_all();
            next_periodic = now2 + ANN_INTERVAL * 1000LL;
        }

        struct pollfd pfd = {.fd = sock_fd, .events = POLLIN};
        int rc = poll(&pfd, 1, 200);
        if (rc > 0 && (pfd.revents & POLLIN)) {
            struct sockaddr_in from;
            socklen_t fl = sizeof from;
            memset(&from, 0, sizeof from);
            char cbuf[256];
            struct iovec iov = {.iov_base = buf, .iov_len = sizeof buf};
            struct msghdr msg;
            memset(&msg, 0, sizeof msg);
            msg.msg_name = &from;
            msg.msg_namelen = fl;
            msg.msg_iov = &iov;
            msg.msg_iovlen = 1;
            msg.msg_control = cbuf;
            msg.msg_controllen = sizeof cbuf;
            ssize_t n = recvmsg(sock_fd, &msg, 0);
            if (n > 0) {
                int in_ifindex = 0;
                for (struct cmsghdr *cm = CMSG_FIRSTHDR(&msg); cm;
                     cm = CMSG_NXTHDR(&msg, cm)) {
                    if (cm->cmsg_level == IPPROTO_IP &&
                        cm->cmsg_type == IP_PKTINFO &&
                        cm->cmsg_len >= CMSG_LEN(sizeof(struct in_pktinfo))) {
                        struct in_pktinfo pi;
                        memcpy(&pi, CMSG_DATA(cm), sizeof pi);
                        in_ifindex = pi.ipi_ifindex;
                        break;
                    }
                }
                handle_query(buf, (size_t)n, &from, in_ifindex);
            }
        }
    }
    return NULL;
}

bool mdns_start(void)
{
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

    memset(&mdns_dst_addr, 0, sizeof mdns_dst_addr);
    mdns_dst_addr.sin_family = AF_INET;
    mdns_dst_addr.sin_port = htons(MDNS_PORT);
    inet_pton(AF_INET, MDNS_ADDR, &mdns_dst_addr.sin_addr);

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
#ifdef IP_MULTICAST_ALL
    int zero = 0;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_ALL, &zero, sizeof zero);
#endif
    if (setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &one, sizeof one) != 0)
        LOGW("mDNS 启用 IP_PKTINFO 失败: %s", strerror(errno));
    int ttl = 255;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &one, sizeof one);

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
    sock_fd = fd;
    raw_fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, htons(ETH_P_ALL));
    if (raw_fd < 0)
        LOGW("mDNS 原始套接字创建失败（将退回普通组播发送）: %s",
             strerror(errno));
    pthread_t tid;
    if (pthread_create(&tid, NULL, mdns_worker, NULL) != 0) {
        LOGW("mDNS 线程创建失败");
        close(fd);
        sock_fd = -1;
        if (raw_fd >= 0) {
            close(raw_fd);
            raw_fd = -1;
        }
        return false;
    }
    pthread_detach(tid);
    LOGI("mDNS 服务已启动，等待局域网接口与地址");
    return true;
}
