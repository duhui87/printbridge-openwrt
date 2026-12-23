#include "config.h"
#include "pb_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

config_t g_cfg;

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
        *--e = 0;
    return s;
}

void config_defaults(void)
{
    memset(&g_cfg, 0, sizeof g_cfg);
    g_cfg.http_port = 8080;
    g_cfg.ipp_port = 631;
    g_cfg.mdns = true;
    g_cfg.mock = false;
    snprintf(g_cfg.pin, sizeof g_cfg.pin, "12345678");
    snprintf(g_cfg.web_root, sizeof g_cfg.web_root, "/usr/share/printbridge/web");
    snprintf(g_cfg.fw_dir, sizeof g_cfg.fw_dir, "/etc/printbridge/fw");
    snprintf(g_cfg.hostname, sizeof g_cfg.hostname, "printbridge");
    snprintf(g_cfg.instance, sizeof g_cfg.instance, "PrintBridge USB Printer");
    snprintf(g_cfg.mock_dir, sizeof g_cfg.mock_dir, "/tmp");
}

bool config_load(const char *path)
{
    size_t len = 0;
    char *buf = pb_read_file(path, &len, 64 * 1024);
    if (!buf)
        return false;
    char *save = NULL;
    for (char *line = strtok_r(buf, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        char *s = trim(line);
        if (!*s || *s == '#')
            continue;
        char *eq = strchr(s, '=');
        if (!eq)
            continue;
        *eq++ = 0;
        char *k = trim(s);
        char *v = trim(eq);
        if (!strcmp(k, "http_port"))
            g_cfg.http_port = pb_parse_int(v, g_cfg.http_port);
        else if (!strcmp(k, "ipp_port"))
            g_cfg.ipp_port = pb_parse_int(v, g_cfg.ipp_port);
        else if (!strcmp(k, "mdns"))
            g_cfg.mdns = pb_parse_int(v, 1) != 0;
        else if (!strcmp(k, "mock"))
            g_cfg.mock = pb_parse_int(v, 0) != 0;
        else if (!strcmp(k, "mock_dir"))
            snprintf(g_cfg.mock_dir, sizeof g_cfg.mock_dir, "%s", v);
        else if (!strcmp(k, "pin"))
            snprintf(g_cfg.pin, sizeof g_cfg.pin, "%s", v);
        else if (!strcmp(k, "web_root"))
            snprintf(g_cfg.web_root, sizeof g_cfg.web_root, "%s", v);
        else if (!strcmp(k, "fw_dir"))
            snprintf(g_cfg.fw_dir, sizeof g_cfg.fw_dir, "%s", v);
        else if (!strcmp(k, "hostname"))
            snprintf(g_cfg.hostname, sizeof g_cfg.hostname, "%s", v);
        else if (!strcmp(k, "instance"))
            snprintf(g_cfg.instance, sizeof g_cfg.instance, "%s", v);
    }
    free(buf);
    return true;
}
