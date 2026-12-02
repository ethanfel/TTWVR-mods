// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Game.h"
#include <cstddef>

namespace dropfloor {
using game::Ptr;

// FalloutNV 1.4.0.525 TES::Pick input/output. Layout and filter convention
// documented in JIP LN NVSE, internal/jip_core.cpp (RayCastData).
struct alignas(16) Ray {
    float from[4]{}, to[4]{};
    unsigned useCollectionFilter{}, filter{}, unused28[2]{};
    float normal[4]{}, fraction{1.f};
    unsigned extraInfo{~0u}, unused48[2]{}, shapeKey{~0u}, unused54[11]{};
    Ptr collidable{};
    unsigned unused84[11]{};
};
static_assert(sizeof(Ray)==0xb0 && offsetof(Ray,collidable)==0x80 && offsetof(Ray,fraction)==0x40);

inline bool floorHit(Vec from, Vec to, Ptr pc, float& height) {
    using namespace game;
    Ptr world=*reinterpret_cast<Ptr*>(0x11dea10);
    Ptr controller=ptr(ptr(pc,0x68),0x138);
    Ptr phantom=ptr(ptr(controller,0x594),8);
    if (!world || !phantom) return false;

    Ray ray;
    const Vec a=from*(1.f/motion::gameUnitsPerHavokUnit);
    const Vec b=to*(1.f/motion::gameUnitsPerHavokUnit);
    std::memcpy(ray.from,&a,sizeof a);
    std::memcpy(ray.to,&b,sizeof b);
    // Use the player's collision group and the projectile query layer.
    ray.filter=(field<unsigned>(phantom,0x2c)&0xffff0000u)|6u;
    using Pick=Ptr (__thiscall*)(Ptr,Ray*,bool);
    reinterpret_cast<Pick>(0x458440)(world,&ray,true);
    if (!ray.collidable || !(ray.fraction>=0.f && ray.fraction<1.f) || !(ray.normal[2]>.5f)) return false;
    const unsigned layer=field<unsigned char>(ray.collidable,0x1c)&0x7f;
    // Static, animated static, transparent architecture, terrain and ground.
    if (layer!=1 && layer!=2 && layer!=3 && layer!=13 && layer!=17) return false;

    const Vec delta=to-from;
    const float t=ray.fraction;
    height=from.z+t*delta.z-(1.f-t)*(ray.normal[0]*delta.x+ray.normal[1]*delta.y)/ray.normal[2];
    return std::isfinite(height);
}

// During the native handoff the display pose has its own ballistic trajectory.
// Once Havok owns the gun neither that pose nor its velocity is adjusted here.
inline bool constrain(Ptr pc,Vec& position,Vec& velocity,float dt,float gravity) {
    if (!position.valid() || !velocity.valid() || !(dt>0.f && dt<=.05f) || !(gravity>0.f && std::isfinite(gravity)))
        return false;
    const float nextVz=velocity.z-gravity*dt;
    if (nextVz>0.f) return false;
    constexpr float clearance=6.f; // game units between the release origin and the surface
    Vec from=position;
    from.z+=2.f;
    Vec to{position.x+dt*velocity.x,position.y+dt*velocity.y,position.z+dt*nextVz-clearance};
    float floor;
    if (!floorHit(from,to,pc,floor) || floor<=to.z) return false;
    position.z=floor+clearance;
    velocity.z=gravity*dt; // the native integrator applies gravity immediately after this check
    return true;
}
}
