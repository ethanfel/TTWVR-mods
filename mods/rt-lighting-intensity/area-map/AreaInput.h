// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
bool rtAreaStart(void* scriptInterface);
void rtAreaMessage(unsigned type, const void* data);
#ifdef __cplusplus
}
#endif
