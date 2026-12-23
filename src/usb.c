// Minimal Linux usbfs backend for the USB printer class.  It has no libusb
// dependency, so the binary stays small on OpenWrt routers.
#include "usb.h"
#include "pb_common.h"
#include "drivers/registry.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static bool read_small(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n <= 0)
        return false;
    buf[n] = 0;
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' ||
                     buf[n - 1] == ' ' || buf[n - 1] == '\t'))
        buf[--n] = 0;
    return n > 0;
}

static bool read_hex_file(const char *dir, const char *name, unsigned *out)
{
    char path[512], buf[64];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!read_small(path, buf, sizeof buf))
        return false;
    char *end = NULL;
    unsigned long v = strtoul(buf, &end, 16);
    if (end == buf)
        return false;
    *out = (unsigned)v;
    return true;
}

bool usb_find_supported(usb_found_t *out)
{
    DIR *d = opendir("/sys/bus/usb/devices");
    if (!d)
        return false;
    bool found = false;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.')
            continue;
        if (strchr(de->d_name, ':'))
            continue;
        char dir[512];
        snprintf(dir, sizeof dir, "/sys/bus/usb/devices/%s", de->d_name);
        unsigned vid = 0, pid = 0, bus = 0, dev = 0;
        if (!read_hex_file(dir, "idVendor", &vid) ||
            !read_hex_file(dir, "idProduct", &pid) ||
            !read_hex_file(dir, "busnum", &bus) ||
            !read_hex_file(dir, "devnum", &dev))
            continue;
        if (!bus || !dev)
            continue;
        if (driver_for((uint16_t)vid, (uint16_t)pid) == DRIVER_NONE)
            continue;
        if (out) {
            memset(out, 0, sizeof *out);
            out->vendor = (uint16_t)vid;
            out->product = (uint16_t)pid;
            snprintf(out->path, sizeof out->path, "/dev/bus/usb/%03u/%03u", bus, dev);
            snprintf(out->sysname, sizeof out->sysname, "%.63s", de->d_name);
        }
        found = true;
        break;
    }
    closedir(d);
    return found;
}

static bool parse_config(const uint8_t *cfg, int len, int *iface_out, int *proto_out,
                         int *out_ep, int *in_ep)
{
    if (len < 9 || cfg[1] != USB_DT_CONFIG)
        return false;
    int total = cfg[2] | (cfg[3] << 8);
    if (total > len)
        total = len;
    int pos = 0;
    int cand_if = -1, cand_proto = 0, cand_out = 0, cand_in = 0;
    int cur_if = -1, cur_class = 0, cur_sub = 0, cur_proto = 0;
    while (pos + 2 <= total) {
        int blen = cfg[pos];
        int type = cfg[pos + 1];
        if (blen < 2 || pos + blen > total)
            break;
        if (type == USB_DT_INTERFACE && blen >= 9) {
            cur_if = cfg[pos + 2];
            cur_class = cfg[pos + 5];
            cur_sub = cfg[pos + 6];
            cur_proto = cfg[pos + 7];
            if (cur_class == USB_CLASS_PRINTER && cur_sub == 1) {
                if (cand_if < 0) {
                    cand_if = cur_if;
                    cand_proto = cur_proto;
                }
            }
        } else if (type == USB_DT_ENDPOINT && blen >= 7 && cur_if >= 0 &&
                   cur_if == cand_if && cur_class == USB_CLASS_PRINTER &&
                   cur_sub == 1) {
            uint8_t ep = cfg[pos + 2];
            uint8_t attr = cfg[pos + 3];
            if ((attr & 3) == 2 /* bulk */) {
                if (ep & 0x80) {
                    if (!cand_in)
                        cand_in = ep;
                } else if (!cand_out) {
                    cand_out = ep;
                }
            }
        }
        pos += blen;
    }
    if (cand_if < 0 || !cand_out)
        return false;
    *iface_out = cand_if;
    *proto_out = cand_proto;
    *out_ep = cand_out;
    *in_ep = cand_in;
    return true;
}

