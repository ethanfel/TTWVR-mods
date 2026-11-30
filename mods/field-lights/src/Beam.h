// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "World.h"
#include <windows.h>

namespace beam {
using world::Ptr;
using noise::Vec;
constexpr float range=4200.f;
inline float dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline float power(float distance){
    float q=distance/720.f;
    float edge=std::clamp((range-distance)/850.f,0.f,1.f);
    return edge*edge*(3-2*edge)/(1.f+q*q);
}
struct Hit { float distance=range; Vec normal{}; bool mesh=false; Ptr shape{}; };

// Gamebryo's NiPick sees rendered triangles without a Havok collision mesh.
// Its constructor, result layout and destructor match the FNV JIP NiPick wrapper.
inline Hit pick(Ptr root,Vec from,Vec axis,Ptr player,Ptr source){
    Hit nearest;
    if(!root)return nearest;
    alignas(16) unsigned char picker[0x34]{};
    using Init=void(__thiscall*)(Ptr,unsigned,unsigned);
    using Cast=bool(__thiscall*)(Ptr,const Vec&,const Vec&,bool);
    using Destroy=void(__thiscall*)(Ptr);
    reinterpret_cast<Init>(0xe98f20)(picker,0,8);
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(root+4));
    std::memcpy(picker+0x14,&root,sizeof(root));
    unsigned options[]={0,1,1,1}; // all intersections, unsorted, triangles, world coordinates
    std::memcpy(picker,options,sizeof(options));
    picker[0x10]=0;picker[0x11]=1;picker[0x31]=1;
    reinterpret_cast<Cast>(0xe98e20)(picker,from,axis,false);
    auto entries=world::ptr(picker,0x1c);
    auto size=std::min(world::field<unsigned>(picker,0x28),unsigned(world::field<unsigned short>(picker,0x20)));
    Ptr first=world::ptr(player,0x694), third=world::root(player);
    for(unsigned j=0;entries && j<size;++j){
        auto record=world::ptr(entries,j*4);
        auto shape=world::ptr(record,0);
        if(!world::as(shape,7))continue;
        auto alpha=world::field<unsigned short>(world::ptr(shape,0x9c),0x18);
        if((alpha&1) && !(alpha&0x200)){
            // Some solid architecture blends two surfaces. Exclude translucent FX,
            // but accept lit opaque material using ordinary surface shaders.
            auto shader=world::ptr(shape,0xa8), material=world::ptr(shape,0xa4);
            auto type=world::field<unsigned>(shader,0x1c);
            if(!(type==1 || type==2 || type==8 || type==12) ||
               !material || world::field<float>(material,0x3c)<.98f ||
               world::field<float>(shader,0x28)<.98f)continue;
        }
        auto point=world::field<Vec>(record,8);
        float dist=dot(point-from,axis);
        if(!point.valid() || !(dist>.05f && dist<nearest.distance))continue;
        bool excluded=false;
        for(Ptr n=shape;n;n=world::ptr(n,0x18)){
            if(n==source || n==first || n==third || (world::field<unsigned>(n,0x30)&1)){excluded=true;break;}
            if(n==root)break;
        }
        if(excluded)continue;
        auto normal=world::field<Vec>(record,0x28);
        float length=normal.length();
        normal=(length>.5f && length<1.5f)?normal*(1.f/length):axis*(-1.f);
        if(dot(normal,axis)>0)normal=normal*(-1.f);
        nearest={dist,normal,true,shape};
    }
    reinterpret_cast<Destroy>(0xe98fa0)(picker);
    return nearest;
}

