// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
bool flareLightStart(void* host, void* scripts, volatile float* roomGain, void (*log)(const char*));
void flareLightMessage(unsigned type, const void* data);
#ifdef __cplusplus
}
#endif
