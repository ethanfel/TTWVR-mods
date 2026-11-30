// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace holsters {
// The game thread locates the holster. The controller poll delivers each entry once.
struct Touch {
    int slot = -1, latched = -1, candidate = -1;
    std::uint32_t sampled{}, changed{};

    void locate(int nearest, std::uint32_t now) {
        slot = nearest;
        sampled = now;
    }
    int poll(bool tracked, std::uint32_t now) {
        if (!tracked || now - sampled >= 150) {
            *this = {};
            return -1;
        }
        if (slot != candidate) {
            candidate = slot;
            changed = now;
        }
        if (slot == latched)
            return -1;
        // First contact is immediate. Brief exits and flicker between overlapping
        // holsters should not produce extra taps.
        if (latched >= 0 && now - changed < (slot < 0 ? 100u : 55u))
            return -1;
        latched = slot;
        return slot;
    }
};

// Each controller owns its modifier. A partial release never changes a draw.
struct Hand {
    bool trigger{}, grip{}, alternate{}, mute{}, eligible{};
    void sample(bool tracked, float triggerValue, float gripValue, bool hovering) {
        if (!tracked) {
            *this = {};
            return;
        }
        bool pressed = triggerValue >= (trigger ? .35f : .55f);
        bool grabbed = gripValue >= (grip ? .35f : .55f);
        if (!grabbed) {
            eligible = true;
            alternate = false;
        }
        if (eligible && grabbed && !grip) {
            alternate = pressed;
            if (pressed && hovering)
                mute = true;
        }
        if (!pressed)
            mute = false;
        trigger = pressed;
        grip = grabbed;
    }
    bool selected() const { return grip ? alternate : trigger; }
};
} // namespace holsters
