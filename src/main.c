// PrintBridge daemon for OpenWrt / generic Linux (MT7621 + USB printer).
#include "config.h"
#include "pb_common.h"
#include "storage.h"
#include "printer.h"
#include "driver.h"
#include "http_server.h"
#include "ipp_server.h"
#include "mdns.h"

#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void usage(FILE *out)
{
    fprintf(out,
            "PrintBridge %s (OpenWrt/Linux)\n"
            "Usage: printbridge [options]\n"
            "  --config PATH       config file (default /etc/printbridge/printbridge.conf)\n"
            "  --web-root DIR      directory with index.html, pdf.gz, worker.gz, assets/\n"
            "  --fw-dir DIR        runtime firmware storage directory\n"
            "  --http-port PORT    web/API port (default 8080)\n"
            "  --ipp-port PORT     IPP port (default 631)\n"
            "  --pin CODE          X-Print-Key access code (default 12345678)\n"
            "  --hostname NAME     mDNS host label (default printbridge)\n"
            "  --instance NAME     mDNS service instance name\n"
            "  --mock              emulate a ready HP LaserJet 1020 (no USB/print)\n"
            "  --no-mdns           disable the built-in mDNS responder\n"
            "  --version           print version\n"
            "  --help              show this help\n",
            PB_VERSION);
}

int main(int argc, char **argv)
{
    const char *config_path = "/etc/printbridge/printbridge.conf";
    bool config_explicit = false;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--config") && i + 1 < argc) {
            config_path = argv[++i];
            config_explicit = true;
        } else if (!strcmp(argv[i], "--version")) {
            printf("printbridge %s\n", PB_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(stdout);
            return 0;
        }
    }

    config_defaults();
    if (pb_file_exists(config_path)) {
        if (!config_load(config_path)) {
            fprintf(stderr, "无法读取配置文件: %s\n", config_path);
            return 1;
        }
    } else if (config_explicit) {
        fprintf(stderr, "配置文件不存在: %s\n", config_path);
        return 1;
    }

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--config")) {
            i++;
        } else if (!strcmp(argv[i], "--mock")) {
            g_cfg.mock = true;
        } else if (!strcmp(argv[i], "--no-mdns")) {
            g_cfg.mdns = false;
        } else if (!strcmp(argv[i], "--web-root") && i + 1 < argc) {
            snprintf(g_cfg.web_root, sizeof g_cfg.web_root, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--fw-dir") && i + 1 < argc) {
            snprintf(g_cfg.fw_dir, sizeof g_cfg.fw_dir, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--http-port") && i + 1 < argc) {
            g_cfg.http_port = pb_parse_int(argv[++i], g_cfg.http_port);
        } else if (!strcmp(argv[i], "--ipp-port") && i + 1 < argc) {
            g_cfg.ipp_port = pb_parse_int(argv[++i], g_cfg.ipp_port);
        } else if (!strcmp(argv[i], "--pin") && i + 1 < argc) {
            snprintf(g_cfg.pin, sizeof g_cfg.pin, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--hostname") && i + 1 < argc) {
            snprintf(g_cfg.hostname, sizeof g_cfg.hostname, "%s", argv[++i]);
        } else if (!strcmp(argv[i], "--instance") && i + 1 < argc) {
            snprintf(g_cfg.instance, sizeof g_cfg.instance, "%s", argv[++i]);
        } else {
            fprintf(stderr, "未知参数: %s\n", argv[i]);
            usage(stderr);
            return 2;
        }
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    LOGI("PrintBridge %s 启动（OpenWrt/Linux，%s）", PB_VERSION,
         g_cfg.mock ? "模拟模式" : "USB 模式");

    storage_init(g_cfg.fw_dir);
    driver_init();
    driver_start();
    printer_init();
    printer_start();

    if (!http_start()) {
        LOGE("HTTP 服务启动失败");
        return 1;
    }
    if (ipp_init() && !ipp_start())
        LOGW("IPP 服务启动失败，网页打印仍可使用");
    if (g_cfg.mdns)
        mdns_start();

    while (!stop_requested)
        sleep(1);
    LOGI("收到退出信号，PrintBridge 停止");
    return 0;
}
