// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace walk {
// Heights in tracking-space metres. A missing controller is represented by NaN.
struct PhysicalJump {
    enum class Gesture { None, Hands, Head };
private:
    double last=-1, previous=0;
    double peak=0, trough=0;
    double dipAt=-1, bottomAt=0, readyAt=0;
    double bottomHands[2]{}, previousHands[2]{};
    bool continuous[2]{};

public:
    Gesture sample(double time,double head,double left,double right) {
        const double hands[]{left,right};
        if (!std::isfinite(time) || !std::isfinite(head)) {
            *this={};
            return Gesture::None;
        }
        const double dt=time-last;
        if (last<0 || dt<0 || dt>.15 || std::abs(head-previous)>.035+3.2*dt) {
            last=time;
            previous=peak=head;
            dipAt=-1;
            readyAt=time+.25;
            std::copy(hands,hands+2,previousHands);
            return Gesture::None;
        }
        // Both controller polling paths can deliver a pose for the same frame.
        if (dt<.004) return Gesture::None;
        last=time;
        const double speed=(head-previous)/dt;
        previous=head;
        for (int i=0;i<2;++i) {
            if (!std::isfinite(hands[i]) || !std::isfinite(previousHands[i]) ||
                std::abs(hands[i]-previousHands[i])>.05+5.*dt) continuous[i]=false;
            previousHands[i]=hands[i];
        }
        if (time<readyAt) {
            peak=head;
            return Gesture::None;
        }
        if (dipAt<0) {
            // Remember the previous crest so another ordinary running step has
            // to clear it as well. Gradually follow changes in standing height.
            peak=std::max(head,peak-.05*dt);
            if (peak-head<.05 || speed>=0.) return Gesture::None;
            dipAt=bottomAt=time;
            trough=head;
            for (int i=0;i<2;++i) {
                bottomHands[i]=hands[i];
                continuous[i]=std::isfinite(hands[i]);
            }
        }
        if (time-dipAt>.55) {
            dipAt=-1;
            peak=head;
            return Gesture::None;
        }
        if (head<trough) {
            trough=head;
            bottomAt=time;
            std::copy(hands,hands+2,bottomHands);
        }
        const double rise=head-trough;
        if (speed<.55 || time-bottomAt>.32) return Gesture::None;
        // An upswing must lift both grips relative to the rising head.
        const bool handsHelp=continuous[0] && continuous[1] &&
            hands[0]-bottomHands[0]>rise+.045 && hands[1]-bottomHands[1]>rise+.045;
        Gesture gesture=Gesture::None;
        if (handsHelp && rise>=.10 && head>=peak+.035) gesture=Gesture::Hands;
        else if (rise>=.16 && head>=peak+.095) gesture=Gesture::Head;
        if (gesture!=Gesture::None) {
            dipAt=-1;
            readyAt=time+.8;
        }
        return gesture;
    }
};
}
