// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <mutex>
#include "Input.h"
#include "ControllerInput.h"
#include "../../../shared/ControllerPoll.h"
namespace input {
using noise::Vec;
namespace {
controller::Host host;
std::atomic<DWORD> buttons{}, stamp{}, mask{}, maskTime{};
#ifdef FIELD_LIGHTS_SMOKE
std::atomic<unsigned> testValidity{};
#endif
std::mutex lock;
std::atomic<bool> watch{};
std::atomic<BankForm> bank{};
std::atomic<unsigned> flareToken{};
std::atomic<unsigned> reservation[2]{};
Vec centers[8]{};
ULONGLONG lastCenters{};
using Basis=bool(__cdecl*)(world::Ptr,Vec*,Vec*);
using Center=Vec*(__cdecl*)(Vec*,const float*,const Vec*,const Vec*,float);
Basis nativeBasis;
const unsigned char* rtHelperReady=nullptr;
// Observe the already computed body origin and axes at a different call site
// from Physical Lockpicking. No holster inputs or anchor records are changed here.
bool __cdecl basis(world::Ptr pc,Vec* origin,Vec* angles) {
    bool ok=nativeBasis(pc,origin,angles);
    if (bank.load() || !watch.load(std::memory_order_relaxed) || !origin || !angles || !origin->valid() || !angles->valid()) return ok;
    float scale=world::field<float>(host.base,host.layout->holsters.units);
    if (!(scale>=10 && scale<=200)) return ok;
    Vec fresh[8]{};
    auto center=reinterpret_cast<Center>(host.base+host.layout->holsters.center);
    for(int i=0;i<8;++i)
        center(&fresh[i],reinterpret_cast<float*>(host.base+host.layout->holsters.slots+16*i),origin,angles,scale);
    std::lock_guard guard(lock);std::copy(fresh,fresh+8,centers);lastCenters=GetTickCount64();
    return ok;
}
template<int B> struct Poll {
    static void process(void*,unsigned char* f,bool ok) {
        unsigned v=controller::buttons(ok,f);
        #ifdef FIELD_LIGHTS_SMOKE
        if(f) testValidity.store((unsigned(ok)<<16)|(unsigned(f[0x12c])<<17)|(unsigned(f[0x5c])<<0)|
                                  (unsigned(f[0x5d])<<1)|(unsigned(f[0x9c])<<2)|(unsigned(f[0x9d])<<3));
#endif
        if(ok && f && f[0x12c]){
            for(int h=0;h<2;++h)if(f[0x120+5*h])v|=1u<<(8+h);
            unsigned m=GetTickCount()-maskTime.load()<100 ? mask.load():0;
            for(int h=0;h<2;++h){
                auto reserve=reservation[h].load();
                if(auto query=bank.load(); query && reserve && GetTickCount()-maskTime.load()<100) {
                    int id=query(h,int((reserve&15)-1));
                    bool flare=id==-1 ? (reserve&16)!=0 : unsigned(id)==flareToken.load();
                    if(flare) m|=1u<<h; else m&=~(1u<<h);
                }
                if(m&(1u<<h))std::memset(f+0x118+4*h,0,4);
                if(m&(4u<<h))std::memset(f+0x110+4*h,0,4);
                if(m&(16u<<h))f[0x120+5*h]=0;
            }
        }
        buttons.store(v);stamp.store(GetTickCount());
    }
};
}
bool install(void (*log)(const char*)){
    host=controller::host();
    if(!host)return false;
    // TTWVR sets this byte after the DXR helper's ready message. Read
    // the relocated operand of the host's readiness check, without changing it.
    const auto check=host.base+host.layout->rtReadyCheck;
    if(check[0]!=0x80 || check[1]!=0x3d || check[6]!=0 || check[7]!=0x0f || check[8]!=0x84)return false;
    rtHelperReady=world::field<unsigned char*>(check,2);
    if(rtHelperReady!=host.base+host.layout->rtReady)return false;
    auto site=host.base+host.layout->holsters.basisCall;nativeBasis=reinterpret_cast<Basis>(host.base+host.layout->holsters.basis);
    if(site[0]!=0xe8 || site+5+world::field<int>(site,1)!=reinterpret_cast<unsigned char*>(nativeBasis))return false;
    DWORD old,temp;
    if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    auto displacement=static_cast<int32_t>(reinterpret_cast<uintptr_t>(&basis)-reinterpret_cast<uintptr_t>(site+5));
    std::memcpy(site+1,&displacement,4);FlushInstructionCache(GetCurrentProcess(),site,5);VirtualProtect(site,5,old,&temp);
    using XR=ttwvr::ControllerPoll<unsigned char,Poll<0>::process>;
    using VR=ttwvr::ControllerPoll<unsigned char,Poll<1>::process>;
    auto xr=reinterpret_cast<void**>(host.base+host.layout->xr.table);
    bool a=XR::installStandard(xr);
    if (a) XR::installFrameGen(host.base,xr,log);
    bool b=VR::installStandard(reinterpret_cast<void**>(host.base+host.layout->vr.table));
    return a||b;
}
void connectBank(BankForm query,unsigned token){flareToken.store(token);bank.store(query);}
void clearReservations(){reservation[0]=0;reservation[1]=0;}
void reserveSlot(int h,int slot,bool primary){reservation[h].store(slot<0?0u:unsigned(slot+1)|(primary?16u:0u));}
void watchHolsters(bool active){watch.store(active,std::memory_order_relaxed);}
bool rtReady(){return rtHelperReady && *rtHelperReady==1;}
bool editing(){return host && (host.base[host.layout->holsters.editStates+8] || host.base[host.layout->holsters.editStates+24]);}
#ifdef FIELD_LIGHTS_SMOKE
void testInputStatus(unsigned& age,unsigned& bits,unsigned& validity,unsigned& poses){
    age=GetTickCount()-stamp.load();bits=buttons.load();validity=testValidity.load();
    Vec p{};
    poses=unsigned(controller::handPoint(host,0,p))|(unsigned(controller::handPoint(host,1,p))<<1);
}
#endif
void consume(unsigned g,unsigned t,unsigned a){mask.store(g|(t<<2)|(a<<4));maskTime.store(GetTickCount());}
Hand read(int h){
    Hand v; if(!host || GetTickCount()-stamp.load()>240)return v;
    unsigned bits=buttons.load()>>h;if(!(bits&4))return v;
    using Pose=bool(__thiscall*)(world::Ptr,int,int,Vec*,float*);
    float r[9]{}; auto fn=reinterpret_cast<Pose>(host.base+host.layout->physicalPose);
    if(!fn(host.base+host.layout->manager,h,0,&v.pos,r)||!v.pos.valid())return v;
    constexpr float deg=57.2957795f;
    v.angle={std::atan2(r[5],r[8])*deg,std::asin(std::clamp(-r[2],-1.f,1.f))*deg,std::atan2(r[1],r[0])*deg};
    if(!v.angle.valid())return {};
    v.tracked=true;v.grip=bits&1;v.trigger=bits&64;v.action=bits&256;
    v.held=controller::heldObject(host,h);
    auto glove=host.base+host.layout->glove+0x88*h; // Per-hand pull state, independent of the caught-object slots
    if(glove[0])v.pulling=world::ptr(glove,4);
    if(bank.load()){
        auto pc=world::player();
        if(pc && watch.load()) v.slot=reinterpret_cast<int(__cdecl*)(world::Ptr,int)>(host.base+host.layout->holsters.nearest)(pc,h);
        return v;
    }
    float units=world::field<float>(host.base,host.layout->holsters.units), best=1e9f;
    std::lock_guard guard(lock);
    if(GetTickCount64()-lastCenters>250)return v;
    for(int i=0;i<8;++i){
        float radius=world::field<float>(host.base,host.layout->holsters.slots+16*i+12)*units;
        float distance=(v.pos-centers[i]).length();
        if(host.base[host.layout->holsters.enabled+i] && radius>=.049f*units && radius<=.451f*units && distance<radius && distance<best){
            best=distance;v.slot=i;
        }
    }
    return v;
}
}
