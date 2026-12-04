// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace walk {
// A fresh sample describes the speed actually sent to Fallout. Pack the
// expiry and multiplier together so an AI read can't mix different polls.
struct PaceStealth {
    static std::uint64_t sample(float pace, std::uint64_t expiry) {
        if (!(pace > 0.f && pace < 1.f) || !expiry) return 0;
        const float eased = pace * pace * (3.f - 2.f * pace);
        const float sound = .25f + .75f * eased;
        return (expiry << 16) | static_cast<unsigned>(std::lround(sound * 65535.f));
    }

    static float multiplier(std::uint64_t sample, std::uint64_t now) {
        return now < (sample >> 16) ? float(sample & 0xffffu) / 65535.f : 1.f;
    }
};
}
