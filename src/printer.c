// Single USB page queue and HP ZjStream printer worker.
#include "printer.h"
#include "config.h"
#include "pb_common.h"
#include "usb.h"
#include "storage.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RECENT_WEB 8
#define USB_CHUNK_TIMEOUT_MS 30000

typedef struct {
    uint8_t *p;
    size_t n;
    unsigned ticket;
} page_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t jobs_cond = PTHREAD_COND_INITIALIZER;

static int state = PRINTER_OFF;
static unsigned submitted;
static unsigned done_seq;
static bool last_ok;
static bool queue_full;
static page_t queue_item;
static int web_done[RECENT_WEB];
static unsigned next_web;
static char stage_buf[160] = "等待 USB 打印机";
static usb_report_t report = {.iface = -1};
static usb_handle_t usb = {.fd = -1};
static bool usb_opened;
static bool mock_mode;
static pthread_t worker_tid;
static bool worker_started;

static void set_stage_locked(const char *msg)
{
    snprintf(stage_buf, sizeof stage_buf, "%s", msg ? msg : "");
    report.stage = stage_buf;
}

static void set_stage(const char *msg)
{
    pthread_mutex_lock(&lock);
    set_stage_locked(msg);
    pthread_mutex_unlock(&lock);
}

static void set_state_stage(int s, const char *msg)
{
    pthread_mutex_lock(&lock);
    state = s;
    set_stage_locked(msg);
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&lock);
}

static void web_finish_locked(unsigned ticket, bool ok)
{
    if (!ticket)
        return;
    web_done[next_web++ % RECENT_WEB] = ok ? (int)ticket : -(int)ticket;
}

static void fill_report_fields(usb_handle_t *h, const printer_id_t *id)
{
    pthread_mutex_lock(&lock);
    report.vendor = h->vendor;
    report.product = h->product;
    report.iface = h->iface;
    report.proto = h->proto;
    report.out = h->out_ep;
    report.in = h->in_ep;
    if (id)
        report.id = *id;
    report.stage = stage_buf;
    pthread_mutex_unlock(&lock);
}

static void clear_report(const char *stage)
{
    pthread_mutex_lock(&lock);
    memset(&report, 0, sizeof report);
    report.iface = -1;
    if (stage)
        set_stage_locked(stage);
    else
        report.stage = stage_buf;
    pthread_mutex_unlock(&lock);
}

static void close_usb(void)
{
    if (usb_opened) {
        usb_close(&usb);
        usb_opened = false;
    }
}

static const char *fw_stage_text(driver_id_t d)
{
    switch (d) {
    case DRIVER_HP1018:
        return "发送 HP LaserJet 1018 启动文件";
    case DRIVER_HP1020:
        return "发送 HP LaserJet 1020 启动文件";
    default:
        return "发送打印机启动文件";
    }
}

/* Wait up to 60s for the printer to re-enumerate with FWVER. */
static bool wait_for_fwver(void)
{
    for (int i = 0; i < 60; i++) {
        sleep(1);
        usb_handle_t h;
        if (!usb_open_supported(&h))
            continue;
        printer_id_t id;
        memset(&id, 0, sizeof id);
        bool ok = usb_identify(&h, &id);
        if (ok && id.started) {
            usb = h;
            usb_opened = true;
            fill_report_fields(&h, &id);
            return true;
        }
        usb_close(&h);
    }
    return false;
}

/* Upload firmware using an already opened device handle. */
static bool upload_firmware(driver_id_t d)
{
    const driver_entry_t *e = driver_lookup(d);
    if (!e || !e->needs_fw)
        return false;
    if (!hp_installed(d)) {
        return false;
    }
    pthread_mutex_lock(&lock);
    state = PRINTER_START;
    set_stage_locked(fw_stage_text(d));
    pthread_mutex_unlock(&lock);

    uint8_t *fw = hp_copy(d, e->fw_bytes);
    if (!fw) {
        set_state_stage(PRINTER_NEED_DATA, "启动文件已更换或内存不足");
        return false;
    }
    bool sent = usb_bulk_out(&usb, fw, e->fw_bytes, USB_CHUNK_TIMEOUT_MS);
    free(fw);
    if (!sent) {
        close_usb();
        clear_report("启动文件传输失败");
        set_state_stage(PRINTER_FAIL, "启动文件传输失败");
        return false;
    }
    close_usb();
    clear_report("等待打印机启动，约 42 秒");
    LOGI("启动文件已发送，等待打印机重新枚举（约 42 秒）");
    if (wait_for_fwver()) {
        LOGI("检测到 FWVER，打印机就绪");
        set_state_stage(PRINTER_READY, "打印机就绪");
        return true;
    }
    set_state_stage(PRINTER_FAIL, "未检测到 FWVER，请检查供电后重新上电");
    return false;
}

