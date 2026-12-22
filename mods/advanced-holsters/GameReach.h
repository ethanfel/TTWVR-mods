// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "calibrator/BodyHeading.h"
#include "calibrator/Hover.h"
#include "calibrator/Profile.h"

namespace holsters {
// Native favorites are zero-based. Calibrator order is thighs, shoulder,
// left/right chest, left/right belly, then lower back.
constexpr std::array<int,reach::slots> favorite={6,7,0,4,5,2,1,3};
inline int mapped(int slot) { return unsigned(slot)<favorite.size()?favorite[slot]:-1; }

struct ReachHand {
    reach::Trace trace;
    reach::Hover hover;
    reach::Grip grip;
    int request=-1, contact=-1;
    double pressed{},sampled{},released{};
    int releaseSlot=-1;
    bool edge{},up{},tap{};
    reach::Point point{};
    float matchDistance=1.f;
    reach::RankedSlots ranking;

    void sample(const std::vector<reach::Example>& examples,int h,reach::Point p,float value,double now,float yaw,std::optional<float> gaze={}) {
        if (sampled && (now-sampled>.125 || now<sampled)) *this={};
        bool held=grip.down;
        edge=grip.update(true,value);
        up=held && !grip.down;
        sampled=now;
        point=p;
        trace.add(now,p,yaw,gaze);
        tap=grip.armed && hover.update(examples,h,trace,edge);
        contact=mapped(hover.active.slot);
        matchDistance=hover.active.distance;
        if (edge || up) {
            reach::recognize(examples,h,trace.stroke(),&ranking);
            if (edge) { request=contact; pressed=now; releaseSlot=-1; }
            if (up) { releaseSlot=contact; released=now; request=-1; }
            // New reaches must originate on this side of the button edge.
            trace.history.clear();
            trace.add(now,p,yaw,gaze);
            hover={};
        }
        // Keep the accepted location visible to companion mods during the
        // grip edge and for a short withdrawal. Never authorize a second draw.
        if (edge || up) edgePoint=p;
        if (!edge && grip.down && pressed && now-pressed<.22 && reach::length(p-edgePoint)<.055f && contact<0)
            contact=pressedSlot;
        if (edge) pressedSlot=request;
        if (up) pressedSlot=-1;
    }
    void adjust(const reach::FrameCorrection& change) {
        trace.adjust(change);
        edgePoint=change.apply(edgePoint);
    }
    int nearby(double now) const {
        if (!sampled || now-sampled>.125) return -1;
        if (!grip.down && releaseSlot>=0 && now-released<.08) return releaseSlot;
        return contact;
    }
    int weaponReturn(const std::vector<reach::Example>& examples,int h,double now) const {
        if (!sampled || now-sampled>.125 || trace.history.empty()) return -1;
        // A held item can pass through its pocket at speed or be released
        // after tracking recovered with the grip closed. Neither needs a
        // second draw motion or an armed grip edge.
        auto zone=reach::supportedZone(examples,h,point,.115f);
        if (zone.slot==reach::none) zone=reach::shoulderPocket(examples,h,trace.history.back());
        return zone.slot!=reach::none ? mapped(zone.slot) : nearby(now);
    }
    int take(double now) {
        int result=grip.down && now-sampled<=.125 && now-pressed<.22 ? request:-1;
        request=-1;
        return result;
    }
private:
    int pressedSlot=-1;
    reach::Point edgePoint{};
};
struct GameReach {
    std::vector<reach::Example> examples;
    reach::BodyHeading heading;
    bool aligned{};
    ReachHand hands[2];
    void interrupt() { heading.interrupt(); hands[0]={}; hands[1]={}; }
    void clear() { aligned=false; heading={}; interrupt(); }
    void sample(const reach::BodyPose& pose,const float (&grips)[2],double now) {
        if (!aligned) aligned=heading.align(pose,now);
        if (!aligned) return;
        if (heading.update(pose,now)) { hands[0]={}; hands[1]={}; }
        if (std::abs(heading.frameCorrection())>1.e-6f) {
            reach::FrameCorrection change(heading.frameCorrection());
            for (auto& hand:hands) hand.adjust(change);
        }
        for (int h=0;h<2;++h) {
            if (!pose.hands[h]) { hands[h]={}; continue; }
            hands[h].sample(examples,h,heading.frame.relative(*pose.hands[h],pose.head),grips[h],now,heading.radians(),pose.gaze);
        }
    }
};
}
