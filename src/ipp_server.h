#pragma once
#include <stdbool.h>

bool ipp_init(void);
bool ipp_start(void);
void ipp_metrics(int out[4]);
bool ipp_active(void);
