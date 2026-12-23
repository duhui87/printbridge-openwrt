#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void storage_init(const char *dir);
void storage_dir(const char *dir);
const char *storage_path(void);
