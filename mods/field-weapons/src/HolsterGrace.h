// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

struct HolsterGrace {
    int drawSlot{};
    int lastSlot{};
    std::uint32_t lastTouch{};

    void sample(int slot, std::uint32_t now) {
        // A draw starts inside its holster. Count it only after leaving and returning.
        if (slot && slot==drawSlot) return;
        drawSlot=0;
        if (slot) {
            lastSlot=slot;
            lastTouch=now;
        }
    }

    int recent(std::uint32_t now, std::uint32_t window) const {
        return window && now-lastTouch<=window ? lastSlot : 0;
    }
};
