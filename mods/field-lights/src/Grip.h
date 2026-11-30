// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Actions.h"
#include "World.h"
namespace grip {
struct FingerFit {
    struct Joint { world::Ptr node{}; float previous[9]{}; };
    world::Ptr wrist{};
    Joint joints[5][3]{};
};
void fingers(FingerFit& fit,world::Ptr wrist,int hand,bool holding);
bool compile();
bool attach(int hand,bool torch,bool show);
bool fire(int hand,bool show);
bool cap(int hand,bool show);
void clear();
void hide(world::Ptr object,bool hidden);
void visuals(world::Ptr model,bool torch,bool on,float capLift=0,bool spent=false,float beamScale=1.f);
world::Ptr body(world::Ptr pc,int hand,bool torch,noise::Vec controller,bool on,float capLift=0,bool spent=false,float beamScale=1.f,world::Ptr previous=nullptr);
}
