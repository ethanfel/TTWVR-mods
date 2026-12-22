// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "LeftFist.h"
#include "HostLayout.h"
#include <atomic>
#include <cstring>

namespace leftfist {
using namespace game;
namespace {
constexpr const char* glovePaths[] = {"TTWVRFieldWeapons\\left-power-fist.nif","TTWVRFieldWeapons\\right-power-fist.nif"};
using WornModel = bool (__fastcall*)(Ptr,Ptr,Ptr,Ptr,Ptr);
using Refresh = void (__cdecl*)(Ptr);
WornModel previous;
Refresh refresh;
Ptr armors[2]{};
unsigned registeredIds[2]{};
Ptr pairedGun;
int pairedHand;
bool twoFists;
std::atomic<Ptr> selected{};
struct HiddenRigid { Ptr node{},form{}; };
HiddenRigid hidden[2]{};

bool isPowerFist(Ptr weapon) {
    if (type(weapon)!=0x28 || field<unsigned char>(weapon,0xf4)!=0) return false;
    auto model=field<const char*>(weapon,0x40);
    Ptr list=ptr(weapon,0xe4);
    // Other unarmed weapons and custom models keep their own visuals.
    return model && !_stricmp(model,"Weapons\\Hand2Hand\\PowerFistRigid.NIF") &&
           id(ptr(list,0x18))==0x44947 && !ptr(list,0x1c);
}

void setPath(Ptr model,const char* path) {
    using Set=void (__thiscall*)(Ptr,const char*);
    field<Set>(ptr(model,0),0x18)(model,path);
}

bool __fastcall render(Ptr actorBase,Ptr edx,Ptr actor,Ptr biped,Ptr weapon) {
    if (!weapon || !biped || actor!=player()) return previous(actorBase,edx,actor,biped,weapon);
    int hand=0;
    bool result=true;
    const bool both=twoFists && weapon==pairedGun;
    if (weapon==pairedGun && !both) {
        result=previous(actorBase,edx,actor,biped,weapon);
        hand=pairedHand;
    } else if (both || weapon==selected.load()) {
        using WeaponSlot=void (__thiscall*)(Ptr,Ptr,unsigned);
        reinterpret_cast<WeaponSlot>(0x4ab400)(biped,weapon,0);
    } else return previous(actorBase,edx,actor,biped,weapon);
    using ArmorSlot=void (__thiscall*)(Ptr,Ptr,unsigned,int);
    auto attach=reinterpret_cast<ArmorSlot>(0x480bd0);
    const unsigned sex=field<unsigned>(actorBase,0x34)&1;
    attach(armors[hand]+0x70,biped,sex,-1);
    if (both) attach(armors[1]+0x70,biped,sex,-1);
    return result;
}
}

bool install(Ptr host) {
    if (previous) return true;
    if (!host || GetFileAttributesA("Data\\meshes\\TTWVRFieldWeapons\\left-power-fist.nif")==INVALID_FILE_ATTRIBUTES)
        return false;
    // The host can suppress worn gloves on grip release. Chain both its normal
    // and holstered paths; the saved TTWVR entry still handles all other equipment.
    auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(host);
    const unsigned built=reinterpret_cast<IMAGE_NT_HEADERS32*>(host+dos->e_lfanew)->FileHeader.TimeDateStamp;
    const host::detail::ClassicLayout* layout=nullptr;
    for (const auto& candidate:host::detail::nativeLayouts)
        if (candidate.timestamp==built) layout=&candidate.classic;
    auto site=reinterpret_cast<Ptr>(0x6061b0);
    if (!layout || *site!=0xe9 || site+5+field<int>(site,1)!=host+layout->wornModel ||
        std::memcmp(host+layout->refreshCheck,"\xb8\x30\xf4\x7a\x00",5)) return false;
    DWORD oldProtect,ignored;
    if (!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&oldProtect)) return false;
    previous=reinterpret_cast<WornModel>(host+layout->wornModel);
    refresh=reinterpret_cast<Refresh>(host+layout->refresh);
    auto displacement=reinterpret_cast<uintptr_t>(render)-reinterpret_cast<uintptr_t>(site+5);
    std::memcpy(site+1,&displacement,4);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    VirtualProtect(site,5,oldProtect,&ignored);
    return true;
}

