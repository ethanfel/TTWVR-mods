// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>
#include "Actions.h"
#include "FlareAI.h"
#include "ThrowMotion.h"
#include "Beam.h"
#include "Grip.h"
#include "Input.h"
#ifdef FIELD_LIGHTS_SMOKE
#include "ControllerInput.h"
#endif

namespace {
using world::Ptr;
using Point=noise::Vec;
using namespace game;
struct NVSE {unsigned version,runtime,editor,isEditor;void *add,*opcode;void*(__cdecl*query)(unsigned);unsigned(__cdecl*handle)();};
struct Info {unsigned version;const char* name;unsigned build;};
struct Message {const char* sender;unsigned type,length;void* data;};
struct Messaging {unsigned version;bool(__cdecl*listen)(unsigned,const char*,void(__cdecl*)(Message*));};
constexpr char ini[]=".\\Data\\NVSE\\Plugins\\TTWVRFieldLights.ini";
constexpr char hostVersion[]="1.1.9";
constexpr unsigned releaseNumber=2;
constexpr unsigned nvsePluginVersion=1010900+releaseNumber;
// Keep the older optics fixtures available in the developer smoke build.
#ifdef FIELD_LIGHTS_SMOKE
constexpr bool inspectionTorch=true;
#else
constexpr bool inspectionTorch=false;
#endif
constexpr unsigned Torch=0x800,Flare=0x801,Battery=0x802,LegacyBurning=0x804,OldPhysicalFlare=0x805,Spent=0x806,PhysicalFlare=0x807;
unsigned prefix{};
Ptr form(unsigned local){return world::lookup(prefix|local);}
unsigned kind(Ptr item){auto base=world::id(world::ptr(item,0x20));return (base&0xff000000)==prefix ? base&0xffffff : 0;}
bool emitter(Ptr p){
    return world::field<unsigned char>(p,4)==0x3a && !(world::field<unsigned>(p,8)&0x20) && kind(p)>=0x820 && kind(p)<=0x823;
}
bool usable(Ptr r){auto k=kind(r);return world::loose(r)&&((inspectionTorch && k==Torch)||k==Flare||k==LegacyBurning||k==OldPhysicalFlare||k==PhysicalFlare);}
int fixed(float f){return static_cast<int>(std::lround(f*16.f));}
float chargeSeconds,wearSeconds,burnSeconds;
bool debug,freeKit,initialized,ready,inWorld,restorePending;
ULONGLONG previous,refreshAt,lightAt,saveAt,diagnosticAt;
Ptr previousCell;
unsigned locations[2]{};
input::BankForm bankForm{};
int binding[2]{-1,-1},counts[2]{};
template<class... A>void log(const char* fmt,A... args){
    if(auto f=std::fopen("TTWVRFieldLights.log","a")){
        std::fprintf(f,"%lu ",GetTickCount());std::fprintf(f,fmt,args...);std::fputc('\n',f);std::fclose(f);
    }
}
Ptr asForm(Value v){return v.type==2?v.object:nullptr;}
double number(Value v){return v.type==1?v.number:0;}
int limit(const char* key,int def,int max){return std::clamp(static_cast<int>(GetPrivateProfileIntA("Lights",key,def,ini)),1,max);}
struct Item {
    unsigned ref{},lightId{};
    double charge{},wear{};
    float capLift{},beamScale=1.f;
    bool on{},frozen{},expired{},landing{};
    unsigned landingUntil{}, npcHolder{}, noiseSource{};
    ULONGLONG releaseTraceAt{}, releasedAt{};
    Point pendingVelocity{};
    bool pendingDrop{};
    grip::FingerFit npcFingers{};
    unsigned spillIds[4]{};
    Point lastLight[5]{};
    Point lastOrigin{},lastAxis{};
    std::array<beam::EdgeContact,5> contacts{};
    std::array<beam::Spot,2> spots{};
    ULONGLONG beamSampled{},edgeChecked{};
    unsigned nextEdge{};

