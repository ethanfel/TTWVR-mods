// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Reach.h"

namespace reach {
struct BodyPose {
    Point head;
    std::array<std::optional<Point>,2> hands;
    std::optional<float> gaze;
};

inline constexpr float pi = 3.14159265f;
inline float angleDelta(float from,float to) { return std::remainder(to-from,2*pi); }
inline float yawOf(Point p) { return std::atan2(p.x,-p.z); }
inline std::optional<float> horizontalGaze(float x,float z) {
    if (std::hypot(x,z)<.45f) return {};
    return std::atan2(x,-z);
}

// Track rotation shared by the hands and head. Absolute hand bearings vary with
// each reach; only changes over a short baseline are evidence of a body turn.
class BodyHeading {
    std::optional<BodyPose> reference;
    BodyPose previous{};
    double referenceTime{}, lastTime{};
    float yaw{}, restOffset{}, referenceYaw{}, targetYaw{}, correction{};
    double restTime{};

    static std::optional<float> span(const BodyPose& p) {
        if (!p.hands[0] || !p.hands[1]) return {};
        Point d=*p.hands[1]-*p.hands[0];
        if (std::hypot(d.x,d.z)<.20f) return {};
        return std::atan2(d.z,d.x);
    }
    static std::optional<float> restingSpan(const BodyPose& p) {
        auto axis=span(p);
        if (!axis) return {};
        Point l=*p.hands[0]-p.head, r=*p.hands[1]-p.head;
        if (std::max(l.y,r.y)>-.36f || std::abs(l.y-r.y)>.18f ||
            std::abs(std::hypot(l.x,l.z)-std::hypot(r.x,r.z))>.17f) return {};
        return axis;
    }
    static bool agree(float a,float b) {
        return a*b>0 && std::abs(a-b)<=.50f*std::max(std::abs(a),std::abs(b));
    }
    static float turn(const BodyPose& a,const BodyPose& b,const BodyPose& prior, float& step) {
        std::array<std::optional<float>,2> handTurn;
        std::array<float,2> reachTravel{};
        for (int h=0;h<2;++h) {
            if (!a.hands[h] || !b.hands[h]) continue;
            Point before=*a.hands[h]-a.head, after=*b.hands[h]-b.head;
            if (std::min(std::hypot(before.x,before.z),std::hypot(after.x,after.z))<.085f) continue;
            reachTravel[h]=std::hypot(after.y-before.y,
                                      std::hypot(after.x,after.z)-std::hypot(before.x,before.z));
            handTurn[h]=angleDelta(yawOf(before),yawOf(after));
        }
        auto axisA=span(a), axisB=span(b);
        std::optional<float> pair;
        if (axisA && axisB) pair=angleDelta(*axisA,*axisB);
        // Shoulders can turn beneath a stationary head. Requiring both hand
        // bearings and the signed span to turn together rejects one-arm reaches.
        if (pair && handTurn[0] && handTurn[1] && agree(*pair,*handTurn[0]) && agree(*pair,*handTurn[1])) {
            if (auto oldAxis=span(prior)) step=angleDelta(*oldAxis,*axisB);
            return *pair;
        }
        if (a.gaze && b.gaze && prior.gaze) {
            float headTurn=angleDelta(*a.gaze,*b.gaze);
            for (int h=0;h<2;++h) {
                if (!handTurn[h] || !agree(*handTurn[h],headTurn)) continue;
                // Prefer a hand maintaining its height and distance to the body.
                // A still offhand vetoes a glance accompanied by a single arm reach.
                if (!handTurn[1-h] || agree(*handTurn[1-h],headTurn) ||
                    (reachTravel[1-h]>.02f && reachTravel[h]<.012f)) {
                    step=angleDelta(*prior.gaze,*b.gaze);
                    return headTurn;
                }
            }
        }
        return 0;
    }
    void anchor(const BodyPose& p,double now) {
        reference=p; referenceTime=now; referenceYaw=targetYaw;
    }
public:
    Heading frame;
    float radians() const { return yaw; }
    float frameCorrection() const { return correction; }
    float residual() const { return angleDelta(yaw,targetYaw); }
    void interrupt() { reference.reset(); restTime=0; }
    bool align(const BodyPose& p,double now) {
        if (!p.gaze) return false;
        yaw=*p.gaze; frame.set(std::sin(yaw),-std::cos(yaw));
        auto hands=restingSpan(p);
        restOffset=hands?angleDelta(yaw,*hands):0;
        if (std::abs(restOffset)>.35f) restOffset=0;
        targetYaw=yaw; correction=0;
        anchor(p,now); previous=p; lastTime=now; restTime=0;
        return true;
    }
    // True means the coordinate frame was reacquired discontinuously. The
    // caller must discard old gesture samples rather than count it as a reach.
    bool update(const BodyPose& p,double now) {
        const double dt=now-lastTime;
        const bool gap=!reference || dt>.125 || dt<0;
        if (gap) { anchor(p,now); restTime=0; }
        lastTime=now;
        const double interval=now-referenceTime;
        float step=0;
        targetYaw=referenceYaw+turn(*reference,p,previous,step);
        const float measuredLimit=8.f*float(std::max(0.,dt));
        float prediction=yaw+std::clamp(step,-measuredLimit,measuredLimit);
        // Brief reliable rest observations can be the only absolute reference
        // during a turn. Retain the observation and settle toward it even
        // after a hand leaves the resting pose.
        bool anchored=false;
        if (auto axis=restingSpan(p); axis && p.gaze &&
            std::abs(angleDelta(*axis-restOffset,*p.gaze))<.21f) {
            restTime+=std::max(dt,0.);
            float restYaw=*axis-restOffset;
            if (gap || std::abs(angleDelta(targetYaw,restYaw))>.32f) {
                targetYaw=restYaw;
                anchored=true;
            } else if (restTime>.10) {
                targetYaw+=angleDelta(targetYaw,restYaw)*float(-std::expm1(-dt/.45));
                anchored=true;
            }
        } else restTime=0;
        correction=0;
        if (gap) yaw=targetYaw;
        else {
            float residual=angleDelta(prediction,targetYaw);
            correction=std::clamp(residual*float(-std::expm1(-dt/.16)),
                                  -float(dt)*1.3f,float(dt)*1.3f);
            yaw=prediction+correction;
        }
        yaw=std::remainder(yaw,2*pi);
        frame.set(std::sin(yaw),-std::cos(yaw));
        previous=p;
        if (anchored || interval>=.085) anchor(p,now);
        return gap;
    }
};
}
