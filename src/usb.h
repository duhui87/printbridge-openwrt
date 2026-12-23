#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "identity.h"

typedef struct {
    uint16_t vendor, product;
    char path[64];
    char sysname[64];
} usb_found_t;

typedef struct {
    int fd;
    uint16_t vendor, product;
    int iface, proto, out_ep, in_ep;
    char path[64];
    char sysname[64];
    bool claimed;
} usb_handle_t;

bool usb_find_supported(usb_found_t *out);
bool usb_open_supported(usb_handle_t *h);
bool usb_identify(usb_handle_t *h, printer_id_t *id);
bool usb_bulk_out(usb_handle_t *h, const uint8_t *data, size_t len, int timeout_ms);
bool usb_device_present(const usb_handle_t *h);
void usb_close(usb_handle_t *h);