/* Try to open and prepare a supported printer. Called without locks. */
static void device_setup(void)
{
    set_stage("读取 USB 描述符");
    usb_handle_t h;
    if (!usb_open_supported(&h)) {
        set_state_stage(PRINTER_OFF, "等待 USB 打印机");
        return;
    }
    usb = h;
    usb_opened = true;
    clear_report("读取 IEEE 1284 标识");
    fill_report_fields(&h, NULL);

    printer_id_t id;
    memset(&id, 0, sizeof id);
    bool got = usb_identify(&h, &id);
    if (!got) {
        close_usb();
        clear_report("设备未返回有效标识，请检查 USB 线和电源");
        set_state_stage(PRINTER_FAIL, "设备未返回有效标识，请检查 USB 线和电源");
        sleep(2);
        return;
    }
    fill_report_fields(&h, &id);
    driver_id_t d = driver_for(h.vendor, h.product);
    const driver_entry_t *e = driver_lookup(d);
    if (!e) {
        close_usb();
        clear_report("未适配，仅识别，不发送打印数据");
        set_state_stage(PRINTER_WRONG, "未适配，仅识别，不发送打印数据");
        sleep(2);
        return;
    }
    if (e->needs_fw && !id.started) {
        if (!hp_installed(d)) {
            set_state_stage(PRINTER_NEED_DATA, "需要下载打印机官方驱动");
            return; /* keep device claimed; firmware can be uploaded later */
        }
        upload_firmware(d);
        return;
    }
    set_state_stage(PRINTER_READY, "打印机就绪");
}

static void mock_setup(void)
{
    usb_report_t r;
    memset(&r, 0, sizeof r);
    r.vendor = 0x03f0;
    r.product = 0x2b17;
    r.iface = 0;
    r.proto = 2;
    r.out = 1;
    r.in = 0x81;
    snprintf(r.id.make, sizeof r.id.make, "HP");
    snprintf(r.id.model, sizeof r.id.model, "LaserJet 1020");
    r.id.started = true;
    pthread_mutex_lock(&lock);
    report = r;
    set_stage_locked("模拟打印机就绪");
    state = PRINTER_READY;
    pthread_mutex_unlock(&lock);
}

static bool mock_deliver(const page_t *pg)
{
    static unsigned seq;
    char path[512];
    snprintf(path, sizeof path, "%s/printbridge-mock-page-%u.zjs", g_cfg.mock_dir,
             ++seq);
    if (!pb_write_file_atomic(path, pg->p, pg->n)) {
        LOGE("mock 写入失败: %s", path);
        return false;
    }
    LOGI("mock 已接收 %zu 字节 ZjStream: %s", pg->n, path);
    usleep(50000);
    return true;
}

static void *printer_worker(void *arg)
{
    (void)arg;
    if (mock_mode)
        mock_setup();

    for (;;) {
        if (!mock_mode) {
            if (usb_opened && !usb_device_present(&usb)) {
                close_usb();
                clear_report("已断开，等待重新连接");
                pthread_mutex_lock(&lock);
                if (state != PRINTER_PRINT && state != PRINTER_START)
                    state = PRINTER_OFF;
                pthread_mutex_unlock(&lock);
                LOGW("检测到 USB 打印机断开");
            }
            if (!usb_opened) {
                device_setup();
            } else if (printer_status() == PRINTER_NEED_DATA) {
                driver_id_t d = driver_for(usb.vendor, usb.product);
                if (hp_installed(d))
                    upload_firmware(d);
            }
        }

        page_t pg = {0};
        bool have = false;
        pthread_mutex_lock(&lock);
        if (queue_full) {
            pg = queue_item;
            queue_full = false;
            have = true;
        }
        pthread_mutex_unlock(&lock);

        if (have) {
            bool ok;
            if (mock_mode)
                ok = mock_deliver(&pg);
            else
                ok = usb_bulk_out(&usb, pg.p, pg.n, USB_CHUNK_TIMEOUT_MS);

            pthread_mutex_lock(&lock);
            if (ok) {
                submitted++;
                state = PRINTER_SENT;
                last_ok = true;
                set_stage_locked("上一页已传至 USB");
            } else {
                state = PRINTER_FAIL;
                last_ok = false;
                set_stage_locked("USB 传输失败");
            }
            web_finish_locked(pg.ticket, ok);
            done_seq++;
            pthread_cond_broadcast(&jobs_cond);
            pthread_cond_broadcast(&cond);
            pthread_mutex_unlock(&lock);
            free(pg.p);
            if (!ok && !mock_mode) {
                close_usb();
                LOGW("USB 页面发送失败，稍后重新连接打印机");
                sleep(2);
            }
            continue;
        }

        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 250 * 1000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        pthread_mutex_lock(&lock);
        if (!queue_full)
            pthread_cond_timedwait(&cond, &lock, &ts);
        pthread_mutex_unlock(&lock);

        /* In FAIL state retry after a short pause. */
        if (!mock_mode && printer_status() == PRINTER_FAIL && !usb_opened) {
            sleep(2);
            set_state_stage(PRINTER_OFF, "等待 USB 打印机");
        }
    }
    return NULL;
}

