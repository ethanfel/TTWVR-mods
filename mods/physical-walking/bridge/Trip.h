// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>

namespace walk {
struct Trip {
    double metres = 0;
    std::uintptr_t space = 0;
    std::uint64_t previousMs = 0;
    float previousX = 0, previousY = 0;

    void interrupt() { space = 0; }

    // Return accepted horizontal speed in metres per second for movement diagnostics.
    double sample(std::uintptr_t currentSpace, float x, float y, float unitsPerMetre, std::uint64_t now) {
        if (!currentSpace || !std::isfinite(x) || !std::isfinite(y) ||
            !(unitsPerMetre >= 10 && unitsPerMetre <= 200)) {
            interrupt();
            return 0.;
        }
        if (currentSpace == space && now == previousMs) return 0.;
        double speed = 0.;
        if (currentSpace == space && now > previousMs && now - previousMs <= 500) {
            const double distance = std::hypot(double(x) - previousX, double(y) - previousY) / unitsPerMetre;
            // Reject discontinuities such as fast travel within the same world.
            const double seconds = (now - previousMs) * .001;
            if (distance <= .15 + 12 * seconds) {
                metres += distance;
                speed = distance / seconds;
            }
        }
        space = currentSpace;
        previousMs = now;
        previousX = x;
        previousY = y;
        return speed;
    }
};
}
