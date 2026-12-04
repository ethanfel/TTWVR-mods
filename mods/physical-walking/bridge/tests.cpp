// SPDX-License-Identifier: GPL-3.0-only
#include "Axis.h"
#include "PaceStealth.h"
#include "Trip.h"
#include "StuckStick.h"
#include <cassert>
#include <limits>

int main() {
    using Stealth=walk::PaceStealth;
    assert(Stealth::sample(0.f,1200)==0 && Stealth::sample(NAN,1200)==0);
    assert(Stealth::sample(1.f,1200)==0 && Stealth::sample(1.2f,1200)==0);
    assert(Stealth::multiplier(0,1000)==1.f);
    float previousGain=.25f;
    for (int step=1;step<=100;++step) {
        auto sample=Stealth::sample(step/100.f,1200);
        const float gain=Stealth::multiplier(sample,1000);
        assert(gain>=previousGain && gain<=1.f && gain-previousGain<.012f);
        assert(Stealth::multiplier(sample,1200)==1.f);
        previousGain=gain;
    }
    assert(std::abs(Stealth::multiplier(Stealth::sample(.5f,1200),1199)-.625f)<.00002f);
    walk::StuckStick stuck;
    constexpr unsigned stale=(22649u<<16)|11841u; // Windows drift capture.
    assert(!stuck.observe(1000,true,stale));
    assert(!stuck.observe(1032,true,stale));
    assert(stuck.observe(1065,true,stale));
    assert(!stuck.observe(1080,true,0));       // Native pad released.
    assert(!stuck.observe(1100,true,stale));
    assert(!stuck.observe(1150,true,stale+1)); // A new direction gets its own window.
    assert(!stuck.observe(1200,true,stale+1));
    assert(!stuck.observe(1215,false,stale+1)); // Stick touched, menu, or tracking loss.
    assert(!stuck.observe(1230,true,stale+1));
    assert(!stuck.observe(1450,true,stale+1)); // Polling paused.
    assert(!stuck.observe(1460,true,stale+1));
    walk::Trip trip;
    trip.sample(1,0,0,70,1000);
    assert(trip.sample(1,0,0,70,1100)==0.);
    assert(std::abs(trip.sample(1,42,56,70,1200)-10.)<1.e-6);
    assert(trip.sample(1,42,56,70,1200)==0.);
    assert(std::abs(trip.metres-1.)<1.e-6);
    assert(trip.sample(1,9042,56,70,1300)==0.); // Warp in one world.
    assert(trip.sample(2,0,0,70,1400)==0.);     // Interior transition.
    assert(trip.sample(2,120,0,70,2200)==0.);   // Long frame gap.
    trip.interrupt();                // Menu or save load in the same cell.
    assert(trip.sample(2,0,0,70,2300)==0.);
    trip.sample(2,0,10,100,2400);
    assert(std::abs(trip.metres-1.1)<1.e-6);
    walk::Axis a;
    std::uint64_t wall=1000000, tick=1000;
    auto put=[&](float v,unsigned delay=0,const char* tag="WCL1") {
        ++wall; char bytes[16];
        auto stamp=wall-delay;
        std::memcpy(bytes,tag,4); std::memcpy(bytes+4,&stamp,8); std::memcpy(bytes+12,&v,4);
        a.packet(bytes,sizeof(bytes),wall,tick);
    };
    auto apply=[&](float x=0,float y=0,bool play=true){return a.apply(x,y,play,tick);};
    auto near=[](float a,float b){return std::abs(a-b)<1.e-5f;};
    auto expect=[&](float x,float y,float outX,float outY,bool play=true){
        auto stick=apply(x,y,play);
        assert(near(stick.x,outX) && near(stick.y,outY));
    };

    put(.35f); expect(0,0,0,0);
    expect(.3f,-.2f,.3f,-.2f);
    put(0); put(.75f); expect(0,0,0,.75f);
    expect(.18f,.04f,.18f,.75f);
    expect(-.18f,-.08f,-.18f,.75f);
    expect(.4f,0,.4f,.75f);
    auto diagonal=apply(-1,0);
    assert(near(std::hypot(diagonal.x,diagonal.y),1) && near(diagonal.y/diagonal.x,-.75f));
    assert(apply(0,.6f).y>.75f);
    expect(0,1,0,1);
    expect(0,-.7f,0,-.7f);
    expect(0,0,0,.75f);  // Same poll lease. No new packet or step is needed.
    put(0); expect(.27f,.33f,.27f,.33f);
    put(.35f); expect(0,0,0,.35f);
    put(.02f); expect(0,.1f,0,.1f);
    for (float speed : {.01f,.35f,.85f,1.f}) {
        put(speed);
        float previous=-1.f;
        for (int i=-1000;i<=1000;++i) {
            float y=i/1000.f, mixed=apply(0,y).y;
            assert(mixed>=previous-.00001f && mixed-previous<.006f);
            assert(mixed>=y-.00001f && mixed<=1.00001f);
            previous=mixed;
        }
    }

    expect(.25f,.3f,.25f,.3f,false);
    put(.85f); put(.85f,0,"WCS1"); expect(0,0,0,0);
    put(0); put(.75f); tick+=201; expect(.25f,.3f,.25f,.3f);
    put(.75f); expect(0,0,0,0);
    put(0); put(.75f,300000); expect(0,0,0,0);
    put(std::numeric_limits<float>::quiet_NaN()); expect(0,0,0,0);
    put(0); put(.35f); expect(0,0,0,.35f);
    const auto deadline=a.until;
    char evidence[16]={'W','C','E','1'};
    std::memcpy(evidence+4,&a.newest,8);
    float uncertain=2.f;
    std::memcpy(evidence+12,&uncertain,4);
    a.packet(evidence,16,wall,tick);
    assert(a.evidence==walk::CameraEvidence::Uncertain && a.until==deadline && near(a.value,.35f));
    put(.40f);
    a.packet(evidence,16,wall,tick);
    assert(a.evidence==walk::CameraEvidence::None);
    std::memcpy(evidence+4,&a.newest,8);
    a.packet(evidence,16,wall,a.until);
    assert(a.evidence==walk::CameraEvidence::None);
    auto invalid=apply(std::numeric_limits<float>::quiet_NaN(),-.125f);
    assert(std::isnan(invalid.x) && invalid.y==-.125f);
    put(.35f); expect(0,0,0,0);
}
