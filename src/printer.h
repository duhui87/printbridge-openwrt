#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "identity.h"

/* Same numeric states as the ESP32 firmware so the existing web UI works. */
enum {
    PRINTER_OFF = 0,
    PRINTER_START = 1,
    PRINTER_READY = 2,
    PRINTER_PRINT = 3,
    PRINTER_FAIL = 4,
    PRINTER_WRONG = 5,
    PRINTER_SENT = 6,
    PRINTER_NEED_DATA = 7
};

void printer_init(void);
void printer_start(void);
int printer_status(void);
unsigned printer_jobs(void);

/* Async submission used by the web /print endpoint. Returns a non-zero ticket. */
unsigned printer_submit_web(uint8_t *buf, size_t len);

/* Synchronous submission used by the IPP server. Always takes ownership of buf. */
bool printer_submit_sync(uint8_t *buf, size_t len, int timeout_ms);

int printer_web_result(unsigned i);
void printer_get_report(usb_report_t *out);
const char *printer_name(void);