    ULONGLONG rayAt{}, beamLogAt{}, clearanceAt{}, clearanceLogAt{};
    Point clearanceEye{},clearanceTip{},clearanceNormal{},clearanceFace{};
    unsigned clearanceCell{};
    bool clearanceHit{};
    int hand=-1;
    bool torchGrip{},attached{},parked{},havePose{},handFire{};
    Ptr gripModel{};
    ULONGLONG fireRetry{},worldFireRetry{},ignitionAt{};
    ULONGLONG attachAt{};
    world::Pose heldPose{}, lensPose{};
    unsigned& lampId(unsigned slot){return slot?spillIds[slot-1]:lightId;}
};
std::vector<Item> items;
struct Hand {
    unsigned manual{},native{};
    int originSlot=-1;
    int hoveredSlot=-1;
    unsigned primaryForm{};
    bool pullingFromHolster{};
    Ptr lastGloveTarget{};
    bool grip{},trigger{},action{},valid{};
    ULONGLONG seen{},drawAt{};
    unsigned pulling{};
    float pullStart{};
    bool looseCap{};
    clutter::ThrowMotion movement;
};
Hand hands[2];
Ptr drawItem(unsigned k,Point pos){
    if(!inspectionTorch && k==0)return nullptr;
    return asForm(call(draw,form(Torch+k),fixed(pos.x),fixed(pos.y),fixed(pos.z),int(k==0),form(k==0?Torch:PhysicalFlare)));
}
Item* existing(unsigned id){for(auto& item:items)if(item.ref==id)return &item;return nullptr;}
void storeState(Item& i){
    if(auto p=world::lookup(i.ref))
        call(state,p,int(i.on)|int(i.frozen)<<1|int(i.expired)<<2,int(std::lround(i.charge*1000)),int(std::lround(i.wear*1000)));
}
Item* track(Ptr p,bool recovered=false){
    if(!usable(p))return nullptr;
    if(auto i=existing(world::id(p)))return i;
    Item i;
    i.ref=world::id(p);
    int flags=int(number(call(readState,p,0)));
    i.charge=kind(p)==Torch?chargeSeconds:burnSeconds;i.wear=wearSeconds;
    if(flags>=0){
        i.on=flags&1;i.frozen=flags&2;i.expired=flags&4;
        i.charge=std::max(0.,number(call(readState,p,1))/1000.);
        i.wear=std::max(0.,number(call(readState,p,2))/1000.);
        for(unsigned j=0;j<5;++j){
            auto l=asForm(call(lampRead,p,j));
            if(emitter(l)){
                if(j==0)i.lightId=world::id(l);
                else{call(game::remove,l);call(lampWrite,p,j,nullptr);} // rebuild transient beam samples on load
            }
        }
    }
    if((i.on || i.expired || kind(p)==LegacyBurning || kind(p)==OldPhysicalFlare) && kind(p)!=PhysicalFlare && kind(p)!=Torch){
        call(swap,p,form(PhysicalFlare));
        if(kind(p)!=PhysicalFlare)return nullptr;
    }
    if(!recovered && !number(call(registry,p)))return nullptr;
    items.push_back(i);
    return &items.back();
}
void eraseLamp(Item& i,unsigned slot){
    auto& id=i.lampId(slot);
    if(!id)return;
    if(auto p=world::lookup(id);emitter(p))call(game::remove,p);
    if(auto p=world::lookup(i.ref))call(lampWrite,p,slot,nullptr);
    id=0;
}
void eraseLight(Item& i){
    for(unsigned j=0;j<5;++j)eraseLamp(i,j);
    i.rayAt=0;i.contacts={};i.spots={};i.beamSampled=i.edgeChecked=0;
}
void dropPose(Item& i,Ptr p){
    if(!i.havePose || !p)return;
    const auto& m=i.heldPose.rot;
    constexpr float degrees=57.2957795f;
    auto pt=i.heldPose.pos;
    call(pose,p,fixed(pt.x),fixed(pt.y),fixed(pt.z),
         fixed(degrees*std::atan2(m[1][2],m[2][2])),fixed(degrees*std::asin(std::clamp(-m[0][2],-1.f,1.f))),
         fixed(degrees*std::atan2(m[0][1],m[0][0])),0);
}
void detach(Item& i,Ptr p){
    if(i.hand>=0){
        if(i.handFire)grip::fire(i.hand,false);
        grip::attach(i.hand,i.torchGrip,false);
    }
    i.handFire=false;i.gripModel=nullptr;i.fireRetry=0;
    grip::hide(world::root(p),false);
    i.hand=-1;i.attached=i.havePose=i.parked=false;i.attachAt=0;
}
bool thaw(Item& i,Point v={}){
    auto p=world::lookup(i.ref);
    if(i.pendingDrop){
        // A placed light may have rendered 3D before its rigid body enters Havok.
        auto body=world::rigidBody(world::named(world::root(p),"FieldLight"));
        if(!world::ptr(body,8))return false;
    }
    if(world::loose(p) && world::root(p)){
        dropPose(i,p);
        auto hv=v*clutter::havokUnitsPerMetre;
        bool applied=number(call(release,p,fixed(hv.x),fixed(hv.y),fixed(hv.z)))!=0;
        if(i.pendingDrop && !applied)return false;
        if(debug && i.on && kind(p)==PhysicalFlare)log("flare_release ref=%08x hand=%d requested_mps=%.2f velocity_applied=%d",i.ref,i.hand,v.length(),applied);
        grip::visuals(world::root(p),kind(p)==Torch,i.on,i.capLift,i.expired,i.beamScale);
    }
    detach(i,p);
    i.frozen=false;storeState(i);
    return true;
}
void followHand(Item& i,Ptr p,Ptr pc,int hand,const input::Hand& raw,ULONGLONG now){
    i.hand=hand;i.torchGrip=kind(p)==Torch;
    if(!i.attached && now>=i.attachAt){
        grip::attach(hand,i.torchGrip,true);i.attachAt=now+600;
    }
    auto model=grip::body(pc,hand,i.torchGrip,raw.pos,i.on,i.capLift,i.expired,i.beamScale,i.gripModel);
    if(auto lens=world::named(model,"LampOrigin")){
        if(!i.attached)log("hand_attachment hand=%d ref=%08x kind=%03x",hand,i.ref,kind(p));
        i.gripModel=model;
        bool wantFire=!i.torchGrip && i.on;
        if(wantFire!=i.handFire && (!wantFire || now>=i.fireRetry)){
            if(grip::fire(hand,wantFire) || !wantFire)i.handFire=wantFire;
            i.fireRetry=now+250;
        }
        i.attached=true;i.havePose=true;
        i.heldPose=world::field<world::Pose>(model,0x68);
        i.lensPose=world::field<world::Pose>(lens,0x68);
        if(auto root=world::root(p)){
            if(!i.parked){call(park,p);i.parked=true;}
            grip::hide(root,true);
        }
        return;
    }
    if(i.attached && now>=i.attachAt){
        if(i.handFire){grip::fire(hand,false);i.handFire=false;}
        grip::attach(hand,i.torchGrip,false);i.gripModel=nullptr;i.attachAt=0;i.fireRetry=0;
    }
    if(i.parked){grip::hide(world::root(p),false);call(release,p,0,0,0);i.parked=false;}
    i.attached=i.havePose=false;
    call(pose,p,fixed(raw.pos.x),fixed(raw.pos.y),fixed(raw.pos.z),fixed(raw.angle.x),fixed(raw.angle.y),fixed(raw.angle.z),int(now-hands[hand].drawAt<350));
}
void releaseHand(int,Item&,Ptr,int,ULONGLONG);
void resetHands(){
    for(auto& h:hands){
        if(h.looseCap)grip::cap(int(&h-hands),false);
        if(h.manual)if(auto i=existing(h.manual))releaseHand(int(&h-hands),*i,world::lookup(h.manual),-1,GetTickCount64());
        h={};
    }
    input::clearReservations();input::consume(0,0);
}
#ifdef FIELD_LIGHTS_SMOKE
unsigned restoreGeneration{};
#endif
// Remove the emitters linked by an older save, including lamps in unloaded
// cells. A torch saved in the player's grip goes back into their inventory.
bool retireTorch(Ptr p){
    for(int slot=0;slot<5;++slot){
        auto lamp=asForm(call(lampRead,p,slot));
        if(emitter(lamp) && kind(lamp)!=0x821){
            call(game::remove,lamp);
            call(lampWrite,p,slot,nullptr);
        }
    }
    grip::visuals(world::root(p),true,false);
    int flags=int(number(call(readState,p,0)));
    if(flags>=0 && (flags&2))
        return number(call(stow,p,form(Torch),1))!=0;
    if(flags>=0 && (flags&1))
        call(state,p,0,int(number(call(readState,p,1))),int(number(call(readState,p,2))));
    return true;
}
void restore(){
#ifdef FIELD_LIGHTS_SMOKE
    ++restoreGeneration;
#endif
    grip::clear();items.clear();hands[0]={};hands[1]={};
    if(!inspectionTorch)call(retireToken,form(0x808));
    int n=int(number(call(regSize)));
    for(int j=n-1;j>=0;--j){
        auto p=asForm(call(regRead,j));
        if(!inspectionTorch && world::loose(p) && kind(p)==Torch){
            if(retireTorch(p))call(regErase,j);
            continue;
        }
        if(!usable(p)||existing(world::id(p))){call(regErase,j);continue;}
        auto i=track(p,true);
        if(i && i->frozen && world::root(p))thaw(*i);
    }
    log("load tracked=%u",unsigned(items.size()));restorePending=false;
}
void forget(unsigned ref){
    int n=int(number(call(regSize)));
    for(int j=n-1;j>=0;--j){
        auto p=asForm(call(regRead,j));
        if(!p || world::id(p)==ref)call(regErase,j);
    }
}
void updateStock(){
    if(freeKit)call(kit,form(Torch),form(Flare),form(Battery),int(inspectionTorch));
    for(int k=inspectionTorch?0:1;k<2;++k){
        binding[k]=int(number(call(slots,form(0x808+k),form(Torch+k))))-1;
        counts[k]=int(number(call(stock,form(Torch+k))));
    }
    input::watchHolsters(binding[0]>=0 || binding[1]>=0 || (bankForm && (counts[1]>0 || !items.empty())));
    for(auto id:locations)if(auto box=world::lookup(id))call(seed,box,form(Torch),form(Flare),form(Battery),int(inspectionTorch));
}
void operate(Item& i,Ptr p,bool service,Ptr actor=nullptr){
    if(kind(p)==Torch){
        if(service){
            if(i.wear<wearSeconds*.99f && number(call(workbench,world::lookup(0x75005))) && number(call(repair,world::lookup(0x13b2b1))))i.wear=wearSeconds;
            else if(i.charge<chargeSeconds*.99f && number(call(battery,form(Battery))))i.charge=chargeSeconds;
        }else if(i.charge>0 && i.wear>0)i.on=!i.on;
        if(!i.on)eraseLight(i);
    }else if(!service && !i.expired && !i.on){
        // Only loose inventory flares need conversion. Holster draws are physical from the start.
        if(kind(p)!=PhysicalFlare){
            call(swap,p,form(PhysicalFlare));
            if(kind(p)!=PhysicalFlare)return;
            i.parked=false;
        }
        i.on=true;i.ignitionAt=GetTickCount64();call(sounds,p,form(0x840));
        i.noiseSource=world::id(actor ? actor : world::player());
        world::reportAt(actor ? actor : world::player(),p,world::field<Point>(p,0x30),18);
    }
    grip::visuals(world::root(p),kind(p)==Torch,i.on,i.capLift,i.expired,i.beamScale);
    storeState(i);i.rayAt=0;lightAt=0;
    log("operate ref=%08x lit=%u charge=%.1f wear=%.1f",i.ref,i.on,i.charge,i.wear);
}
void releaseHand(int which,Item& item,Ptr p,int nearSlot,ULONGLONG now){
    auto& h=hands[which];bool torch=kind(p)==Torch;int k=torch?0:1;
    int returnSlot=h.originSlot>=0?h.originSlot:binding[k];
    h.originSlot=-1;
    if((torch || (returnSlot>=0 && nearSlot==returnSlot && !item.on)) && !item.expired){
        storeState(item);
        if(number(call(stow,p,form(Torch+k),int(torch)))){
            if(debug)log("stowed ref=%08x hand=%d",item.ref,which);
            detach(item,p);eraseLight(item);item.on=false;item.frozen=false;h.manual=0;refreshAt=0;return;
        }
    }
    thaw(item,h.movement.release(now*.001));
    if(item.on && !torch){item.noiseSource=world::id(world::player());item.landing=true;item.landingUntil=DWORD(now)+4000;}
    h.manual=0;
}
// Reserve the free grip before TTWVR can interpret it as a holster draw.
unsigned updateCaps(const input::Hand (&raw)[2],bool editing){
    unsigned reserved=0;
    for(int h=0;h<2;++h){
        auto& hand=hands[h];
        const auto& free=raw[h];
        const auto& holder=raw[1-h];
        if(hand.looseCap){
            if(free.grip && free.tracked && !editing){reserved|=1u<<h;continue;}
            grip::cap(h,false);hand.looseCap=false;
        }
        auto ref=hands[1-h].manual;
        if(!ref)ref=world::id(holder.held);
        auto i=ref?existing(ref):nullptr;
        auto p=i?world::lookup(ref):nullptr;
        world::Pose tip{};
        if(i && !i->on && !i->expired && (kind(p)==Flare || kind(p)==PhysicalFlare) && free.tracked && holder.tracked &&
           !editing && !hands[h].manual && (!free.held || free.held==p) &&
           (!hands[1-h].manual || holder.grip)){
            if(i->havePose)tip=i->lensPose;
            else if(auto marker=world::named(world::root(p),"LampOrigin"))tip=world::field<world::Pose>(marker,0x68);
        }
        if(i)i->capLift=0;
        if(!tip.pos.valid() || !(tip.scale>.01f) || !p){hand.pulling=0;continue;}
        auto relative=tip.local(free.pos);
        bool withinReach=relative.length()<=9.f;
        if(hand.pulling!=ref)hand.pulling=0;
        if(withinReach || hand.pulling)reserved|=1u<<h;
        if(!free.grip){hand.pulling=0;continue;}
        if(withinReach && hand.valid && !hand.grip && !hand.pulling){
            hand.pulling=ref;hand.pullStart=relative.y;
        }
        if(!hand.pulling)continue;
        float travel=relative.y-hand.pullStart;
        if(relative.length()>30.f){hand.pulling=0;continue;}
        i->capLift=std::clamp(travel,0.f,4.f);
        if(travel>=4.f){
            i->capLift=0;
            hand.pulling=0;
            operate(*i,p,false);
            hand.looseCap=grip::cap(h,true);
            if(debug)log("flare_uncapped holder=%d cap_hand=%d ref=%08x pull=%.2f",1-h,h,ref,travel);
        }
    }
    return reserved;
}
// Use the rendered tube. The reference and its Havok body can be far apart after a throw.
Item* nearbyFlare(Point palm,Ptr cell,bool assist,bool holster,Ptr targeted,const input::Hand (&samples)[2],float& nearest){
    Item* best=nullptr;
    nearest=1e9f;
    float bestScore=1e9f;
    for(auto& i:items){
        if(i.hand>=0 || i.npcHolder || i.pendingDrop || i.expired || hands[0].native==i.ref || hands[1].native==i.ref)continue;
        auto p=world::lookup(i.ref);
        if(p==samples[0].pulling || p==samples[1].pulling)continue;
        if(!world::loose(p) || kind(p)!=PhysicalFlare || !world::samePlaySpace(world::ptr(p,0x40),cell))continue;
        auto marker=world::named(world::root(p),"LampOrigin");
        if(!marker)continue;
        auto tip=world::field<world::Pose>(marker,0x68);
        if(!(tip.scale>.01f && tip.scale<10.f))continue;
        Point axis{tip.rot[0][1],tip.rot[1][1],tip.rot[2][1]};
        auto delta=palm-tip.pos;
        delta=delta-axis*std::clamp(beam::dot(delta,axis),-14.f*tip.scale,0.f);
        float distance=delta.length();
        nearest=std::min(nearest,distance);
        if(distance>14.f){
            if(!assist || holster || distance>84.f)continue;
            bool aimed=p==targeted;
            bool below=delta.z>0 && distance<=65.f && std::hypot(delta.x,delta.y)<=22.f;
            if(!aimed && !below)continue;
            // Aimed or downward reach cannot take a flare through scenery.
            auto end=palm-delta;
            auto gap=number(call(ray,fixed(palm.x),fixed(palm.y),fixed(palm.z),fixed(end.x),fixed(end.y),fixed(end.z)));
            if(gap>4.f)continue;
        }
        if(distance<bestScore){bestScore=distance;best=&i;}
    }
    return best;
}
void applyHandInput(Ptr pc,ULONGLONG now,const input::Hand (&samples)[2],bool editing){
    unsigned grips=0,triggers=0,actions=0;
    unsigned previousNative[2]{hands[0].native,hands[1].native};
    for(int h=0;h<2;++h)hands[h].native=usable(samples[h].held)?world::id(samples[h].held):0;
    const unsigned capHands=updateCaps(samples,editing);
    grips|=capHands;
    for(int h=0;h<2;++h){
        auto& hand=hands[h];const auto& raw=samples[h];
        input::reserveSlot(h,-1,false);
        if(!raw.tracked){
            if(now-hand.seen>250){
                if(auto i=existing(hand.manual);hand.manual && i)releaseHand(h,*i,world::lookup(hand.manual),-1,now);
                hand={};
            }
            continue;
        }
        bool pressed=hand.valid && raw.grip && !hand.grip;
        bool fired=hand.valid && raw.trigger && !hand.trigger;
        bool service=hand.valid && raw.action && !hand.action;
        hand.seen=now;hand.valid=true;hand.grip=raw.grip;hand.trigger=raw.trigger;hand.action=raw.action;
        auto pos=world::field<Point>(pc,0x30);
        hand.movement.sample(raw.pos-pos,now*.001);
        if(debug && raw.pulling && raw.pulling!=hand.lastGloveTarget){
            for(auto& item:items)if(world::lookup(item.ref)==raw.pulling){
                log("flare_glove_pull ref=%08x hand=%d remaining=%.1f",item.ref,h,item.charge);
                break;
            }
        }
        hand.lastGloveTarget=raw.pulling;
        unsigned previousHeld=previousNative[h];
        if(previousHeld && previousHeld!=hand.native && !GetModuleHandleW(L"TTWVRClutterAudio.dll"))
            if(auto i=existing(previousHeld);i && i->on && kind(world::lookup(previousHeld))!=Torch){i->landing=true;i->landingUntil=DWORD(now)+4000;}
        if(debug && hand.native && hand.native!=previousHeld && kind(raw.held)==PhysicalFlare)
            log("flare_native_grab hand=%d ref=%08x",h,hand.native);
        int choice=bankForm && raw.slot>=0 ? bankForm(h,raw.slot) : -1;
        // Refresh the real favorite on entering the holster and again on grip:
        // the player may have reassigned it in PauseBoy since the last stock poll.
        if(bankForm && (hand.hoveredSlot!=raw.slot || pressed)){
            hand.hoveredSlot=raw.slot;
            hand.primaryForm=raw.slot<0?0:world::id(asForm(call(primaryFavorite,raw.slot+1)));
        }
        bool atHolster=bankForm && raw.slot>=0 && (choice!=-1 || hand.primaryForm!=0);
        bool primaryFlare=bankForm ? hand.primaryForm==(prefix|0x809) : raw.slot>=0 && raw.slot==binding[1];
        if(!raw.grip || editing)hand.pullingFromHolster=false;
        if(pressed && atHolster && !editing && !hand.manual && !raw.held){
            hand.pullingFromHolster=true;
            log("holster_grip hand=%d slot=%d main=%08x bank=%s selected=%08x stock=%d",
                h,raw.slot+1,hand.primaryForm,choice==-1?"main":"alt",
                choice==-1?hand.primaryForm:unsigned(choice),counts[1]);
        }
        if(editing || (capHands&(1u<<h)) || (!hand.manual && raw.pulling))continue;
        int nearSlot=-1;
        for(int k=inspectionTorch?0:1;k<2;++k) {
            bool main=k==1 ? primaryFlare : binding[k]>=0 && raw.slot==binding[k];
            bool selected=choice==-1 ? main : unsigned(choice)==(prefix|(0x808u+k));
            if(selected && counts[k]>0) nearSlot=k;
        }
        float nearest=1e9f;
        auto cell=world::ptr(pc,0x40);
        Ptr target=nullptr;
        // A body-holster pull owns the grip until release, including travel
        // through the reach-assist radius of a flare lying on the ground.
        bool worldReach=!atHolster && !hand.pullingFromHolster && !hand.manual && !raw.held;
        if(worldReach && raw.grip && nearSlot<0)target=asForm(call(crosshair));
        auto ground=worldReach?nearbyFlare(raw.pos,cell,raw.grip,nearSlot>=0,target,samples,nearest):nullptr;
        if(debug && pressed && nearest<120.f)
            log("flare_reach hand=%d distance_cm=%.1f chosen=%08x aim=%08x holster=%d",h,nearest/0.7f,ground?ground->ref:0,world::id(target),nearSlot);
        if(bankForm && !ground && !hand.manual && !raw.held && counts[1]>0)
            input::reserveSlot(h,raw.slot,primaryFlare);
        if(ground){
            grips|=1u<<h;
            if(raw.grip){
                ground->hand=h;ground->frozen=true;ground->landing=false;
                hand.originSlot=-1;hand.manual=ground->ref;hand.drawAt=now;storeState(*ground);
                if(debug)log("flare_regrip ref=%08x hand=%d remaining=%.1f",ground->ref,h,ground->charge);
            }
        }else if(!hand.manual && !raw.held && nearSlot>=0){
            grips|=1u<<h;
            if(pressed){
                auto k=unsigned(nearSlot);
                auto p=drawItem(k,raw.pos);
                if(auto i=track(p)){
                    hand.originSlot=raw.slot;input::reserveSlot(h,-1,false);
                    hand.manual=i->ref;hand.drawAt=now;i->frozen=true;storeState(*i);counts[k]--;refreshAt=0;
                    if(debug || bankForm)log("holster_draw hand=%d slot=%d alt=%d world_ref=%08x stock=%d",h,raw.slot+1,choice!=-1,i->ref,counts[k]);
                }
                else if(p){call(stow,p,form(Torch+k),0);}
            }
        }
        Ptr p=hand.manual?world::lookup(hand.manual):raw.held;
        if(!usable(p)){if(auto stale=existing(hand.manual))detach(*stale,p);hand.manual=0;continue;}
        auto i=track(p);if(!i)continue;
        if(hand.manual){
            grips|=1u<<h;
            if(!raw.grip){releaseHand(h,*i,p,raw.slot,now);continue;}
            followHand(*i,p,pc,h,raw,now);
        }
        triggers|=1u<<h;i->landing=false;
        if(kind(p)==Torch)actions|=1u<<h;
        if(kind(p)==Torch && (fired||service))operate(*i,p,service);
    }
    input::consume(grips,triggers,actions);
}
void updateHands(Ptr pc,ULONGLONG now){
    const input::Hand samples[2]={input::read(0),input::read(1)};
    applyHandInput(pc,now,samples,input::editing());
}
Ptr nativePoint(Ptr root){
    // JIP CreatePointLight attaches the light directly to its reference's model.
    constexpr uintptr_t niPointLight=0x109dd0c;
    world::Children children(root);
    for(unsigned j=0;j<children.size();++j){
        auto child=children[j];
        if(world::field<uintptr_t>(child,0)==niPointLight)return child;
    }
    return nullptr;
}
void setPoint(Ptr node,float radius,float fade){
    if(!node)return;
    // Per-instance settings. A disabled/re-enabled LIGH can submit its base
    // brightness for a frame while Fallout recreates its native light.
    std::memcpy(node+0xc4,&fade,sizeof(fade));
    std::memcpy(node+0xe0,&radius,sizeof(radius));
    std::memcpy(node+0xe4,&radius,sizeof(radius));
}
void placeLamp(Item& i,Ptr p,Ptr cell,unsigned slot,unsigned type,Point point,float radius,float intensity=1.f){
    unsigned& id=i.lampId(slot);
    auto lamp=world::lookup(id);
    // A hit can land in an adjacent exterior cell. Ownership follows the source.
    if(id && (!emitter(lamp)||kind(lamp)!=type)){eraseLamp(i,slot);lamp=nullptr;}
    Ptr parent=world::cellAt(cell,point);
    bool relocate=lamp && world::ptr(lamp,0x40)!=parent;
    bool hidden=lamp && !world::loose(lamp);
    if(!lamp || hidden || relocate || (point-i.lastLight[slot]).length()>.35f){
        auto result=asForm(call(light,form(type),parent,lamp,fixed(point.x),fixed(point.y),fixed(point.z)));
        if(!result)return;
        if(hidden)call(showEmitter,result);
        if(!lamp){
            call(lampWrite,p,slot,result);
            if(debug)log("light_created item=%08x light=%08x form=%03x sample=%u",i.ref,world::id(result),type,slot);
        }
        id=world::id(result);i.lastLight[slot]=point;lamp=result;
    }
    if(radius>0)setPoint(nativePoint(world::root(lamp)),radius,(type==0x822?1.65f:3.8f)*intensity);
}
bool worldEye(Ptr pc,Point& eye){
    auto feet=world::field<Point>(pc,0x30);
    auto camera=world::ptr(*reinterpret_cast<Ptr*>(0x11dea0c),0xa0);
    auto nearPlayer=[&](Point point){return point.valid() && (point-feet).length()<240.f;};
    if(camera){
        auto view=world::field<world::Pose>(camera,0x68).pos;
        if(nearPlayer(view)){eye=view;return true;}
    }
    // PlayerCharacter::cameraPos is the world origin used by Fallout's own
    // object raycasts. A VR camera can still be tracking-relative during a cell move.
    auto view=world::field<Point>(pc,0xde0);
    if(nearPlayer(view)){eye=view;return true;}
    auto head=world::named(world::root(pc),"Bip01 Head");
    if(head){
        view=world::field<world::Pose>(head,0x68).pos;
        if(nearPlayer(view)){eye=view;return true;}
    }
    return false;
}
// Move the emitted light up to the near face when the tracked hand crosses a
// solid surface. The visible wrist and the physical item still follow TTWVR.
Point heldLightPosition(Item& i,Ptr source,Ptr cell,Point tip,ULONGLONG now){
    auto pc=world::player();Point eye{};
    if(!worldEye(pc,eye))return tip;
    auto segment=tip-eye;
    float reach=segment.length();
    if(!(reach>1.f && reach<180.f))return tip;
    auto axis=segment*(1.f/reach);
    // Keep a shadow-ray origin clear of the metal, even when the cap is
    // immediately in front of it. Retain no scene object between frames.
    constexpr float margin=8.f;
    bool motion=(eye-i.clearanceEye).length()>1.f || (tip-i.clearanceTip).length()>1.f;
    if(!i.clearanceAt || i.clearanceCell!=world::id(cell) || now-i.clearanceAt>=(motion?25u:120u)){
        auto scene=world::ptr(*reinterpret_cast<Ptr*>(0x11dea10),0x0c);
        auto hit=beam::pick(scene,eye,axis,pc,source);
        i.clearanceHit=hit.mesh && hit.distance<=reach+margin+4.f;
        i.clearanceFace=eye+axis*hit.distance;
        i.clearanceNormal=hit.normal;
        i.clearanceEye=eye;i.clearanceTip=tip;i.clearanceCell=world::id(cell);i.clearanceAt=now;
    }
    if(!i.clearanceHit)return tip;
    float incidence=-beam::dot(axis,i.clearanceNormal);
    if(incidence<.03f)return tip;
    float hit=beam::dot(eye-i.clearanceFace,i.clearanceNormal)/incidence;
    if(hit<0.f || (eye+axis*hit-i.clearanceFace).length()>8.f)return tip;
    float depth=std::clamp(hit-margin,0.f,reach);
    if(debug && depth<reach-.5f && now>=i.clearanceLogAt){
        log("held_light_clearance ref=%08x cell=%08x reach=%.1f surface=%.1f setback=%.1f",i.ref,world::id(cell),reach,hit,reach-depth);
        i.clearanceLogAt=now+750;
    }
    return eye+axis*depth;
}
void positionLight(Item& i,Ptr p,Ptr cell,ULONGLONG now){
    if(!input::rtReady() || !i.on || (!i.havePose && !world::samePlaySpace(world::ptr(p,0x40),cell))){eraseLight(i);return;}
    auto marker=world::named(world::root(p),"LampOrigin");
    if(!marker && !i.havePose){eraseLight(i);return;}
    auto pose=i.havePose?i.lensPose:world::field<world::Pose>(marker,0x68);
    if(!pose.pos.valid())return;
    Point forward{pose.rot[0][1],pose.rot[1][1],pose.rot[2][1]};
    float magnitude=forward.length();
    if(!(magnitude>.85f && magnitude<1.15f))return;
    forward=forward*(1.f/magnitude);
    bool carried=i.havePose || hands[0].native==i.ref || hands[1].native==i.ref;
    if(kind(p)!=Torch){
        // Put the source in the bright part of the jet, clear of the solid tube.
        Point flame=pose.pos+forward*((carried?6.4f:3.3f)*pose.scale);
        if(!carried)flame.z=std::max(flame.z,pose.pos.z+2.4f);
        if(carried)flame=heldLightPosition(i,world::root(p),cell,flame,now);
        placeLamp(i,p,cell,0,0x821,flame,0);
        if(debug && carried && now>=i.beamLogAt){
            auto lamp=world::lookup(i.lightId);
            auto node=nativePoint(world::root(lamp));
            auto actual=world::field<world::Pose>(node,0x68).pos;
            log("held_flare_emitter ref=%08x cell=%08x lamp_cell=%08x fuse=%.1f,%.1f,%.1f light=%.1f,%.1f,%.1f native=%d",
                i.ref,world::id(cell),world::id(world::ptr(lamp,0x40)),pose.pos.x,pose.pos.y,pose.pos.z,actual.x,actual.y,actual.z,!!node);
            i.beamLogAt=now+1000;
        }
        if(i.ignitionAt){
            auto node=nativePoint(world::root(world::lookup(i.lightId)));
            if(node && (world::field<world::Pose>(node,0x68).pos-flame).length()<2.f){
                if(debug)log("flare_light_ready ref=%08x elapsed_ms=%llu hand=%d",i.ref,GetTickCount64()-i.ignitionAt,i.hand);
                i.ignitionAt=0;
            }
        }
        return;
    }
    if(now<i.rayAt)return;
    bool moved=(pose.pos-i.lastOrigin).length()>.12f || (forward-i.lastAxis).length()>.001f;
    i.lastAxis=forward;i.lastOrigin=pose.pos;i.rayAt=now+(moved?20:65);
    if(carried)pose.pos=heldLightPosition(i,world::root(p),cell,pose.pos,now);
    auto start=pose.pos-forward*5.f;
    auto scene=world::ptr(*reinterpret_cast<Ptr*>(0x11dea10),0x0c);
    auto pc=world::player(),source=world::root(p);
    Point across{pose.rot[0][0],pose.rot[1][0],pose.rot[2][0]};
    Point up=beam::unit(beam::cross(across,forward));
    std::array<beam::Sample,5> rays{};
    std::array<Point,5> offsets{Point{},across*.075f,across*(-.075f),up*.075f,up*(-.075f)};
    // Always measure the rendered centre. Reusing an expiring edge plane for
    // the centre made the same stationary wall alternate with geometry behind it.
    auto center=beam::pick(scene,start,forward,pc,source);
    auto tes=*reinterpret_cast<Ptr*>(0x11dea10);
    auto lod=world::ptr(tes,0x10);
    if(lod && lod!=scene && !world::ptr(tes,0x34) && center.distance>210.f){
        auto distant=beam::pick(lod,start,forward,pc,source);
        if(distant.distance<center.distance)center=distant;
    }
    int refresh=-1;
    if(now>=i.edgeChecked){refresh=1+i.nextEdge++%4;i.edgeChecked=now+75;}
    for(int j=0;j<5;++j){
        auto axis=beam::unit(forward+offsets[j]),end=start+axis*beam::range;
        auto hit=j?beam::pick(center.shape,start,axis,pc,source):center;
        if(j==refresh){
            auto edge=beam::pick(scene,start,axis,pc,source);
            i.contacts[j].remember(start,axis,edge,now);
            if(edge.distance<hit.distance)hit=edge;
        }else if(j){
            auto edge=i.contacts[j].project(start,axis,now);
            if(edge.distance<hit.distance)hit=edge;
        }
        // Havok also sees invisible collision barriers. Use it for surfaces
        // whose rendered polygons were unavailable, never in front of a known face.
        if(!hit.mesh){
            auto rem=number(call(ray,fixed(start.x),fixed(start.y),fixed(start.z),fixed(end.x),fixed(end.y),fixed(end.z)));
            float solid=beam::range-float(rem);
            if(rem>.25 && solid>.05f && solid<beam::range)hit={solid,axis*(-1.f),false};
        }
        rays[j]={axis,hit};
    }
    auto patches=beam::footprint(rays);
    float distance=std::max(0.f,rays[0].hit.distance-5.f);
    i.beamScale=std::clamp(distance/155.f,.001f,1.f);
    bool low=i.charge<=chargeSeconds*.1f;
    // Warm lens spill lights nearby surfaces even if every ray looks out through a gap.
    auto spill=pose.pos+forward*std::clamp(distance*.25f,0.f,7.f);
    placeLamp(i,p,cell,2,0x823,spill,240.f,low?.10f:.20f);
    auto slots=beam::match(i.spots,patches,now);
    float elapsed=i.beamSampled?std::min<float>(now-i.beamSampled,250.f):250.f;
    i.beamSampled=now;
    for(unsigned j=0;j<patches.size();++j){
        const auto& patch=patches[j];
        auto slot=slots[j];
        auto& spot=i.spots[slot];
        if(patch.weight>0){
            float depth=std::max(0.f,patch.distance-5.f);
            spot.radius=std::clamp(7.f+depth*.18f,10.f,465.f);
            float setback=std::min(patch.distance*.40f,spot.radius*.40f);
            spot.position=start+patch.offset+(patch.normal*.45f-patch.dir*.55f)*setback;
            float energy=beam::power(depth)*patch.weight;
            spot.energy=spot.seen?beam::blend(spot.energy,energy,elapsed):energy;
            spot.seen=now;spot.depth=patch.distance;
        }else{
            if(!spot.seen || now-spot.seen>350){
                auto lamp=world::lookup(i.lampId(slot));
                if(emitter(lamp))setPoint(nativePoint(world::root(lamp)),.1f,0.f);
                spot={};continue;
            }
            if(now-spot.seen>55)spot.energy=beam::blend(spot.energy,0,elapsed);
        }
        placeLamp(i,p,cell,slot,low?0x822:0x820,spot.position,spot.radius,spot.energy);
    }
    if(debug && now>=i.beamLogAt){
        auto shape=rays[0].hit.shape;
        auto name=world::field<const char*>(shape,8);
        log("beam_footprint ref=%08x center_m=%.2f primary_m=%.2f weight=%.2f second_m=%.2f weight=%.2f lens_spill=%08x mesh=%d core_slot=%d surface=%.64s",i.ref,distance/70.f,patches[0].distance/70.f,patches[0].weight,patches[1].distance/70.f,patches[1].weight,i.lampId(2),rays[0].hit.mesh,slots[0],name?name:"-");
        i.beamLogAt=now+1000;
    }
}
// A carried NPC flare uses the same persistent world item as a player's lit flare.
Action npcTake{"npcTake",R"(ref who
ref sealed
ref body
ref made
ref cell
int x
int y
int z
int before
begin Function {who sealed body x y z}
 let before := who.GetItemCount sealed
 if before < 1
  return
 endif
 let cell := who.GetParentCell
 let made := PlaceAtCell body 1 cell (x/16.0) (y/16.0) (z/16.0)
 if eval !made
  return
 endif
 who.RemoveItem sealed 1 1
 if eval (who.GetItemCount sealed) != before - 1
  made.Disable
  made.MarkForDelete
  return
 endif
 SetFunctionValue made
end)"};
Action npcRefund{"npcRefund","ref who\nref sealed\nbegin Function {who sealed}\n who.AddItem sealed 1 1\nend"};
unsigned npcIgnite(Ptr actor,Point hand){
    Ptr p=asForm(call(npcTake,actor,form(Flare),form(PhysicalFlare),fixed(hand.x),fixed(hand.y),fixed(hand.z)));
    if(!p)return 0;
    auto i=track(p);
    if(!i){call(npcRefund,actor,form(Flare));call(game::remove,p);return 0;}
    i->npcHolder=world::id(actor);i->frozen=true;
    operate(*i,p,false,actor);
    return i->ref;
}
void npcCarry(unsigned ref,Point){
    auto item=existing(ref);
    auto p=world::lookup(ref);
    if(!item || !world::root(p))return;
    auto wrist=world::named(world::root(world::lookup(item->npcHolder)),"Bip01 R Hand");
    if(!wrist)return;
    const auto hand=world::field<world::Pose>(wrist,0x68);
    // Use the same centre and grip frame as HandRFlare.nif.
    const auto& r=hand.rot;
    Point center=hand.pos+Point{r[0][0]*6.35f+r[0][1]*2.35f,r[1][0]*6.35f+r[1][1]*2.35f,r[2][0]*6.35f+r[2][1]*2.35f}*hand.scale;
    constexpr float deg=57.2957795f;
    call(pose,p,fixed(center.x),fixed(center.y),fixed(center.z),
         fixed(deg*std::atan2(-r[1][1],-r[2][1])),fixed(deg*std::asin(std::clamp(r[0][1],-1.f,1.f))),
         fixed(deg*std::atan2(r[0][2],r[0][0])),1);
    grip::fingers(item->npcFingers,wrist,1,true);
}
void npcDrop(unsigned ref,Point velocity){
    auto i=existing(ref);
    if(!i)return;
    grip::fingers(i->npcFingers,world::named(world::root(world::lookup(i->npcHolder)),"Bip01 R Hand"),1,false);
    i->npcHolder=0;i->pendingDrop=true;i->pendingVelocity=velocity;
}
bool flareCovers(Ptr cell,Point pos){
    for(auto& i:items){
        if(!i.on || i.expired)continue;
        auto p=world::lookup(i.ref);
        if(kind(p)!=PhysicalFlare || !world::samePlaySpace(cell,world::ptr(p,0x40)))continue;
        auto root=world::root(p);
        Point from=i.havePose?i.heldPose.pos:(root?world::field<world::Pose>(root,0x68).pos:world::field<Point>(p,0x30));
        if((from-pos).length()<500)return true;
    }
    return false;
}
void npcReport(const char* event,Ptr who,unsigned ref,float lux){
    if(std::strncmp(event,"trial_",6)==0)
        log("npc_flare event=%s actor=%08x stock=%u light=%.2f",event,world::id(who),ref,lux);
    else log("npc_flare event=%s actor=%08x flare=%08x light=%.2f",event,world::id(who),ref,lux);
}
grip::FingerFit playerFingers[2][2]{};
DWORD gameThread;
void playerGrip(bool playing){
    auto pc=world::player();
    for(int h=0;h<2;++h){
        auto item=playing && hands[h].manual?existing(hands[h].manual):nullptr;
        bool hold=item && item->attached && !item->torchGrip;
        for(int rig=0;rig<2;++rig){
            auto& fit=playerFingers[h][rig];
            if(!hold && !fit.wrist)continue;
            auto root=rig?world::ptr(pc,0x694):world::root(pc);
            if(rig && root==world::root(pc))continue;
            grip::fingers(fit,world::named(root,h?"Bip01 R Hand":"Bip01 L Hand"),h,hold);
        }
    }
}
void __cdecl renderGrip(Message* m){
    if(m->type==10014 && ready && inWorld && previous && GetCurrentThreadId()==gameThread)playerGrip(true);
}
void tick(){
    auto pc=world::player(),cell=world::ptr(pc,0x40);
    auto now=GetTickCount64();
#ifdef FIELD_LIGHTS_SMOKE
    static ULONGLONG heartbeat;
    if(now>=heartbeat){log("smoke heartbeat cell=%08x play=%.0f",world::id(cell),number(call(mode)));heartbeat=now+1500;}
#endif
    if(!cell || !number(call(mode))){
        playerGrip(false);input::clearReservations();input::consume(0,0);
        for(int h=0;h<2;++h){
            if(hands[h].looseCap)grip::cap(h,false);
            hands[h].looseCap=false;hands[h].pulling=0;hands[h].valid=false;hands[h].pullingFromHolster=false;
            hands[h].hoveredSlot=-1;hands[h].primaryForm=0;
        }
        previous=refreshAt=0;return;
    }
    if(restorePending)restore();
    if(cell!=previousCell){if(!world::samePlaySpace(cell,previousCell))resetHands();previousCell=cell;refreshAt=0;lightAt=0;}
    float dt=previous && now-previous<1000?float(now-previous)*.001f:0;previous=now;
    if(now>=refreshAt){updateStock();refreshAt=now+750;}
    flareai::update(pc,now,input::rtReady(),world::lookup(locations[0]));
    updateHands(pc,now);playerGrip(true);
    bool frame=now>=lightAt,save=now>=saveAt;
    if(frame)lightAt=now+30;
    if(save)saveAt=now+1000;
    for(auto it=items.begin();it!=items.end();){
        auto& i=*it;auto p=world::lookup(i.ref);
        if(!usable(p)){
            if(i.hand>=0)detach(i,p);
            eraseLight(i);forget(i.ref);it=items.erase(it);continue;
        }
        bool held=false,manual=false;
        for(auto& h:hands){held|=h.native==i.ref || h.manual==i.ref;manual|=h.manual==i.ref;}
        if(i.pendingDrop){
            if(thaw(i,i.pendingVelocity)){
                i.pendingDrop=false;i.landing=true;i.landingUntil=DWORD(now)+4000;
                if(debug){i.releasedAt=now;i.releaseTraceAt=now;}
            }
        }else if(i.frozen && !i.npcHolder && !manual && world::root(p))thaw(i);
        if(i.on){
            i.charge=std::max(0.,i.charge-dt);
            if(kind(p)==Torch)i.wear=std::max(0.,i.wear-dt);
            if(i.charge<=0 || i.wear<=0){
                i.on=false;i.expired=kind(p)!=Torch;eraseLight(i);storeState(i);
            }
            else if(save)storeState(i);
        }
        if(frame || held){
            if(auto root=world::root(p);root && (held || i.on || i.expired))grip::visuals(root,kind(p)==Torch,i.on,i.capLift,i.expired,i.beamScale);
            if(kind(p)==PhysicalFlare && world::root(p)){
                bool rendered=world::named(world::root(p),"FLFuseEffect")!=nullptr;
                bool wanted=i.on && !i.havePose;
                if(rendered && !wanted){call(removeFlame,p);i.worldFireRetry=0;}
                if(!rendered && wanted && now>=i.worldFireRetry){
                    call(attachFlame,p);i.worldFireRetry=now+250;
                }
            }
            if(!held && kind(p)!=Torch && world::root(p)){
                if(i.expired){
                    call(swap,p,form(Spent));
                    if(kind(p)==Spent){forget(i.ref);it=items.erase(it);continue;}
                }
            }
            positionLight(i,p,cell,now);
            if(i.releaseTraceAt && now>=i.releaseTraceAt){
                auto root=world::root(p),model=world::named(root,"FieldLight"),body=world::mobileBody(root,true);
                auto xyz=world::field<Point>(model,0x8c),orig=world::field<Point>(root,0x8c);
                auto src=world::field<Point>(nativePoint(world::root(world::lookup(i.lightId))),0x8c);
                auto vel=world::field<Point>(body,0x1b0);
                log("npc_flare_flight ref=%08x ms=%llu model=%.1f,%.1f,%.1f root_z=%.1f lamp_z=%.1f body=%d in_world=%d speed=%.2f contact=%u",
                    i.ref,now-i.releasedAt,xyz.x,xyz.y,xyz.z,orig.z,src.z,world::field<unsigned char>(body,0xe8),
                    !!world::ptr(body,8),vel.length(),unsigned(world::field<unsigned short>(body,0xb0)));
                i.releaseTraceAt=now-i.releasedAt>=4000?0:now+250;
            }
            if(i.landing && !held && world::samePlaySpace(world::ptr(p,0x40),cell)){
                if(int32_t(i.landingUntil-DWORD(now))<=0)i.landing=false;
                else if(world::root(p) && number(call(contact,p))>0){
                    auto point=world::field<world::Pose>(world::root(p),0x68).pos;
                    auto source=world::lookup(i.noiseSource);
                    if(source)world::reportAt(source,p,point,35);
                    i.landing=false;
                }
            }
        }
        ++it;
    }
    if(debug && now>=diagnosticAt){
        diagnosticAt=now+1500;
        auto target=asForm(call(measure,2));
        log("sample cell=%08x player_light=%.2f observer=%08x detection=%.2f slots=%d,%d stock=%d,%d rt_ready=%d",
            world::id(cell),number(call(measure,0)),world::id(target),target?number(call(measure,1)):0.,binding[0]+1,binding[1]+1,counts[0],counts[1],input::rtReady());
    }
}
#ifdef FIELD_LIGHTS_GROUND_TEST
#include "../tests/SettledFlare.inc"
#endif
#ifdef FIELD_LIGHTS_SMOKE
#include "../tests/Runtime.inc"
#endif
Messaging* messageBus;unsigned pluginHandle;
void __cdecl onMessage(Message* m){
    switch(m->type){
        case 0: messageBus->listen(pluginHandle,"JohnnyGuitarNVSE",renderGrip);return;
        case 4: if(ready && inWorld)for(auto& i:items){dropPose(i,world::lookup(i.ref));storeState(i);}return;
        case 1:case 2:case 6:case 7:case 8:case 14:
            playerGrip(false);input::clearReservations();input::consume(0,0);inWorld=m->type==14||(m->type==8&&m->data);items.clear();hands[0]={};hands[1]={};
            previous=refreshAt=saveAt=lightAt=0;previousCell=nullptr;restorePending=true;flareai::reset();return;
        case 20:break;
        default:return;
    }
    if(!inWorld)return;
    if(!initialized){
        initialized=true;
        if(!compileActions() || !grip::compile()){log("inactive script compilation");return;}
        int mod=int(number(call(index)));
        if(mod<1 || mod>=255){log("inactive missing ESP");return;}
        prefix=unsigned(mod)<<24;
        if(auto addon=GetModuleHandleW(L"TTWVRAdvancedHolsters.dll")) {
            bankForm=reinterpret_cast<input::BankForm>(reinterpret_cast<uintptr_t>(GetProcAddress(addon,"AdvancedHolsterFormV1")));
            input::connectBank(bankForm,prefix|0x809);
            log("advanced_holsters_bridge revision=2 connected=%d",bankForm!=nullptr);
        }
        for(unsigned id:{Torch,Flare,Battery,PhysicalFlare,Spent,0x808u,0x809u,0x820u,0x821u,0x822u,0x823u,0x840u})
            if(!form(id)){log("inactive missing form=%03x",id);return;}
        chargeSeconds=60.f*limit("BatteryMinutes",90,10080);wearSeconds=3600.f*limit("WearHours",8,500);burnSeconds=60.f*limit("FlareMinutes",3,1440);
        debug=GetPrivateProfileIntA("Testing","Diagnostics",0,ini)!=0;freeKit=GetPrivateProfileIntA("Testing","GiveKit",0,ini)!=0;
        auto locate=api->compile("begin Function {}\n SetFunctionValue (GetFormFromMod \"Fallout3.esm\" \"09FB96\")\nend");
        if(locate){Value value{};api->call(locate,nullptr,nullptr,&value,0);locations[0]=world::id(asForm(value));}
        npcTake.compiled=api->compile(npcTake.source);npcRefund.compiled=api->compile(npcRefund.source);
        bool npcs=npcTake.compiled && npcRefund.compiled && flareai::init(prefix,limit("NpcMaxLight",35,100),{npcIgnite,npcCarry,npcDrop,flareCovers,npcReport});
        log("flare_distribution ready=%d",npcs);
        bool controls=input::install([](const char* line){ log("%s",line); });ready=controls;
        log("version=%s-r%u ready=%d ESP=%02x test_kit=%d diagnostics=%d torch=%d",hostVersion,releaseNumber,ready,mod,freeKit,debug,int(inspectionTorch));
    }
    if(ready){gameThread=GetCurrentThreadId();tick();
#ifdef FIELD_LIGHTS_GROUND_TEST
        testSettledFlare();
#endif
#ifdef FIELD_LIGHTS_SMOKE
        smoke();
#endif
    }
}
}
extern "C" __declspec(dllexport) bool FieldLightsAdvancedSlotsV1(){return true;}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n,Info* info){
    if(!n||!info)return false;
    *info={1,"TTWVR Field Lights",nvsePluginVersion};return !n->isEditor && n->runtime==0x040020d0 && n->version>=6;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n){
    game::api=static_cast<Scripts*>(n->query(6));
    auto messages=static_cast<Messaging*>(n->query(2));
    messageBus=messages;pluginHandle=n->handle();
    return game::api && game::api->compile && messages && messages->listen(pluginHandle,"NVSE",onMessage);
}