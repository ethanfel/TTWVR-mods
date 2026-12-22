// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Reach.h"

namespace reach {
inline Match sidewaysRetry(const std::vector<Example>& examples,int hand,const Trace& trace) {
    if (trace.history.size()<3) return {};
    const auto& end=trace.history.back();
    Match zone=supportedZone(examples,hand,end.point);
    if (zone.slot==none) return {};
    // Use the entire recent move within the zone. Selecting any diagonal
    // subsegment of a longer motion would turn ordinary grips into draws.
    const Frame* start=&end;
    for (auto it=trace.history.rbegin()+1;it!=trace.history.rend();++it) {
        if (end.time-it->time>.40) break;
        if (length(end.point-it->point)>.075f) return {};
        start=&*it;
    }
    Point delta=end.point-start->point;
    float side=std::abs(delta.x);
    if (end.time-start->time<.045 || side<.028f || std::hypot(delta.y,delta.z)>.65f*side) return {};
    return supportedZone(examples,hand,start->point).slot==zone.slot ? zone : Match{};
}

struct Hover {
    Match active, pending;
    Point confirmed{};
    double pendingSince{};
    // The returned edge sends a single pulse. The grip consumes `active` from
    // this same update, even if the player pauses after feeling the pulse.
    bool update(const std::vector<Example>& examples,int hand,const Trace& trace,bool squeezing=false) {
        if (trace.history.size()<2) { *this={}; return false; }
        const auto& frame=trace.history.back();
        auto stroke=trace.stroke();
        Match current=stroke ? recognize(examples,hand,stroke) : sidewaysRetry(examples,hand,trace);
        if (current.slot==none && hand==1 && frame.point.y>-.24f && stroke && approachingShoulder(*stroke))
            current=shoulderPocket(examples,hand,frame);
        if (current.slot==active.slot && current.slot!=none) {
            active=current;
            confirmed=frame.point;
            pending={};
            return false;
        }
        if (active.slot!=none && length(frame.point-confirmed)>.045f) active={};
        if (current.slot==none) { pending={}; return false; }
        // A reach can cross another holster on the way. Cue on arrival,
        // once the hand slows, while still accepting a decisive fast squeeze.
        if (!squeezing) {
            auto earlier=trace.history.rbegin();
            while (earlier+1!=trace.history.rend() && frame.time-earlier->time<.045) ++earlier;
            double dt=frame.time-earlier->time;
            if (dt<.025 || length(frame.point-earlier->point)>.50*dt) {
                pending={};
                return false;
            }
        }
        if (pending.slot!=current.slot) pendingSince=frame.time;
        pending=current;
        if (!squeezing && frame.time-pendingSince<.035) return false;
        active=current;
        confirmed=frame.point;
        pending={};
        return true;
    }
};
}
