// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace walk {
constexpr unsigned port = 37941;
constexpr std::uint64_t leaseUs = 200000;

struct MovementStick {
    float x, y;
};

enum class CameraEvidence { None, Planted, Uncertain, Stride };

struct Axis {
    CameraEvidence evidence=CameraEvidence::None;
    std::uint64_t newest = 0, until = 0;
    float value = 0;
    bool needsNeutral = true;

    void packet(const char* bytes, int length, std::uint64_t wallUs, std::uint64_t uptimeMs) {
        if (length != 16) return;
        std::uint64_t stamp;
        float axis;
        std::memcpy(&stamp, bytes+4, 8);
        std::memcpy(&axis, bytes+12, 4);
        if (!std::memcmp(bytes,"WCE1",4)) {
            // Optional annotation for precisely this WCL1 acquisition. Old
            // receivers ignore it. It can never arm or extend a movement lease.
            if (stamp==newest && uptimeMs<until) {
                if (axis==1.f) evidence=CameraEvidence::Planted;
                if (axis==2.f) evidence=CameraEvidence::Uncertain;
                if (axis==3.f) evidence=CameraEvidence::Stride;
            }
            return;
        }
        if (std::memcmp(bytes,"WCL1",4)) return;
        if (!std::isfinite(axis) || axis < 0 || axis > 1 || stamp > wallUs ||
            wallUs-stamp >= leaseUs || stamp <= newest) return;
        if (uptimeMs >= until) needsNeutral = true;
        evidence = CameraEvidence::None;
        newest = stamp;
        until = uptimeMs + (leaseUs-(wallUs-stamp))/1000;
        value = axis;
        if (axis == 0) needsNeutral = false;
    }

    MovementStick apply(float x, float y, bool eligible, std::uint64_t now) {
        if (!eligible || !std::isfinite(x) || !std::isfinite(y) || now >= until) {
            needsNeutral = true;
            return {x, y};
        }
        return mix(x,y,needsNeutral ? 0.f : value);
    }

    static MovementStick mix(float x, float y, float value) {
        if (!std::isfinite(x) || !std::isfinite(y)) return {x,y};
        constexpr float nudge = .12f, fullReverse = .50f;
        if (value == 0 || y <= -fullReverse) return {x, y};

        float forward;
        if (y >= 0) {
            const float boost = std::max(0.f, (y-nudge)/(1.f-nudge));
            forward = std::max(y, value + (1.f-value)*boost);
        } else {
            // A small backward nudge can be absorbed by an active stride.
            // Fade the webcam contribution to zero as the stick reaches half travel.
            const float weight = std::min(1.f, (fullReverse+y)/(fullReverse-nudge));
            forward = y + weight*(value + std::min(value, -y));
        }
        if (forward == y) return {x, y};
        const float magnitude = std::hypot(x, forward);
        if (magnitude > 1.f) return {x/magnitude, forward/magnitude};
        return {x, forward};
    }
};
}
