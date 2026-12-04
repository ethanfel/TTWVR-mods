// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace bodytrace {
void configure();
void attach(unsigned char* module,unsigned char* xrTable);
void poll(void* device,unsigned char* frame,bool ok,bool xr,bool timed);
void lifecycle(unsigned type,void* data,unsigned length);
void sample(unsigned char* player,bool timed);
}
