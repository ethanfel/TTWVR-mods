// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Axis.h"

namespace walk {
enum class Mode { Webcam, Physical, Combined, Original };

// Estimate height near the neck so looking down around a planted neck does not
// resemble a small step. Input is a tracking-space OpenXR pose, in metres.
inline double neckHeight(float y, const float* q) {
    const double x=q[0], v=q[1], z=q[2], w=q[3];
    const double norm=x*x+v*v+z*z+w*w;
    if (!(norm>.85 && norm<1.15)) return NAN;
    const double forwardY=2.*(w*x-v*z)/norm, upY=1.-2.*(x*x+z*z)/norm;
    return y-.09*forwardY-.12*upY;
}

struct PhysicalGait {
    static constexpr unsigned build=25;
    double previous=-1, raw=0, filtered=0, extremum=0, extremeTime=0;
    double lastEdge=-1, motionAt=-1, fineMotionAt=-1, level=0, rate=0, range=0, quiet=0;
    int direction=0, halves=0;
    bool prepared=false;

    double sample(double t, double height, bool eligible) {
        if (!eligible || !std::isfinite(t) || !std::isfinite(height)) {
            *this={};
            return 0;
        }
        if (previous>=0 && t==previous) return level;
        const double dt=t-previous;
        if (previous<0 || dt<=0 || dt>.16 || std::abs(height-raw)>.12) {
            *this={};
            previous=extremeTime=t;
            raw=filtered=extremum=fastHeight=fastExtreme=height;
            return 0;
        }
        previous=t;
        raw=height;
        const double heightFilter=halves==1 && !walking ? .020 : .035;
        const double delta=(height-filtered)*(-std::expm1(-dt/heightFilter));
        filtered+=delta;
        fastHeight+=(height-fastHeight)*(-std::expm1(-dt/.009));
        const double velocity=delta/dt;
        if (!prepared) {
            quiet=std::abs(velocity)<.065 ? quiet+dt : 0.;
            prepared=quiet>=.16;
            extremum=filtered;
            extremeTime=t;
            return 0;
        }
        if (std::abs(velocity)>.035) motionAt=t;
        if (std::abs(velocity)>.022) fineMotionAt=t;
        if (!direction) {
            if (std::abs(filtered-extremum)<.003) {
                if (std::abs(velocity)<.02) extremeTime=t;
                return 0;
            }
            edgeHeight=extremum;
            lastEdge=extremeTime;
            direction=filtered>extremum ? 1 : -1;
            fastExtreme=fastHeight;
        }
        if (direction*(fastHeight-fastExtreme)>0) fastExtreme=fastHeight;
        const double excursion=direction*(filtered-extremum);
        if (excursion>=0) {
            extremum=filtered;
            extremeTime=t;
        } else if (excursion<-.003) {
            // A completed half-cycle has a peak, a trough, and an elapsed time.
            // A single bend or a tracking-space height change cannot start a walk.
            const double period=extremeTime-lastEdge;
            const double span=std::abs(extremum-edgeHeight);
            if (lastEdge>=0 && period>=.115 && period<=.55 && span>=.007 && span<=.105) {
                ++halves;
                // Sum the rise and fall to estimate cadence. Unequal motion in
                // the two halves of one step should produce one sustained speed.
                const bool fullCycle=previousPeriod>0;
                const double hz=fullCycle ? 1./(previousPeriod+period) : .5/period;
                const double amplitude=fullCycle ? (previousSpan+span)*.5 : span;
                const double gain=halves==1 && !walking ? 1. : .42;
                rate+=gain*(hz-rate);
                range+=gain*(amplitude-range);
                previousPeriod=period;
                previousSpan=span;
                if (halves>=2) walking=true;
                lastStride=extremeTime;
            } else {
                halves=0;
                previousPeriod=0;
            }
            lastEdge=extremeTime;
            edgeHeight=extremum;
            direction=-direction;
            fastExtreme=fastHeight;
            extremum=filtered;
            extremeTime=t;
        }
        const double still=t-motionAt;
        if (still>.245 || (lastEdge>=0 && t-lastEdge>.65)) {
            halves=0;
            lastEdge=-1;
            level=0;
            direction=0;
            previousPeriod=0;
            walking=false;
            extremum=filtered;
            extremeTime=t;
        } else {
            const double pace=std::clamp(.22+.32*(rate-.9)+2.5*(range-.012),.18,.85);
            // Ease into motion as the second valid stroke reverses. The full pace
            // still requires the normal 3 mm reversal used for cadence estimation.
            const double stroke=direction*(extremum-edgeHeight);
            const double period=extremeTime-lastEdge;
            const bool secondStroke=halves==1 && period>=.115 && period<=.55 &&
                stroke>=.008 && stroke<=.105;
            const bool reversed=direction*(fastExtreme-fastHeight)>.00085 ||
                (excursion<-.0007 && velocity*direction<-.030);
            // An irregular half-step can interrupt the estimate. Carry the last
            // pace for at most one expected interval while motion continues.
            if (walking && t-lastStride>std::clamp(.70/std::max(rate,1.),.32,.62) && halves<2)
                walking=false;
            double drive=0.;
            if (walking) drive=pace;
            else if (secondStroke && reversed) drive=std::min(.29,pace);

            // A genuinely quiet headset can release sooner after a brisk step.
            // Small continued motions at a slow stride's extrema retain its pace.
            const double release=std::clamp(.37/std::max(rate,1.),.17,.238);
            const double quietFade=(release-(t-fineMotionAt))/.085;
            const double strideFade=(.245-still)/.115;
            const double motion=std::clamp(std::min(quietFade,strideFade),0.,1.);
            const double target=drive*motion;
            const bool settling=drive==0 || motion<1.;
            double response=.16;
            if (settling) response=.018;
            else if (halves<3 && level<.8*drive) response=.030;
            level+=(target-level)*(-std::expm1(-dt/response));
            if (level<.008) level=0;
        }
        return level;
    }
private:
    double edgeHeight=0, fastHeight=0, fastExtreme=0;
    double previousPeriod=0, previousSpan=0, lastStride=-1;
    bool walking=false;
};

struct CombinedGait {
    double supportAt=-1;
    float pace=0;
    float sample(double t, const Axis& camera, double head, bool eligible, std::uint64_t now) {
        if (!eligible || camera.needsNeutral || now>=camera.until || camera.evidence==CameraEvidence::None) {
            *this={};
            return eligible && !camera.needsNeutral && now<camera.until ? camera.value : 0.f;
        }
        if (camera.evidence==CameraEvidence::Planted) {
            *this={};
            return camera.value;
        }
        if (camera.evidence==CameraEvidence::Stride && camera.value>.08f) {
            supportAt=t;
            pace=camera.value;
            return camera.value;
        }
        const double age=t-supportAt;
        if (supportAt<0 || age<0 || age>=.45 || head<=.05) return camera.value;
        const double weight=std::clamp((.45-age)/.20,0.,1.);
        const float carried=static_cast<float>(std::min<double>(pace,head)*weight);
        return std::max(camera.value,carried);
    }
};
}
