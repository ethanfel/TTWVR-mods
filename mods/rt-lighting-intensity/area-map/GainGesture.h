// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

class GainGesture {
    enum class Phase { idle, opening, adjusting };
    Phase phase = Phase::idle;
    std::uint64_t started = 0, stillSince = 0;
    float reference = 0, low = 0, high = 0;
    int initial = 0, previous = 0;
    bool held = false, moved = false;

    bool steady(float gap, std::uint64_t now, unsigned wait) {
        if (!stillSince || std::max(high, gap) - std::min(low, gap) > .018f) {
            stillSince = now;
            low = high = gap;
        } else {
            low = std::min(low, gap);
            high = std::max(high, gap);
        }
        return now - stillSince >= wait;
    }
public:
    enum class Action { none, anchored, preview, commit, cancel };
    struct Result { Action action; int percent = 0; };
    bool active() const { return phase != Phase::idle; }
    void start(std::uint64_t now, int percent) {
        *this = {};
        phase = Phase::opening;
        initial = previous = percent;
        started = now;
    }
    Result sample(std::uint64_t now, float gap, bool tracked, bool bothTriggers) {
        if (!active()) return {Action::none};
        if (!tracked || !std::isfinite(gap) || gap < 0 || gap > 2.5f ||
            (!bothTriggers && held) || now-started > (phase==Phase::opening ? 3000u : 15000u)) {
            phase = Phase::idle;
            return {Action::cancel};
        }
        if (!bothTriggers) return {Action::none};
        held = true;
        if (phase == Phase::opening) {
            if (gap < .30f) { stillSince = 0; return {Action::none}; }
            if (!steady(gap, now, 300)) return {Action::none};
            reference = (low+high)*.5f;
            phase = Phase::adjusting;
            stillSince = 0;
            return {Action::anchored, initial};
        }
        if (!moved && std::abs(gap-reference) < .024f) return {Action::none};
        moved = true;
        const int steps = static_cast<int>(std::lround((gap-reference)/.025f));
        const int value = std::clamp(initial + steps*5, 5, 150);
        // Keep the hold timer tied to both a stationary gap and an unchanged slider step.
        const bool changed = previous != value;
        if (changed) stillSince = 0;
        previous = value;
        if (steady(gap, now, 500)) {
            phase = Phase::idle;
            return {Action::commit,value};
        }
        return {changed ? Action::preview : Action::none,value};
    }
};