inline Vec cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec unit(Vec a){float len=a.length();return len>.0001f?a*(1.f/len):Vec{};}
// Keep only the measured plane, never a scene pointer, across frames. Moving
// the beam outside the small sampled patch invalidates that edge immediately.
struct EdgeContact {
    Vec point{},normal{}; ULONGLONG sampled{};
    void remember(Vec from,Vec axis,Hit hit,ULONGLONG now){
        sampled=hit.mesh?now:0;
        point=from+axis*hit.distance;normal=hit.normal;
    }
    Hit project(Vec from,Vec axis,ULONGLONG now)const{
        if(!sampled || now-sampled>700)return {};
        float incidence=dot(normal,axis);
        if(incidence>-.08f)return {};
        float depth=dot(point-from,normal)/incidence;
        if(!(depth>.05f && depth<range))return {};
        if((from+axis*depth-point).length()>std::max(2.f,depth*.022f))return {};
        return {depth,normal,true};
    }
};
struct Sample { Vec dir; Hit hit; };
struct Patch { Vec offset{},normal{},dir{}; float distance{},weight{}; };
inline bool sameDepth(float a,float b){
    return std::abs(a-b)<=std::max(24.f,.38f*std::min(a,b));
}
// Two surfaces can share the beam at the edge of a door or railing. Each
// receives only its share. Never interpolate the lamp through the space between them.
inline std::array<Patch,2> footprint(const std::array<Sample,5>& rays){
    std::array<Patch,2> patches{};
    bool used[5]{};
    for(auto& patch:patches){
        int anchor=-1;float best=-1.f;
        for(int j=0;j<5;++j){
            if(used[j] || rays[j].hit.distance>=range)continue;
            float coverage=0;
            for(int k=0;k<5;++k)if(!used[k] && sameDepth(rays[j].hit.distance,rays[k].hit.distance) && rays[k].hit.distance<range)
                coverage+=k==0?.36f:.16f;
            if(coverage>best){best=coverage;anchor=j;}
        }
        if(anchor<0)break;
        float clusterDepth=rays[anchor].hit.distance;
        bool centerInside=!used[0] && rays[0].hit.distance<range && sameDepth(clusterDepth,rays[0].hit.distance);
        if(centerInside)anchor=0;
        auto ray=rays[anchor];
        patch.dir=ray.dir;patch.distance=ray.hit.distance;patch.offset=ray.dir*patch.distance;
        Vec tangent{},averageDirection{};float area=0;
        for(int j=0;j<5;++j){
            if(used[j] || rays[j].hit.distance>=range || !sameDepth(clusterDepth,rays[j].hit.distance))continue;
            float weight=j==0?.36f:.16f;
            patch.weight+=weight;averageDirection=averageDirection+rays[j].dir*weight;used[j]=true;
            if(j==anchor)continue;
            Vec side=rays[j].dir*rays[j].hit.distance-patch.offset;
            if(tangent.length()==0){tangent=side;continue;}
            auto n=cross(tangent,side);
            if(n.length()>area){area=n.length();patch.normal=unit(n);}
        }
        if(ray.hit.mesh || area<.1f)patch.normal=ray.hit.normal;
        if(dot(patch.normal,ray.dir)>0)patch.normal=patch.normal*(-1.f);
        if(!centerInside){
            // A hairline gap under the centre must not move the spot one whole
            // probe angle sideways. Project the covered directions onto the face.
            auto middle=unit(averageDirection);
            float cosine=dot(patch.normal,middle);
            if(cosine<-.08f){
                float depth=dot(patch.normal,patch.offset)/cosine;
                if(depth>.05f && sameDepth(depth,patch.distance)){
                    patch.distance=depth;patch.dir=middle;patch.offset=middle*depth;
                }
            }
        }
    }
    return patches;
}
struct Spot {
    Vec position{};
    float depth{},radius{},energy{};
    ULONGLONG seen{};
};
// Keep emitter identities attached to their surfaces when coverage order
// changes. A single missing sample decays in place instead of blinking out.
inline std::array<int,2> match(const std::array<Spot,2>& spots,const std::array<Patch,2>& patches,ULONGLONG now){
    auto cost=[&](int slot,const Patch& patch){
        if(!patch.weight)return 0.f;
        auto& old=spots[slot];
        if(!old.seen || now-old.seen>350)return .53f;
        return std::abs(std::log(patch.distance/old.depth));
    };
    if(cost(1,patches[0])+cost(0,patches[1])<cost(0,patches[0])+cost(1,patches[1]))return {1,0};
    return {0,1};
}
inline float blend(float current,float target,float elapsedMs){
    float milliseconds=target>current?48.f:85.f;
    return target+(current-target)*std::exp(-elapsedMs/milliseconds);
}

}
