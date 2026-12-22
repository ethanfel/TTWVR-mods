// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <vector>
#include "Host.h"
#ifdef FIELD_WEAPONS_CLASSIC
#include "LeftFist.h"
#endif
#include "BodyTrace.h"
#include "DropFloor.h"
#include "HostLayout.h"

namespace host {
namespace {
using namespace detail;
Ptr base;
const Layout* layout;
const ReloadLayout* reload;
const NativeLayout* native; // 1.2 and later, in either edition
using DropTick=bool (__cdecl*)(Ptr,double);
DropTick originalDropTick;
thread_local bool nativeGameThread;
bool floorLayout;
const ClassicLayout& classic() { return native->classic; }
Ptr hostSettings() { return reinterpret_cast<Ptr (__cdecl*)()>(base+native->settings)(); }
SRWLOCK dropLock=SRWLOCK_INIT;
DropBatch drops;
unsigned dropCount;
struct DropKey { unsigned ref; double born; };
std::array<DropKey,16> seen{};
unsigned nextKey;

// The physics tick lacks the original stack. Join it to the successful inventory
// removal by world reference so two copies of a weapon can have different names.
struct DropOrigin { unsigned ref{}, form{}, pickup{}; int slot{}; };
std::array<DropOrigin,16> origins{};
unsigned nextOrigin{};
struct PickupSource { unsigned ref{}, form{}; } lastPickup;
unsigned objectId(Ptr object) {
    unsigned id{};
    if (object) std::memcpy(&id,object+0xc,sizeof id);
    return id;
}
using SlotLookup=int (__cdecl*)(Ptr);
using RemoveWeapon=int (__cdecl*)(Ptr,Ptr,int,Ptr*,int*,Ptr);
thread_local int* removingSlot;
int __cdecl observeRemovedSlot(Ptr stack) {
    int seat=reinterpret_cast<SlotLookup>(base+native->removedSlot.target)(stack);
    if (removingSlot && seat>=0 && seat<8) *removingSlot=seat+1;
    return seat;
}
int __cdecl observeRemoval(Ptr pc,Ptr form,int requested,Ptr* world,int* previous,Ptr reason) {
    int slot=0;
    int* outer=removingSlot;
    removingSlot=&slot;
    const bool temporary=*reinterpret_cast<Ptr*>(base+native->temporaryForm)==form;
    const int status=reinterpret_cast<RemoveWeapon>(base+native->remove.target)(pc,form,requested,world,previous,reason);
    removingSlot=outer;
    if (status==0 && world && *world) {
        const unsigned gun=objectId(form);
        AcquireSRWLockExclusive(&dropLock);
        unsigned pickup=temporary && lastPickup.form==gun ? lastPickup.ref : 0;
        origins[nextOrigin++%origins.size()]={objectId(*world),gun,pickup,slot};
        if (pickup) lastPickup={};
        ReleaseSRWLockExclusive(&dropLock);
    }
    return status;
}
bool __cdecl observeDrop(Ptr record,double time) {
    // At creation the host sets last-update and birth to the same timestamp.
    // Copy values before its tick, which can finish the job and retire the reference.
    unsigned ref,form;
    double born,lastUpdate;
    std::memcpy(&born,record+0x50,sizeof born);
    std::memcpy(&lastUpdate,record+0x58,sizeof lastUpdate);
    if (born==lastUpdate) {
        std::memcpy(&ref,record,4);
        std::memcpy(&form,record+4,4);
        Vec velocity;
        std::memcpy(&velocity,record+0x14,sizeof velocity);
        if (ref && form && velocity.valid()) {
            AcquireSRWLockExclusive(&dropLock);
            const auto prior=std::find_if(seen.begin(),seen.end(),[&](const DropKey& k){
                return k.ref==ref && k.born==born;
            });
            if (prior==seen.end() && dropCount<drops.size()) {
                seen[nextKey++%seen.size()]={ref,born};
                Drop event{ref,form,velocity*(1.f/motion::gameUnitsPerMetre)};
                for (auto& origin:origins) {
                    if (origin.ref!=ref || origin.form!=form) continue;
                    event.slot=origin.slot;
                    event.pickedReference=origin.pickup;
                    origin={};
                    break;
                }
                drops[dropCount++]=event;
            }
            ReleaseSRWLockExclusive(&dropLock);
        }
    }
    if (nativeGameThread && floorLayout && game::field<int>(record,0x68)<2) {
        const float dt=static_cast<float>(std::clamp(time-lastUpdate,0.0,0.05));
        Ptr pc=game::player();
        Ptr ref=game::lookup(game::field<unsigned>(record,0));
        if (dt>0.f && pc && game::eligible(ref) && game::ptr(pc,0x40)==game::ptr(ref,0x40) &&
            game::id(game::ptr(ref,0x20))==game::field<unsigned>(record,4)) {
            const float gravity=9.81f*game::field<float>(hostSettings(),0x28);
            Vec position=game::field<Vec>(record,8), velocity=game::field<Vec>(record,0x14);
            if (dropfloor::constrain(pc,position,velocity,dt,gravity)) {
                std::memcpy(record+0x10,&position.z,sizeof(float));
                std::memcpy(record+0x1c,&velocity.z,sizeof(float));
            }
        }
    }
    return originalDropTick(record,time);
}

NativePickup notifyPickup;
using NativeTake=bool (__cdecl*)(int);

bool __cdecl takeNativeWeapon(int hand) {
    Ptr ref=held(hand);
    const PickupSource source{objectId(ref),objectId(ref ? *reinterpret_cast<Ptr*>(ref+0x20) : nullptr)};
    notifyPickup(ref,false);
    bool taken=reinterpret_cast<NativeTake>(base+native->take.target)(hand);
    if (taken) {
        AcquireSRWLockExclusive(&dropLock);
        lastPickup=source;
        ReleaseSRWLockExclusive(&dropLock);
    }
    notifyPickup(nullptr,taken);
    return taken;
}

bool pointsTo(Ptr site,unsigned target) {
    int disp;
    std::memcpy(&disp,site+1,4);
    return *site==0xe8 && site+5+disp==base+target;
}
void writeCall(Ptr site,uintptr_t to) {
    unsigned displacement=to-reinterpret_cast<uintptr_t>(site+5);
    std::memcpy(site+1,&displacement,4);
    FlushInstructionCache(GetCurrentProcess(),site,5);
}

bool pointsTo(const CallAt& call) { return pointsTo(base+call.site,call.target); }
bool usesTable(const TableUse& use,unsigned table) {
    return !std::memcmp(base+use.site,use.opcode,sizeof use.opcode) && game::ptr(base,use.site+3)==base+table;
}

struct CallSite { CallAt call; uintptr_t callback; DWORD protection{}; };
bool installCalls(std::vector<CallSite> sites) {
    // A host without one of these calls leaves its entry empty.
    sites.erase(std::remove_if(sites.begin(),sites.end(),[](const CallSite& s) { return !s.call.site; }),sites.end());
    for (const auto& site:sites) if (!pointsTo(site.call)) return false;
    size_t writable=0;
    for (auto& site:sites) {
        if (!VirtualProtect(base+site.call.site,5,PAGE_EXECUTE_READWRITE,&site.protection)) break;
        ++writable;
    }
    bool installed=writable==sites.size();
    if (installed) {
        for (const auto& site:sites) writeCall(base+site.call.site,site.callback);
    }
    DWORD ignored;
    while (writable) {
        auto& site=sites[--writable];
        VirtualProtect(base+site.call.site,5,site.protection,&ignored);
    }
    return installed;
}

bool connectDropTick() {
    // Shared tick for immediate and deferred TTWVR drops, including either hand.
    const unsigned char after[]={0x83,0xc4,0x0c,0x84,0xc0};
    const unsigned char reads[]={0xf2,0x0f,0x5c,0x4f,0x58}, stores[]={0xf2,0x0f,0x11,0x5f,0x58};
    Ptr call=base+native->dropTick.site;
    if (call[-1]!=0x50 || !pointsTo(native->dropTick) || std::memcmp(call+5,after,sizeof after) ||
        std::memcmp(base+native->tickReadsTime,reads,sizeof reads) ||
        std::memcmp(base+native->tickStoresTime,stores,sizeof stores)) return false;
    DWORD old,ignored;
    if (!VirtualProtect(call,5,PAGE_EXECUTE_READWRITE,&old)) return false;
    // Match the native phase check, gravity accessor, and final position write.
    // 1.3.4 already stops a falling weapon at the floor in this tick.
    const unsigned char phase[]={0x83,0x7f,0x68,0x02};
    const unsigned char units[]={0xe8,0x93,0x6b,0xb3,0xff};
    const unsigned char positionZ[]={0xf3,0x0f,0x11,0x4f,0x10};
    floorLayout=native->floorPhase && !std::memcmp(base+native->floorPhase,phase,sizeof phase) &&
        !std::memcmp(base+native->floorUnits,units,sizeof units) &&
        !std::memcmp(base+native->floorPosition,positionZ,sizeof positionZ);
    originalDropTick=reinterpret_cast<DropTick>(base+native->dropTick.target);
    DWORD dest=DWORD(reinterpret_cast<uintptr_t>(observeDrop)-reinterpret_cast<uintptr_t>(call+5));
    std::memcpy(call+1,&dest,sizeof dest);
    FlushInstructionCache(GetCurrentProcess(),call,5);
    VirtualProtect(call,5,old,&ignored);
    return true;
}
using WeaponSlot=int (__cdecl*)(Ptr);
int (*wornReloadSlot)(Ptr);
int __cdecl reloadSlot(Ptr gun) {
    int exact=wornReloadSlot ? wornReloadSlot(gun) : -2;
    return exact>=-1 ? exact : reinterpret_cast<WeaponSlot>(base+reload->slot)(gun);
}
bool reloadActive(Ptr gun) {
    return reload && base[reload->active] && *reinterpret_cast<Ptr*>(base+reload->gun)==gun;
}

using ShotCheck=bool (__cdecl*)();
ShotCheck nativeShotBlocked;
bool (*tracksChamber)(Ptr);
bool __cdecl shotBlocked() {
    if (nativeShotBlocked()) return true;
    Ptr gun=*reinterpret_cast<Ptr*>(base+reload->gun);
    if (!gun || !tracksChamber(gun) || !reloadActive(gun)) return false;
    Ptr magazine=*reinterpret_cast<Ptr*>(base+reload->magazine);
    Ptr slide=*reinterpret_cast<Ptr*>(base+reload->slide);
    const bool openBolt=base[reload->openBolt], cylinder=base[reload->cylinder];
    const bool chambered=base[reload->chambered], seated=*reinterpret_cast<int*>(base+reload->magazineState)==0;
    const int rounds=*reinterpret_cast<int*>(base+reload->rounds);
    return magazine && slide && !openBolt && !cylinder && seated && rounds>0 && !chambered;
}

// Observe only TTWVR's physical slot action. Wheel, keyboard and inventory equips
// never enter this call. The game thread checks which exact stack was drawn.
constexpr DWORD clockMask = 0x00ffffff;
using SlotAction=void (__cdecl*)(int,int,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
SlotAction slotAction{};
using BankForm=int (__cdecl*)(int hand,int slot);
BankForm advancedHolsterForm{};
using GestureReturn=int (__cdecl*)(int,int);
GestureReturn gestureReturn{};
std::atomic<DWORD> holsterEvents[2]{};
std::atomic<Ptr> wornFists[2]{};
std::atomic<bool> stowGrip[2]{};
struct Pair { int hand; Ptr fist,gun; bool twoFists; };
Pair pair{};
SRWLOCK fistPullLock=SRWLOCK_INIT;
FistPull pendingFistPull{};
// A wearable can stay equipped and drawn after TTWVR releases its draw-hand
// override. Only treat it as active while the player's exact WEAP still matches.
int wornCombatHand() {
    Ptr left=wornFists[0].load(), right=wornFists[1].load();
    if (left || right) {
        Ptr form=game::equipped(game::player());
        if (form && form==left) return 0;
        if (form && form==right) return 1;
    }
    return -1;
}
// A worn glove occupies one hand. The host normally treats any drawn WEAP
// as occupying the primary weapon role, including a glove on the other hand.
bool freeGloveHand(int hand) {
    return unsigned(hand)<2 && !pair.gun && wornFists[1-hand].load() && wornCombatHand()==1-hand;
}
using HolsterUpdate=void (__cdecl*)(Ptr,Ptr,int,bool,Ptr,const unsigned char*,unsigned,unsigned,bool);
void __cdecl updateGloveHolsters(Ptr frame,Ptr pc,int kind,bool drawn,Ptr weapon,const unsigned char* grips,
                                unsigned timeLow,unsigned timeHigh,bool allowPull) {
    unsigned char freeGrip[2]{};
    if (!allowPull && !pair.gun && kind==0 && grips && weapon) {
        const int glove=wornCombatHand();
        if (glove>=0 && wornFists[glove].load()==weapon) {
            const int hand=1-glove;
            // Keep an accepted pull alive as the hand leaves the sphere.
            int pending=game::field<int>(base,classic().pendingPulls+8*hand);
            if (unsigned(pending)<8 || (grips[hand] && holsterAt(pc,hand))) {
                freeGrip[hand]=grips[hand];
                grips=freeGrip;
                allowPull=true;
            }
        }
    }
    reinterpret_cast<HolsterUpdate>(base+classic().holsterUpdate.target)(frame,pc,kind,drawn,weapon,grips,timeLow,timeHigh,allowPull);
}
bool __cdecl holsterHandAvailable(int hand) {
    return freeGloveHand(hand) || reinterpret_cast<bool (__cdecl*)(int)>(base+classic().handAvailable.target)(hand);
}
// 1.3.4 also refuses a hand that could be supporting the drawn weapon.
// The hand beside a worn glove never does.
bool __cdecl holsterHandSupports(int hand) {
    return !freeGloveHand(hand) && reinterpret_cast<bool (__cdecl*)(int)>(base+classic().supportHand.target)(hand);
}
bool companionWeapon(int hand,Ptr form) {
    if (!freeGloveHand(hand) || game::type(form)!=0x28) return false;
    auto kind=game::field<unsigned char>(form,0xf4);
    return kind>=1 && kind<=13;
}
bool secondFist(int hand,Ptr form) {
#ifdef FIELD_WEAPONS_CLASSIC
    return freeGloveHand(hand) && leftfist::supports(wornFists[1-hand].load()) && leftfist::supports(form);
#else
    (void)hand; (void)form; return false;
#endif
}
// The native holster action already resolved MAIN/ALT at this point. Follow
// its selected resolver to carry the same inventory instance into the game tick.
bool __cdecl drawSecondFist(int hand,Ptr form,int slot) {
    if (!secondFist(hand,form))
        return reinterpret_cast<bool (__cdecl*)(int,Ptr,int)>(base+classic().drawSecond.target)(hand,form,slot);
    if (unsigned(slot)>=8) return false;
    Ptr call=base+classic().resolveCall;
    if (*call!=0xe8) return false;
    using Resolve=bool (__cdecl*)(Ptr,int,Ptr);
    auto resolve=reinterpret_cast<Resolve>(call+5+game::field<int>(call,1));
    alignas(4) unsigned char row[20]{};
    Ptr pc=game::player();
    if (!pc || !resolve(pc,slot,row) || game::ptr(row,0)!=form || !row[0xd] || row[0xc]) return false;
    AcquireSRWLockExclusive(&fistPullLock);
    pendingFistPull={wornFists[1-hand].load(),form,game::ptr(row,4),hand,slot+1};
    ReleaseSRWLockExclusive(&fistPullLock);
    return true;
}
bool __cdecl allowHolsterWeapon(int hand,Ptr form) {
    return secondFist(hand,form) || companionWeapon(hand,form) ||
        reinterpret_cast<bool (__cdecl*)(int,Ptr)>(base+classic().allowWeapon.target)(hand,form);
}
struct FistDraw { Ptr form{}; DWORD time{}; int slot{}; };
FistDraw fistDraws[2]{};
thread_local Ptr* resolvingFistDraw{};
bool __cdecl useSecondaryWeapon(int hand,Ptr form) {
    // At the actual pull TTWVR has already resolved MAIN/ALT and the stack.
    // Use its ordinary draw so grenades/mines retain their native throw state.
    if (secondFist(hand,form)) return true;
    if (companionWeapon(hand,form)) return false;
    return reinterpret_cast<bool (__cdecl*)(int,Ptr)>(base+classic().secondWeapon.target)(hand,form);
}
bool __cdecl drawCompanion(int hand,Ptr form) {
    const bool accepted=reinterpret_cast<bool (__cdecl*)(int,Ptr)>(base+classic().drawNative.target)(hand,form);
    if (accepted && resolvingFistDraw) *resolvingFistDraw=form;
    return accepted;
}
bool __cdecl previewEquip(Ptr pc,Ptr item) {
    // Equipping during hover would remove the glove before the pull commits.
    if (wornCombatHand()>=0) return false;
    return reinterpret_cast<bool (__cdecl*)(Ptr,Ptr)>(base+classic().previewEquip.target)(pc,item);
}
bool __cdecl activeDrawnWeapon(int kind) {
    if (kind==0 && wornCombatHand()>=0) return true;
    return reinterpret_cast<bool (__cdecl*)(int)>(base+classic().drawnWeapon.target)(kind);
}
bool __cdecl visibleNativeWeapon(int kind) {
    // The left glove has its own skinned model. Activating the right rigid
    // model for it would also give the empty right hand a weapon collider.
    if (kind==0) {
        int hand=wornCombatHand();
        if (hand>=0) return !pair.twoFists && hand==1;
    }
    return reinterpret_cast<bool (__cdecl*)(int)>(base+classic().visible[0].target)(kind);
}
bool nativeLeftHanded() {
    return reinterpret_cast<bool (__cdecl*)()>(base+classic().leftHanded[0].target)();
}
bool __cdecl meleeLeftHanded() {
    int hand=wornCombatHand();
    if (hand>=0) return hand==0;
    return nativeLeftHanded();
}
// VATS uses the gamepad attack channel for whichever weapon Fallout equipped.
using VatsMenuInput=void (__thiscall*)(Ptr,Ptr);
void vatsLeftTrigger(Ptr controls,Ptr pad,bool readyBefore) {
    const float trigger=std::clamp(game::field<float>(controls,0x170),0.f,1.f);
    const bool ready=readyBefore || trigger<=game::field<float>(hostSettings(),classic().triggerThreshold);
    controls[classic().triggerReady]=ready;
    pad[3]=ready ? static_cast<unsigned char>(trigger*255.f) : 0;
}
void __fastcall vatsMenuInput(Ptr controls,Ptr,Ptr pad) {
    auto next=reinterpret_cast<VatsMenuInput>(base+classic().vatsMenu.target);
    const bool left=wornCombatHand()==0, readyBefore=controls[classic().triggerReady]!=0;
    next(controls,pad); // Stick, accept, cancel, and all other menu buttons.
    if (left) vatsLeftTrigger(controls,pad,readyBefore);
}

}
// 1.3.4 has the menu routine inline, with its controls in ESI. Sample the latch
// at the call before it and add the glove at the stick conversion that ends it.
extern "C" {
uintptr_t fwVatsMenuNext[2]{};
void fwVatsMenuBegin();
void fwVatsMenuEnd();
static bool vatsReadyBefore;
void __attribute__((force_align_arg_pointer)) fwVatsMenuEnter(Ptr controls) {
    vatsReadyBefore=controls[classic().triggerReady]!=0;
}
void __attribute__((force_align_arg_pointer)) fwVatsMenuLeave(Ptr controls,Ptr pad) {
    if (wornCombatHand()==0) vatsLeftTrigger(controls,pad,vatsReadyBefore);
}
}
asm(R"(
.text
.globl _fwVatsMenuBegin, _fwVatsMenuEnd
_fwVatsMenuBegin:
    pushl %esi
    call _fwVatsMenuEnter
    addl $4, %esp
    jmp *_fwVatsMenuNext
_fwVatsMenuEnd:
    leal 0x20(%esp), %eax
    pushl %eax
    pushl %esi
    call _fwVatsMenuLeave
    addl $8, %esp
    jmp *_fwVatsMenuNext+4
)");
namespace {

// World VATS runs the ordinary gameplay input routine. Select its existing
// left-melee trigger path only for the duration of this VATS input sample.
thread_local bool leftGloveVats;
using WorldVatsInput=void (__thiscall*)(Ptr,float,Ptr,Ptr);
void __fastcall worldVatsInput(Ptr controls,Ptr,float delta,Ptr pad,Ptr actions) {
    const bool previous=leftGloveVats;
    leftGloveVats=wornCombatHand()==0;
    reinterpret_cast<WorldVatsInput>(base+classic().worldVats.target)(controls,delta,pad,actions);
    leftGloveVats=previous;
}
int __cdecl vatsTriggerKind() {
    int kind=reinterpret_cast<int (__cdecl*)()>(base+classic().triggerKind.target)();
    // Only this input selector groups weapons by kind (1/2 = hand-held melee).
    return leftGloveVats && kind==0 ? 1 : kind;
}
bool __cdecl vatsTriggerLeft() {
    return leftGloveVats || reinterpret_cast<bool (__cdecl*)()>(base+classic().triggerLeft.target)();
}
// Keep the gun in TTWVR's active reload slot. The glove lends its inventory
// entry only for a native offhand impact, which restores the gun on return.
thread_local Ptr strikingEntry;
bool pairHooks;
bool handoffReloadInUse(Ptr gun) {
    if (!reloadActive(gun)) return false;
    int mag=game::field<int>(base,reload->magazineState);
    return (mag>=1 && mag<=3) || game::field<int>(base,classic().spareState)==1 || base[classic().slideHeld];
}
bool reloadContact(int hand,Ptr gun) {
    if (!input(hand).tracked || reinterpret_cast<bool (__cdecl*)(int)>(base+classic().handHolding)(hand)) return true;
    if (!reloadActive(gun)) return false;
    if (handoffReloadInUse(gun)) return true; // support hand owns a magazine or the slide
    // The magazine and slide use the gun's support hand. Cover the initial
    // grab frame as well, before the next physical reload update has run.
    if (!input(hand).grip) return false;
    Vec grip{},angles{};
    if (!pose(hand,grip,angles)) return true;
    for (unsigned offset:{reload->slide,reload->magazine}) {
        Ptr node=game::ptr(base,offset);
        if (node && (game::field<Vec>(node,0x8c)-grip).length()<13.f) return true;
    }
    return false;
}
bool glovePunch{};
bool nativePairActive() { return reinterpret_cast<bool (__cdecl*)()>(base+classic().nativePair)(); }
void __cdecl classifyGlove(Ptr pc,int weaponType) {
    reinterpret_cast<void (__cdecl*)(Ptr,int)>(base+classic().classify.target)(pc,weaponType);
    glovePunch=false;
    if (!pair.gun || game::equipped(pc)!=pair.gun || nativePairActive()) return;
    const bool ready=pair.twoFists ? input(pair.hand).tracked : !reloadContact(pair.hand,pair.gun);
    const bool primaryTracked=pair.twoFists && input(1-pair.hand).tracked;
    const int count=std::clamp(game::field<int>(base,classic().colliderCount),0,420);
    auto* kinds=reinterpret_cast<int*>(base+classic().colliderKinds);
    // The two hands are collider groups 0 and 1. Groups 2 and 3 include
    // the gun and its bash contacts and retain their original classification.
    bool otherBare=false;
    for (int i=0;i<count;++i) {
        int group=game::field<int>(base,classic().colliders+36*i);
        if (group==pair.hand) kinds[i]=ready ? 1 : -1;
        else if (pair.twoFists && group==1-pair.hand) kinds[i]=primaryTracked ? 0 : -1;
        else if (kinds[i]==1) otherBare=true;
    }
    glovePunch=ready && !otherBare;
}
Ptr __cdecl offhandEntry() {
    return strikingEntry ? strikingEntry : reinterpret_cast<Ptr (__cdecl*)()>(base+classic().impactEntry.target)();
}
using Hit=void (__cdecl*)(Ptr,Ptr,int,const Vec*,const Vec*,int,int,const Vec*,int);
void __cdecl offhandHit(Ptr pc,Ptr target,int limb,const Vec* a,const Vec* b,int power,int world,const Vec* c,int kind) {
    Ptr old=strikingEntry;
    if (kind==1 && glovePunch && pair.gun && game::equipped(pc)==pair.gun &&
        (pair.twoFists || !reloadContact(pair.hand,pair.gun))) {
        strikingEntry=game::itemEntry(pc,pair.fist);
        if (strikingEntry) kind=3;
    }
    reinterpret_cast<Hit>(base+classic().impact.target)(pc,target,limb,a,b,power,world,c,kind);
    strikingEntry=old;
}
bool __cdecl automaticHolster(Ptr pc) {
    // This is the host's automatic put-away call, after it releases the draw hand.
    Ptr form=game::equipped(pc);
    if (form && (form==wornFists[0].load() || form==wornFists[1].load())) return false;
    return reinterpret_cast<bool (__cdecl*)(Ptr)>(base+classic().autoStow.target)(pc);
}
void __cdecl observeSlot(int hand,int slot,unsigned a,unsigned b,unsigned c,unsigned d,
                         unsigned e,unsigned f,unsigned g,unsigned h) {
    if (classicEdition && unsigned(hand)<2) {
        Ptr fist=wornFists[hand].load();
        if ((pair.gun && pair.hand==hand) || stowGrip[hand].load() || (fist && game::equipped(game::player())==fist)) return;
    }
    // The bank is latched on grip. Read it before the forwarded draw can clear it.
    const bool primary=unsigned(hand)<2 && unsigned(slot)<8 &&
        (!advancedHolsterForm || advancedHolsterForm(hand,slot)==-1);
    Ptr resolved{};
    auto outer=resolvingFistDraw;
    resolvingFistDraw=classicEdition && freeGloveHand(hand) ? &resolved : nullptr;
    slotAction(hand,slot,a,b,c,d,e,f,g,h);
    resolvingFistDraw=outer;
    if (unsigned(hand)>=2) return;
    int selected;
    std::memcpy(&selected,base+layout->handSlots+hand*4,4);
    if (classicEdition && unsigned(slot)<8 && selected==slot && resolved)
        fistDraws[hand]={resolved,GetTickCount(),slot+1};
    const bool accepted=primary && selected==slot;
    holsterEvents[hand].store(accepted ? ((GetTickCount()&clockMask)<<8)|unsigned(slot+1) : 0);
}
bool matches(const Layout& candidate) {
    const unsigned char xrStore[]{0x88,candidate.xrStoreModRM,0x2c,0x01,0,0};
    const unsigned char validStore[]{0x88,0x86,0x2c,0x01,0,0};
    const unsigned char takeStart[]{0x53,0x55,candidate.takePush,0xe8};
    const unsigned char takeAfterCall[]{0x8b,0xe8,0x85,0xed,0x0f,0x84};
    const unsigned char drawStart[]{0x55,0x8b,0xec,0x6a,0xfe,0x68};
    const unsigned char poseStart[]{0x83,0xec,0x70,0xa1};
    return !std::memcmp(base+candidate.xrValidStore,xrStore,sizeof xrStore) &&
           !std::memcmp(base+candidate.vrValidStore,validStore,sizeof validStore) &&
           !std::memcmp(base+candidate.take,takeStart,sizeof takeStart) &&
           !std::memcmp(base+candidate.take+8,takeAfterCall,sizeof takeAfterCall) &&
           !std::memcmp(base+candidate.draw,drawStart,sizeof drawStart) &&
           !std::memcmp(base+candidate.physicalPose,poseStart,sizeof poseStart);
}
std::atomic<DWORD> sample{}, timedSample{};
using Poll = bool (__thiscall*)(void*, Ptr);
using TimedPoll = bool (__thiscall*)(void*, int64_t, Ptr);
TimedPoll nextTimedPoll{};

// Keep the raw headset-to-grip distance for the active input route. It remains
// independent of TTWVR's avatar scale, pickup offset and arm solver.
std::atomic<float> gripDistances[2][2]{};
void record(std::atomic<DWORD>& dest,bool ok,Ptr frame) {
    unsigned bits=0;
    if (ok && frame && frame[0x12c]) {
        for (int h=0;h<2;++h) {
            Ptr pose=frame+0x40+h*0x40;
            if (!pose[0x1c] || !pose[0x1d]) continue;
            if (classicEdition && wornFists[h].load(std::memory_order_relaxed)) {
                Vec gripPosition,head;
                std::memcpy(&gripPosition,pose,sizeof gripPosition);
                std::memcpy(&head,frame,sizeof head);
                float cm=frame[0x1c] && head.valid() && gripPosition.valid() ?
                    (gripPosition-head).length()*100.f : -1.f;
                gripDistances[&dest==&timedSample][h].store(cm,std::memory_order_relaxed);
            }
            float grip;
            std::memcpy(&grip,frame+0x118+h*4,4);
            bits|=(1u | (unsigned(grip>=.55f)<<2) | (unsigned(frame[0x120+h*5]!=0)<<4))<<h;
        }
    }
    dest.store(((GetTickCount()&clockMask)<<8)|bits);
}
template<class Method,class Wrapper>
bool attachMethod(unsigned table,unsigned index,Method& next,Wrapper wrapper) {
    auto slot=reinterpret_cast<void**>(base+table)+index;
    void* previous=*slot;
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(previous,&page,sizeof page) || page.State!=MEM_COMMIT || (page.Protect&PAGE_GUARD) ||
        !(page.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))) return false;
    DWORD old,ignored;
    if (!VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&old)) return false;
    next=reinterpret_cast<Method>(previous);
    bool ok=InterlockedCompareExchangePointer(slot,reinterpret_cast<void*>(wrapper),previous)==previous;
    VirtualProtect(slot,sizeof(*slot),old,&ignored);
    if (!ok) next=nullptr;
    return ok;
}
template<unsigned Backend> struct Reader {
    static inline Poll next;
    static bool __fastcall poll(void* self,void*,Ptr frame) {
        const bool ok=next(self,frame);
        if constexpr(classicEdition) bodytrace::poll(self,frame,ok,Backend==0,false);
        record(sample,ok,frame);
        return ok;
    }
};
bool __fastcall timedPoll(void* self,void*,int64_t displayTime,Ptr frame) {
    const bool ok=nextTimedPoll(self,displayTime,frame);
    if constexpr(classicEdition) bodytrace::poll(self,frame,ok,true,true);
    record(timedSample,ok,frame);
    return ok;
}
}
bool connect() {
    if (layout || originalDropTick) return true;
    base = reinterpret_cast<Ptr>(GetModuleHandleW(L"TTWVR.dll"));
    if (!base) return false;
    auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic!=IMAGE_DOS_SIGNATURE) return false;
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    if (nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;
    native=nullptr;
    for (const auto& candidate : nativeLayouts)
        if (nt->FileHeader.TimeDateStamp==candidate.timestamp &&
            nt->OptionalHeader.SizeOfImage==candidate.imageSize) native=&candidate;
    if (classicEdition && !native) return false;
    if (native && !classicEdition) return connectDropTick();
    for (const auto& candidate : layouts) {
        if (nt->FileHeader.TimeDateStamp!=candidate.timestamp ||
            nt->OptionalHeader.SizeOfImage!=candidate.imageSize || !matches(candidate)) continue;
        if constexpr(classicEdition) bodytrace::attach(base,base+candidate.xrTable,*native);
        bool xr=attachMethod(candidate.xrTable,6,Reader<0>::next,Reader<0>::poll);
        bool vr=attachMethod(candidate.vrTable,6,Reader<1>::next,Reader<1>::poll);
        // The scheduled game update calls method 36 (41 in 1.3.4) with a display time and
        // skips method 6. OpenVR's is a stub. Its gameplay input stays on the ordinary path.
        const unsigned char dispatch[]{0x8b,0x80,static_cast<unsigned char>(candidate.timedMethod*4),0,0,0,0xff,0xd0};
        bool timed=candidate.timedDispatch && !std::memcmp(base+candidate.timedDispatch,dispatch,sizeof dispatch) &&
            attachMethod(candidate.xrTable,candidate.timedMethod,nextTimedPoll,timedPoll);
        if (xr || vr || timed) {
            layout=&candidate;
            // Hosts since 1.1.8 also restore a
            // per-slot reload record, including live/spent shells and the action.
            const unsigned char capture[]{0x83,0xec,0x34,0x80,0x3d};
            const unsigned char restore[]{0x83,0xec,0x38,0x83,0x3d};
            const unsigned char slot[]{0x83,0xec,0x1c,0xa1};
            const auto* r=candidate.reload;
            if (r && !std::memcmp(base+r->capture,capture,sizeof capture) &&
                !std::memcmp(base+r->remember,r->rememberStart,sizeof r->rememberStart) &&
                !std::memcmp(base+r->restore,restore,sizeof restore) &&
                !std::memcmp(base+r->slot,slot,sizeof slot)) {
                if (!r->restoreFindCall || pointsTo(base+r->restoreFindCall,r->find)) reload=r;
            }
        }
        break;
    }
    return layout!=nullptr;
}
// The grip handler gets the held base form once, before it records a
// temporary weapon or transfers inventory. Leave eligible weapons physically
// held until the game thread takes their exact reference using the Classic path.
static Ptr __cdecl nativePickupCandidate(int hand) {
    auto candidate=reinterpret_cast<Ptr (__cdecl*)(int)>(base+classic().candidate.target)(hand);
    if (game::type(candidate)==0x28) {
        Ptr ref=held(hand);
        if (game::ptr(ref,0x20)==candidate && game::eligible(ref)) return nullptr;
    }
    return candidate;
}
static void __fastcall keepNativeDropsOff(Ptr settings,void*,int) {
    settings[0x54]=0;
}
// TTWVR normally puts a drawn favourite back on an inventory copy of the same
// form when the slot becomes empty. A Classic throw reserves it for the world reference.
static void* volatile* pendingFavourites;
static void* volatile* rememberedFavourites;
void forgetReleasedFavourite(int slot,Ptr form) {
    if (!pendingFavourites || slot<1 || slot>8 || !form) return;
    InterlockedCompareExchangePointer(pendingFavourites+slot-1,nullptr,form);
    InterlockedCompareExchangePointer(rememberedFavourites+slot-1,nullptr,form);
}
void setWornFist(int hand,Ptr form) {
    if (unsigned(hand)<2) wornFists[hand].store(form);
#ifdef FIELD_WEAPONS_CLASSIC
    if (hand==0) leftfist::select(form,true);
#endif
}
bool enableWornMelee() {
    if (!classicEdition || !native || !reload) return false;
    const auto& c=classic();
    if (c.vatsMenuEnd.site) {
        fwVatsMenuNext[0]=reinterpret_cast<uintptr_t>(base+c.vatsMenuBegin.target);
        fwVatsMenuNext[1]=reinterpret_cast<uintptr_t>(base+c.vatsMenuEnd.target);
    }
    pairHooks=installCalls({
        {c.holsterUpdate,reinterpret_cast<uintptr_t>(updateGloveHolsters)},
        {c.handAvailable,reinterpret_cast<uintptr_t>(holsterHandAvailable)},
        {c.supportHand,reinterpret_cast<uintptr_t>(holsterHandSupports)},
        {c.allowWeapon,reinterpret_cast<uintptr_t>(allowHolsterWeapon)},
        {c.secondWeapon,reinterpret_cast<uintptr_t>(useSecondaryWeapon)},
        {c.drawSecond,reinterpret_cast<uintptr_t>(drawSecondFist)},
        {c.drawNative,reinterpret_cast<uintptr_t>(drawCompanion)},
        {c.previewEquip,reinterpret_cast<uintptr_t>(previewEquip)},
        // Already drawn, no live grip override: should this weapon be considered out?
        {c.drawnWeapon,reinterpret_cast<uintptr_t>(activeDrawnWeapon)},
        // Biped glove refresh and per-frame weapon-node visibility query the same
        // draw state independently. Keep the worn model visible on grip release.
        {c.visible[0],reinterpret_cast<uintptr_t>(visibleNativeWeapon)},
        {c.visible[1],reinterpret_cast<uintptr_t>(visibleNativeWeapon)},
        // TTWVR chooses the striking fist and routes impact haptics separately.
        {c.leftHanded[0],reinterpret_cast<uintptr_t>(meleeLeftHanded)},
        {c.leftHanded[1],reinterpret_cast<uintptr_t>(meleeLeftHanded)},
        {c.vatsMenu,reinterpret_cast<uintptr_t>(vatsMenuInput)},
        {c.vatsMenuBegin,reinterpret_cast<uintptr_t>(fwVatsMenuBegin)},
        {c.vatsMenuEnd,reinterpret_cast<uintptr_t>(fwVatsMenuEnd)},
        {c.worldVats,reinterpret_cast<uintptr_t>(worldVatsInput)},
        {c.triggerKind,reinterpret_cast<uintptr_t>(vatsTriggerKind)},
        {c.triggerLeft,reinterpret_cast<uintptr_t>(vatsTriggerLeft)},
        {c.classify,reinterpret_cast<uintptr_t>(classifyGlove)},
        {c.impact,reinterpret_cast<uintptr_t>(offhandHit)},
        {c.impactEntry,reinterpret_cast<uintptr_t>(offhandEntry)}
    });
    return pairHooks;
}
bool primaryHolster(int hand,int slot) {
    return unsigned(slot-1)<8 && (!advancedHolsterForm || advancedHolsterForm(hand,slot-1)==-1);
}
bool pouchSpot(Ptr pc,Vec& center,float& radius) {
    if (!pairHooks || !pc) return false;
    using Spot=bool (__cdecl*)(Ptr,int,Vec*,float*,Vec*);
    Vec direction{}; float metres{};
    if (!reinterpret_cast<Spot>(base+classic().pouchSpot)(pc,0,&center,&metres,&direction)) return false;
    radius=metres*game::field<float>(base,classic().units);
    return center.valid() && radius>0 && std::isfinite(radius);
}
bool reloadHandBusy(Ptr pc,int hand,Ptr gun) {
    if (reloadContact(hand,gun)) return true;
    Vec center{},grip{},angles{}; float radius{};
    if (!reloadActive(gun) || !pouchSpot(pc,center,radius)) return false;
    if (pose(hand,grip,angles) && (center-grip).length()<=radius) return true;
    Ptr wrist=game::ptr(base,classic().wrists+4*hand);
    Vec joint{};
    return wrist && ReadProcessMemory(GetCurrentProcess(),wrist+0x8c,&joint,sizeof joint,nullptr) &&
           joint.valid() && (center-joint).length()<=radius;
}
bool pairFist(int hand,Ptr fist,Ptr gun) {
#ifdef FIELD_WEAPONS_CLASSIC
    if (gun && (!pairHooks || !leftfist::supports(fist) || nativePairActive())) return false;
    if (!leftfist::pair(hand,fist,gun)) return false;
    pair={hand,fist,gun,gun && leftfist::matches(gun)}; glovePunch=false;
    return true;
#else
    (void)hand; (void)fist; (void)gun; return false;
#endif
}
void finishFistStow(int hand) { stowGrip[hand].store(true); }
void gripOpened(int hand) { stowGrip[hand].store(false); }
bool enableClassicDrops() {
    if (!classicEdition || !native || !reload || !nativeShotBlocked || !wornReloadSlot)
        return false;
    const auto& c=classic();
    auto candidate=base+c.candidate.site, menu=base+c.settingsMenu.site;
    // The handler skips the pickup when the candidate is null. 1.3.4 keeps it on
    // the stack across a check of what else the hand could be doing.
    const unsigned char skipNull120[]{0x83,0xc4,0x04,0x89,0x44,0x24,0x20,0x85,0xc0,0x0f,0x84};
    const unsigned char keep134[]{0xff,0x74,0x24,0x34,0x89,0x44,0x24,0x40,0x56,0xe8};
    const unsigned char skipNull134[]{0x8b,0x44,0x24,0x38,0x85,0xc0,0x0f,0x84};
    const bool skipsNull=!std::memcmp(candidate+5,skipNull120,sizeof skipNull120) ||
        (!std::memcmp(candidate+5,keep134,sizeof keep134) && !std::memcmp(candidate+0x1e,skipNull134,sizeof skipNull134));
    const unsigned char optionWrite[]{0x88,0x51,0x54};
    if (!pointsTo(c.candidate) || !skipsNull || !pointsTo(c.settingsMenu) || !pointsTo(c.settingsRead) ||
        std::memcmp(base+c.dropOptionWrite,optionWrite,sizeof optionWrite)) return false;
    if (!usesTable(c.favouriteStore,c.favourites) || !usesTable(c.favouriteRead,c.favourites) ||
        !pointsTo(c.favouriteAssign) || !usesTable(c.rememberedStore,c.remembered) ||
        !usesTable(c.rememberedRead,c.remembered)) return false;
    Ptr settings=hostSettings();
    Ptr autoStow=base+c.autoStow.site;
    if (!pointsTo(c.autoStow) || autoStow[-1]!=c.autoStowPush) return false;
    DWORD oldCandidate,oldMenu,oldStow,ignored;
    if (!settings || !VirtualProtect(candidate,5,PAGE_EXECUTE_READWRITE,&oldCandidate)) return false;
    if (!VirtualProtect(menu,5,PAGE_EXECUTE_READWRITE,&oldMenu)) {
        VirtualProtect(candidate,5,oldCandidate,&ignored);
        return false;
    }
    if (!VirtualProtect(autoStow,5,PAGE_EXECUTE_READWRITE,&oldStow)) {
        VirtualProtect(menu,5,oldMenu,&ignored);
        VirtualProtect(candidate,5,oldCandidate,&ignored);
        return false;
    }
    writeCall(autoStow,reinterpret_cast<uintptr_t>(automaticHolster));
    VirtualProtect(autoStow,5,oldStow,&ignored);
    writeCall(menu,reinterpret_cast<uintptr_t>(keepNativeDropsOff));
    pendingFavourites=reinterpret_cast<void* volatile*>(base+c.favourites);
    rememberedFavourites=reinterpret_cast<void* volatile*>(base+c.remembered);
    settings[0x54]=0;
    writeCall(candidate,reinterpret_cast<uintptr_t>(nativePickupCandidate));
    VirtualProtect(menu,5,oldMenu,&ignored);
    VirtualProtect(candidate,5,oldCandidate,&ignored);
    return true;
}
bool readReload(Ptr gun,ReloadState& state) {
    using Fn=bool (__cdecl*)(ReloadState*);
    return reloadActive(gun) && reinterpret_cast<Fn>(base+reload->capture)(&state);
}
bool installChamberCheck(bool (*tracksWeapon)(Ptr)) {
    if (!reload || !tracksWeapon) return false;
    if (nativeShotBlocked) return tracksChamber==tracksWeapon;
    // The shot veto and dry-trigger feedback both consult this predicate.
    Ptr predicate=base+reload->veto;
    Ptr calls[]{base+reload->fireCheck,base+reload->dryCheck};
    for (Ptr site:calls) {
        int expected=int(predicate-(site+5));
        if (*site!=0xe8 || std::memcmp(site+1,&expected,4) || std::memcmp(site+5,"\x84\xc0\x74",3)) return false;
    }
    // Validate both call sites before installing either.
    DWORD old,ignored;
    SIZE_T span=calls[1]+5-calls[0];
    if (!VirtualProtect(calls[0],span,PAGE_EXECUTE_READWRITE,&old)) return false;
    nativeShotBlocked=reinterpret_cast<ShotCheck>(predicate);
    tracksChamber=tracksWeapon;
    for (Ptr site:calls) {
        auto rel=DWORD(reinterpret_cast<uintptr_t>(shotBlocked)-reinterpret_cast<uintptr_t>(site+5));
        std::memcpy(site+1,&rel,4);
    }
    FlushInstructionCache(GetCurrentProcess(),calls[0],span);
    VirtualProtect(calls[0],span,old,&ignored);
    return true;
}
bool observeReloadSlots(int (*slotForWornCopy)(Ptr)) {
    if (!reload || !slotForWornCopy) return false;
    if (wornReloadSlot) return true;
    // TTWVR saves its active magazine under the first matching base form's
    // holster. Use the equipped instance's key when Field Weapons handles a copy.
    Ptr site=base+reload->saveSlotCall;
    if (reload->slotThunk) {
        Ptr thunk=base+reload->slotThunk;
        if (thunk[0]!=0xe9 || thunk+5+game::field<int>(thunk,1)!=base+reload->slot) return false;
    }
    if (!pointsTo(site,reload->slotThunk ? reload->slotThunk : reload->slot) ||
        site[9]!=0xa3 || game::ptr(site,10)!=base+reload->currentKey) return false;
    DWORD old,ignored;
    if (!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old)) return false;
    wornReloadSlot=slotForWornCopy;
    auto disp=DWORD(reinterpret_cast<uintptr_t>(reloadSlot)-reinterpret_cast<uintptr_t>(site+5));
    std::memcpy(site+1,&disp,4);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    VirtualProtect(site,5,old,&ignored);
    return true;
}
bool rememberReload(Ptr gun,Ptr ammo,const ReloadState& state,int numberedSlot) {
    if (!reload || !gun || !ammo) return false;
    using Remember=void (__cdecl*)(Ptr,int,Ptr,const ReloadState*);
    int slot=numberedSlot>=1 && numberedSlot<=8 ? numberedSlot-1 : reloadSlot(gun);
    reinterpret_cast<Remember>(base+reload->remember)(gun,slot,ammo,&state);
    return true;
}
bool readHolsterReload(Ptr gun,int numberedSlot,unsigned& ammoID,ReloadState& state) {
    if (!reload || !gun || numberedSlot<1 || numberedSlot>8) return false;
    // TTWVR looks up the record by (weapon form ID, zero-based hotkey).
    using Find=Ptr (__cdecl*)(unsigned,int);
    unsigned formID;
    std::memcpy(&formID,gun+0xc,sizeof formID);
    Ptr entry=reinterpret_cast<Find>(base+reload->find)(formID,numberedSlot-1);
    if (!entry) return false;
    std::memcpy(&ammoID,entry+8,sizeof ammoID);
    std::memcpy(&state,entry+0x10,sizeof state);
    return true;
}
bool rememberEmptyHolster(Ptr gun,Ptr ammo,int numberedSlot,const ReloadState& state) {
    if (numberedSlot<1 || numberedSlot>8 || state.live || state.magazineRounds) return false;
    ReloadState saved{};
    unsigned ammoID{};
    if (readHolsterReload(gun,numberedSlot,ammoID,saved)) {
        if (ammoID || saved.live || saved.magazineRounds) return false;
        // Holstering with no reserve can produce a valid empty action with
        // no ammo ID. Preserve its magazine, slide and chambers.
        return rememberReload(gun,ammo,saved,numberedSlot);
    }
    return rememberReload(gun,ammo,state,numberedSlot);
}
void applyReload(Ptr player,Ptr gun) {
    using Apply=void (__cdecl*)(Ptr);
    if (!reloadActive(gun)) return;
    if (wornReloadSlot) {
        int exact=wornReloadSlot(gun);
        if (exact>=-1) std::memcpy(base+reload->currentKey,&exact,sizeof exact);
    }
    reinterpret_cast<Apply>(base+reload->restore)(player);
}
bool observeHolsters() {
    if (!layout) return false;
    if (slotAction) return true;
    Ptr call=base+layout->holsterActionCall;
    const unsigned char cleanup[]{0x83,0xc4,0x28};
    int previous;
    std::memcpy(&previous,call+1,4);
    if (std::memcmp(call-3,layout->holsterArguments,3) || call[0]!=0xe8 ||
        std::memcmp(call+5,cleanup,sizeof cleanup)) return false;
    Ptr next=call+5+previous;
    HMODULE advanced=GetModuleHandleW(L"TTWVRAdvancedHolsters.dll");
    auto bank=advanced ? reinterpret_cast<BankForm>(reinterpret_cast<uintptr_t>(
        GetProcAddress(advanced,"AdvancedHolsterFormV1"))) : nullptr;
    if (next!=base+layout->holsterAction) {
        // Advanced Holsters can already own this call. Forward through its draw
        // handler so that its per-hand item selection and cleanup still run.
        MEMORY_BASIC_INFORMATION page{};
        if (!bank || !VirtualQuery(next,&page,sizeof page) || page.AllocationBase!=advanced ||
            page.State!=MEM_COMMIT || (page.Protect&PAGE_GUARD) || !(page.Protect&0xf0)) return false;
    }
    DWORD old,ignored;
    if (!VirtualProtect(call,5,PAGE_EXECUTE_READWRITE,&old)) return false;
    advancedHolsterForm=bank;
    if (advanced) gestureReturn=reinterpret_cast<GestureReturn>(reinterpret_cast<uintptr_t>(
        GetProcAddress(advanced,"AdvancedGestureReturnSlotV1")));
    slotAction=reinterpret_cast<SlotAction>(next);
    auto displacement=DWORD(reinterpret_cast<uintptr_t>(observeSlot)-reinterpret_cast<uintptr_t>(call+5));
    std::memcpy(call+1,&displacement,4);
    FlushInstructionCache(GetCurrentProcess(),call,5);
    VirtualProtect(call,5,old,&ignored);
    return true;
}
int returnHolsterAt(Ptr player,int hand,bool releasing) {
    if (gestureReturn && player && unsigned(hand)<2) {
        int slot=gestureReturn(hand,releasing);
        if (slot!=-2) return unsigned(slot)<8 ? slot+1 : 0;
    }
    return holsterAt(player,hand);
}
int holsterAt(Ptr player,int hand) {
    if (!layout || !player || unsigned(hand)>=2) return 0;
    // Use the same enabled spheres, anchors, radii and hand eligibility as a native draw.
    Ptr fn=base+layout->nearestHolster;
    const unsigned char start[]{0x83,0xec,0x68,0xa1};
    if (std::memcmp(fn,start,sizeof start)) return 0;
    int index=reinterpret_cast<int (__cdecl*)(Ptr,int)>(fn)(player,hand);
    return unsigned(index)<8 ? index+1 : 0;
}
// TTWVR 1.2 uses a hand interaction point to decide where a pulled magazine
// landed. A per-weapon grip can put the magazine itself well away from that point.
using Distance=float (__cdecl*)(const Vec*,const Vec*);
static PouchLog pouchLog;
extern "C" float __attribute__((force_align_arg_pointer)) fwMagazineDistance(
        const Vec* hand,const Vec* pouch,const Vec* magazine,const Vec* dock) {
    auto distance=reinterpret_cast<Distance>(base+0x3c6d60);
    const float handGap=distance(hand,pouch);
    const Ptr gun=game::ptr(base,0x1cfa894);
    if (!gun || (gun!=game::ptr(base,0x19187f8) &&
        !(classicEdition && tracksChamber && tracksChamber(gun)))) return handGap;
    auto positioned=[](const Vec& p) { return p.valid() && (p.x || p.y || p.z); };
    if (!positioned(*magazine)) return handGap;
    const float magazineGap=distance(magazine,pouch);
    // Compare mesh origins as well. The native dock transform includes the
    // model's offset from the pouch interaction point, particularly on cells.
    float gap=std::fmin(handGap,magazineGap);
    float dockGap=-1.f;
    if (positioned(*dock)) {
        dockGap=distance(magazine,dock);
        gap=std::fmin(gap,dockGap);
    }
    if (pouchLog) pouchLog("field_magazine_release gun=%08x hand_gap=%.2f magazine_gap=%.2f dock_gap=%.2f",
                          objectId(gun),handGap,magazineGap,dockGap);
    return gap;
}
extern "C" void fwCheckMagazine();
asm(R"(
.text
_fwCheckMagazine:
    leal -0x1db4(%ebp), %eax
    pushl %eax
    leal -0x199c(%ebp), %eax
    pushl %eax
    pushl 16(%esp)
    pushl 16(%esp)
    call _fwMagazineDistance
    addl $16,%esp
    ret
)");
// These two branches are taken only when TTWVR accepts a release in its pouch.
// The neighbouring world-drop path supplies the active ammo and round count.
struct PouchReturn {
    Ptr resume;
    const int* rounds;
    int ammoFrameOffset;
    LONG pendingId;
};
static_assert(sizeof(PouchReturn)==16);
extern "C" {
PouchReturn fwPouchReturns[2]{};
void fwMagazineReturned();
void fwSpareReturned();
}
// Run inside the host's existing frame. Preserve flags and both scratch registers,
// leave the FP/SIMD state alone, and defer sound playback to the NVSE game tick.
asm(R"(
.text
_fwMagazineReturned:
    pushl %edx
    movl $_fwPouchReturns, %edx
    call .LfwReadPouchAmmo
    popl %edx
    jmp *_fwPouchReturns
_fwSpareReturned:
    pushl %edx
    movl $_fwPouchReturns+16, %edx
    call .LfwReadPouchAmmo
    popl %edx
    jmp *_fwPouchReturns+16
.LfwReadPouchAmmo:
    pushfl
    pushl %eax
    movl 4(%edx), %eax
    cmpl $0, (%eax)
    jle .LfwPouchDone
    movl 8(%edx), %eax
    movl (%ebp,%eax), %eax
    testl %eax, %eax
    jz .LfwPouchDone
    cmpb $0x29, 4(%eax)
    jne .LfwPouchDone
    movl 12(%eax), %eax
    xchgl %eax, 12(%edx)
.LfwPouchDone:
    popl %eax
    popfl
    ret
)");
bool observePouchReturns(PouchLog trace) {
    if (!layout && !nativeDrops()) return false;
    PouchLayout pouch{};
    if (native) pouch=native->pouch;
    else {
        const unsigned accepted[]{layout->magazineReturn+6+0x82,layout->spareReturn+6+0xe4};
        pouch={{layout->magazineReturn,layout->spareReturn},{0x82,0xe4},{accepted[0]-21,accepted[1]-32},
               {accepted[0]-15,accepted[1]-26},{{0xff,0xb5},{0xff,0xb5}},false};
    }
    Ptr branches[]{base+pouch.branches[0],base+pouch.branches[1]};
    const unsigned imageSize=native ? native->imageSize : layout->imageSize;
    void (*observers[])()={fwMagazineReturned,fwSpareReturned};
    // Verify both destinations and where the native drop finds its rounds and ammo.
    for (unsigned i=0;i<2;++i) {
        Ptr branch=branches[i];
        unsigned span;
        std::memcpy(&span,branch+2,4);
        if (branch[0]!=0x0f || branch[1]!=(i ? 0x87 : 0x85) || span!=pouch.spans[i]) return false;
        Ptr rounds=base+pouch.rounds[i], ammo=base+pouch.ammo[i];
        if (rounds[0]!=0xff || rounds[1]!=0x35 || std::memcmp(ammo,pouch.ammoOpcode[i],2)) return false;
        auto& event=fwPouchReturns[i];
        event.resume=branch+6+span;
        std::memcpy(&event.rounds,rounds+2,4);
        std::memcpy(&event.ammoFrameOffset,ammo+2,4);
        auto roundsRva=reinterpret_cast<uintptr_t>(event.rounds)-reinterpret_cast<uintptr_t>(base);
        if (roundsRva>imageSize-sizeof(int)) return false;
        if (event.ammoFrameOffset>=0 || event.ammoFrameOffset < -0x4000) return false;
    }
    Ptr first=branches[0];
    if (pouch.handDistanceOnly) { // 1.2. Later hosts test the magazine and its dock as well.
        Ptr check=base+0x3f9a71;
        const unsigned char hand[]{0x8d,0x85,0xa0,0xe6,0xff,0xff,0x50};
        const unsigned char magazine[]{0x8d,0x85,0x64,0xe6,0xff,0xff,0x50};
        const unsigned char dock[]{0x8d,0x85,0x4c,0xe2,0xff,0xff,0x50};
        if (!pointsTo(check,0x3c6d60) || !pointsTo(base+0x3f9a51,0x3c52f0) ||
            !pointsTo(base+0x3f9ae9,0x3d47e0) || std::memcmp(check-7,hand,sizeof hand) ||
            std::memcmp(base+0x3f9ad5,magazine,sizeof magazine) ||
            std::memcmp(base+0x3f9a56,dock,sizeof dock)) return false;
        first=check;
    }
    SIZE_T size=branches[1]+6-first;
    DWORD old,ignored;
    if (!VirtualProtect(first,size,PAGE_EXECUTE_READWRITE,&old)) return false;
    if (pouch.handDistanceOnly) {
        pouchLog=trace;
        writeCall(first,reinterpret_cast<uintptr_t>(fwCheckMagazine));
    }
    for (unsigned i=0;i<2;++i) {
        auto offset=DWORD(reinterpret_cast<uintptr_t>(observers[i])-reinterpret_cast<uintptr_t>(branches[i]+6));
        std::memcpy(branches[i]+2,&offset,sizeof offset);
    }
    FlushInstructionCache(GetCurrentProcess(),first,size);
    VirtualProtect(first,size,old,&ignored);
    return true;
}
unsigned takePouchReturn(unsigned kind) {
    return kind<2 ? static_cast<unsigned>(InterlockedExchange(&fwPouchReturns[kind].pendingId,0)) : 0;
}
int recentHolster(int hand) {
    auto event=holsterEvents[hand].load();
    if (!event || ((GetTickCount()-(event>>8))&clockMask)>=3000) return 0;
    int selected;
    std::memcpy(&selected,base+layout->handSlots+hand*4,4);
    return selected==int(event&255)-1 ? selected+1 : 0;
}
int recentFistDraw(int hand,Ptr form) {
    if (unsigned(hand)>1 || !form) return 0;
    const auto& draw=fistDraws[hand];
    return draw.form==form && GetTickCount()-draw.time<1000 ? draw.slot : 0;
}
FistPull takeFistPull() {
    AcquireSRWLockExclusive(&fistPullLock);
    FistPull pull=pendingFistPull;
    pendingFistPull={};
    ReleaseSRWLockExclusive(&fistPullLock);
    return pull;
}
void forgetHolsters() {
    takeFistPull();
    for (auto& event:holsterEvents) event.store(0);
    fistDraws[0]=fistDraws[1]={};
}
bool observeNativeInventory(NativePickup onPickup,NativeEquip deferEquip) {
    if (!originalDropTick || !onPickup || !deferEquip) return false;
    const unsigned char loadPrologue[]={0x83,0xec,0x38,0x83,0x3d};
    const unsigned char readPrologue[]={0x83,0xec,0x34,0x80,0x3d};
    const auto& records=*native->reload;
    if (std::memcmp(base+records.capture,readPrologue,sizeof readPrologue) ||
        std::memcmp(base+records.remember,records.rememberStart,sizeof records.rememberStart) ||
        std::memcmp(base+records.restore,loadPrologue,sizeof loadPrologue)) return false;
    NativePickup previous=notifyPickup;
    notifyPickup=onPickup;
    if (installCalls({
        {native->take,reinterpret_cast<uintptr_t>(takeNativeWeapon)},
        {native->restore,reinterpret_cast<uintptr_t>(deferEquip)},
        // 1.3.4 also restores a holstered weapon by slot, with the enabled slots as a
        // fourth argument. The delayed equip finds the same stack in the inventory.
        {native->restoreHolstered,reinterpret_cast<uintptr_t>(deferEquip)},
        {native->remove,reinterpret_cast<uintptr_t>(observeRemoval)},
        {native->removedSlot,reinterpret_cast<uintptr_t>(observeRemovedSlot)}
    })) return true;
    notifyPickup=previous;
    return false;
}
bool restoreNativeWeapon(Ptr pc,Ptr gun,Ptr stack) {
    return nativeDrops() && reinterpret_cast<NativeEquip>(base+native->equip)(pc,gun,stack);
}
bool emptyNativeMagazine(Ptr pc,Ptr gun,Ptr ammo) {
    if (!nativeDrops()) return false;
    const auto& records=*native->reload;
    if (!base[records.active] || *reinterpret_cast<Ptr*>(base+records.gun)!=gun) return false;
    int slot=*reinterpret_cast<int*>(base+records.currentKey);
    if (slot!=-1) return false;
    using Capture=bool (__cdecl*)(ReloadState*);
    using Remember=void (__cdecl*)(Ptr,int,Ptr,const ReloadState*);
    using Restore=void (__cdecl*)(Ptr);
    ReloadState current{};
    if (!reinterpret_cast<Capture>(base+records.capture)(&current)) return false;
    // Keep an already-empty action exactly as the host recorded it.
    if (!current.live && !current.magazineRounds && !current.chamber) return true;
    ReloadState empty{};
    reinterpret_cast<Remember>(base+records.remember)(gun,slot,ammo,&empty);
    reinterpret_cast<Restore>(base+records.restore)(pc);
    return true;
}
bool nativeDrops() { return originalDropTick!=nullptr; }
const char* version() { return nativeDrops() ? native->version : layout ? layout->version : "unavailable"; }
void resetDrops() {
    AcquireSRWLockExclusive(&dropLock);
    dropCount=nextKey=nextOrigin=0;
    origins={}; seen={}; lastPickup={};
    ReleaseSRWLockExclusive(&dropLock);
}
unsigned drainDrops(DropBatch& out) {
    nativeGameThread=true;
    AcquireSRWLockExclusive(&dropLock);
    const unsigned count=dropCount;
    std::copy_n(drops.begin(),count,out.begin());
    dropCount=0;
    ReleaseSRWLockExclusive(&dropLock);
    return count;
}
bool timedInputActive() {
    return layout && nextTimedPoll && base[layout->manager+layout->timedMode]!=0;
}
Input input(int hand) {
    DWORD value=timedInputActive() ? timedSample.load() : sample.load();
    if (((GetTickCount()-(value>>8))&clockMask)>250) return {};
    value >>= hand;
    return {bool(value&1),bool(value&4),bool(value&16)};
}
Ptr held(int hand) {
    if (nativeDrops()) {
        for (const auto* slot:{&native->primary,&native->secondary})
            if (base[slot->active] && *reinterpret_cast<int*>(base+slot->hand)==hand)
                return *reinterpret_cast<Ptr*>(base+slot->object);
        return nullptr;
    }
    if (!layout) return nullptr;
    for (const GrabSlot* slot : {&layout->primary,&layout->secondary}) {
        if (base[slot->active] && *reinterpret_cast<int*>(base+slot->hand)==hand)
            return *reinterpret_cast<Ptr*>(base+slot->object);
    }
    return nullptr;
}
int explicitDrawHand() {
    return layout ? game::field<int>(base,layout->drawHand) : -1;
}
Handoff handoff(Ptr pc,Ptr gun,int from,bool returningToHolster) {
    if (!classicEdition || !native || !reload || unsigned(from)>1 ||
        !gun || game::equipped(pc)!=gun) return Handoff::none;
    const int to=1-from;
    auto receiving=input(to);
    if (!receiving.tracked || !receiving.grip || held(to)) return Handoff::none;
    if (explicitDrawHand()==to) return Handoff::native;
    if (returningToHolster || handoffReloadInUse(gun)) return Handoff::none;
    Vec giving{},other{},angles{};
    if (!pose(from,giving,angles) || !pose(to,other,angles) ||
        (giving-other).length()>9.f || !draw(to,gun)) return Handoff::none;
    return Handoff::atGrip;
}

