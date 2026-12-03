// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace walk {
// A normal in-flight pad update can lag its VR poll by a frame. Only release
// a pair of axes that is still identical across consecutive centered polls.
struct StuckStick {
    std::uint32_t pair=0;
    std::uint64_t since=0, previous=0;

    bool observe(std::uint64_t now, bool centered, std::uint32_t axes) {
        if (!centered || !axes) {
            *this={};
            return false;
        }
        if (pair!=axes || now<previous || now-previous>150) {
            pair=axes;
            since=now;
        }
        previous=now;
        return now-since>=65;
    }
};
}