// The host refreshes the rigid WEAP separately from the skinned hand. Hide
// only its bound instance while the complete left wearable is present.
void update(Ptr pc) {
    Ptr form=twoFists ? pairedGun : selected.load();
    if (!form && !hidden[0].node && !hidden[1].node) return;
    for (int i=0;i<2;++i) {
        Ptr biped=ptr(pc,i ? 0x68c : 0x1b4);
        Ptr node=ptr(biped,0x84);
        Ptr item=ptr(biped,0x7c);
        auto& saved=hidden[i];
        if (saved.node!=node || saved.form!=item) saved={};
        if (!node) continue;
        auto& flags=*reinterpret_cast<unsigned*>(node+0x30);
        if (form && form==item && ptr(biped,0x5c)==armors[0] && ptr(biped,0x64)) {
            if (!(flags&1)) { flags|=1; saved={node,item}; }
        } else if (saved.node) {
            flags&=~1u;
            saved={};
        }
    }
}

#ifdef FIELD_WEAPONS_HOST_TEST
void useTestModels() {
    // The test actor has no biped. Only its inventory and contact callbacks run.
    static unsigned char models[2][0xa0]{};
    armors[0]=models[0]; armors[1]=models[1];
    struct Biped {
        static bool __fastcall draw(Ptr,Ptr,Ptr,Ptr,Ptr) { return true; }
    };
    previous=Biped::draw;
}
#endif
bool matches(Ptr weapon) { return isPowerFist(weapon); }
bool supports(Ptr weapon) { return previous && matches(weapon); }
static bool prepare(int hand) {
    auto& armor=armors[hand];
    auto& registeredArmorId=registeredIds[hand];
    if (registeredArmorId && lookup(registeredArmorId)!=armor) {
        armor=nullptr;
        registeredArmorId=0;
    }
    if (!armor) {
        // Render-only armor, never equipped or added to the player inventory.
        using Create=Ptr (__cdecl*)(unsigned char);
        armor=reinterpret_cast<Create>(0x465110)(0x60);
        if (!armor) return false;
        if (lookup(id(armor))==armor) registeredArmorId=id(armor);
        unsigned leftSlot=1u<<(3+hand);
        std::memcpy(armor+0x74,&leftSlot,sizeof leftSlot);
        setPath(armor+0x7c,glovePaths[hand]);
        setPath(armor+0x9c,glovePaths[hand]);
    }
    return true;
}
bool pair(int hand,Ptr glove,Ptr gun) {
    if (gun && (unsigned(hand)>1 || !supports(glove))) return false;
    bool both=gun && matches(gun);
    if (gun && !armors[1] && (hand==1 || both) &&
        GetFileAttributesA("Data\\meshes\\TTWVRFieldWeapons\\right-power-fist.nif")==INVALID_FILE_ATTRIBUTES) return false;
    if (gun && (!prepare(hand) || (both && !prepare(1-hand)))) return false;
    if (pairedGun==gun && (!gun || pairedHand==hand)) return true;
    pairedHand=hand; pairedGun=gun; twoFists=both;
    if (Ptr pc=player(); previous && pc && root(pc)) refresh(pc);
    return true;
}
void select(Ptr weapon,bool rebuild) {
    if (!rebuild) { pairedGun=nullptr; twoFists=false; selected=nullptr; hidden[0]=hidden[1]={}; return; }
    if (!supports(weapon)) weapon=nullptr;
    if (weapon && !prepare(0)) return;
    if (selected.exchange(weapon)==weapon) return;
    if (Ptr pc=player(); pc && root(pc)) { refresh(pc); update(pc); }
}
}