bool usb_open_supported(usb_handle_t *h)
{
    memset(h, 0, sizeof *h);
    h->fd = -1;
    usb_found_t f;
    if (!usb_find_supported(&f))
        return false;
    int fd = open(f.path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        LOGW("无法打开 USB 设备 %s: %s", f.path, strerror(errno));
        return false;
    }
    uint8_t desc[1024];
    memset(desc, 0, sizeof desc);
    int n = -1;
    struct usbdevfs_ctrltransfer ctrl;
    memset(&ctrl, 0, sizeof ctrl);
    ctrl.bRequestType = 0x80;
    ctrl.bRequest = USB_REQ_GET_DESCRIPTOR;
    ctrl.wValue = USB_DT_CONFIG << 8;
    ctrl.wIndex = 0;
    ctrl.wLength = sizeof desc;
    ctrl.timeout = 2000;
    ctrl.data = desc;
    int r;
    do {
        r = ioctl(fd, USBDEVFS_CONTROL, &ctrl);
    } while (r < 0 && errno == EINTR);
    if (r >= 0)
        n = r;
    if (n < 9) {
        LOGW("读取 USB 配置描述符失败: %s", strerror(errno));
        close(fd);
        return false;
    }
    int iface = -1, proto = 0, out_ep = 0, in_ep = 0;
    if (!parse_config(desc, n, &iface, &proto, &out_ep, &in_ep)) {
        LOGW("USB 设备 %04x:%04x 未找到打印接口/输出端点", f.vendor, f.product);
        close(fd);
        return false;
    }

    struct usbdevfs_disconnect_claim dc;
    memset(&dc, 0, sizeof dc);
    dc.interface = (unsigned)iface;
    dc.flags = 0;
    if (ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &dc) < 0) {
        unsigned int ifno = (unsigned)iface;
        if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifno) < 0) {
            LOGW("申请 USB 打印接口失败: %s（请确认未加载 usblp 或被占用）",
                 strerror(errno));
            close(fd);
            return false;
        }
    }
    h->fd = fd;
    h->vendor = f.vendor;
    h->product = f.product;
    h->iface = iface;
    h->proto = proto;
    h->out_ep = out_ep;
    h->in_ep = in_ep;
    h->claimed = true;
    snprintf(h->path, sizeof h->path, "%s", f.path);
    snprintf(h->sysname, sizeof h->sysname, "%s", f.sysname);
    return true;
}

bool usb_identify(usb_handle_t *h, printer_id_t *id)
{
    uint8_t buf[1024 + 16];
    memset(buf, 0, sizeof buf);
    struct usbdevfs_ctrltransfer ctrl;
    memset(&ctrl, 0, sizeof ctrl);
    ctrl.bRequestType = 0xA1; /* class, interface, device-to-host */
    ctrl.bRequest = 0;        /* GET_DEVICE_ID */
    ctrl.wValue = 0;
    ctrl.wIndex = (uint16_t)h->iface;
    ctrl.wLength = 1024;
    ctrl.timeout = 2500;
    ctrl.data = buf;
    int r;
    do {
        r = ioctl(h->fd, USBDEVFS_CONTROL, &ctrl);
    } while (r < 0 && errno == EINTR);
    if (r <= 2)
        return false;
    return parse_id(id, buf, (size_t)r);
}

bool usb_bulk_out(usb_handle_t *h, const uint8_t *data, size_t len, int timeout_ms)
{
    size_t off = 0;
    while (off < len) {
        struct usbdevfs_bulktransfer bt;
        unsigned chunk = (unsigned)((len - off) > 4096 ? 4096 : (len - off));
        bt.ep = (unsigned)h->out_ep;
        bt.len = chunk;
        bt.timeout = (unsigned)timeout_ms;
        bt.data = (void *)(data + off);
        int r;
        do {
            r = ioctl(h->fd, USBDEVFS_BULK, &bt);
        } while (r < 0 && errno == EINTR);
        if (r < 0) {
            LOGW("USB Bulk OUT 失败: %s", strerror(errno));
            return false;
        }
        if (r == 0)
            return false;
        off += (size_t)r;
    }
    return true;
}

bool usb_device_present(const usb_handle_t *h)
{
    if (!h || h->fd < 0)
        return false;
    struct stat st;
    return stat(h->path, &st) == 0;
}

void usb_close(usb_handle_t *h)
{
    if (!h)
        return;
    if (h->fd >= 0) {
        if (h->claimed) {
            unsigned int ifno = (unsigned)h->iface;
            ioctl(h->fd, USBDEVFS_RELEASEINTERFACE, &ifno);
        }
        close(h->fd);
    }
    memset(h, 0, sizeof *h);
    h->fd = -1;
}