void printer_init(void)
{
    mock_mode = g_cfg.mock;
    pthread_mutex_lock(&lock);
    state = PRINTER_OFF;
    set_stage_locked("等待 USB 打印机");
    report.stage = stage_buf;
    pthread_mutex_unlock(&lock);
}

void printer_start(void)
{
    if (worker_started)
        return;
    if (pthread_create(&worker_tid, NULL, printer_worker, NULL) == 0)
        worker_started = true;
    else
        LOGE("无法创建打印机工作线程");
}

int printer_status(void)
{
    pthread_mutex_lock(&lock);
    int s = state;
    pthread_mutex_unlock(&lock);
    return s;
}

unsigned printer_jobs(void)
{
    pthread_mutex_lock(&lock);
    unsigned n = submitted;
    pthread_mutex_unlock(&lock);
    return n;
}

unsigned printer_submit_web(uint8_t *buf, size_t len)
{
    pthread_mutex_lock(&lock);
    if (!((state == PRINTER_READY || state == PRINTER_SENT) && !queue_full)) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    unsigned ticket;
    bool repeat;
    do {
        ticket = (unsigned)random() & 0x7fffffff;
        repeat = ticket == 0;
        for (int i = 0; i < RECENT_WEB; i++)
            if ((unsigned)abs(web_done[i]) == ticket)
                repeat = true;
    } while (repeat);
    queue_item.p = buf;
    queue_item.n = len;
    queue_item.ticket = ticket;
    queue_full = true;
    state = PRINTER_PRINT;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&lock);
    return ticket;
}

bool printer_submit_sync(uint8_t *buf, size_t len, int timeout_ms)
{
    pthread_mutex_lock(&lock);
    if (!((state == PRINTER_READY || state == PRINTER_SENT) && !queue_full)) {
        pthread_mutex_unlock(&lock);
        free(buf);
        return false;
    }
    unsigned target = done_seq + 1;
    queue_item.p = buf;
    queue_item.n = len;
    queue_item.ticket = 0;
    queue_full = true;
    state = PRINTER_PRINT;
    pthread_cond_broadcast(&cond);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    int64_t nsec = (int64_t)ts.tv_nsec + (int64_t)(timeout_ms % 1000) * 1000000LL;
    ts.tv_sec += timeout_ms / 1000 + (time_t)(nsec / 1000000000LL);
    ts.tv_nsec = (long)(nsec % 1000000000LL);
    while (done_seq < target) {
        int rc = pthread_cond_timedwait(&jobs_cond, &lock, &ts);
        if (rc == ETIMEDOUT)
            break;
    }
    bool ok = done_seq >= target && last_ok;
    pthread_mutex_unlock(&lock);
    return ok;
}

int printer_web_result(unsigned i)
{
    if (i >= RECENT_WEB)
        return 0;
    pthread_mutex_lock(&lock);
    int v = web_done[i];
    pthread_mutex_unlock(&lock);
    return v;
}

void printer_get_report(usb_report_t *out)
{
    pthread_mutex_lock(&lock);
    *out = report;
    pthread_mutex_unlock(&lock);
}

const char *printer_name(void)
{
    usb_report_t current;
    printer_get_report(&current);
    switch (driver_for(current.vendor, current.product)) {
    case DRIVER_HP1020:
        return "HP LaserJet 1020 Plus";
    case DRIVER_HP1018:
        return "HP LaserJet 1018";
    case DRIVER_HP1022:
        return "HP LaserJet 1022";
    default:
        return "PrintBridge USB Printer";
    }
}
