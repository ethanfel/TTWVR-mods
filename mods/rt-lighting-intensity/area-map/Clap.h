// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>

class DoubleClap {
    bool open = false, first = false;
    std::uint64_t firstAt = 0, lastSample = 0, cooldown = 0;
public:
    bool sample(std::uint64_t now, float separationSquared, bool tracked) {
        if (!tracked || !std::isfinite(separationSquared) ||
            (lastSample && now - lastSample > 250)) {
            open = first = false;
        }
        lastSample = now;
        if (!tracked || !std::isfinite(separationSquared) || now < cooldown) return false;
        if (first && now - firstAt > 1100) first = false;
        if (separationSquared >= .27f * .27f) open = true;
        if (!open || separationSquared > .15f * .15f) return false;
        open = false;
        if (first && now - firstAt >= 180) {
            first = false;
            cooldown = now + 1200;
            return true;
        }
        first = true;
        firstAt = now;
        return false;
    }
};
