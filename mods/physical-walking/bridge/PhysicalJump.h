// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace walk {
// Head and grip heights in tracking-space metres. A missing grip is NaN.
class PhysicalJump {
public:
    enum class Gesture { None, Hands, Head };
    struct Evidence {
        double rise=0, aboveCrest=0, speed=0, riseTime=0, leftLift=0, rightLift=0;
    } evidence;

    bool traceCandidate=false;
    void reset() { count=0; traceCandidate=false; }

    Gesture sample(double time,double head,double left,double right) {
        traceCandidate=false;
        if (!std::isfinite(time) || !std::isfinite(head)) {
            count=0;
            return Gesture::None;
        }
        const double hands[]{left,right};
        if (count) {
            const Sample& last=ago(0);
            const double dt=time-last.time;
            if (dt<0 || dt>.15 || std::abs(head-last.head)>.035+3.2*dt) count=0;
            else if (dt<.006) return Gesture::None;
            else {
                for (int i=0;i<2;++i) {
                    if (!std::isfinite(last.hands[i]) || !std::isfinite(hands[i]) ||
                        std::abs(last.hands[i]-hands[i])>.05+5.*dt) ++epoch[i];
                }
            }
        }
        if (!count) {
            readyAt=time+.25;
            nextCandidateAt=time;
        }
        history[next]={time,head,{left,right},{epoch[0],epoch[1]}};
        next=(next+1)%capacity;
        count=std::min(count+1,capacity);
        if (time<readyAt || count<3) return Gesture::None;

        // A short velocity window tolerates repeated poses on Frame Gen polls.
        int velocityBase=1;
        while (velocityBase+1<count && time-ago(velocityBase).time<.035) ++velocityBase;
        const auto& base=ago(velocityBase);
        const double speed=(head-base.head)/(time-base.time);
        if (speed<.55) return Gesture::None;

        // Look back from the upswing. An earlier footstep cannot use up the
        // time allowed for the next dip while the player is already walking.
        int bottom=0;
        for (int n=1;n<count && time-ago(n).time<=.40;++n)
            if (ago(n).head<ago(bottom).head) bottom=n;
        const auto& low=ago(bottom);
        const double rise=head-low.head;
        if (rise<.09 || time-low.time>.38) return Gesture::None;
        double crest=low.head;
        for (int n=bottom+1;n<count && low.time-ago(n).time<=.52;++n)
            crest=std::max(crest,ago(n).head);
        if (crest-low.head<.045) return Gesture::None;

        const double leftLift=epoch[0]==low.epoch[0] ? left-low.hands[0]-rise : NAN;
        const double rightLift=epoch[1]==low.epoch[1] ? right-low.hands[1]-rise : NAN;
        const bool handsHelp=leftLift>.04 && rightLift>.04;
        // Credit up to 3 cm of travel on a fast rise. Slower rises still have
        // to clear the original height. Both cases require a preceding dip.
        const double lead=std::clamp((speed-.65)*.05,0.,.03);
        Gesture result=Gesture::None;
        // A strong swing of both arms provides independent evidence earlier in takeoff.
        const bool strongSwing=speed>=.75 && leftLift>.06 && rightLift>.06;
        const double handClearance=strongSwing ? .01 : .03;
        if (handsHelp && rise>=.10 && head>=crest+handClearance) result=Gesture::Hands;
        else if (rise>=.16-lead*.5 && head>=crest+.095-lead) result=Gesture::Head;
        // Also report a plausible upswing that has not yet crossed a threshold.
        // This leaves evidence for missed attempts while the stick is centered.
        traceCandidate=result==Gesture::None && rise>=.12 && head>=crest && time>=nextCandidateAt;
        if (traceCandidate || result!=Gesture::None) {
            evidence={rise,head-crest,speed,time-low.time,leftLift,rightLift};
            nextCandidateAt=time+.55;
        }
        if (result!=Gesture::None) readyAt=time+.8;
        return result;
    }

private:
    struct Sample { double time,head,hands[2]; unsigned epoch[2]; };
    // 160 samples at the shortest accepted interval cover both lookback windows.
    static constexpr int capacity=160;
    std::array<Sample,capacity> history{};
    int next=0,count=0;
    unsigned epoch[2]{};
    double readyAt=0, nextCandidateAt=0;
    const Sample& ago(int n) const { return history[(next+capacity-1-n)%capacity]; }
};
}
