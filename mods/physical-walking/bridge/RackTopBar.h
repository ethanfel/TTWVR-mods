// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RackFootprint.h"

namespace rack {
enum class RackPart { TopBar, RearPost };
struct RackSegment {
    std::array<XrVector3f,2> ends{};
    float length() const {
        const auto& a=ends[0];const auto& b=ends[1];
        return std::hypot(b.x-a.x,b.y-a.y,b.z-a.z);
    }
    bool fits(const Footprint& f,RackPart kind) const {
        if(!f.valid()) return false;
        if(kind==RackPart::RearPost) {
            const auto& low=ends[0];const auto& high=ends[1];
            for(auto p:ends) {
                if(!std::isfinite(p.x+p.y+p.z) || std::abs(p.x)>f.width/2+.12f ||
                   p.z < -2.f || p.z>std::min(.35f,.5f*std::min(f.leftZ,f.rightZ)) ||
                   p.y<.15f || p.y>2.8f) return false;
            }
            return high.y-low.y>=.18f && std::hypot(high.x-low.x,high.z-low.z)<=.12f;
        }
        for(auto p:ends) {
            if(!std::isfinite(p.x+p.y+p.z) || p.y<1.f || p.y>3.f ||
               p.x<std::min(-f.width/2,f.leftX)-.2f || p.x>std::max(f.width/2,f.rightX)+.2f ||
               p.z<-.30f || p.z>std::max(f.leftZ,f.rightZ)+.30f) return false;
        }
        const auto& a=ends[0];const auto& b=ends[1];
        return b.x-a.x>=.25f && std::abs(b.y-a.y)<=.22f && std::abs(b.z-a.z)<=(b.x-a.x)*.65f;
    }
    // Match saved endpoints to the same footprint, including after a new room origin.
    bool load(const char* record,const Footprint& f,RackPart kind) {
        RackSegment bar; auto& a=bar.ends[0];auto& b=bar.ends[1];Footprint key;char tail;
        if(std::sscanf(record,"%f %f %f %f %f %f %f %f %f %f %f %c",
                &key.width,&key.leftX,&key.leftZ,&key.rightX,&key.rightZ,
                &a.x,&a.y,&a.z,&b.x,&b.y,&b.z,&tail)!=11 || !bar.fits(f,kind) || !key.valid() ||
                std::abs(key.width-f.width)>.0001f || std::abs(key.leftX-f.leftX)>.0001f ||
                std::abs(key.rightX-f.rightX)>.0001f || std::abs(key.leftZ-f.leftZ)>.0001f ||
                std::abs(key.rightZ-f.rightZ)>.0001f) return false;
        *this=bar;return true;
    }
    void format(char (&buf)[192],const Footprint& f) const {
        const auto& a=ends[0];const auto& b=ends[1];
        std::snprintf(buf,sizeof(buf),"%.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f",
            f.width,f.leftX,f.leftZ,f.rightX,f.rightZ,a.x,a.y,a.z,b.x,b.y,b.z);
    }
};

struct PartMark {
    RackPart kind;
    bool enabled=false,retry=false,writeFailed=false;
    const char* recordKey() const {return kind==RackPart::TopBar?"TopBarV1":"RearPostV1";}
    const char* retryKey() const {return kind==RackPart::TopBar?"TopBarRetry":"RearPostRetry";}
    bool pending=false,ready=false,released=false,holding=false,preview=false;
    XrTime last=0,since=0;
    RackSegment bar{},candidate{},start{};
    void interrupt() {released=holding=preview=false;last=0;}
    void reset(){interrupt();pending=ready=writeFailed=false;}
    void begin(){reset();pending=true;}
    bool sample(const HandSample (&hands)[2],const XrVector3f& head,const Anchor& anchor,
                const Footprint& fit,XrTime time) {
        if(last && (time<=last || time-last>200000000)) interrupt();
        last=time;preview=false;
        float c=std::cos(anchor.yaw),s=std::sin(anchor.yaw);
        for(int i=0;i<2;++i){
            if(!hands[i].tracked || hands[i].squeeze<0){interrupt();return false;}
            const auto p=hands[i].point;float x=p.x-anchor.x,z=p.z-anchor.z;
            candidate.ends[i]={x*c-z*s,p.y-anchor.y,x*s+z*c};
        }
        auto a=candidate.ends[0],b=candidate.ends[1];
        if(kind==RackPart::RearPost?a.y>b.y:a.x>b.x) std::swap(candidate.ends[0],candidate.ends[1]);
        if(hands[0].squeeze<.25f && hands[1].squeeze<.25f) released=true;
        preview=candidate.fits(fit,kind) && (kind==RackPart::RearPost ||
            std::min(candidate.ends[0].y,candidate.ends[1].y)>=head.y-anchor.y-.06f);
        if(!preview && (hands[0].squeeze>=.75f || hands[1].squeeze>=.75f)) released=false;
        if(!released || !preview || hands[0].squeeze<.75f || hands[1].squeeze<.75f){holding=false;return false;}
        auto drift=[&](int i){
            const auto a=start.ends[i],b=candidate.ends[i];return std::hypot(a.x-b.x,a.y-b.y,a.z-b.z);
        };
        if(!holding || drift(0)>.025f || drift(1)>.025f){holding=true;start=candidate;since=time;return false;}
        if(time-since<800000000) return false;
        bar=candidate;pending=false;ready=true;interrupt();return true;
    }
};

// Orient the quad's X axis along the measured segment, then roll toward the viewer.
inline XrPosef barPose(const RackSegment& bar,const Anchor& base,const XrVector3f& eye) {
    auto a=bar.ends[0],b=bar.ends[1];
    auto mid=translate(base,(a.x+b.x)/2,(a.y+b.y)/2,(a.z+b.z)/2);
    float yaw=base.yaw+std::atan2(a.z-b.z,b.x-a.x);
    float tilt=std::atan2(b.y-a.y,std::hypot(b.x-a.x,b.z-a.z));
    float x=eye.x-mid.x,y=eye.y-mid.y,z=eye.z-mid.z;
    float vy=y*std::cos(tilt)-(x*std::cos(yaw)-z*std::sin(yaw))*std::sin(tilt);
    float vz=x*std::sin(yaw)+z*std::cos(yaw);
    float roll=std::atan2(-vy,vz);
    auto mul=[](XrQuaternionf p,XrQuaternionf q)->XrQuaternionf{
        return {p.w*q.x+p.x*q.w+p.y*q.z-p.z*q.y,p.w*q.y-p.x*q.z+p.y*q.w+p.z*q.x,
                p.w*q.z+p.x*q.y-p.y*q.x+p.z*q.w,p.w*q.w-p.x*q.x-p.y*q.y-p.z*q.z};
    };
    XrQuaternionf up{0,0,std::sin(tilt/2),std::cos(tilt/2)};
    XrQuaternionf turn{std::sin(roll/2),0,0,std::cos(roll/2)};
    return {mul(mul(yawRotation(yaw),up),turn),mid};
}
}
