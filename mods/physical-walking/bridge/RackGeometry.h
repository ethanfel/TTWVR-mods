// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <openxr.h>

namespace rack {
struct Shape {
    bool interior=false, rearPost=true;
    float rightOffsetM=0;
    float width=1.15f, depth=1.10f, height=2.04f, opacity=.055f, rail=0, frontBar=0, pullup=2.164f;
};
struct Anchor { float x{}, z{}, yaw{}, y{}; };
inline XrQuaternionf yawRotation(float a) { return {0,std::sin(a/2),0,std::cos(a/2)}; }
inline XrVector3f translate(const Anchor& a,float x,float y,float z) {
    return {a.x+x*std::cos(a.yaw)+z*std::sin(a.yaw),a.y+y,a.z-x*std::sin(a.yaw)+z*std::cos(a.yaw)};
}
inline bool align(const XrPosef& head,float x,float z,const Shape& s,Anchor& anchor) {
    const auto& q=head.orientation;
    const float fx=2*(q.x*q.z+q.w*q.y), fy=2*(q.y*q.z-q.w*q.x), fz=1-2*(q.x*q.x+q.y*q.y);
    if (!std::isfinite(fx+fy+fz+x+z+head.position.x+head.position.y+head.position.z) ||
        std::abs(fy)>.32f || std::abs(x)>.52f || std::abs(z)>.52f ||
        head.position.y<.8f || head.position.y>2.35f) return false;
    Anchor origin{head.position.x,head.position.z,std::atan2(fx,fz)};
    auto center=translate(origin,s.rightOffsetM-x*s.width,0,-z*s.depth);
    anchor={center.x,center.z,origin.yaw};
    return true;
}
// OpenXR supplies the new floor origin expressed in the old floor space.
inline bool rebase(Anchor& a,const XrPosef& newInOld) {
    const auto& q=newInOld.orientation;
    const auto& p=newInOld.position;
    float norm=q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w;
    // Both stages must share gravity for the upright rack representation.
    if(!std::isfinite(norm+p.x+p.y+p.z) || std::abs(norm-1.f)>.001f ||
       q.x*q.x+q.z*q.z>1e-6f) return false;
    float yaw=2.f*std::atan2(q.y,q.w);
    float dx=a.x-p.x, dz=a.z-p.z;
    float c=std::cos(yaw), s=std::sin(yaw);
    a={dx*c-dz*s,dx*s+dz*c,std::remainder(a.yaw-yaw,6.28318530718f),a.y-p.y};
    return true;
}
constexpr int tile=384;
enum Face { Side, Front, Rear, Floor, Overhead, Marker, Upright };
// Palette inputs are display sRGB. OpenXR blends premultiplied colors in linear light.
inline std::uint32_t atlasColor(int r,int g,int b,unsigned alpha,bool srgb,bool bgra) {
    auto channel=[=](int code)->std::uint32_t {
        float c=code/255.f;
        c=c<=.04045f?c/12.92f:std::pow((c+.055f)/1.055f,2.4f);
        c*=alpha/255.f;
        if(srgb) c=c<=.0031308f?12.92f*c:1.055f*std::pow(c,1.f/2.4f)-.055f;
        return std::lround(c*255);
    };
    if(bgra) std::swap(r,b);
    return (alpha<<24)|(channel(b)<<16)|(channel(g)<<8)|channel(r);
}
struct RackColors {
    std::uint32_t line,corner,upright;
    std::array<std::uint32_t,8> guides{};
    RackColors(float opacity,bool srgb,bool bgra) {
        auto alpha=std::lround(opacity*255);
        // Two adjoining faces can cover the same inside corner. Their combined
        // coverage should match one rail after normal source-over blending.
        auto edgeAlpha=std::lround((1.f-std::sqrt(1.f-opacity))*255);
        line=atlasColor(75,82,80,alpha,srgb,bgra);
        corner=atlasColor(75,82,80,edgeAlpha,srgb,bgra);
        upright=atlasColor(87,67,41,alpha,srgb,bgra);
        for(unsigned i=0;i<guides.size();++i) guides[i]=atlasColor(218,231,148,42+i*17,srgb,bgra);
    }
};
inline std::uint32_t pixel(Face face,float u,float v,const Shape& s,const RackColors& colors) {
    if(face==Marker) {
        if(v>.95f) return colors.line;
        auto band=std::min(7,int(u*8));
        return colors.guides[band];
    }
    float span=face==Side?s.depth:s.width;
    float x=(u-.5f)*(span+.06f);
    float y=(1-v)*s.height;
    // A steady amber outline with diagonal bands identifies the rear center upright.
    if(face==Upright || (face==Rear && s.rearPost && std::abs(x)<.026f)) {
        if(face==Upright) x=(u-.5f)*.052f;
        bool edge=std::abs(x)>.020f;
        bool stripe=std::fmod(y+x+.08f,.16f)<.023f;
        if(edge || stripe) return colors.upright;
    }
    if(face==Upright) return 0;
    bool ink=false;
    if (face==Floor) {
        float z=(v-.5f)*s.depth;
        ink=(std::abs(x)<.004f && std::abs(z)<.065f) || (std::abs(z)<.004f && std::abs(x)<.065f);
    } else if (face==Overhead) {
        // Show the pull-up crosspiece and two short grips at the front overhead.
        float z=(.5f-v)*s.depth;
        ink=(std::abs(z-.39f*s.depth)<.009f && std::abs(x)<span*.48f) ||
            (std::abs(std::abs(x)-span*.24f)<.008f && z>.17f*s.depth && z<.40f*s.depth);
    } else {
        // Two faint edges mark the 6 cm posts; keep the middle transparent.
        float postEdge=std::abs(std::abs(x)-span/2);
        if(s.interior && std::min(u,1.f-u)<.005f/span) return colors.corner;
        ink=!s.interior && std::abs(postEdge-.025f)<.004f;
        ink |= std::abs(y-(s.height-.027f))<.007f;
        if (face==Side || face==Rear) ink |= std::abs(y-.035f)<.006f;
        float bar=face==Side?s.rail:face==Front?s.frontBar:0;
        if (bar>0) ink |= std::abs(std::abs(y-bar)-.018f)<.004f;
    }
    return ink?colors.line:0;
}
}
