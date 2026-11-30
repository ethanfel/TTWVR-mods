// SPDX-License-Identifier: GPL-3.0-only
#include "PhysicalGait.h"
#include "TestLane.h"
#include "OriginalWalking.h"
#include <cassert>
#include <cstdio>


static void checkOriginalWalking() {
    walk::OriginalOptions o;
    o.strideSmoothing=0.; // Reference response used before between-step smoothing.
    for (int hz : {30,72,90,120}) {
        walk::OriginalWalking gait;
        walk::DirectedStep step;
        const double dt=1./hz;
        // A stationary stick cannot move the lane. Then use fixed vertical speed
        // so the original filters have an independent closed-form expectation.
        for (int i=0;i<=hz;++i)
            assert(gait.sample(i*dt,1.6,.5,0,true,o).stick.x==0.);
        for (int i=1;i<=hz;++i) {
            step=gait.sample(1.+i*dt,1.6+i*dt*.1,.2,-.2,true,o);
            const double expected=(1.-std::pow(1.-10.*dt,i))*(.1*2.5+3.*.1*dt)*1.8;
            assert(std::abs(step.intensity-expected)<1.e-7);
            assert(std::abs(step.stick.x-expected/std::sqrt(2.))<1.e-6 && step.stick.y==-step.stick.x);
        }
        step=gait.sample(2.,1.7,-1,0,true,o);
        assert(step.stick.x<-.45 && step.stick.y==0.);
        assert(gait.sample(2.,1.7,.14,0,true,o).stick.x==0.);
        assert(gait.sample(2.,1.7,0,1,false,o).stick.y==0.);
        assert(gait.sample(3.,1.5,0,1,true,o).stick.y==0.);
        assert(gait.sample(3.5,1.75,0,1,true,o).intensity==0.);
    }
    walk::OriginalWalking gait;
    o.gradualSprint=false;
    o.sprintDelay=.04;
    bool sprint=false;
    for (int i=0;i<20;++i) {
        auto step=gait.sample(i*.01,1.5+i*.02,0,1,true,o);
        if (i<5) assert(!step.sprint);
        sprint|=step.sprint;
        assert(std::hypot(step.stick.x,step.stick.y)<=1.);
    }
    assert(sprint);
    assert(!gait.sample(.20,1.9,0,0,true,o).sprint);
    o.autoSprint=false;
    assert(!gait.sample(.21,1.92,0,1,true,o).sprint);
    o.minimumMotion=6.;
    assert(gait.sample(.22,1.94,0,1,true,o).intensity==0.);
    lab::TestLane lane; lane.placed=true;
    lane.advance(-1.,.1,1.);
    assert(lane.east==.1 && lane.north==-.1 && std::abs(lane.distance-std::sqrt(.02))<1.e-8);
    walk::SprintOwnership owner; int flips=0; bool active=false;
    auto toggle=[&] { ++flips; return active=!active; };
    owner.update(true,active,toggle);owner.update(true,active,toggle);
    assert(active && flips==1);
    owner.update(false,active,toggle);assert(!active && flips==2);
    active=true; // User started sprint manually.
    owner.update(true,active,toggle);owner.update(false,active,toggle);
    assert(active && flips==2);
    active=false;
    owner.update(true,active,toggle);active=false; // Player canceled or ran out of AP.
    owner.update(true,active,toggle);owner.update(false,active,toggle);
    assert(!active && flips==3);
}

static void checkSprintRamp() {
    for (int hz : {30,72,90,120}) {
        walk::OriginalOptions options;
        walk::OriginalWalking gait;
        double time=0., height=1.6;
        // Constant absolute vertical speed, with direction changes to stay near rest height.
        auto march=[&](double speed) {
            walk::DirectedStep step;
            for (int i=0;i<hz*3;++i) {
                time+=1./hz;
                height+=(i%(hz/2)<hz/4 ? 1. : -1.)*speed/hz;
                step=gait.sample(time,height,0,1,true,options);
            }
            return step;
        };
        assert(!march(.16).sprint);
        const auto jog=march(.30), run=march(.39), fast=march(.55);
        assert(jog.sprint && jog.stick.y==1.f && jog.sprintFraction>.3f);
        assert(run.sprintFraction>jog.sprintFraction+.2f && run.sprintFraction<1.f);
        assert(fast.sprintFraction==1.f && fast.stick.y==1.f);
        assert(!march(.12).sprint);
        assert(!gait.sample(time,height,0,0,true,options).sprint);
        assert(!gait.sample(time,height,0,1,false,options).sprint);
        assert(!gait.sample(time+.01,height,0,1,true,options).sprint);
    }
    const auto paid=walk::sprintTuning(true,.5f,true), free=walk::sprintTuning(true,.5f,false);
    assert(std::abs(paid.multiplier-1.175f)<.0001f && paid.costFraction==.5f);
    assert(free.multiplier==paid.multiplier && free.costFraction==0.f);
    const auto manual=walk::sprintTuning(false,0.f,false);
    assert(manual.multiplier==walk::fullSprintMultiplier && manual.costFraction==1.f);
}

