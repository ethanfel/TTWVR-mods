// SPDX-License-Identifier: GPL-3.0-only
#include "Practice.h"
#include "BodyHeading.h"
#include "Hover.h"
#include <iostream>
using namespace reach;

static void require(bool value,const char* why) { if(!value) throw std::runtime_error(why); }
static Trace motion(int hand,int slot,double now,int route=1) {
    constexpr Point targets[]={{-.24f,-.79f,0},{.24f,-.79f,0},{.20f,-.15f,-.08f},
        {-.14f,-.26f,.11f},{.14f,-.26f,.11f},{-.14f,-.52f,.14f},{.14f,-.52f,.14f},{0,-.55f,-.24f}};
    constexpr Point positions[]={{.25f,-.68f,.19f},{.20f,-.40f,.48f},{.24f,-.19f,.32f},{.20f,-.43f,.42f}};
    Point start=positions[route],end=targets[slot];
    if(hand==0) start.x=-start.x;
    Trace trace;
    for(int i=0;i<36;++i) {
        float t=std::min(1.f,float(i)/31), u=1-t;
        trace.add(now+(i-35)*.014,{u*start.x+t*end.x,u*start.y+t*end.y,u*start.z+t*end.z});
    }
    return trace;
}
static void verifyCurves() {
    // Both paths finish on the same simulated seam with the same final tangent.
    // Only the earlier left/right arc can distinguish these two training samples.
    auto arc=[](float side,int frames) {
        Trace t;
        for(int i=0;i<=frames;++i) {
            float u=float(i)/frames;
            Point p{side*std::max(0.f,.30f-.42f*u),-.2f,.17f+.38f*(1-u)};
            t.add(u*.8,p);
        }
        return t.stroke().value();
    };
    auto l=arc(-1,72), r=arc(1,72);
    std::vector<Example> trained={{0,3,0,{},l},{0,4,0,{},r}};
    require(recognize(trained,0,arc(-1,40)).slot==3 && recognize(trained,0,arc(1,110)).slot==4,
            "Curved approach must contribute beyond the final direction, across frame rates");
    require(recognize({{0,2,0,{},l}},0,l).slot==none,"Left hand cannot draw right shoulder");
}
// Construct the room-space poses the runtime would report when the player
// faces a new direction. Inputs for the hands are in learned body coordinates.
static BodyPose player(float torso,float gaze,Point left={-.24f,-.65f,.10f},Point right={.24f,-.65f,.10f}) {
    Point head{2,1.63f,-3};
    auto world=[&](Point p) {
        return Point{head.x+std::cos(torso)*p.x+std::sin(torso)*p.z,head.y+p.y,
                     head.z+std::sin(torso)*p.x-std::cos(torso)*p.z};
    };
    return {head,{world(left),world(right)},gaze};
}
static void verifyBodyTurns() {
    const std::array<float,5> turns={pi/2,-pi/2,pi,-2*pi,2.4f*pi};
    for(float total:turns) {
        BodyHeading heading;
        double now=0;
        auto poses=player(0,0);
        require(heading.align(poses,now),"Initial body heading");
        Trace emptyGrip;
        for(int i=1;i<=180;++i) {
            float yaw=total*i/180;
            poses=player(yaw,std::remainder(yaw,2*pi));
            now+=1./90;
            if(heading.update(poses,now)) emptyGrip.history.clear();
            emptyGrip.add(now,heading.frame.relative(*poses.hands[1],poses.head));
            require(std::abs(angleDelta(heading.radians(),yaw))<.015f,"Body frame must follow through turns and wraparound");
            require(!emptyGrip.stroke(),"Turning in place must not count as reaching");
        }
        // Look over one shoulder with hands stationary, then test actual slot
        // recognition against samples recorded facing the original direction.
        for(int i=1;i<=90;++i) {
            poses=player(total,total+1.35f*i/90);
            heading.update(poses,now+=1./90);
            require(std::abs(angleDelta(heading.radians(),total))<.025f,"Head-only glance must not rotate holsters");
        }
        for(int h=0;h<2;++h) {
            std::vector<Example> samples;
            for(int s=0;s<slots;++s) if(allowed(h,s)) samples.push_back({h,s,1,{},*motion(h,s,10).stroke()});
            for(int s=0;s<slots;++s) {
                if(!allowed(h,s)) continue;
                Trace reached;
                for(auto f:motion(h,s,10).history) {
                    poses= h ? player(total,total+1.35f,{-.24f,-.65f,.10f},f.point)
                             : player(total,total+1.35f,f.point,{.24f,-.65f,.10f});
                    heading.update(poses,now+=.014);
                    reached.add(now,heading.frame.relative(*poses.hands[h],poses.head));
                }
                require(recognize(samples,h,reached.stroke()).slot==s,"Same slot must draw after turn and side glance");
            }
        }
    }
    BodyHeading heading;
    heading.align(player(0,0),0);
    for(int i=1;i<=90;++i) {
        float a=float(i)/90;
        auto p=player(a,a);
        p.hands[1].reset();
        heading.update(p,i/90.);
    }
    require(std::abs(heading.radians()-1)<.06f,"One tracked hand must corroborate a body turn");
    heading.interrupt();
    require(heading.update(player(-2.2f,-2.2f),2.5),"Tracking reacquisition clears old motion");
    require(std::abs(angleDelta(heading.radians(),-2.2f))<.03f,"Recover after turning during occlusion");
    heading.align(player(0,0),4);
    for(int i=1;i<=90;++i) {
        float a=i/90.f;
        auto p=player(a,0);
        heading.update(p,4.+i/90.);
    }
    require(std::abs(heading.radians()-1)<.04f,"Body can rotate underneath a steady gaze");
    heading.align(player(0,.8f),0);
    auto neutral=player(0,0);
    float previous=heading.radians();
    Trace resting;
    for(int i=1;i<=180;++i) {
        heading.update(neutral,i/90.);
        require(std::abs(angleDelta(previous,heading.radians()))<=1.31f/90,
                "A stationary rest correction must not snap");
        previous=heading.radians();
        resting.adjust(FrameCorrection(heading.frameCorrection()));
        resting.add(i/90.,heading.frame.relative(*neutral.hands[0],neutral.head));
        require(!resting.stroke(),"Settling the frame must not create a reach from a stationary hand");
    }
    require(std::abs(previous)<.01f,"Stable relaxed posture repairs a drifted heading");
    require(!horizontalGaze(.01f,.02f),"Looking straight down must not supply a yaw");
}
static void verifyHover(const std::vector<Example>& examples) {
    auto reach=motion(0,0,1.0);
    Point end=reach.history.back().point;
    Trace trace;
    Hover hover;
    int pulses=0;
    for (auto f:reach.history) {
        trace.add(f.time,f.point);
        pulses+=hover.update(examples,0,trace);
    }
    for (int i=1;i<=180;++i) {
        trace.add(1.+i/90.,end);
        pulses+=hover.update(examples,0,trace);
    }
    require(pulses==1 && hover.active.slot==0,"A normal reach pulses once and stays ready while resting");
    trace.add(3.01,end);
    require(!hover.update(examples,0,trace,true) && hover.active.slot==0,"Squeezing consumes the same slot silently");
    Hover fast;
    require(fast.update(examples,0,reach,true) && fast.active.slot==0,
            "If the grip arrives first, confirm that draw with one tap");
    require(!fast.update(examples,0,reach,true),"One fast draw cannot produce a second tap");
    trace.add(4.,end);
    require(!hover.update(examples,0,trace) && hover.active.slot==none,"Tracking gaps cancel the cue");
    auto nudge=[&](const std::vector<Example>& profile,int hand,Point origin,Point delta) {
        Trace t;
        Hover state;
        int taps=0;
        for (int i=0;i<80;++i) {
            float u=std::clamp((i-12)/12.f,0.f,1.f);
            t.add(i/90.,{origin.x+delta.x*u,origin.y+delta.y*u,origin.z+delta.z*u});
            taps+=state.update(profile,hand,t);
        }
        return std::pair<int,int>{state.active.slot,taps};
    };
    for (float dx:{-.035f,.035f}) {
        require(nudge(examples,0,end,{dx,0,0})==std::make_pair(0,1),"Local lateral retry in either direction");
    }
    require(nudge(examples,1,motion(1,1,1).history.back().point,{.035f,0,0})==std::make_pair(1,1),"Right hand retry");
    require(nudge(examples,0,end,{.009f,0,0}).second==0,"Resting jitter");
    require(nudge(examples,0,end,{0,.04f,0}).second==0,"Vertical adjustment");
    require(nudge(examples,1,end,{.035f,0,0}).second==0,"Hand restriction");
    require(nudge(examples,0,{0,0,.7f},{.035f,0,0}).second==0,"Remote nudge");
    require(nudge({examples.front()},0,end,{.035f,0,0}).second==0,"One misplaced route cannot establish a retry zone");
    auto overlap=examples;
    for (auto e:examples) if (e.hand==0 && e.slot==0) {e.slot=3; overlap.push_back(e);}
    require(nudge(overlap,0,end,{.035f,0,0}).second==0,"Overlapping zones cannot select the slot");
}
static void verifyChestPull() {
    auto line=[](Point start,Point end) {
        Trace trace;
        for (int i=0;i<=60;++i) {
            float t=float(i)/60.f;
            trace.add(i/90.,{start.x+(end.x-start.x)*t,start.y+(end.y-start.y)*t,start.z+(end.z-start.z)*t});
        }
        return trace.stroke().value();
    };
    std::vector<Example> profile;
    for (int slot:{3,4}) {
        for (int route=0;route<3;++route) {
            float x=slot==3?-.065f:.15f;
            // A cross-body sample was recorded over the same-side chest.
            if (slot==3 && route==2) x=.16f;
            Point end{x+.009f*route,-.29f,.07f},start{end.x,-.89f,end.z};
            profile.push_back({1,slot,route,start,line(start,end)});
        }
    }
    checkChestLabels(profile);
    require(profile[2].conflictsWithOtherChest &&
            std::count_if(profile.begin(),profile.end(),[](const auto& e){return e.conflictsWithOtherChest;})==1,
            "An isolated competing chest label is excluded; both coherent groups remain");
    require(recognize(profile,1,profile[2].stroke).slot==4,
            "A grip at the right chest must not select the stray left-chest label");
    Point front{.19f,-.15f,.56f};
    for (int slot:{3,4}) {
        Point end=profile[slot==3?0:3].stroke.end;
        auto pull=line(front,end);
        require(pulledFromFront(pull) && recognize(profile,1,pull).slot==slot,"Extended right hand reaches either side of the chest");
        require(recognize(profile,0,pull).slot==none,"Extended pull uses that hand's training");
        require(recognize(profile,1,line(end,front)).slot==none,"Stretching away cannot draw the chest");
    }
    Point middle{.048f,-.29f,.07f};
    require(recognize(profile,1,line(front,middle)).slot==none,"Pull ending between the chest holsters stays ambiguous");
    require(!pulledFromFront(line({.55f,-.29f,.07f},profile[3].stroke.end)),"A sideways sweep is not a pull from in front");
    auto reversed=line(front,profile[3].stroke.end);
    reversed.offsets.front().z=-.05f;
    require(!pulledFromFront(reversed),"Reject a pull that has reversed direction");
    std::vector<Example> split{profile[0],profile[1]};
    split[1].stroke.end.x+=.17f;
    require(supportedZone(split,1,{.02f,-.29f,.07f}).slot==none,"Two distant samples cannot confirm a slot between them");
}
static void verifyRetry(const fs::path& dir) {
    Practice p(dir); p.begin(false);
    p.tasks={{0,0,-1},{1,1,-1},{0,-1,-1}};
    p.press(0,{},1,true,Match{});
    require(p.index==0 && p.retryPending && p.missed==1,"Stay on the missed holster");
    p.press(0,{},1.21,true,Match{0,.03f});
    require(p.index==1 && !p.retryPending && p.correct==0 && p.missed==1,"Fast retry keeps original score");
    p.press(1,{},2,true,Match{2,.03f});
    require(p.retryPending && p.wrong==1 && p.trigger(0,2.1) && p.index==2,"Skip a retry");
    p.press(0,{},3,true,Match{});
    require(p.mode==Mode::result && p.ordinary==1 && p.falseDraw==0,"Finish ordinary grips without retries");
}
static void verifyRepair(const fs::path& dir) {
    Practice damaged(dir);
    // Reproduce a high-start thigh sample ending on the chest.
    size_t bad=26;
    auto& e=damaged.examples.at(bad);
    require(e.hand==0 && e.slot==0 && e.route==2,"Saved trial 27 identity");
    e.stroke=*motion(0,3,10,2).stroke();
    damaged.saveProfile();
    auto lines=[&]() {
        std::ifstream in(dir/"profile-v2.txt");
        std::vector<std::string> rows; std::string line;
        while (std::getline(in,line)) rows.push_back(line);
        return rows;
    };
    auto before=lines();
    Practice ui(dir); ui.openLog("repair");
    ui.trigger(1,1);
    require(ui.mode==Mode::review && ui.selected==bad,"Select the isolated endpoint first");
    ui.trigger(0,2); ui.trigger(1,3);
    require(ui.selected==bad,"Browse both ways");
    ui.press(0,{},4);
    require(ui.mode==Mode::orient && lines()==before,"Exit picker without touching the profile");
    ui.trigger(1,5); ui.press(1,{},6);
    auto reach=motion(0,0,9,2);
    Trace start; start.history.push_back(reach.history.front());
    ui.press(0,start,7);
    require(ui.mode==Mode::repair && ui.capturing(0),"Can reuse the original starting position");
    ui.trigger(1,8);
    require(ui.mode==Mode::review && !ui.mark && lines()==before,"Cancel partial repair without edits");
    ui.press(1,{},9);
    ui.press(0,start,10);
    ui.press(0,reach,11);
    auto after=lines();
    require(ui.mode==Mode::test && ui.index==0 && before.size()==after.size(),"Restart blind test after repair");
    for(size_t i=0;i<after.size();++i)
        require((after[i]!=before[i])==(i==bad),"Only the chosen saved reach may change");
}
int selfTest() {
    verifyBodyTurns();
    std::vector<Example> shoulders;
    for (int i=0;i<3;++i) shoulders.push_back({1,2,i,{},{{.13f+i*.02f,-.07f,-.18f},{}}});
    Frame reach{1.,{.015f,-.05f,-.22f},0.f,.72f};
    require(shoulderPocket(shoulders,1,reach).slot==2,"Shoulder beside a turned head");
    require(shoulderPocket(shoulders,0,reach).slot==none,"Shoulder hand restriction");
    for (Point outside:{Point{.055f,-.05f,-.06f},Point{0,-.05f,.21f},Point{-.21f,-.06f,-.14f}}) {
        reach.point=outside;
        require(shoulderPocket(shoulders,1,reach).slot==none,"Face, centre of head and opposite side reject");
    }

    verifyCurves();
    verifyChestPull();
    Grip g;
    require(!g.update(true,1),"Held grip at startup");
    require(!g.update(true,0)&&g.update(true,.6f)&&!g.update(true,.9f),"Fresh grip edge");
    require(!g.update(false,0)&&!g.update(true,.8f),"Grip held across tracking loss");
    Heading frame;
    require(frame.set(-1,0),"Heading setup");
    auto p=frame.relative({4,6,9},{5,6,9});
    require(std::abs(p.z-1)<.001f&&std::abs(p.x)<.001f,"Heading transform");
    auto trace=motion(0,0,10);
    require(trace.stroke().has_value(),"Reach with brief pause");
    trace.add(13,{0,0,0}); require(!trace.stroke(),"Stale trajectory");
    auto dir=fs::temp_directory_path()/("ttwvr-reach-selftest-"+std::to_string(std::random_device{}()));
    require(fs::create_directory(dir),"Create isolated test folder");
    try {
        Practice p(dir); p.openLog("synthetic"); p.press(1,{},1);
        require(p.mode==Mode::train,"Start training");
        p.press(1,motion(1,1,2),2);
        require(p.index==0,"Wrong hand cannot train prompted slot");
        p.press(0,{},3);
        require(p.index==0,"Stationary grip cannot train");
        double clock=4;
        Trace seed;
        seed.add(clock,{0,-.5f,.3f});
        p.press(0,seed,clock);
        require(p.capturing(0) && !p.capturing(1),"Only the prompted hand may mark");
        p.interrupt(1);
        require(p.capturing(0),"Offhand tracking loss must not abort capture");
        p.interrupt(0);
        require(!p.mark && p.index==0,"Interrupted capture must retry the same route");
        bool testedUndo=false;
        double lastTime=clock;
        while(p.mode==Mode::train) {
            clock=lastTime+2;
            auto t=p.tasks[p.index];
            if(t.route>0) {
                auto duplicate=motion(t.hand,t.slot,clock,0);
                Trace sameStart;
                sameStart.history.push_back(duplicate.history.front());
                p.press(t.hand,sameStart,sameStart.history.front().time);
                require(!p.mark,"Repeating a previous starting point must retry");
                clock+=2;
            }
            auto reach=motion(t.hand,t.slot,clock,t.route);
            Trace first;
            first.history.push_back(reach.history.front());
            auto count=p.examples.size();
            p.press(t.hand,first,first.history.front().time);
            require(p.capturing(t.hand) && count==p.examples.size(),"Start grip must not draw or train");
            p.press(t.hand,reach,clock);
            require(!p.mark && p.examples.size()==count+1,"One training sample per complete reach");
            if(!testedUndo) {
                testedUndo=true;
                p.trigger(0,clock+.1);
                require(p.index==0 && p.examples.empty(),"Undo returns to previous reach and removes only its sample");
            }
            lastTime=clock;
        }
        require(p.examples.size()==39 && p.tasks.size()==17,"Three variants across 13 hand-slot pairs");
        p.saveProfile();
        Practice reloaded(dir);
        require(reloaded.examples.size()==39,"Reload saved trajectories");
        auto conflict=motion(0,0,clock).stroke();
        auto ambiguous=reloaded.examples; ambiguous.push_back({0,3,0,{},*conflict});
        require(recognize(ambiguous,0,conflict).slot==none,"Ambiguous reaches must reject");
        ++clock;
        p.press(p.tasks[p.index].hand,{},clock,false);
        require(p.index==0 && p.trackingRetries==1,"Tracking loss must get its own count and retry");
        int negatives=0;
        while(p.mode==Mode::test) {
            auto t=p.tasks[p.index]; Trace trial;
            ++clock;
            if(t.slot>=0) trial=motion(t.hand,t.slot,clock,3);
            else if(++negatives==1) trial=motion(t.hand,3,clock,1);
            p.press(t.hand,trial,clock);
        }
        require(p.mode==Mode::result&&p.correct==13&&p.falseDraw==1&&p.ordinary==4,"Independent test scoring");
        reloaded.press(1,{},clock+1);
        require(reloaded.mode==Mode::test,"Saved profile can start a fresh test");
        verifyHover(reloaded.examples);
        verifyRetry(dir);
        verifyRepair(dir);
    } catch(...) {fs::remove_all(dir);throw;}
    fs::remove_all(dir);
    std::cout << "PASS  extended chest reaches, single haptic cue, held selection, lateral re-grips, ambiguous and negative controls, retry scoring, undo, targeted repair, cancellation, multi-start training, hand rules, curve recognition, grip edges, tracking loss, full body turns, head-only glances, post-turn draws, approach, ambiguous reaches, training, profile replacement, blind scoring\n";
    return 0;
}

