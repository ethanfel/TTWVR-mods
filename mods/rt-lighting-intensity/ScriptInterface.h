// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <cstddef>

struct Value { union { double num; BYTE* form; }; BYTE type; };
struct Scripts { bool (__cdecl* call)(void*,void*,void*,Value*,unsigned char,...);
    void *params, *extract, *format, *alt; void* (__cdecl* compile)(const char*); };
static_assert(sizeof(Value)==16 && offsetof(Value,type)==8 && sizeof(void*)==4);
