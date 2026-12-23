#pragma once
#include <stdbool.h>

typedef struct {
    char state[16];   /* "", "pending", "fetching", "done", "error" */
    char key[32];
    char msg[160];
    unsigned generation;
} driver_report_t;

void driver_init(void);
void driver_start(void);
bool driver_set_auto(const char *key, unsigned *generation_out);
bool driver_cancel(void);
void driver_get_report(driver_report_t *out);
