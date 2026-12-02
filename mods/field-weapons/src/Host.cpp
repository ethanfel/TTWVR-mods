// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include "Host.h"
#include "DropFloor.h"
#include "HostLayout.h"

namespace host {
namespace {
using namespace detail;
Ptr base;
const Layout* layout;
const ReloadLayout* reload;
using DropTick=bool (__cdecl*)(Ptr,double);
DropTick originalDropTick;
thread_local bool nativeGameThread;
bool floorLayout;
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
    int seat=reinterpret_cast<SlotLookup>(base+0x137c90)(stack);
    if (removingSlot && seat>=0 && seat<8) *removingSlot=seat+1;
    return seat;
}
int __cdecl observeRemoval(Ptr pc,Ptr form,int requested,Ptr* world,int* previous,Ptr reason) {
    int slot=0;
    int* outer=removingSlot;
    removingSlot=&slot;
    const bool temporary=*reinterpret_cast<Ptr*>(base+0x19187f8)==form;
    const int status=reinterpret_cast<RemoveWeapon>(base+0x131f40)(pc,form,requested,world,previous,reason);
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
            using Settings=Ptr (__cdecl*)();
            const Ptr settings=reinterpret_cast<Settings>(base+0xcb44)();
            const float gravity=9.81f*game::field<float>(settings,0x28);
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
    bool taken=reinterpret_cast<NativeTake>(base+0x1fdd00)(hand);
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

bool connectDropTick() {
    // Shared tick for immediate and deferred TTWVR 1.2 drops, including either hand.
    const unsigned char expected[]={0x50,0xe8,0xa9,0xea,0xff,0xff,0x83,0xc4,0x0c,0x84,0xc0};
    const unsigned char reads[]={0xf2,0x0f,0x5c,0x4f,0x58,0xff,0x37,0xf2,0x0f,0x11,0x5f,0x58};
    Ptr call=base+0x4d7422;
    if (std::memcmp(call-1,expected,sizeof expected) || std::memcmp(base+0x4d5f1c,reads,sizeof reads))
        return false;
    DWORD old,ignored;
    if (!VirtualProtect(call,5,PAGE_EXECUTE_READWRITE,&old)) return false;
    // Match the native phase check, gravity accessor, and final position write.
    const unsigned char phase[]={0x83,0x7f,0x68,0x02};
    const unsigned char units[]={0xe8,0x93,0x6b,0xb3,0xff};
    const unsigned char positionZ[]={0xf3,0x0f,0x11,0x4f,0x10};
    floorLayout=!std::memcmp(base+0x4d5f96,phase,sizeof phase) &&
        !std::memcmp(base+0x4d5fac,units,sizeof units) &&
        !std::memcmp(base+0x4d6009,positionZ,sizeof positionZ);
    originalDropTick=reinterpret_cast<DropTick>(base+0x4d5ed0);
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
std::atomic<DWORD> holsterEvents[2]{};
void __cdecl observeSlot(int hand,int slot,unsigned a,unsigned b,unsigned c,unsigned d,
                         unsigned e,unsigned f,unsigned g,unsigned h) {
    // The bank is latched on grip. Read it before the forwarded draw can clear it.
    const bool primary=unsigned(hand)<2 && unsigned(slot)<8 &&
        (!advancedHolsterForm || advancedHolsterForm(hand,slot)==-1);
    slotAction(hand,slot,a,b,c,d,e,f,g,h);
    if (unsigned(hand)>=2) return;
    int selected;
    std::memcpy(&selected,base+layout->handSlots+hand*4,4);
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

void record(std::atomic<DWORD>& dest,bool ok,Ptr frame) {
    unsigned bits=0;
    if (ok && frame && frame[0x12c]) {
        for (int h=0;h<2;++h) {
            Ptr pose=frame+0x40+h*0x40;
            if (!pose[0x1c] || !pose[0x1d]) continue;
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
        record(sample,ok,frame);
        return ok;
    }
};
bool __fastcall timedPoll(void* self,void*,int64_t displayTime,Ptr frame) {
    const bool ok=nextTimedPoll(self,displayTime,frame);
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
    const bool host120=nt->FileHeader.TimeDateStamp==0x6b0f3ded && nt->OptionalHeader.SizeOfImage==0x20eb000;
    if (classicEdition && !host120) return false;
    if (host120 && !classicEdition) return connectDropTick();
    for (const auto& candidate : layouts) {
        if (nt->FileHeader.TimeDateStamp!=candidate.timestamp ||
            nt->OptionalHeader.SizeOfImage!=candidate.imageSize || !matches(candidate)) continue;
        bool xr=attachMethod(candidate.xrTable,6,Reader<0>::next,Reader<0>::poll);
        bool vr=attachMethod(candidate.vrTable,6,Reader<1>::next,Reader<1>::poll);
        // The scheduled game update calls method 36 with a display time and skips method 6.
        // OpenVR's method 36 is a stub. Its gameplay input stays on the ordinary path.
        const unsigned char dispatch[]{0x8b,0x80,0x90,0,0,0,0xff,0xd0};
        bool timed=candidate.timedDispatch && !std::memcmp(base+candidate.timedDispatch,dispatch,sizeof dispatch) &&
            attachMethod(candidate.xrTable,36,nextTimedPoll,timedPoll);
        if (xr || vr || timed) {
            layout=&candidate;
            // Hosts since 1.1.8 also restore a
            // per-slot reload record, including live/spent shells and the action.
            const unsigned char capture[]{0x83,0xec,0x34,0x80,0x3d};
            const unsigned char remember[]{0x56,0xff,0x74,0x24,0x10,0xe8};
            const unsigned char restore[]{0x83,0xec,0x38,0x83,0x3d};
            const unsigned char slot[]{0x83,0xec,0x1c,0xa1};
            const auto* r=candidate.reload;
            if (r && !std::memcmp(base+r->capture,capture,sizeof capture) &&
                !std::memcmp(base+r->remember,remember,sizeof remember) &&
                !std::memcmp(base+r->restore,restore,sizeof restore) &&
                !std::memcmp(base+r->slot,slot,sizeof slot)) {
                Ptr call=base+r->restoreFindCall;
                int displacement;
                std::memcpy(&displacement,call+1,4);
                if (call[0]==0xe8 && displacement==int(r->find)-int(r->restoreFindCall+5))
                    reload=r;
            }
        }
        break;
    }
    return layout!=nullptr;
}
// The 1.2 grip handler gets the held base form once, before it records a
// temporary weapon or transfers inventory. Leave eligible weapons physically
// held until the game thread takes their exact reference using the Classic path.
static Ptr __cdecl nativePickupCandidate(int hand) {
    auto candidate=reinterpret_cast<Ptr (__cdecl*)(int)>(base+0xcb6c)(hand);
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
bool enableClassicDrops() {
    if (!classicEdition || reload!=&detail::reload120 || !nativeShotBlocked || !wornReloadSlot)
        return false;
    auto candidate=base+0x88fdc2, menu=base+0x4d109a;
    const unsigned char skipNull[]{0x83,0xc4,0x04,0x89,0x44,0x24,0x20,0x85,0xc0,0x0f,0x84};
    const unsigned char optionWrite[]{0x88,0x51,0x54};
    if (!pointsTo(candidate,0xcb6c) || std::memcmp(candidate+5,skipNull,sizeof skipNull) ||
        !pointsTo(menu,0x1c3be) || !pointsTo(base+0x4d1062,0xcb44) ||
        std::memcmp(base+0xb4f60,optionWrite,sizeof optionWrite)) return false;
    Ptr favouriteTable=base+0x19187c4;
    if (std::memcmp(base+0x261ed0,"\x89\x04\x9d",3) || game::ptr(base,0x261ed3)!=favouriteTable ||
        std::memcmp(base+0x25de39,"\xff\x34\xb5",3) || game::ptr(base,0x25de3c)!=favouriteTable ||
        !pointsTo(base+0x25de41,0x1d4d5)) return false;
    Ptr rememberedTable=base+0x153e338;
    if (std::memcmp(base+0x138669,"\x89\x04\xb5",3) || game::ptr(base,0x13866c)!=rememberedTable ||
        std::memcmp(base+0x138685,"\x8b\x04\xb5",3) || game::ptr(base,0x138688)!=rememberedTable)
        return false;
    using Settings=Ptr (__cdecl*)();
    Ptr settings=reinterpret_cast<Settings>(base+0xcb44)();
    DWORD oldCandidate,oldMenu,ignored;
    if (!settings || !VirtualProtect(candidate,5,PAGE_EXECUTE_READWRITE,&oldCandidate)) return false;
    if (!VirtualProtect(menu,5,PAGE_EXECUTE_READWRITE,&oldMenu)) {
        VirtualProtect(candidate,5,oldCandidate,&ignored);
        return false;
    }
    writeCall(menu,reinterpret_cast<uintptr_t>(keepNativeDropsOff));
    pendingFavourites=reinterpret_cast<void* volatile*>(favouriteTable);
    rememberedFavourites=reinterpret_cast<void* volatile*>(rememberedTable);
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
    Ptr site=base+reload->saveSlotCall, thunk=base+reload->slotThunk;
    int rel,tail;
    std::memcpy(&rel,site+1,4);
    std::memcpy(&tail,thunk+1,4);
    Ptr currentKey;
    std::memcpy(&currentKey,site+10,4);
    if (site[0]!=0xe8 || site+5+rel!=thunk || thunk[0]!=0xe9 ||
        thunk+5+tail!=base+reload->slot || site[9]!=0xa3 || currentKey!=base+reload->currentKey) return false;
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
    const unsigned char args[]{0x53,0x56,0x57,0xe8}, cleanup[]{0x83,0xc4,0x28};
    int previous;
    std::memcpy(&previous,call+1,4);
    if (std::memcmp(call-3,args,sizeof args) || std::memcmp(call+5,cleanup,sizeof cleanup)) return false;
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
    slotAction=reinterpret_cast<SlotAction>(next);
    auto displacement=DWORD(reinterpret_cast<uintptr_t>(observeSlot)-reinterpret_cast<uintptr_t>(call+5));
    std::memcpy(call+1,&displacement,4);
    FlushInstructionCache(GetCurrentProcess(),call,5);
    VirtualProtect(call,5,old,&ignored);
    return true;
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
    Ptr branches[]{base+(layout ? layout->magazineReturn : 0x3f9ac3),
                   base+(layout ? layout->spareReturn : 0x3fc55c)};
    unsigned imageSize=layout ? layout->imageSize : 0x20eb000;
    void (*observers[])()={fwMagazineReturned,fwSpareReturned};
    // Verify both destinations and the push instructions for the native drop arguments.
    for (unsigned i=0;i<2;++i) {
        Ptr branch=branches[i];
        int span;
        std::memcpy(&span,branch+2,4);
        if (branch[0]!=0x0f || branch[1]!=(i ? 0x87 : 0x85) || span!=(i ? 0xe4 : 0x82)) return false;
        Ptr resume=branch+6+span;
        Ptr args=resume-(i ? 32 : 21);
        if (args[0]!=0xff || args[1]!=0x35 || args[6]!=0xff || args[7]!=0xb5) return false;
        auto& event=fwPouchReturns[i];
        event.resume=resume;
        std::memcpy(&event.rounds,args+2,4);
        std::memcpy(&event.ammoFrameOffset,args+8,4);
        auto roundsRva=reinterpret_cast<uintptr_t>(event.rounds)-reinterpret_cast<uintptr_t>(base);
        if (roundsRva>imageSize-sizeof(int)) return false;
        if (event.ammoFrameOffset>=0 || event.ammoFrameOffset < -0x4000) return false;
    }
    Ptr first=branches[0];
    if (nativeDrops() || classicEdition) {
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
    if (nativeDrops() || classicEdition) {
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
void forgetHolsters() { for (auto& event:holsterEvents) event.store(0); }
bool observeNativeInventory(NativePickup onPickup,NativeEquip deferEquip) {
    if (!originalDropTick || !onPickup || !deferEquip) return false;
    struct Site { unsigned rva, original; uintptr_t callback; DWORD protection{}; };
    Site sites[]={
        {0x88fe36,0x11f5e,reinterpret_cast<uintptr_t>(takeNativeWeapon)},
        {0x26221b,0x2b413,reinterpret_cast<uintptr_t>(deferEquip)},
        {0x4d391e,0x7509,reinterpret_cast<uintptr_t>(observeRemoval)},
        {0x132226,0x137c90,reinterpret_cast<uintptr_t>(observeRemovedSlot)}
    };
    const unsigned char storePrologue[]={0x56,0xff,0x74,0x24,0x10,0xe8};
    const unsigned char loadPrologue[]={0x83,0xec,0x38,0x83,0x3d};
    const unsigned char readPrologue[]={0x83,0xec,0x34,0x80,0x3d};
    if (std::memcmp(base+0x3cfb90,readPrologue,sizeof readPrologue) ||
        std::memcmp(base+0x3dfd30,storePrologue,sizeof storePrologue) ||
        std::memcmp(base+0x3c0220,loadPrologue,sizeof loadPrologue)) return false;
    for (const auto& site:sites) if (!pointsTo(base+site.rva,site.original)) return false;
    size_t writable=0;
    for (auto& site:sites) {
        if (!VirtualProtect(base+site.rva,5,PAGE_EXECUTE_READWRITE,&site.protection)) break;
        ++writable;
    }
    bool installed=writable==std::size(sites);
    if (installed) {
        notifyPickup=onPickup;
        for (const auto& site:sites) writeCall(base+site.rva,site.callback);
    }
    DWORD ignored;
    while (writable) {
        auto& site=sites[--writable];
        VirtualProtect(base+site.rva,5,site.protection,&ignored);
    }
    return installed;
}
bool restoreNativeWeapon(Ptr pc,Ptr gun,Ptr stack) {
    return nativeDrops() && reinterpret_cast<NativeEquip>(base+0x1333f0)(pc,gun,stack);
}
bool emptyNativeMagazine(Ptr pc,Ptr gun,Ptr ammo) {
    if (!nativeDrops() || !base[0x1cfa82d] || *reinterpret_cast<Ptr*>(base+0x1cfa894)!=gun)
        return false;
    int slot=*reinterpret_cast<int*>(base+0x13331ec);
    if (slot!=-1) return false;
    using Capture=bool (__cdecl*)(ReloadState*);
    using Remember=void (__cdecl*)(Ptr,int,Ptr,const ReloadState*);
    using Restore=void (__cdecl*)(Ptr);
    ReloadState current{};
    if (!reinterpret_cast<Capture>(base+0x3cfb90)(&current)) return false;
    // Keep an already-empty action exactly as the host recorded it.
    if (!current.live && !current.magazineRounds && !current.chamber) return true;
    ReloadState empty{};
    reinterpret_cast<Remember>(base+0x3dfd30)(gun,slot,ammo,&empty);
    reinterpret_cast<Restore>(base+0x3c0220)(pc);
    return true;
}
bool nativeDrops() { return originalDropTick!=nullptr; }
const char* version() { return nativeDrops() ? "1.2" : layout ? layout->version : "unavailable"; }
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
        constexpr GrabSlot primary{0x182ca0d,0x1328050,0x182d7e8}, secondary{0x182cadc,0x182cae0,0x182cae4};
        for (const auto* slot:{&primary,&secondary})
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
bool pose(int hand,Vec& point,Vec& angles) {
    // TTWVR's world-space pose used by its own physical pickup query.
    using Fn=bool (__thiscall*)(Ptr,int,int,Vec*,float*);
    float matrix[9]{};
    if (!reinterpret_cast<Fn>(base+layout->physicalPose)(base+layout->manager,hand,0,&point,matrix)) return false;
    angles={std::atan2(matrix[5],matrix[8]),std::asin(std::clamp(-matrix[2],-1.f,1.f)),
            std::atan2(matrix[1],matrix[0])};
    return point.valid() && angles.valid();
}
bool take(int hand) { return reinterpret_cast<bool (__cdecl*)(int)>(base+layout->take)(hand); }
bool draw(int hand, Ptr gun) { return reinterpret_cast<bool (__cdecl*)(int,Ptr)>(base+layout->draw)(hand,gun); }
int drawHand() { return *reinterpret_cast<int*>(base+layout->drawHand)==0 ? 0 : 1; }
}
