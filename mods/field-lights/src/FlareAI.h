// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "World.h"
namespace flareai {
using world::Ptr;
using world::Vec;
struct Effects {
    unsigned (*ignite)(Ptr actor, Vec hand);
    void (*carry)(unsigned ref, Vec hand);
    void (*drop)(unsigned ref, Vec velocity);
    bool (*covered)(Ptr cell, Vec location);
    void (*report)(const char* event, Ptr actor, unsigned flare, float light);
};
bool init(unsigned prefix, int maxLight, Effects effects);
void reset();
void update(Ptr player, unsigned long long now, bool rtReady, Ptr guaranteedBox);
}