static void checkStrideSmoothing() {
    for (int hz : {30,72,90,120}) {
        walk::OriginalOptions defaults, raw;
        raw.strideSmoothing=0.;
        walk::OriginalWalking gait, reference;
        double low=1., high=0., rawLow=1., rawHigh=0., sum=0., rawSum=0.;
        double first=-1., rawFirst=-1., last=-1., rawLast=-1.;
        for (int i=0;i<hz*9;++i) {
            const double t=double(i)/hz;
            const double y=1.65+(t>=2. && t<7. ? .02*std::sin(2.*3.141592653589793*1.6*(t-2.)) : 0.);
            const auto step=gait.sample(t,y,0,1,true,defaults);
            const auto baseline=reference.sample(t,y,0,1,true,raw);
            assert(step.intensity==baseline.intensity && step.sprint==baseline.sprint);
            const double a=step.stick.y, b=baseline.stick.y;
            if (a>.1) { if (first<0.) first=t; last=t; }
            if (b>.1) { if (rawFirst<0.) rawFirst=t; rawLast=t; }
            if (t>=3. && t<6.5) {
                low=std::min(low,a); high=std::max(high,a); sum+=a;
                rawLow=std::min(rawLow,b); rawHigh=std::max(rawHigh,b); rawSum+=b;
                // Changing the stick during a stride takes effect on the same poll.
                assert(gait.sample(t,y,0,0,true,defaults).stick.y==0.);
                assert(gait.sample(t,y,-1,0,true,defaults).stick.x==-step.stick.y);
            }
        }
        assert(first==rawFirst && last<=rawLast+.035);
        assert(high-low<(rawHigh-rawLow)*.45 && std::abs(sum/rawSum-1.)<.025);
        assert(gait.sample(9.,1.6,0,1,false,defaults).stick.y==0.);
    }
}