unsigned pullingReference(int hand) {
    if (!classicEdition || !native || !reload || unsigned(hand)>1) return 0;
    // The flick/flight controller and the alternate glove controller each have
    // a per-hand target. Neither is a physical grab slot.
    Ptr ref=game::ptr(base,classic().pullTargets+0xa0*hand);
    Ptr glove=base+classic().gloveTargets+0x88*hand;
    if (!ref && glove[0] && !glove[0x35]) ref=game::ptr(glove,4);
    unsigned id{};
    if (ref) ReadProcessMemory(GetCurrentProcess(),ref+0xc,&id,sizeof id,nullptr);
    return id;
}
bool catchLoose(Ptr pc,int hand,Ptr ref) {
    if (!classicEdition || !native || !reload || !pc || unsigned(hand)>1 || !ref ||
        held(hand) || held(1-hand)==ref) return false;
    const auto& c=classic();
    if (!pointsTo(base+c.grabCalls[0],c.grab) || !pointsTo(base+c.grabCalls[1],c.grab) ||
        base[c.grabTablePush]!=0x68 || game::ptr(base,c.grabTablePush+1)!=base+c.grabTable) return false;
    // 1.3.4's callers free the first grab slot before a second grab.
    if (c.swapHeld && base[native->primary.active]) {
        if (base[native->secondary.active]) return false;
        reinterpret_cast<void (__cdecl*)()>(base+c.swapHeld)();
    }
    // Use the host's game-thread targeted grab, as its grab test does. The
    // native reach query restricts candidates to this reference and hand.
    using Grab=int (__cdecl*)(Ptr,Ptr,int,Ptr);
    reinterpret_cast<Grab>(base+c.grab)(pc,base+c.grabTable,hand,ref);
    return held(hand)==ref;
}
bool pose(int hand,Vec& point,Vec& angles) {
    // TTWVR's world-space pose used by its own physical pickup query.
    using Fn=bool (__thiscall*)(Ptr,int,int,Vec*,float*);
    float matrix[9]{};
    if (!reinterpret_cast<Fn>(base+layout->physicalPose)(base+layout->manager,hand,0,&point,matrix)) return false;
    angles={std::atan2(matrix[5],matrix[8]),std::asin(std::clamp(-matrix[2],-1.f,1.f)),
            std::atan2(matrix[1],matrix[0])};
    return point.valid() && angles.valid();
}
bool fistReach(int hand,float& physicalCm,float& wristCm,float& headToGripCm) {
    if (!classicEdition || !native || !reload || unsigned(hand)>=2 || !input(hand).tracked) return false;
    headToGripCm=gripDistances[timedInputActive()][hand].load(std::memory_order_relaxed);
    if (!(headToGripCm>0) || !std::isfinite(headToGripCm)) return false;
    Vec physical{},angles{};
    if (!pose(hand,physical,angles)) return false;
    // The body renderer caches the L/R wrist nodes. Their parent chain is
    // forearm, then upper arm. A skeleton rebuild can invalidate a sampled node.
    Ptr node=game::ptr(base,classic().wrists+4*hand);
    auto read=[](Ptr p,unsigned offset,void* out,size_t size) {
        return p && ReadProcessMemory(GetCurrentProcess(),p+offset,out,size,nullptr)!=0;
    };
    Ptr fore{},upper{};
    Vec wrist{},shoulder{};
    float units=game::field<float>(base,classic().units);
    if (!(units>0) || !std::isfinite(units) || !read(node,0x8c,&wrist,sizeof wrist) ||
        !read(node,0x18,&fore,sizeof fore) || !read(fore,0x18,&upper,sizeof upper) ||
        !read(upper,0x8c,&shoulder,sizeof shoulder) || !wrist.valid() || !shoulder.valid()) return false;
    physicalCm=(physical-shoulder).length()*100/units;
    wristCm=(wrist-shoulder).length()*100/units;
    return std::isfinite(physicalCm) && std::isfinite(wristCm);
}
bool take(int hand) { return reinterpret_cast<bool (__cdecl*)(int)>(base+layout->take)(hand); }
bool draw(int hand, Ptr gun) { return reinterpret_cast<bool (__cdecl*)(int,Ptr)>(base+layout->draw)(hand,gun); }
int drawHand() {
    int hand=game::field<int>(base,layout->drawHand);
    if (classicEdition && unsigned(hand)>1 && pairHooks)
        return nativeLeftHanded() ? 0 : 1;
    return hand==0 ? 0 : 1;
}
}
