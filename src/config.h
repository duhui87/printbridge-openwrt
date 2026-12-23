#pragma once
#include <stdbool.h>

typedef struct {
    int http_port;
    int ipp_port;
    bool mdns;
    bool mock;
    char mock_dir[256];
    char pin[32];
    char web_root[256];
    char fw_dir[256];
    char hostname[64];
    char instance[96];
} config_t;

extern config_t g_cfg;

void config_defaults(void);
bool config_load(const char *path);
