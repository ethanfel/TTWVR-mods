// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RackCorner.h"
#include <cstdio>

namespace rack {
// Local coordinates use the rear midpoint as origin and +Z toward the front.
struct Footprint {
    float width{}, leftX{}, leftZ{}, rightX{}, rightZ{};
    bool valid() const {
        return std::isfinite(width+leftX+leftZ+rightX+rightZ) &&
            width>=.45f && width<=3.f && leftZ>=.4f && rightZ>=.4f &&
            leftZ<=3.f && rightZ<=3.f && std::abs(leftZ-rightZ)<.25f &&
            std::abs(leftX+width/2)<.24f && std::abs(rightX-width/2)<.24f &&
            rightX-leftX>=.45f && rightX-leftX<=3.f;
    }
    bool parse(const char* text) {
        Footprint f;char trailing;
        if(std::sscanf(text,"%f %f %f %f %f %c",&f.width,&f.leftX,&f.leftZ,&f.rightX,&f.rightZ,&trailing)!=5 ||
           !f.valid()) return false;
        *this=f;return true;
    }
    std::array<XrVector3f,4> corners() const {
        return {{{-width/2,0,0},{width/2,0,0},{rightX,0,rightZ},{leftX,0,leftZ}}};
    }
};

enum class MarkResult { Waiting, Rear, Complete, Retry };
struct PostMeasure {
    Footprint saved{}, measured{};
    Anchor rear{};
    bool rearSet=false, full=false, released=false, holding=false, retry=false;
    XrTime since=0,last=0;
    std::array<XrVector3f,2> start{}, samples{}, lastPair{};
    bool visible[2]{};
    void restart(bool measureAll) {
        auto keep=saved; *this={}; saved=keep; full=measureAll || !saved.valid();
    }
    void interrupt() { released=holding=false;last=0;visible[0]=visible[1]=false; }
    const char* status() const {
        if(retry) return rearSet?"RKFE":full?"RKBE":"RKQE";
        return rearSet?"RKFP":full?"RKBP":"RKQP";
    }
    MarkResult recordPair(const XrVector3f& head,const std::array<XrVector3f,2>& pair) {
        auto a=pair[0], b=pair[1];
        float dx=b.x-a.x,dz=b.z-a.z;
        float width=std::hypot(dx,dz);
        if(!std::isfinite(width) || width<.45f || width>3.f) return MarkResult::Retry;
        if(!rearSet) {
            Anchor base{(a.x+b.x)/2,(a.z+b.z)/2,std::atan2(-dz,dx)};
            float inside=(-dz*(head.x-base.x)+dx*(head.z-base.z))/width;
            if(!std::isfinite(inside) || std::abs(inside)<.07f || std::abs(inside)>3.f) return MarkResult::Retry;
            if(inside<0) base.yaw=std::atan2(dz,-dx);
            if(!full && std::abs(width-saved.width)>std::max(.075f,.08f*saved.width)) return MarkResult::Retry;
            rear=base;rearSet=true;lastPair=pair;
            if(!full){measured=saved;return MarkResult::Complete;}
            measured.width=width;return MarkResult::Rear;
        }
        float c=std::cos(rear.yaw),s=std::sin(rear.yaw);
        auto local=[&](XrVector3f p){float x=p.x-rear.x,z=p.z-rear.z;return XrVector3f{x*c-z*s,0,x*s+z*c};};
        auto left=local(a),right=local(b);
        if(left.x>right.x) std::swap(left,right);
        Footprint fit{measured.width,left.x,left.z,right.x,right.z};
        if(!fit.valid()) return MarkResult::Retry;
        measured=fit;return MarkResult::Complete;
    }
    MarkResult step(const HandSample (&h)[2],const XrVector3f& head,XrTime time) {
        if(last && (time<=last || time-last>200000000)) interrupt();
        last=time;
        for(int i=0;i<2;++i){visible[i]=h[i].tracked;samples[i]=h[i].point;}
        if(!visible[0] || !visible[1] || h[0].squeeze<0 || h[1].squeeze<0) {
            holding=released=false;return MarkResult::Waiting;
        }
        if(h[0].squeeze<.25f && h[1].squeeze<.25f) released=true;
        if(!released || h[0].squeeze<.75f || h[1].squeeze<.75f){holding=false;return MarkResult::Waiting;}
        auto drift=[&](int i){return std::hypot(samples[i].x-start[i].x,samples[i].z-start[i].z);};
        if(!holding || drift(0)>.025f || drift(1)>.025f) {
            holding=true;start=samples;since=time;return MarkResult::Waiting;
        }
        if(time-since<800000000) return MarkResult::Waiting;
        released=holding=false;
        auto result=recordPair(head,samples);retry=result==MarkResult::Retry;return result;
    }
};
}