int main() {
    checkOriginalWalking();
    checkSprintRamp();
    checkStrideSmoothing();
    constexpr double pi=3.141592653589793;
    for (int hz : {30,72,90,120}) {
        double slowMean=0;
        for (double cadence : {1.2,2.2}) {
            walk::PhysicalGait gait;
            double sum=0,first=-1,last=-1;int n=0;
            for (int i=0;i<8*hz;++i) {
                double t=double(i)/hz;
                double y=1.62+.020*std::sin(2*pi*cadence*std::clamp(t-1.,0.,5.));
                double s=gait.sample(t,y,true);
                if (s>.05) {if (first<0) first=t;last=t;}
                if (t>=3. && t<5.5) {sum+=s;++n;}
                if (t<1. || t>6.46) assert(s==0.);
            }
            const double mean=sum/n;
            std::printf("%d Hz, %.1f steps/s: onset %.3fs, stop %.3fs, mean %.3f\n",hz,cadence,first-1.,last-6.,mean);
            assert(first>1. && first-1.<(cadence==1.2 ? .73 : .41));
            assert(last>=5.98 && last-6.<(cadence==1.2 ? .31 : .29));
            if (cadence==1.2) {assert(mean>.20);slowMean=mean;}
            else assert(mean>slowMean+.15);
        }
    }
    for (int hz : {30,72,90,120}) {
        // A brisk rise and a slower fall repeat at one cadence. Once underway,
        // the forward axis should remain continuous throughout both phases.
        walk::PhysicalGait asymmetric;
        double low=1,high=0;
        for (int i=0;i<8*hz;++i) {
            const double t=double(i)/hz;
            const double phase=std::fmod(std::clamp(t-1.,0.,5.),.5);
            const double position=phase<.16 ? phase/.16 : (.5-phase)/.34;
            const double height=1.6+.0175*(1.-std::cos(pi*position));
            const double axis=asymmetric.sample(t,height,true);
            if (t>=4. && t<6.) {low=std::min(low,axis);high=std::max(high,axis);}
            if (t>6.30) assert(axis==0.);
        }
        assert(low>.4 && high-low<.012);

        // One down-and-up reach with a little sensor noise is not a march.
        walk::PhysicalGait isolated;
        for (int i=0;i<4*hz;++i) {
            const double t=double(i)/hz;
            const double phase=std::clamp((t-1.)/.68,0.,1.);
            const double height=1.62-.035*std::pow(std::sin(pi*phase),2)+.0003*std::sin(21*t);
            assert(isolated.sample(t,height,true)<.05);
        }
    }

    // Start facing an arbitrary direction, walk forward, then pivot right in place.
    lab::TestLane lane;
    auto faceRight=[&](double degrees) {
        double half=-degrees*pi/360;
        float q[]{0,float(std::sin(half)),0,float(std::cos(half))};
        return lane.face(q);
    };
    assert(faceRight(145));
    lane.advance(1.,.1);
    assert(faceRight(235));
    lane.advance(0.,.1);
    assert(std::abs(lane.heading-pi/2)<1e-6 && std::abs(lane.north-.1)<1e-8 && lane.east==0);
    lane.advance(1.,.1);
    assert(std::abs(lane.east-.1)<1e-8 && std::abs(lane.north-.1)<1e-7);
    assert(faceRight(325));
    lane.advance(1.,.1);
    assert(std::abs(lane.north)<1e-7);
    assert(faceRight(55));
    lane.advance(1.,.1);
    assert(std::abs(lane.east)<1e-7 && std::abs(lane.distance-.4)<1e-8);
    const float vertical[]{.70710678f,0,0,.70710678f};
    assert(!lane.face(vertical) && std::abs(lane.heading+pi/2)<1e-6);
    lane.placed=false;
    assert(faceRight(17) && lane.segment==2 && lane.heading==0 && lane.east==0 && lane.north==0);
    lane.advance(1.,.5);
    assert(std::abs(lane.distance-.4)<1e-8);

    walk::PhysicalGait gait;
    for (int frame=0;frame<950;++frame) {
        const double t=double(frame)/90.;
        // A turn on the spot, repeated nods about the neck, then one crouch and a recenter.
        const double pitch=.32*std::sin(8*t),yaw=.7*t;
        const float x=std::sin(pitch/2)*std::cos(yaw/2),y=std::sin(yaw/2)*std::cos(pitch/2);
        const float z=-std::sin(yaw/2)*std::sin(pitch/2),w=std::cos(yaw/2)*std::cos(pitch/2);
        const float q[]{x,y,z,w};
        double kneeBend=.32*std::clamp(t-3.,0.,1.)-.32*std::clamp(t-4.5,0.,1.);
        float sensorY=1.5f-kneeBend+.09*std::sin(pitch)+.12*std::cos(pitch)+(t>8. ? .4f : 0.f);
        assert(gait.sample(t,walk::neckHeight(sensorY,q),true)==0.);
    }
    for (int i=0;i<300;++i) gait.sample(11.+i/90.,1.5+.025*std::sin(std::max(0,i-40)*.15),true);
    assert(gait.level>.1);
    assert(gait.sample(14.35,0,false)==0.);
    assert(gait.sample(14.36,1.62,true)==0.);
    walk::Axis axis;walk::CombinedGait fusion;
    axis.until=2000;axis.needsNeutral=false;axis.evidence=walk::CameraEvidence::Stride;axis.value=.54f;
    assert(fusion.sample(1.,axis,.35,true,1000)==axis.value);
    axis.value=0.;axis.evidence=walk::CameraEvidence::Uncertain;
    assert(fusion.sample(1.16,axis,.35,true,1160)>.3);
    assert(fusion.sample(1.16,axis,0.,true,1160)==0.);
    assert(fusion.sample(1.55,axis,.35,true,1550)==0.);
    axis.evidence=walk::CameraEvidence::Planted;
    assert(fusion.sample(1.6,axis,.65,true,1600)==0.);
    axis.evidence=walk::CameraEvidence::Uncertain;
    assert(fusion.sample(1.65,axis,.65,true,1650)==0.);
    axis.value=.5;axis.evidence=walk::CameraEvidence::Stride;
    assert(fusion.sample(2.,axis,.6,true,2000)==0.);
    assert(fusion.sample(1.65,axis,.6,false,1650)==0.);
    std::puts("Physical, Combined and Original checks passed.");
}
