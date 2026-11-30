// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Axis.h"

namespace walk {
struct OriginalOptions {
    double velocitySensitivity=2.5, minimumMotion=0., stickDeadzone=.15;
    bool autoSprint=true, gradualSprint=true, sprintConsumesAP=true;
    double fullSprintPace=2.;
    double sprintVelocity=4., sprintDelay=0., strideSmoothing=.22;
};

struct DirectedStep {
    MovementStick stick{};
    double intensity=0.;
    bool sprint=false;
    float sprintFraction=0.f;
};

// Physical Walking 1.1 uses absolute headset travel and velocity, independently
// smoothed at 10/s. Stick magnitude is discarded after the direction deadzone.
struct OriginalWalking {
    double previous=-1., lastHeight=0., velocity=0., amplitude=0., instantaneous=0.;
    double sprintSince=-1., sprintEffort=0.;
    double steadyPace=0., recentHeadSpeed=0., lastMotion=-1., startedMoving=-1.;

    // Average pace across the rise and fall of the head once walking. Use a
    // shorter velocity window to recognize a fresh start or a genuine stop.
    double smoothPace(double time, double dt, double headSpeed, double raw, double smoothing) {
        if (smoothing<=0.) return raw;
        if (dt<=0.) return steadyPace;
        recentHeadSpeed+=-std::expm1(-dt/.022)*(headSpeed-recentHeadSpeed);
        if (recentHeadSpeed>.03) {
            if (lastMotion<0. || time-lastMotion>.10) startedMoving=time;
            lastMotion=time;
        }
        const bool starting=startedMoving>=0. && time-startedMoving<.095;
        const bool still=lastMotion<0. || time-lastMotion>.065;
        if (raw==0. || (starting && raw>steadyPace)) {
            steadyPace=raw;
        } else {
            const double response=still && raw<steadyPace ? std::min(.016,smoothing) : smoothing;
            steadyPace+=-std::expm1(-dt/response)*(raw-steadyPace);
        }
        return steadyPace;
    }

    DirectedStep sample(double time, double height, float x, float y, bool eligible,
                        const OriginalOptions& options) {
        if (!eligible || !std::isfinite(time) || !std::isfinite(height)) {
            *this={};
            return {};
        }
        const double dt=time-previous, dy=std::abs(height-lastHeight);
        if (previous<0 || dt<0 || dt>.16 || dy>.12) {
            *this={};
            previous=time;
            lastHeight=height;
            return {};
        }
        if (dt>0) {
            const double weight=std::min(1.,dt*10.);
            instantaneous=options.velocitySensitivity*dy/dt;
            velocity+=weight*(instantaneous-velocity);
            amplitude+=weight*(3.*dy-amplitude);
            previous=time;
            lastHeight=height;
        }
        DirectedStep result;
        const double motion=velocity+amplitude;
        if (motion>=options.minimumMotion) result.intensity=std::min(1.2,motion*1.8);
        if (result.intensity<.03) result.intensity=0.;
        const double pace=smoothPace(time,dt,dt>0 ? dy/dt : 0.,result.intensity,options.strideSmoothing);
        const double magnitude=std::hypot(x,y);
        if (!std::isfinite(magnitude) || magnitude<=0. || magnitude<options.stickDeadzone || result.intensity==0.) {
            sprintSince=-1.;
            sprintEffort=0.;
            return result;
        }
        const double length=std::min(1.,pace); // TTWVR's controller axis is normalized.
        result.stick={float(x/magnitude*length),float(y/magnitude*length)};
        if (!options.autoSprint) { sprintSince=-1.; return result; }
        double fraction=1.;
        bool aboveThreshold=result.intensity>=1. && instantaneous>=options.sprintVelocity;
        if (options.gradualSprint) {
            // Follow sustained effort above full walk without sampling each footfall as a sprint.
            const double response=std::max(.18,options.strideSmoothing);
            sprintEffort+=-std::expm1(-dt/response)*(motion*1.8-sprintEffort);
            fraction=std::clamp((sprintEffort-1.)/(options.fullSprintPace-1.),0.,1.);
            aboveThreshold=pace>=1. && sprintEffort>(sprintSince<0. ? 1.03 : 1.);
        }
        if (aboveThreshold) {
            if (sprintSince<0) sprintSince=time;
            result.sprint=time-sprintSince>=options.sprintDelay;
            if (result.sprint) result.sprintFraction=static_cast<float>(fraction);
        } else sprintSince=-1.;
        return result;
    }
};

// TTWVR 1.1.8 and 1.1.9's movement multiplier for a native sprint.
inline constexpr float fullSprintMultiplier=1.35f;
struct SprintTuning {
    float multiplier, costFraction;
};
inline SprintTuning sprintTuning(bool owned, float fraction, bool consumeAP) {
    if (!owned) return {fullSprintMultiplier,1.f};
    fraction=std::clamp(fraction,0.f,1.f);
    return {1.f+(fullSprintMultiplier-1.f)*fraction,consumeAP ? fraction : 0.f};
}

// TTWVR toggles sprint. Act once per request and release only a sprint we started.
struct SprintOwnership {
    bool requested=false, owned=false;
    template<class Toggle>
    void update(bool want, bool active, Toggle toggle) {
        if (!active) owned=false;
        if (want!=requested) {
            if (want && !active) owned=toggle();
            if (!want && owned && active) toggle();
            if (!want) owned=false;
            requested=want;
        }
    }
};
}
