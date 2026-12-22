// SPDX-License-Identifier: GPL-3.0-only
#include "../GameReach.h"
#include <cassert>
#include <sstream>
using namespace reach;
int main() {
    constexpr Point ends[]={{-.24f,-.79f,0},{.24f,-.79f,0},{.20f,-.15f,-.08f},{-.14f,-.26f,.11f},
        {.14f,-.26f,.11f},{-.14f,-.52f,.14f},{.14f,-.52f,.14f},{0,-.55f,-.24f}};
    constexpr int expected[]={7,8,1,5,6,3,2,4};
    const Point start{.06f,-.41f,.53f};
    auto path=[&](Point end,int n) {
        float t=std::min(n/35.f,1.f);
        return Point{start.x+(end.x-start.x)*t,start.y+(end.y-start.y)*t,start.z+(end.z-start.z)*t};
    };
    holsters::GameReach game;
    for (int h=0;h<2;++h) for (int slot=0;slot<slots;++slot) if(allowed(h,slot)) {
        Trace t;
        for(int i=0;i<44;++i) t.add(i*.01,path(ends[slot],i));
        game.examples.push_back({h,slot,0,start,*t.stroke()});
    }
    for (int h=0;h<2;++h) for (int slot=0;slot<slots;++slot) if(allowed(h,slot)) {
        game.clear();
        float squeeze[2]{};
        BodyPose pose{{0,1.65f,0},{},0.f};
        auto frame=[&](int i,Point p) {
            pose.hands[h]=Point{p.x,pose.head.y+p.y,-p.z};
            game.sample(pose,squeeze,1.+i*.01);
        };
        auto& hand=game.hands[h];
        for(int i=0;i<=65;++i) frame(i,path(ends[slot],i));
        assert(hand.nearby(1.65)+1==expected[slot]);
        assert(hand.take(1.65)==-1);
        squeeze[h]=.85f;
        frame(66,ends[slot]);
        assert(hand.take(1.66)+1==expected[slot]);
        assert(hand.take(1.66)==-1);
        frame(67,ends[slot]);
        assert(hand.nearby(1.67)+1==expected[slot] && hand.take(1.67)==-1);
        pose.hands[h].reset();game.sample(pose,squeeze,1.68);
        assert(hand.nearby(1.68)==-1);
        frame(69,ends[slot]);
        assert(hand.take(1.69)==-1);
        squeeze[h]=0; frame(70,ends[slot]); squeeze[h]=1;frame(71,ends[slot]);
        assert(hand.take(1.71)==-1);
    }
    // After tracking resumes with the grip closed there is no new edge.
    // Classic must still observe a tracked weapon entering a return pocket.
    auto trained=game.examples;
    for (auto e:game.examples) {e.route=1;trained.push_back(e);}
    holsters::ReachHand holding;
    holding.sample(trained,1,ends[1],1.f,1.,0.f);
    assert(!holding.grip.armed && holding.take(1.)==-1);
    assert(holding.weaponReturn(trained,1,1.)==7);
    assert(holding.weaponReturn(trained,1,1.2)==-1);
    holding.sample(trained,1,start,1.f,1.3,0.f);
    assert(holding.weaponReturn(trained,1,1.3)==-1 && holding.take(1.3)==-1);
    std::istringstream bad("0 9 2");assert(readProfile(bad).empty());
}
