// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "Api.h"
#include "Game.h"
#include "Host.h"
#ifdef FIELD_WEAPONS_CLASSIC
#include "LeftFist.h"
#endif
#include "BodyTrace.h"
#include "HolsterGrace.h"
#include "Impact.h"
#include "Stagger.h"
#include "NpcThrow.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <cstdlib>

namespace {
using namespace game;
using Clock=std::chrono::steady_clock;
double elapsedMs(Clock::time_point from,Clock::time_point to) {
    return std::chrono::duration<double,std::milli>(to-from).count();
}
Scripts* scripts;
Arrays* arrays;
using MakeRef=Ptr (__stdcall*)(Ptr,Ptr,int,Ptr);
using ReadRef=Ptr (__cdecl*)(unsigned);
MakeRef makeRef;
ReadRef readRef;
void *hasContact;
void *gameplay,*materialize,*holster,*readClip,*readAmmo,*fundedClip,*writeClip,*available;
void *addAmmo,*removeAmmo,*readSlot,*writeSlot,*keyOwner,*selectAmmo;
void *readAction,*writeAction,*ownedLabel,*assignSlot,*pouchSound;
void *getClaim,*exchangeClaim;
unsigned lastFocus;
std::atomic<Ptr> watchedReloadForm{};
bool tracksReload(Ptr form) { return form && form==watchedReloadForm.load(); }
int wornReloadSlot(Ptr form) {
    if (!tracksReload(form)) return -2; // use TTWVR's ordinary lookup
    Ptr entry=ptr(ptr(player(),0x68),0x114);
    if (ptr(entry,8)!=form) return -2;
    for (Ptr node=ptr(entry,0);node;node=ptr(node,4)) {
        Ptr stack=ptr(node,0);
        if (extra(stack,0x16)) return hotkey(stack)-1; // -1 is the host's unslotted key
    }
    return -2;
}
bool extended,physicalStore,anyOwnedSlot,holdToKeep,watchDraws;
DWORD holsterGraceMs;
constexpr DWORD keepHoldMs=1000;
bool initialized,ready,loaded,npcReady;
unsigned gated, reported{};
unsigned observedWorldWeapon[2]{};
int lastInputRoute=-1;
struct Clip {
    Ptr ammo{};
    int rounds{};
    host::ReloadState action{};
    bool hasAction{};
};
struct Equipment { Ptr form{},stack{}; bool out{}; int hand{}; Clip clip; unsigned healthBits{}; bool plain{}; int wornFistSlot{-1}; };
struct Loan {
    Ptr base{}, stack{},cell{};
    int hand{}, slot{};
    bool nativeHolster{}, wearingWithOpenGrip{};
    DWORD lastReachSample{};
    float reachPeakCm{};
    Equipment before;
    HandMotion motion;
    HolsterGrace holsterGrace;
    Vec angles{};
    bool armedKeep{}, holdingKeep{};
    Clip clip{}, returningClip{};
    DWORD keepSince{}, equipSince{};
    Clock::time_point equipRequested{};
    unsigned source{};
    bool equipping{};
    Stacks protectedStacks;
} loan;
struct WornPair {
    Equipment glove{};
    Ptr gun{},cell{};
    bool gripDown{};
    Equipment prior{};
    int stowSlot{};
    DWORD stowSince{};
    bool twoFists{};
    bool nativeGun{}; // TTWVR owns the companion weapon and its release.
    DWORD drawnAt{};
} wornPair;
struct PairDraw { Equipment glove{}; Ptr gun{},stack{}; int hand{},slot{}; DWORD since{}; } pairDraw;
struct PullCatch {
    unsigned ref{};
    Ptr cell{};
    DWORD lastSeen{}, lastTry{};
    bool awaitingPullEnd{};
};
std::array<PullCatch,2> pulls{};
unsigned pairGrips;
void clearPair() {
    if (!wornPair.gun) return;
    host::pairFist(0,nullptr,nullptr);
    wornPair={};
}
struct PendingTake {
    unsigned reference{};
    int hand{};
    Ptr cell{};
    Equipment previous;
    DWORD since{};
    bool gravityPickup{};
} pendingTake;
struct Restoration {
    Equipment wanted;
    bool merged{};
    Ptr cell{}, initial{};
    DWORD since{};
} restoring;
struct Flight {
    unsigned ref, base, thrower;
    Ptr cell;
    Vec releaseVelocity;
    DWORD since, lastSample{}, lastMoving{};
    float incomingSpeed{};
    bool launched{}, nativeDrop{};
};
std::vector<Flight> flights;
void log(const char* format,...) {
    static SRWLOCK lock=SRWLOCK_INIT;
    static HANDLE file=INVALID_HANDLE_VALUE;
    char line[1024];
    int prefix=std::snprintf(line,sizeof line,"%lu ",GetTickCount());
    va_list args;
    va_start(args,format);
    int body=std::vsnprintf(line+prefix,sizeof line-prefix-2,format,args);
    va_end(args);
    if (body<0) return;
    DWORD length=std::min<DWORD>(prefix+body,sizeof line-3);
    line[length++]='\r';
    line[length++]='\n';

    AcquireSRWLockExclusive(&lock);
    if (file==INVALID_HANDLE_VALUE) {
        // Keep the write cursor between events. Reopening the virtual path per
        // line costs game-thread time. Some mod mounts also cache EOF until close.
        file=CreateFileA("Data/NVSE/Plugins/TTWVRFieldWeapons.log",GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_DELETE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        LARGE_INTEGER end{};
        if (file!=INVALID_HANDLE_VALUE && !SetFilePointerEx(file,end,nullptr,FILE_END)) {
            CloseHandle(file);
            file=INVALID_HANDLE_VALUE;
        }
    }
    if (file!=INVALID_HANDLE_VALUE) {
        DWORD written=0;
        if (!WriteFile(file,line,length,&written,nullptr) || written!=length) {
            CloseHandle(file);
            file=INVALID_HANDLE_VALUE;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
template<class... Args> Value call(void* script,Args... args) {
    Value v;
    if (!scripts->call(script,nullptr,nullptr,&v,sizeof...(args),args...)) return {};
    return v;
}
struct NativeRestore {
    unsigned previous{}, released{};
    Ptr stack{}, cell{};
    DWORD since{};
    bool passedFrame{};
};
NativeRestore delayedEquip;
SRWLOCK inventoryLock=SRWLOCK_INIT;
struct InventoryGuard {
    InventoryGuard() { AcquireSRWLockExclusive(&inventoryLock); }
    ~InventoryGuard() { ReleaseSRWLockExclusive(&inventoryLock); }
};
// Fallout can still be processing the removal when TTWVR requests the prior gun.
bool __cdecl deferNativeEquip(Ptr pc,Ptr gun,Ptr stack) {
    if (!pc || !gun) return false;
    InventoryGuard guard;
    delayedEquip={id(gun),id(equipped(pc)),stack,ptr(pc,0x40),GetTickCount()};
    return true;
}
void finishNativeEquip(Ptr pc,DWORD now) {
    NativeRestore request;
    {
        InventoryGuard guard;
        if (!delayedEquip.previous) return;
        if (!delayedEquip.passedFrame) { delayedEquip.passedFrame=true; return; }
        if (static_cast<LONG>(now-delayedEquip.since)<250) return;
        request=delayedEquip;
        delayedEquip={};
    }
    if (request.cell!=ptr(pc,0x40) || now-request.since>1000) return;
    Ptr form=lookup(request.previous), current=equipped(pc);
    if (!form || (current && current!=form && id(current)!=request.released && id(current)!=0x1f4)) return;
    const auto inventory=stacks(pc,form);
    if (current==form && (!request.stack || inventory.worn()==request.stack)) return;
    if (!inventory.contains(request.stack) && inventory.listed.size()>1) return;
    Ptr exact=inventory.contains(request.stack) ? request.stack : nullptr;
    log("native_weapon_restore base=%08x accepted=%d",request.previous,host::restoreNativeWeapon(pc,form,exact));
}
struct EmptyPickup { unsigned source{},form{},ammo{}; Ptr cell{}; DWORD since{}; };
EmptyPickup pendingEmpty;
thread_local EmptyPickup enteringPickup;
void nativePickup(Ptr ref,bool taken) {
    if (ref) {
        enteringPickup={};
        if (!eligible(ref)) return;
        Ptr form=ptr(ref,0x20), bonus=extra(ref+0x44,0x6e);
        if (bonus && !field<unsigned>(bonus,0x10) && supportsAmmo(form,ptr(bonus,0xc)))
            enteringPickup={id(ref),id(form),id(ptr(bonus,0xc)),ptr(ref,0x40),GetTickCount()};
        log("native_weapon_pickup ref=%08x base=%08x empty=%d",id(ref),id(form),bool(enteringPickup.source));
    } else {
        if (taken) {
            InventoryGuard guard;
            pendingEmpty=enteringPickup;
            delayedEquip={};
        }
        enteringPickup={};
    }
}
void finishEmptyPickup(Ptr pc,DWORD now) {
    InventoryGuard guard;
    if (!pendingEmpty.source) return;
    if (ptr(pc,0x40)!=pendingEmpty.cell || static_cast<LONG>(now-pendingEmpty.since)>2000) { pendingEmpty={}; return; }
    Ptr form=equipped(pc), info=ammoInfo(pc);
    Ptr ammo=lookup(pendingEmpty.ammo);
    if (id(form)!=pendingEmpty.form || !info || !supportsAmmo(form,ammo)) return;
    if (host::emptyNativeMagazine(pc,form,ammo)) {
        int zero=0;
        std::memcpy(info+4,&zero,sizeof zero);
        log("native_empty_pickup ref=%08x base=%08x",pendingEmpty.source,pendingEmpty.form);
        pendingEmpty={};
    }
}
std::array<unsigned,8> nativeHomes{};
bool homesLoaded{};
DWORD lastHomeCheck{};
bool compileOwnership() {
    readSlot=scripts->compile("ref item\nbegin Function {item}\n SetFunctionValue (item.AuxVarGetFlt \"_TTWVRFieldSlot\")\nend");
    writeSlot=scripts->compile("ref item\nint slot\nbegin Function {item slot}\n item.AuxVarSetFlt \"_TTWVRFieldSlot\" slot\nend");
    // A null entry is a pre-r7 slot. The player reference means that the slot
    // was filled again, even if its new weapon has since been dropped.
    getClaim=scripts->compile(R"(int slot
begin Function {slot}
 SetFunctionValue (player.AuxVarGetRef "_TTWVRFieldSlotClaims" (slot - 1))
end)");
    exchangeClaim=scripts->compile(R"(int slot
ref nextClaim
ref previous
int index
int size
begin Function {slot nextClaim}
 let index := slot - 1
 let previous := player.AuxVarGetRef "_TTWVRFieldSlotClaims" index
 let size := player.AuxVarSize "_TTWVRFieldSlotClaims"
 while size < index
  player.AuxVarSetFlt "_TTWVRFieldSlotClaims" 0 -1
  let size += 1
 loop
 player.AuxVarSetRef "_TTWVRFieldSlotClaims" nextClaim index
 SetFunctionValue previous
end)");
    ownedLabel=scripts->compile(R"(ref item
int owned
int pos
string_var displayName
begin Function {item owned}
 let displayName := item.LNGetName
 let pos := sv_Find " [Yours]" displayName
 if owned
  if eval pos == -1 && (sv_Length displayName) <= 119
   item.SetRefName (sv_Construct "%z [Yours]" displayName)
  endif
 elseif eval pos >= 0 && pos + 8 == (sv_Length displayName)
  sv_Erase displayName pos 8
  item.SetRefName
  if eval (item.LNGetName) != displayName
   item.SetRefName $displayName
  endif
 endif
 sv_Destruct displayName
end)");
    return readSlot && writeSlot && getClaim && exchangeClaim && ownedLabel;
}
bool initialize() {
    if (!host::connect()) return false;
    writeClip=scripts->compile(R"(ref item
int rounds
ref ammo
begin Function {item rounds ammo}
 item.AuxVarSetFlt "_TTWVRFieldMagazine" rounds
 item.AuxVarSetRef "_TTWVRFieldMagazine" ammo 1
 item.AuxVarSetFlt "_TTWVRFieldMagazine" 1 2
end)");
    // JIP exposes the actor controller and the loose rigid body's contact lists separately.
    hasContact=scripts->compile("ref item\nref actorRef\nbegin Function {item actorRef}\n SetFunctionValue (eval (item.GetHasContact actorRef) || (actorRef.GetHasContact item))\nend");
    const char* ini=host::classicEdition ? ".\\Data\\NVSE\\Plugins\\TTWVRFieldWeaponsClassic.ini"
                                         : ".\\Data\\NVSE\\Plugins\\TTWVRFieldWeapons.ini";
    log("stagger_rigs=%u",stagger::initialize(scripts,arrays));
    npcReady=GetPrivateProfileIntA("NPC","ThrowEmptyPistols",1,ini) &&
        GetModuleHandleW(L"kNVSE.dll") && npc::initialize(scripts,log);
    pouchSound=scripts->compile(R"(ref ammo
ref cue
begin Function {ammo}
 let cue := GetPickupSound ammo
 if eval !cue
  let cue := ITMAmmunitionUp
 endif
 PlaySound cue
 SetFunctionValue cue
end)");
    const bool pouchReady=host::observePouchReturns(log);
    log("ammo_pouch_return=%d ammo_pouch_audio=%d",pouchReady,pouchReady && pouchSound);
    keyOwner=scripts->compile("int slot\nbegin Function {slot}\n SetFunctionValue (GetHotkeyItemRef slot)\nend");
    if (host::nativeDrops()) return keyOwner && hasContact && writeClip && compileOwnership() &&
        host::observeNativeInventory(nativePickup,deferNativeEquip);
    gameplay=scripts->compile("int m\nbegin Function {}\n let m := GetActiveMenuMode\n SetFunctionValue (eval (m == 0 || m == 1004) && player.GetDead == 0)\nend");
    materialize=scripts->compile("ref item\nfloat hp\nbegin Function {item}\n let hp := item.GetItemRefCurrentHealth\n SetFunctionValue (item.SetItemRefCurrentHealth hp)\nend");
    holster=scripts->compile("begin Function {}\n player.HolsterWeapon\nend");
    // Loaded rounds count toward carried ammo until the gun is dropped.
    // A zero-length magazine must be distinguishable from an untouched world gun.
    readClip=scripts->compile(R"(ref item
begin Function {item}
 if eval (item.AuxVarSize "_TTWVRFieldMagazine") >= 2
  SetFunctionValue (item.AuxVarGetFlt "_TTWVRFieldMagazine")
 else
  SetFunctionValue -1
 endif
end)");
    readAmmo=scripts->compile("ref item\nbegin Function {item}\n SetFunctionValue (item.AuxVarGetRef \"_TTWVRFieldMagazine\" 1)\nend");
    fundedClip=scripts->compile("ref item\nbegin Function {item}\n SetFunctionValue (item.AuxVarSize \"_TTWVRFieldMagazine\")\nend");
    // Each world reference owns its reload snapshot. Store unsigned words as
    // exact doubles in JIP; split the input because xNVSE script ints are signed.
    readAction=scripts->compile(R"(ref item
int word
begin Function {item word}
 if eval (item.AuxVarSize "_TTWVRFieldAction") == 13
  SetFunctionValue (item.AuxVarGetFlt "_TTWVRFieldAction" word)
 else
  SetFunctionValue -1
 endif
end)");
    writeAction=scripts->compile(R"(ref item
int word
int lo
int hi
begin Function {item word lo hi}
 item.AuxVarSetFlt "_TTWVRFieldAction" (lo + (hi * 65536.0)) word
end)");
    available=scripts->compile("ref ammo\nbegin Function {ammo}\n SetFunctionValue (player.GetItemCount ammo)\nend");
    addAmmo=scripts->compile("ref ammo\nint n\nbegin Function {ammo n}\n player.AddItem ammo n 1\nend");
    removeAmmo=scripts->compile("ref ammo\nint n\nbegin Function {ammo n}\n player.RemoveItem ammo n 1\nend");
    selectAmmo=scripts->compile("ref ammo\nbegin Function {ammo}\n player.EquipItem ammo 0 1\nend");
    if (!gameplay || !materialize || !holster || !readClip || !readAmmo || !fundedClip || !writeClip ||
        !available || !addAmmo || !removeAmmo || !selectAmmo) return false;
    host::observeReloadSlots(wornReloadSlot);
    log("empty_chamber_check=%d",host::installChamberCheck(tracksReload));
    holdToKeep=GetPrivateProfileIntA("Holsters","HoldToKeep",host::classicEdition ? 0 : 1,ini)!=0;
    physicalStore=GetPrivateProfileIntA("Holsters","PhysicalHolstering",host::classicEdition ? 1 : 0,ini)!=0;
    char grace[64]{};
    GetPrivateProfileStringA("Holsters","HolsterGraceSeconds",host::classicEdition ? "2" : "0",grace,sizeof grace,ini);
    char* end{};
    double seconds=std::strtod(grace,&end);
    if (*end=='\0' && seconds>0 && seconds<=MAXDWORD/1000.0)
        holsterGraceMs=static_cast<DWORD>(std::llround(seconds*1000));
    anyOwnedSlot=GetPrivateProfileIntA("Holsters","ReturnOwnedAtAnySlot",host::classicEdition ? 1 : 0,ini)!=0;
    bool throwable=GetPrivateProfileIntA("Holsters","ThrowableWeapons",host::classicEdition ? 1 : 0,ini)!=0;
    if (throwable || physicalStore) {
        bool ownership=compileOwnership() && keyOwner;
        if (physicalStore)
            assignSlot=scripts->compile("ref item\nint slot\nbegin Function {item slot}\n SetFunctionValue (item.SetHotkeyItemRef slot)\nend");
        physicalStore=physicalStore && assignSlot && ownership;
        watchDraws=ownership && (throwable || physicalStore) && host::observeHolsters();
        extended=throwable && watchDraws;
    }
    if (host::classicEdition) {
        if ((throwable || physicalStore) && !watchDraws) return false;
        if (!readAction || !writeAction || !pouchReady || !host::enableClassicDrops()) return false;
#ifdef FIELD_WEAPONS_CLASSIC
        log("worn_fist_melee=%d",host::enableWornMelee());
        log("left_power_fist_render=%d",leftfist::install(reinterpret_cast<Ptr>(GetModuleHandleA("TTWVR.dll"))));
#endif
        log("classic_drops active=1 native_drop_weapons=off");
    }
    return true;
}
Clip magazine(Ptr pc) {
    Ptr info=ammoInfo(pc);
    return {ptr(info,8),field<int>(info,4)};
}
Ptr defaultAmmo(Ptr weapon) {
    if (field<unsigned char>(weapon,0xf4)<3) return nullptr;
    Ptr a=ptr(weapon,0xa8);
    if (type(a)==0x55) a=ptr(a,0x18);
    return type(a)==0x29 ? a : nullptr;
}
Clip physicalMagazine(Ptr pc,Ptr weapon,Ptr knownAmmo=nullptr) {
    Clip clip=magazine(pc);
    clip.hasAction=host::readReload(weapon,clip.action) && clip.action.live>=0;
    // Fallout can clear its ammo type when the final round leaves inventory.
    // An active, empty reload mechanism still has a state worth storing.
    if (!clip.ammo && clip.hasAction && !clip.action.live)
        clip.ammo=knownAmmo ? knownAmmo : defaultAmmo(weapon);
    if (clip.hasAction) clip.rounds=clip.action.live;
    return clip;
}
void readWorldAction(Ptr ref,Clip& clip) {
    if (!clip.ammo || !readAction) return;
    unsigned words[13];
    for (int i=0;i<13;++i) {
        Value word=call(readAction,ref,i);
        if (word.type!=1 || !std::isfinite(word.number) || word.number<0 || word.number>4294967295.) return;
        words[i]=static_cast<unsigned>(word.number);
    }
    std::memcpy(static_cast<void*>(&clip.action),words,sizeof words);
    const auto& s=clip.action;
    clip.hasAction=s.live==clip.rounds && s.magazine<=1 && s.chamber<=1 &&
        s.magazineRounds>=0 && s.magazineRounds<=s.live && s.spent>=0 && s.spent<=65535 &&
        std::isfinite(s.action) && s.action>=0 && s.action<=1 && s.chamberIndex>=0 && s.chamberIndex<16 &&
        std::all_of(s.chambers,s.chambers+16,[](unsigned char value){return value<=2;});
}
void setMagazine(Ptr pc,Clip clip,Ptr weapon) {
    Ptr info=ammoInfo(pc);
    Ptr activeAmmo=ptr(info,8);
    if (!clip.ammo || clip.rounds<0) return;
    if (activeAmmo!=clip.ammo) {
        if (clip.rounds || (activeAmmo && !supportsAmmo(weapon,activeAmmo))) return;
        if (activeAmmo) clip.ammo=activeAmmo;
    }
    Value count=call(available,clip.ammo);
    if (count.type!=1) return;
    int rounds=std::clamp(clip.rounds,0,std::max(0,int(count.number)));
    if (info) std::memcpy(info+4,&rounds,sizeof rounds);
    host::ReloadState action{};
    if (clip.hasAction && clip.action.live==rounds) action=clip.action;
    else {
        action.live=rounds;
        action.chamber=rounds>0;
        action.magazineRounds=std::max(0,rounds-1);
        std::fill_n(action.chambers,std::min(rounds,16),1);
    }
    if (action.reconcileMagazine())
        log("magazine_reseated base=%08x rounds=%d at=equip",id(weapon),rounds);
    if (host::rememberReload(weapon,clip.ammo,action)) host::applyReload(pc,weapon);
}
int inventory(Ptr ammo) {
    Value v=call(available,ammo);
    return v.type==1 ? std::max(0,int(v.number)) : -1;
}
void restoreSlot(Ptr pc,Ptr form,Ptr stack,int slot) {
    if (!keyOwner || slot<1 || slot>8 || !stacks(pc,form).contains(stack) || hotkey(stack)) return;
    Value owner;
    if (!scripts->call(keyOwner,nullptr,nullptr,&owner,1,slot) || (owner.type==2 && owner.object)) return;
    if (setHotkey(stack,slot)) log("holster_restored base=%08x slot=%d",id(form),slot);
}
void storeMagazine(Ptr dropped,Clip clip,int before) {
    if (!clip.ammo || before<0) return;
    int after=inventory(clip.ammo);
    if (after<0) return;
    int wanted=std::clamp(clip.rounds,0,before);
    Ptr node=worldAmmo(dropped,clip.ammo);
    if (!node) return;
    int stillOwed=std::max(0,wanted-std::max(0,before-after));
    if (stillOwed) call(removeAmmo,clip.ammo,stillOwed);
    int finalCount=inventory(clip.ammo);
    int moved=std::clamp(before-(finalCount<0 ? after : finalCount),0,wanted);
    std::memcpy(node+0x10,&moved,4);
    call(writeClip,dropped,moved,clip.ammo);
    if (writeAction && clip.hasAction && moved==clip.action.live) {
        clip.action.reconcileMagazine();
        std::fill_n(clip.action.padding,3,0);
        unsigned words[13];
        std::memcpy(words,&clip.action,sizeof words);
        for (int i=0;i<13;++i) call(writeAction,dropped,i,int(words[i]&65535),int(words[i]>>16));
    }
    log("ammo_drop ref=%08x ammo=%08x rounds=%d carried=%d",id(dropped),id(clip.ammo),moved,finalCount);
}
Equipment equipment(Ptr pc) {
    Ptr form=equipped(pc);
    Equipment old={form,form ? stacks(pc,form).worn() : nullptr,drawn(pc),host::drawHand(),physicalMagazine(pc,form)};
    // A holstered weapon can remain equipped after TTWVR has shut down its
    // active reload mechanism. Read the numbered slot before the loan adds ammo.
    unsigned ammoID{};
    host::ReloadState saved{};
    if (!old.out && host::readHolsterReload(form,hotkey(old.stack),ammoID,saved)) {
        Ptr ammo=lookup(ammoID);
        if (!ammoID && !saved.live && !saved.magazineRounds)
            ammo=old.clip.ammo ? old.clip.ammo : defaultAmmo(form);
        if (supportsAmmo(form,ammo) && saved.live>=0)
            old.clip={ammo,saved.live,saved,true};
    }
    old.plain=plainCondition(old.stack,old.healthBits);
    return old;
}
bool pairGun(Ptr pc,Equipment glove,int hand,Ptr gun,bool fromHolster=false) {
    unsigned kind=field<unsigned char>(gun,0xf4);
    bool twoFists=false;
#ifdef FIELD_WEAPONS_CLASSIC
    twoFists=leftfist::supports(gun);
#endif
    if (twoFists && (!containsStack(itemEntry(pc,glove.form),glove.stack) ||
        (gun==glove.form && stacks(pc,gun).worn()==glove.stack))) return false;
    if (hand==glove.hand || type(gun)!=0x28 || (!twoFists && (fromHolster ? (kind<1 || kind>13) : (kind<3 || kind>9))) ||
        !host::pairFist(glove.hand,glove.form,gun)) return false;
    wornPair={glove,gun,ptr(pc,0x40),host::input(glove.hand).grip};
    wornPair.drawnAt=GetTickCount();
    wornPair.twoFists=twoFists;
    if (twoFists) {
        log("dual_fists primary=%08x hand=%d offhand=%08x hand=%d",id(gun),hand,id(glove.form),glove.hand);
        return true;
    }
    Vec pouch{}; float radius{};
    if (host::pouchSpot(pc,pouch,radius))
        log("glove_ammo_pouch world=%.2f,%.2f,%.2f radius=%.2f",pouch.x,pouch.y,pouch.z,radius);
    log("glove_paired glove=%08x hand=%d gun=%08x",id(glove.form),glove.hand,id(gun));
    return true;
}
void finishRestore(Ptr pc,DWORD now) {
    if (!restoring.wanted.form) return;
    Equipment old=restoring.wanted;
    Ptr current=equipped(pc);
    bool timedOut=now-restoring.since>650;
    if ((ptr(pc,0x40)!=restoring.cell && old.wornFistSlot<0) || timedOut ||
        (current && current!=old.form && current!=restoring.initial && id(current)!=0x1f4)) {
        restoring={};
        return;
    }
    if (current!=old.form) return;
    auto items=stacks(pc,old.form);
    if (old.stack && items.worn()!=old.stack) {
        unsigned bits{};
        if (!restoring.merged || !plainCondition(items.worn(),bits) || bits!=old.healthBits) return;
    }
    restoring={};
    if (!old.out) call(holster);
    else if (host::draw(old.hand,old.form) && old.wornFistSlot>=0 && !loan.base) {
        loan.base=old.form; loan.stack=items.worn(); loan.cell=ptr(pc,0x40);
        loan.hand=old.hand; loan.slot=old.wornFistSlot; loan.wearingWithOpenGrip=true;
        host::setWornFist(old.hand,old.form);
        clearPair();
    }
    int before=magazine(pc).rounds;
    setMagazine(pc,old.clip,old.form);
    if (!old.out && old.clip.ammo && before!=magazine(pc).rounds)
        log("holster_restore base=%08x slot=%d auto_clip=%d restored_clip=%d",
            id(old.form),hotkey(items.worn()),before,magazine(pc).rounds);
}
void restore(Ptr pc,const Equipment& old) {
    restoring={};
    if (!old.form) {
        if (!old.out && (!equipped(pc) || id(equipped(pc))==0x1f4)) call(holster);
        return;
    }
    auto items=stacks(pc,old.form);
    Ptr exact=old.stack;
    bool merged=false;
    if (!items.contains(exact) && old.plain) {
        // Unequipping may fold this instance into a single stack of identical
        // plain weapons. Match the original condition and reject other metadata.
        exact=nullptr;
        for (Ptr candidate:items.listed) {
            unsigned bits{};
            if (!plainCondition(candidate,bits) || bits!=old.healthBits) continue;
            if (exact) { exact=nullptr; break; }
            exact=candidate;
        }
        merged=exact!=nullptr;
    }
    if (!items.contains(exact)) {
        // A worn-only list can disappear on unequip. A unique remaining copy is unambiguous.
        Value count=call(available,old.form);
        if (count.type!=1 || count.number!=1) { log("restore skipped ambiguous previous weapon"); return; }
        exact=items.listed.empty()?nullptr:items.listed.front();
    }
    DWORD now=GetTickCount();
    restoring={old,merged,ptr(pc,0x40),equipped(pc),now};
    restoring.wanted.stack=exact;
    watchedReloadForm=old.form;
    equip(pc,old.form,exact);
    finishRestore(pc,now);
}
Ptr resolvePickup(Ptr pc,Ptr form,const Stacks& before,const Stacks& after) {
    if (after.delta-before.delta!=1) return nullptr;
    Ptr added=nullptr;
    for (Ptr p:after.listed) {
        int growth=after.count(p)-before.count(p);
        if (!growth) continue;
        if (growth!=1 || added) return nullptr;
        added=p;
    }
    for (Ptr p:before.listed) if (!after.contains(p)) return nullptr;
    if (added) return quantity(added)==1 ? added : splitOne(itemEntry(pc,form),added);
    if (after.tagged!=before.tagged) return nullptr;
    // Allocate one inventory reference for the new plain unit. JIP materializes
    // one real stack at its current condition, even when other plain copies exist.
    Ptr item=makeRef(pc,form,1,nullptr);
    if (!item) return nullptr;
    unsigned refID=id(item);
    if (call(materialize,item).number!=1) return nullptr;
    Ptr exact=ptr(readRef(refID),8);
    auto now=stacks(pc,form);
    return exact && !before.contains(exact) && now.contains(exact) && quantity(exact)==1 ? exact : nullptr;
}
int markedSlot(Ptr ref) {
    if (!readSlot) return 0;
    auto marker=call(readSlot,ref);
    return marker.type==1 && marker.number>=1 && marker.number<=8 ? int(marker.number) : 0;
}
void clearHome(Ptr ref,int slot) {
    call(writeSlot,ref,0);
    call(ownedLabel,ref,0);
    log("holster_claim_released ref=%08x slot=%d",id(ref),slot);
}
int worldHome(Ptr ref) {
    int slot=markedSlot(ref);
    if (!slot || !getClaim || !keyOwner || !ownedLabel || !writeSlot) return 0;
    Value claim,occupant;
    if (!scripts->call(getClaim,nullptr,nullptr,&claim,1,slot) ||
        !scripts->call(keyOwner,nullptr,nullptr,&occupant,1,slot)) return 0;
    // Fallout may transfer the hotkey to an identical inventory copy on drop.
    // An explicit physical replacement changes the saved claim, even for the same model.
    bool claimedHere=claim.type==2 && claim.object==ref;
    bool superseded=claim.type==2 && claim.object && !claimedHere;
    bool occupied=occupant.type==2 && occupant.object;
    if (superseded || (occupied && (!claimedHere || ptr(occupant.object,0x20)!=ptr(ref,0x20)))) {
        clearHome(ref,slot);
        return 0;
    }
    return slot;
}
void claimSlot(int slot,Ptr claimant) {
    auto previous=call(exchangeClaim,slot,claimant);
    if (previous.type==2 && previous.object!=claimant && loose(previous.object) && markedSlot(previous.object)==slot)
        clearHome(previous.object,slot);
}
void rememberEmptyHolsters(Ptr receivedAmmo,const Equipment& previous) {
    if (!keyOwner) return;
    for (int slot=1;slot<=8;++slot) {
        Value owner=call(keyOwner,slot);
        if (owner.type!=2 || !owner.object) continue;
        Ptr gun=ptr(owner.object,0x20);
        if (!eligibleForm(gun) || !supportsAmmo(gun,receivedAmmo)) continue;
        // The newly acquired rounds are accounted for separately. Existing
        // alternate ammo makes the previously loaded count ambiguous.
        Ptr ammo=ptr(gun,0xa8);
        if (type(ammo)==0x55) {
            bool otherRounds=false;
            for (Ptr node=ammo+0x18;node;node=ptr(node,4)) {
                Ptr other=ptr(node,0);
                if (other && other!=receivedAmmo && inventory(other)!=0) { otherRounds=true; break; }
            }
            if (otherRounds) continue;
        }
        Ptr stack=ptr(readRef(id(owner.object)),8);
        if (!stack || field<unsigned>(extra(stack,0x6e),0x10)>0) continue;
        host::ReloadState state{};
        if (previous.form==gun && stack==previous.stack) {
            if (previous.clip.rounds>0) continue;
            if (previous.clip.hasAction) state=previous.clip.action;
        }
        if (host::rememberEmptyHolster(gun,receivedAmmo,slot,state))
            log("holster_empty_recorded base=%08x slot=%d ammo=%08x",id(gun),slot,id(receivedAmmo));
    }
}
bool isWornFist(Ptr form) {
    // TESObjectWEAP::eWeaponType 0 covers wearable hand-to-hand weapons.
    return host::classicEdition && form && field<unsigned char>(form,0xf4)==0;
}
void borrow(Ptr pc,Ptr ref,int hand,const Equipment& previous,bool gravityPickup) {
    const auto start=Clock::now();
    Ptr form=ptr(ref,0x20);
    unsigned source=id(ref);
    const bool sameEquipped=previous.form==form && previous.stack;
    auto before=stacks(pc,form);
    Vec angles=field<Vec>(ref,0x24);
    int slot=worldHome(ref);
    Clip clip{};
    bool storedLoad=false, legacy=false;
    Ptr native=extra(ref+0x44,0x6e);
    if (native && supportsAmmo(form,ptr(native,0xc))) {
        clip={ptr(native,0xc),int(std::min(field<unsigned>(native,0x10),65535u))};
    } else if (field<unsigned char>(form,0xf4)>=3) {
        auto stored=call(readClip,ref);
        if (stored.type==1 && stored.number>=0) {
            auto kind=call(readAmmo,ref);
            if (kind.type==2 && supportsAmmo(form,kind.object)) {
                clip={kind.object,int(std::min(stored.number,65535.))};
                storedLoad=true;
                auto fields=call(fundedClip,ref);
                legacy=fields.type!=1 || fields.number<3; // r1 left these rounds in carried ammo.
            }
        }
        if (!clip.ammo) clip.ammo=defaultAmmo(form);
    }
    readWorldAction(ref,clip);
    int carried=clip.ammo ? inventory(clip.ammo) : -1;
    const auto taking=Clock::now();
    if (!host::take(hand)) {
        log("pickup_declined source=%08x base=%08x hand=%d reason=native_take",source,id(form),hand);
        if (sameEquipped) restore(pc,previous);
        return;
    }
    const auto taken=Clock::now();
    if (carried>=0 && !legacy) {
        int afterTake=inventory(clip.ammo);
        if (afterTake>=0) {
            int received=std::max(0,afterTake-carried);
            if (!native && !storedLoad) clip.rounds=received;
            else if (received<clip.rounds) call(addAmmo,clip.ammo,clip.rounds-received);
            int total=inventory(clip.ammo);
            if (!carried && total>0) rememberEmptyHolsters(clip.ammo,previous);
            log("ammo_pickup source=%08x ammo=%08x rounds=%d native_credit=%d carried=%d",
                source,id(clip.ammo),clip.rounds,received,total);
        }
    }
    auto after=stacks(pc,form);
    Ptr exact=resolvePickup(pc,form,before,after);
    if (!exact) {
        if (sameEquipped) restore(pc,previous);
        log("native_take source=%08x before=%d after=%d no unique stack",source,before.delta,after.delta);
        return;
    }
    watchedReloadForm=form;
    loan={}; loan.base=form; loan.stack=exact; loan.before=previous;
    loan.slot=slot; loan.angles=angles; loan.hand=hand; loan.cell=ptr(pc,0x40);
    loan.holsterGrace.releaseInsideOnly=gravityPickup;
    loan.armedKeep=!host::input(hand).keep;
    loan.equipSince=GetTickCount(); loan.equipping=true; loan.source=source;
    loan.protectedStacks=stacks(pc,form); loan.returningClip=clip;
    equip(pc,form,exact);
    loan.equipRequested=Clock::now();
    log("pickup source=%08x base=%08x hand=%d count_before=%d transfer_ms=%.2f native_take_ms=%.2f gravity=%d",
        source,id(form),hand,before.delta,elapsedMs(start,loan.equipRequested),elapsedMs(taking,taken),gravityPickup);
}
void beginPickup(Ptr pc,Ptr ref,int hand,DWORD now,const Equipment& previous) {
    auto& pull=pulls[hand];
    bool gravityPickup=pull.ref && pull.ref==id(ref) && pull.cell==ptr(pc,0x40) && now-pull.lastSeen<=350;
    pull={};
    // Equip can remove a worn-only list. Give that *specific* previous copy its
    // existing health so it can still be identified among duplicates on return.
    if (previous.stack && !extra(previous.stack,0x25)) {
        if (Ptr item=makeRef(pc,previous.form,1,previous.stack)) call(materialize,item);
    }
    if (previous.form==ptr(ref,0x20) && previous.stack) {
        // The player queues equipment changes. Keep holding the world reference
        // until the old copy has left the process weapon slot, then transfer it.
        pendingTake={id(ref),hand,ptr(pc,0x40),previous,now,gravityPickup};
        unequip(pc,previous.form,previous.stack);
    } else borrow(pc,ref,hand,previous,gravityPickup);
}
void finishPickup(Ptr pc,DWORD now) {
    const auto pending=pendingTake;
    Ptr ref=host::held(pending.hand);
    auto input=host::input(pending.hand);
    Value mode=call(gameplay);
    Ptr current=equipped(pc);
    bool sameCell=ptr(pc,0x40)==pending.cell;
    bool otherWeapon=current && current!=pending.previous.form && id(current)!=0x1f4;
    if (!sameCell || !input.tracked || !input.grip || mode.type!=1 || !mode.number ||
        otherWeapon || id(ref)!=pending.reference || !eligible(ref) || now-pending.since>650) {
        log("pickup_interrupted source=%08x hand=%d held=%08x grip=%d tracked=%d gameplay=%d same_cell=%d current=%08x elapsed=%lu",
            pending.reference,pending.hand,id(ref),input.grip,input.tracked,mode.type==1 && mode.number,
            sameCell,id(current),now-pending.since);
        pendingTake={};
        if (sameCell && !otherWeapon) restore(pc,pending.previous);
        return;
    }
    if (now-pending.since<65 || current==pending.previous.form) return;
    pendingTake={};
    borrow(pc,ref,pending.hand,pending.previous,pending.gravityPickup);
}
void cancel(const char* reason) {
    log("end base=%08x reason=%s",id(loan.base),reason);
    if (isWornFist(loan.base)) host::setWornFist(loan.hand,nullptr);
    loan={};
}
bool storeAtHolster(Ptr pc,int touched) {
    if (!touched) return false;
    auto items=stacks(pc,loan.base);
    if (!items.contains(loan.stack) || quantity(loan.stack)!=1 || items.worn()!=loan.stack ||
        equipped(pc)!=loan.base) return false;
    if (loan.slot && touched!=loan.slot && !anyOwnedSlot && !isWornFist(loan.base)) return false;
    int slot=loan.slot ? loan.slot : touched;
    Clip clip=physicalMagazine(pc,loan.base,loan.clip.ammo);
    if (hotkey(loan.stack)!=slot) {
        Value owner;
        if (!scripts->call(keyOwner,nullptr,nullptr,&owner,1,slot)) return false;
        if (owner.type==2 && owner.object) {
            // Only the old hotkey moves. JIP leaves the previous item in inventory.
            Ptr item=makeRef(pc,loan.base,1,loan.stack);
            if (!item || call(assignSlot,item,slot).number!=1) return false;
        } else if (!setHotkey(loan.stack,slot)) return false;
    }
    watchedReloadForm=loan.base;
    claimSlot(slot,pc);
    if (clip.hasAction) {
        if (clip.action.reconcileMagazine())
            log("magazine_reseated base=%08x rounds=%d at=store",id(loan.base),clip.rounds);
        host::rememberReload(loan.base,clip.ammo,clip.action,slot);
    }
    call(holster);
    // A glove must also come off the wrist. Fallout can retain a holstered gun even when
    // another numbered slot draws a different copy of the same model.
    if (isWornFist(loan.base) || std::any_of(items.listed.begin(),items.listed.end(),[](Ptr other) {
        return other!=loan.stack && hotkey(other);
    })) unequip(pc,loan.base,loan.stack);
    log("holster_store base=%08x hand=%d touched=%d home=%d assigned=%d clip=%d magazine_in=%d magazine_rounds=%d",
        id(loan.base),loan.hand,touched,loan.slot,slot,clip.ammo?clip.rounds:-1,
        clip.hasAction?int(clip.action.magazine):-1,clip.hasAction?clip.action.magazineRounds:-1);
    Equipment glove=wornPair.glove;
    bool resume=wornPair.gun && wornPair.gun==loan.base;
    cancel("holstered");
    if (resume) { clearPair(); restore(pc,glove); }
    return true;
}
void markHolsterDrop(Ptr ref,int slot) {
    if (!slot) {
        if (int stale=markedSlot(ref)) clearHome(ref,stale);
        return;
    }
    claimSlot(slot,ref);
    call(writeSlot,ref,slot);
    call(ownedLabel,ref,1);
}
void loadNativeHomes() {
    if (homesLoaded) return;
    for (int slot=1;slot<=8;++slot) {
        Value claim=call(getClaim,slot);
        if (claim.type!=2 || !eligible(claim.object) || markedSlot(claim.object)!=slot) continue;
        nativeHomes[slot-1]=id(claim.object);
        call(ownedLabel,claim.object,1);
    }
    homesLoaded=true;
}
void nativeDropName(Ptr ref,const host::Drop& drop) {
    int slot=drop.slot;
    if (drop.pickedReference) {
        auto home=std::find(nativeHomes.begin(),nativeHomes.end(),drop.pickedReference);
        // A temporary pickup inherits only the claim on that exact world reference.
        slot=home!=nativeHomes.end() ? static_cast<int>(home-nativeHomes.begin())+1 : 0;
    }
    if (slot) {
        markHolsterDrop(ref,slot);
        nativeHomes[slot-1]=drop.reference;
        log("owned_drop ref=%08x slot=%d pickup=%08x native_slot=%d",drop.reference,slot,drop.pickedReference,drop.slot);
    }
}
void checkNativeHomes(Ptr pc,DWORD now) {
    if (now-lastHomeCheck<200) return;
    lastHomeCheck=now;
    for (int slot=1;slot<=8;++slot) {
        auto& claim=nativeHomes[slot-1];
        if (!claim) continue;
        Ptr ref=lookup(claim);
        auto occupant=call(keyOwner,slot);
        if (occupant.type!=2 || !occupant.object) continue;
        if (eligible(ref)) clearHome(ref,slot);
        call(exchangeClaim,slot,pc);
        claim=0;
    }
}
void release(Ptr pc,Vec* point,Vec velocity,DWORD now) {
    auto items=stacks(pc,loan.base);
    if (!items.contains(loan.stack) || quantity(loan.stack)!=1) { cancel("instance no longer available"); return; }
    const Equipment previous=loan.before;
    const bool ours=equipped(pc)==loan.base && items.worn()==loan.stack;
    Clip clip=ours ? physicalMagazine(pc,loan.base,loan.clip.ammo) : loan.clip;
    if (!supportsAmmo(loan.base,clip.ammo)) clip={defaultAmmo(loan.base),0};
    int carried=clip.ammo ? inventory(clip.ammo) : -1;
    if (ours && clip.hasAction && magazine(pc).rounds!=clip.rounds)
        log("ammo_release_mismatch base=%08x engine=%d physical=%d",id(loan.base),magazine(pc).rounds,clip.rounds);
    int slot=loan.slot, hand=loan.hand;
    Ptr form=loan.base, stack=loan.stack;
    // Fallout otherwise gives this hotkey to another owned copy during DropItem.
    bool unbound=slot && hotkey(stack)==slot;
    if (unbound) removeExtra(stack,0x4a);
    Ptr dropped=drop(pc,loan.base,loan.stack,point,&loan.angles);
    unsigned base=id(loan.base);
    loan={};
    if (dropped && loose(dropped) && id(ptr(dropped,0x20))==base) {
        if (extra(dropped+0x44,0x4a)) removeExtra(dropped+0x44,0x4a);
        if (host::classicEdition) host::forgetReleasedFavourite(slot,form);
        markHolsterDrop(dropped,slot);
        storeMagazine(dropped,clip,carried);
        flights.push_back({id(dropped),base,id(pc),ptr(pc,0x40),velocity,now});
        log("release ref=%08x base=%08x speed=%.2f clip=%d velocity_mps=%.2f,%.2f,%.2f hand=%d slot=%d",
            id(dropped),base,velocity.length(),clip.ammo?clip.rounds:-1,velocity.x,velocity.y,velocity.z,hand,slot);
    } else {
        if (unbound) restoreSlot(pc,form,stack,slot);
        log("native drop returned no loose weapon base=%08x",base);
    }
    Ptr current=equipped(pc);
    if (ours && (!current || id(current)==0x1f4 || id(current)==base || current==previous.form))
        restore(pc,previous);
    else if (!current) restore(pc,previous);
}
bool finishEquip(Ptr pc,DWORD now) {
    const auto start=Clock::now();
    auto active=stacks(pc,loan.base);
    Ptr worn=active.worn();
    // Equip can complete on the next game frame, replacing the extra-data
    // list supplied to EquipItem. Only follow a replacement that did not
    // belong to another copy and whose original list has disappeared.
    bool replacement=worn && !active.contains(loan.stack) && !loan.protectedStacks.contains(worn);
    if (equipped(pc)==loan.base && worn && quantity(worn)==1 && (worn==loan.stack || replacement)) {
        loan.stack=worn;
        if (host::draw(loan.hand,loan.base)) {
            if (loan.before.wornFistSlot>=0)
                pairGun(pc,loan.before,loan.hand,loan.base);
            Clip load=loan.returningClip;
            if (load.ammo) {
                load.rounds=std::min(load.rounds,capacity(loan.base,worn));
                if (magazine(pc).ammo!=load.ammo && load.rounds>0) call(selectAmmo,load.ammo);
                setMagazine(pc,load,loan.base);
            }
            if (isWornFist(loan.base)) host::setWornFist(loan.hand,loan.base);
            loan.clip=load;
            loan.equipping=false; loan.protectedStacks={};
            log("borrow source=%08x base=%08x hand=%d previous=%08x equip_wait_ms=%.2f draw_clip_ms=%.2f",
                loan.source,id(loan.base),loan.hand,id(loan.before.form),
                elapsedMs(loan.equipRequested,start),elapsedMs(start,Clock::now()));
            return true;
        }
    }
    if (now-loan.equipSince<650) return false;
    log("draw declined source=%08x current=%08x original=%p worn=%p listed=%d",loan.source,id(equipped(pc)),loan.stack,worn,active.contains(loan.stack));
    if (active.contains(loan.stack) && quantity(loan.stack)==1) {
        Vec point{},angles{};
        bool located=host::pose(loan.hand,point,angles);
        Clip clip=loan.returningClip;
        int before=clip.ammo ? inventory(clip.ammo) : -1;
        Ptr dropped=drop(pc,loan.base,loan.stack,located?&point:nullptr,&loan.angles);
        if (loose(dropped)) {
            markHolsterDrop(dropped,loan.slot);
            storeMagazine(dropped,clip,before);
        }
    }
    const bool restorePrevious=equipped(pc)==loan.base || id(equipped(pc))==0x1f4;
    const Equipment previous=loan.before;
    loan={};
    if (restorePrevious) restore(pc,previous);
    return false;
}
void npcReleased(Ptr actor,Ptr item,Ptr ammo,Vec velocity) {
    // DropItem can attach bonus ammunition even after the last round was fired.
    // The engine transfers this extra to whoever next picks up the world reference.
    Ptr extraList=item+0x44;
    Ptr bonus=extra(extraList,0x6e); // ExtraAmmo
    unsigned pickupRounds=field<unsigned>(bonus,0x10);
    if (host::nativeDrops() && ammo) {
        if (Ptr node=worldAmmo(item,ammo)) {
            unsigned empty=0;
            std::memcpy(node+0x10,&empty,sizeof empty);
        } else if (bonus) removeExtra(extraList,0x6e);
    } else if (bonus) removeExtra(extraList,0x6e);
    if (ammo) call(writeClip,item,0,ammo);
    flights.push_back({id(item),id(ptr(item,0x20)),id(actor),ptr(actor,0x40),velocity,GetTickCount()});
    log("npc_throw actor=%08x target=%08x ref=%08x base=%08x speed=%.2f clip=0 reserve=0 pickup_rounds_removed=%u",
        id(actor),id(ptr(actor,0x128)),id(item),id(ptr(item,0x20)),velocity.length(),pickupRounds);
}
bool touchingActor(Ptr actor,Ptr ref,Ptr node) {
    if (type(actor)!=0x3b && type(actor)!=0x3c) return false;
    unsigned life=field<unsigned>(actor,0x108);
    Ptr actorNode=root(actor);
    if (!actorNode || life==1 || life==2 || (field<unsigned>(actor,8)&(0x20|0x800))) return false;
    if (!boundsNear(node,actorNode)) return false;
    Value touching=call(hasContact,ref,actor);
    return touching.type==1 && touching.number;
}
Ptr struckActor(Ptr owner,Ptr pc,Ptr ref,Ptr node) {
    if (owner!=pc && touchingActor(pc,ref,node)) return pc;
    HighActors actors;
    for (unsigned i=actors.begin;i<actors.end;++i) {
        Ptr actor=actors[i];
        if (actor!=owner && actor!=pc && touchingActor(actor,ref,node)) return actor;
    }
    return nullptr;
}
// Return true when this release no longer needs tracking.
bool finishFlight(Flight& flight, Ptr pc, DWORD now) {
    Ptr ref=lookup(flight.ref);
    Ptr owner=lookup(flight.thrower);
    if (!owner || ptr(pc,0x40)!=flight.cell || !loose(ref) || id(ptr(ref,0x20))!=flight.base ||
        host::held(0)==ref || host::held(1)==ref) return true;
    if (now-flight.since>(flight.launched?3000u:700u)) return true;
    Ptr node=root(ref);
    Ptr body=mobileBody(node);
    if (!body) return flight.launched;
    float weight=field<float>(ptr(ref,0x20),0x90);
    if (!flight.launched) {
        float speed=flight.releaseVelocity.length();
        if (!flight.nativeDrop && speed>.18f) launch(body,flight.releaseVelocity);
        log("world_body ref=%08x speed=%.2f",flight.ref,speed);
        if (!hasContact || impact::damage(weight,speed)<=0) return true;
        flight.launched=true;
        flight.since=flight.lastSample=flight.lastMoving=now;
        flight.incomingSpeed=speed;
        return false;
    }
    if (now-flight.lastSample>250) return true;
    // Havok can already have stopped or deflected the item on the contact frame.
    float damage=impact::damage(weight,flight.incomingSpeed);
    if (damage>0) {
        if (Ptr target=struckActor(owner,pc,ref,node)) {
            unsigned targetID=id(target);
            float bulk=stagger::targetBulk(target);
            dealImpactDamage(target,owner,damage);
            unsigned reaction=0;
            if (target!=pc && impact::staggers(weight,flight.incomingSpeed,bulk) && lookup(targetID)==target)
                reaction=stagger::play(target);
            log("throw_impact ref=%08x target=%08x weight=%.2f incoming=%.2f damage=%.2f bulk=%.2f stagger_idle=%08x attacker=%08x",
                flight.ref,targetID,weight,flight.incomingSpeed,damage,bulk,reaction,flight.thrower);
            return true;
        }
    }
    flight.lastSample=now;
    flight.incomingSpeed=motion::fromHavokVelocity(field<Vec>(body,0x1b0)).length();
    if (!std::isfinite(flight.incomingSpeed)) return true;
    // An upward throw can briefly stop at the top of its arc.
    if (flight.incomingSpeed>=.18f) flight.lastMoving=now;
    return now-flight.lastMoving>150;
}
void followHolster(Ptr pc,DWORD now) {
    if (!watchDraws || !drawn(pc)) return;
    int slots[2]={host::recentHolster(0),host::recentHolster(1)};
    if (!slots[0] && !slots[1]) return;
    const auto start=Clock::now();
    Ptr form=equipped(pc);
    if (!eligibleForm(form)) return;
    Ptr worn=stacks(pc,form).worn();
    int slot=hotkey(worn);
    if (!slot) return;
    // The host can leave the primary draw-hand override unset after a native draw.
    // The accepted holster action identifies the controller that actually drew it.
    int hand=-1;
    for (int h=0;h<2;++h) {
        if (slots[h]!=slot || host::held(h)) continue;
        auto grip=host::input(h);
        if (!grip.tracked || !grip.grip) continue;
        if (hand>=0) return;
        hand=h;
    }
    if (hand<0) return;
    auto input=host::input(hand);
    Value mode=call(gameplay);
    if (mode.type!=1 || !mode.number) return;
    watchedReloadForm=form;
    Clip clip=physicalMagazine(pc,form);
    if (clip.hasAction && clip.action.reconcileMagazine()) {
        host::rememberReload(form,clip.ammo,clip.action,slot);
        host::applyReload(pc,form);
        log("magazine_reseated base=%08x rounds=%d at=draw",id(form),clip.rounds);
    }
    host::forgetHolsters();
    if ((!extended && !(physicalStore && isWornFist(form))) || (quantity(worn)!=1 && !splitOne(itemEntry(pc,form),worn,true))) return;
    loan={};
    loan.base=form; loan.stack=worn; loan.hand=hand; loan.slot=slot; loan.nativeHolster=true;
    if (isWornFist(form)) host::setWornFist(hand,form);
    loan.holsterGrace.drawSlot=slot;
    loan.cell=ptr(pc,0x40); loan.clip=clip; loan.armedKeep=!input.keep;
    loan.equipSince=now;
    log("holster_draw base=%08x hand=%d slot=%d clip=%d magazine_in=%d magazine_rounds=%d setup_ms=%.2f",
        id(form),hand,slot,clip.ammo?clip.rounds:-1,
        clip.hasAction?int(clip.action.magazine):-1,clip.hasAction?clip.action.magazineRounds:-1,elapsedMs(start,Clock::now()));
}
// A glove is worn equipment. TTWVR's ordinary second-weapon draw can reject
// an unarmed WEAP. Resolve only a paired numbered draw, using the exact hotkey
// inventory instance and leaving magazines and ordinary dual wield to TTWVR.
bool pairingGesture(Ptr pc,DWORD now,unsigned rising) {
#ifdef FIELD_WEAPONS_CLASSIC
    auto pull=host::takeFistPull();
    if (pull.form && !wornPair.gun && !loan.equipping && !restoring.wanted.form &&
        loan.base==pull.primary && equipped(pc)==loan.base && loan.cell==ptr(pc,0x40) &&
        pull.hand==1-loan.hand && leftfist::supports(loan.base) && leftfist::supports(pull.form) &&
        loan.stack && stacks(pc,loan.base).worn()==loan.stack) {
        auto items=stacks(pc,pull.form);
        Ptr stack=pull.stack;
        if (!stack) {
            // An alternate holster can refer to an untagged inventory copy.
            auto count=call(available,pull.form);
            if (count.type!=1 || count.number<=items.tagged) return false;
            Ptr ref=makeRef(pc,pull.form,1,nullptr);
            if (!ref || call(materialize,ref).number!=1) return false;
            stack=ptr(readRef(id(ref)),8);
            items=stacks(pc,pull.form);
        }
        if (!stack || !items.contains(stack) || stack==loan.stack || extra(stack,0x16) ||
            (quantity(stack)!=1 && !splitOne(itemEntry(pc,pull.form),stack,true))) return false;
        Equipment second{};
        second.form=pull.form; second.stack=stack; second.hand=pull.hand;
        second.out=true; second.wornFistSlot=hotkey(stack);
        if (!pairGun(pc,second,loan.hand,loan.base)) return false;
        wornPair.prior=loan.before;
        loan.before=second;
        return true;
    }
    if (pairDraw.gun) {
        auto p=pairDraw;
        if (!itemEntry(pc,p.glove.form)) { pairDraw={}; return false; }
        Ptr current=equipped(pc);
        if (current==p.gun && host::input(p.hand).grip) {
            Ptr worn=stacks(pc,p.gun).worn();
            if (worn && (worn==p.stack || !stacks(pc,p.gun).contains(p.stack)) && hotkey(worn)==p.slot && host::draw(p.hand,p.gun)) {
                loan={}; loan.base=p.gun; loan.stack=worn; loan.cell=ptr(pc,0x40);
                loan.hand=p.hand; loan.slot=p.slot; loan.nativeHolster=true;
                loan.before=p.glove; loan.equipSince=now; loan.holsterGrace.drawSlot=p.slot;
                loan.armedKeep=!host::input(p.hand).keep; watchedReloadForm=p.gun;
                host::applyReload(pc,p.gun); loan.clip=physicalMagazine(pc,p.gun);
                pairGun(pc,p.glove,p.hand,p.gun);
                host::forgetHolsters(); pairDraw={}; return true;
            }
        }
        if (current && current!=p.gun && current!=p.glove.form && id(current)!=0x1f4) { pairDraw={}; return false; }
        if (now-p.since>650 || !host::input(p.hand).grip) { pairDraw={}; restore(pc,p.glove); }
        return true;
    }
    if (!extended || !rising || wornPair.gun || loan.equipping || restoring.wanted.form) return false;
    bool managed=loan.base!=nullptr;
    Ptr active=managed ? loan.base : equipped(pc);
    if (!eligibleForm(active) || (managed ? loan.cell!=ptr(pc,0x40) : !drawn(pc))) return false;
    int primary=managed ? loan.hand : host::drawHand();
    int hand=1-primary;
    if (!(rising&(1u<<hand)) || host::held(hand)) return false;
    bool gloveFirst=managed && leftfist::supports(active);
    if (!gloveFirst && (field<unsigned char>(active,0xf4)<3 ||
        host::reloadHandBusy(pc,hand,active))) return false;
    int slot=host::holsterAt(pc,hand);
    if (!host::primaryHolster(hand,slot)) return false;
    Value mode=call(gameplay);
    if (mode.type!=1 || !mode.number) return false;
    Value owner=call(keyOwner,slot);
    if (owner.type!=2 || !owner.object) return false;
    Ptr form=ptr(owner.object,0x20),stack=ptr(readRef(id(owner.object)),8);
    if (!eligibleForm(form) || !stack || hotkey(stack)!=slot) return false;
    if (gloveFirst) {
        auto kind=field<unsigned char>(form,0xf4);
        if (kind<3 || kind>9 || (quantity(stack)!=1 && !splitOne(itemEntry(pc,form),stack,true))) return false;
        Equipment glove{};
        glove.form=loan.base; glove.stack=loan.stack; glove.hand=loan.hand; glove.out=true; glove.wornFistSlot=loan.slot;
        cancel("opposite gun holster draw");
        pairDraw={glove,form,stack,hand,slot,now};
        equip(pc,form,stack);
        return true;
    }
    if (!leftfist::supports(form) || equipped(pc)!=active) return false;
    Equipment glove{};
    glove.form=form; glove.stack=stack; glove.out=true; glove.hand=hand; glove.wornFistSlot=slot;
    if (!pairGun(pc,glove,primary,active)) return false;
    wornPair.nativeGun=!managed;
    if (managed) { wornPair.prior=loan.before; loan.before=glove; }
    return true;
#else
    (void)pc; (void)now; (void)rising; return false;
#endif
}
// Retry TTWVR's physical grab as the called item enters reach, including a
// brief regrip after the pull ends. The native pull must relinquish the item
// before Field Weapons takes it into inventory.
Ptr catchPulledWeapon(Ptr pc,int hand,DWORD now,Ptr held) {
    auto& pull=pulls[hand];
    if (!pull.ref || now-pull.lastSeen>350 || pull.cell!=ptr(pc,0x40)) {
        pull={};
        return held;
    }
    const bool active=host::pullingReference(hand)==pull.ref;
    if (held) {
        if (pull.awaitingPullEnd && active && id(held)==pull.ref) return nullptr;
        // beginPickup consumes the matching pull, including a native catch.
        if (id(held)!=pull.ref) pull={};
        return held;
    }
    if (now-pull.lastTry<25 || host::pullingReference(1-hand)==pull.ref) return nullptr;
    Ptr ref=lookup(pull.ref);
    if (!eligible(ref) || ptr(ref,0x40)!=pull.cell || !root(ref)) { pull={}; return nullptr; }
    Ptr equippedGun=equipped(pc);
    if (host::held(1-hand)==ref ||
        (equippedGun && id(equippedGun)!=0x1f4 && drawn(pc) && host::drawHand()==hand)) return nullptr;
    Vec palm{},angles{};
    if (!host::pose(hand,palm,angles)) return nullptr;
    float distance=(field<Vec>(root(ref),0x8c)-palm).length();
    if (!std::isfinite(distance) || distance>28.f) return nullptr;
    Value mode=call(gameplay);
    if (mode.type!=1 || !mode.number) return nullptr;
    const bool firstTry=!pull.lastTry;
    pull.lastTry=now;
    if (!host::catchLoose(pc,hand,ref)) {
        if (firstTry) log("gravity_catch_declined ref=%08x hand=%d pull_active=%d distance=%.1f",
                          pull.ref,hand,active,distance);
        return nullptr;
    }
    log("gravity_catch ref=%08x hand=%d pull_active=%d",pull.ref,hand,active);
    if (active) { pull.awaitingPullEnd=true; return nullptr; }
    return ref;
}
bool transferGun(Ptr pc,int from,int returnSlot) {
    const int to=1-from;
    if (wornPair.gun || !host::input(to).grip || equipped(pc)!=loan.base ||
        stacks(pc,loan.base).worn()!=loan.stack) return false;
    const bool returningToHolster=physicalStore ? returnSlot!=0 : host::holsterAt(pc,from)!=0;
    auto handoff=host::handoff(pc,loan.base,from,returningToHolster);
    if (handoff==host::Handoff::none) return false;
    // Same worn stack and reload state. Throw velocity, A/X and holster
    // touches belong to the receiving hand from this point forward.
    loan.hand=to;
    loan.motion.clear();
    loan.holsterGrace={};
    loan.holsterGrace.drawSlot=physicalStore ? host::returnHolsterAt(pc,to,false) : 0;
    loan.holdingKeep=false;
    loan.armedKeep=!host::input(to).keep;
    gated|=1u<<to;
    log("weapon_handoff base=%08x from=%d to=%d native=%d",id(loan.base),from,to,handoff==host::Handoff::native);
    return true;
}
void updateImpactsAndPouch(Ptr pc,DWORD now) {
    for (unsigned kind=0;kind<2;++kind) {
        unsigned ammo=host::takePouchReturn(kind);
        if (!ammo) continue;
        Ptr form=lookup(ammo);
        if (type(form)!=0x29 || !pouchSound) continue;
        Value cue=call(pouchSound,form);
        if (cue.type==2 && cue.object)
            log("ammo_pouch_sound ammo=%08x sound=%08x",ammo,id(cue.object));
    }
    flights.erase(std::remove_if(flights.begin(),flights.end(),
        [pc,now](Flight& flight){return finishFlight(flight,pc,now);}),flights.end());
}
void frame() {
    Ptr pc=player();
    if (!pc || !ptr(pc,0x40)) {
        loan.holsterGrace.lastSlot=0;
        flights.clear();
        return;
    }
    DWORD now=GetTickCount();
    if constexpr(host::classicEdition) bodytrace::sample(pc,host::timedInputActive());
    if (host::nativeDrops()) {
        loadNativeHomes();
        finishNativeEquip(pc,now);
        finishEmptyPickup(pc,now);
        host::DropBatch drops;
        unsigned count=host::drainDrops(drops);
        for (unsigned i=0;i<count;++i) {
            const auto& d=drops[i];
            Ptr ref=lookup(d.reference);
            if (!eligible(ref) || id(ptr(ref,0x20))!=d.base || ptr(ref,0x40)!=ptr(pc,0x40)) continue;
            nativeDropName(ref,d);
            log("native_weapon_drop ref=%08x base=%08x speed=%.2f",d.reference,d.base,d.velocity.length());
            if (impact::damage(field<float>(ptr(ref,0x20),0x90),d.velocity.length())>0) {
                Flight flight{d.reference,d.base,id(pc),ptr(pc,0x40),d.velocity,now};
                flight.nativeDrop=true;
                flights.push_back(flight);
            }
        }
        checkNativeHomes(pc,now);
        updateImpactsAndPouch(pc,now);
        if (npcReady) npc::update(pc,now,npcReleased);
        return;
    }
#ifdef FIELD_WEAPONS_CLASSIC
    leftfist::update(pc);
#endif
    int route=host::timedInputActive();
    if (route!=lastInputRoute && (host::input(0).tracked || host::input(1).tracked)) {
        log("controller_input route=%s",route ? "scheduled" : "regular");
        lastInputRoute=route;
    }
    // A grip release can coincide with dropping the loan or restoring the previous weapon.
    // Observe it before those paths return, so the next physical grab gets its own attempt.
    for (int h=0;h<2;++h) {
        auto input=host::input(h);
        if (input.tracked && !input.grip) {
            gated&=~(1u<<h);
            if (host::classicEdition) host::gripOpened(h);
        }
        Ptr ref=host::held(h);
        if constexpr(host::classicEdition) {
            if (!input.tracked || (loan.base && !loan.wearingWithOpenGrip) || pendingTake.reference || restoring.wanted.form) pulls[h]={};
            else if (unsigned target=host::pullingReference(h)) {
                if (pulls[h].ref!=target || pulls[h].cell!=ptr(pc,0x40)) {
                    pulls[h]={};
                    if (eligible(lookup(target))) log("gravity_pull ref=%08x hand=%d",target,h);
                }
                pulls[h].ref=target;
                pulls[h].cell=ptr(pc,0x40);
                pulls[h].lastSeen=now;
            }
        }
        Ptr form=ptr(ref,0x20);
        unsigned seen=type(form)==0x28 ? id(ref) : 0;
        if (seen && seen!=observedWorldWeapon[h]) {
            Value mode=call(gameplay);
            log("world_weapon source=%08x base=%08x hand=%d grip=%d tracked=%d gated=%d gameplay=%d eligible=%d loan=%08x pending=%08x restoring=%08x class=%u flags=%08x script=%08x weapon_flags=%02x ref_flags=%08x count=%d",
                seen,id(form),h,input.grip,input.tracked,bool(gated&(1u<<h)),mode.type==1 && mode.number,
                eligible(ref),id(loan.base),pendingTake.reference,id(restoring.wanted.form),
                unsigned(field<unsigned char>(form,0xf4)),field<unsigned>(form,8),id(ptr(form,0x6c)),
                unsigned(field<unsigned char>(form,0x100)),field<unsigned>(ref,8),quantity(ref+0x44));
        }
        observedWorldWeapon[h]=seen;
    }
    updateImpactsAndPouch(pc,now);
    // JIP display names are session-local. Reapply the persistent slot marker on focus after loading.
    if (ownedLabel && readSlot) {
        Ptr ui=*reinterpret_cast<Ptr*>(0x11d8a80);
        Ptr target=ptr(ui,0xfc);
        if (id(target)!=lastFocus) {
            lastFocus=id(target);
            if (eligible(target)) {
                if (worldHome(target)) call(ownedLabel,target,1);
            }
        }
    }
    if (npcReady) npc::update(pc,now,npcReleased);
    finishRestore(pc,now);
    Ptr cell=ptr(pc,0x40);
    // Worn inventory travels with the player. Revalidate the exact worn instance
    // and discard spatial samples from the old cell before handling any grips.
    if (loan.base && loan.cell!=cell && (isWornFist(loan.base) || wornPair.gun==loan.base) &&
        equipped(pc)==loan.base && loan.stack && stacks(pc,loan.base).worn()==loan.stack) {
        loan.cell=cell;
        loan.motion.clear();
        loan.holsterGrace={};
        loan.holdingKeep=false;
        loan.armedKeep=!host::input(loan.hand).keep;
        log("worn_cell_transition base=%08x hand=%d",id(loan.base),loan.hand);
    }
    if (wornPair.gun) {
        const auto glove=wornPair.glove;
        Ptr gun=wornPair.gun;
        Ptr current=equipped(pc);
        if (wornPair.cell!=cell) {
            wornPair.cell=cell;
            wornPair.stowSlot=0;
            wornPair.gripDown=host::input(glove.hand).grip;
        }
        Ptr gloveEntry=itemEntry(pc,glove.form);
        if (wornPair.twoFists && !containsStack(gloveEntry,glove.stack)) {
            loan.before=wornPair.prior;
            clearPair();
        } else if (!gloveEntry ||
            (!wornPair.nativeGun && (loan.base!=gun || loan.cell!=cell))) {
            clearPair();
        } else if (current!=gun || (wornPair.nativeGun && !drawn(pc) && now-wornPair.drawnAt>=650)) {
            const bool resume=wornPair.nativeGun && (!current || current==gun || current==glove.form || id(current)==0x1f4);
            clearPair();
            if (resume) restore(pc,glove);
        } else {
            auto grip=host::input(glove.hand);
            if (grip.tracked && grip.grip && !wornPair.gripDown) {
                wornPair.stowSlot=host::holsterAt(pc,glove.hand);
                wornPair.stowSince=now;
            }
            if (wornPair.stowSlot && (!grip.tracked || !grip.grip ||
                (!wornPair.twoFists && host::reloadHandBusy(pc,glove.hand,gun)) ||
                host::holsterAt(pc,glove.hand)!=wornPair.stowSlot)) wornPair.stowSlot=0;
            if (wornPair.stowSlot && now-wornPair.stowSince>=120) {
                if (loan.before.form==glove.form) loan.before=wornPair.prior;
                clearPair();
                host::finishFistStow(glove.hand);
                log("glove_stowed hand=%d gun=%08x",glove.hand,id(gun));
            } else if (grip.tracked) wornPair.gripDown=grip.grip;
        }
    }
    unsigned grips=0;
    for (int h=0;h<2;++h) {
        auto sample=host::input(h);
        if (sample.tracked && sample.grip) grips|=1u<<h;
    }
    unsigned rising=grips&~pairGrips; pairGrips=grips;
    if (pendingTake.reference) { finishPickup(pc,now); return; }
    if (pairingGesture(pc,now,rising)) return;
    if (loan.base) {
        const bool wornFist=isWornFist(loan.base);
        bool changedWeapon=!loan.equipping && (loan.nativeHolster || wornFist) && equipped(pc)!=loan.base;
        // Equipping the gun from a worn glove first lowers the old weapon. Fallout
        // can report the new gun equipped with weaponOut clear during that animation.
        bool switchingFromGlove=wornPair.gun==loan.base && loan.before.wornFistSlot>=0 &&
            host::input(loan.hand).grip && now-loan.equipSince<1000;
        if (changedWeapon || (loan.nativeHolster && !wornFist && !drawn(pc) && !switchingFromGlove)) {
            int other=1-loan.hand;
            Ptr current=equipped(pc);
            int companionSlot=wornFist && changedWeapon ? host::recentFistDraw(other,current) : 0;
            if (wornFist && changedWeapon && ptr(pc,0x40)==loan.cell &&
                (companionSlot || host::recentHolster(other))) {
                Equipment glove{};
                glove.form=loan.base; glove.stack=loan.stack; glove.hand=loan.hand;
                glove.out=true; glove.wornFistSlot=loan.slot;
                cancel("opposite holster draw");
                followHolster(pc,now);
                if (loan.base && pairGun(pc,glove,loan.hand,loan.base,true)) loan.before=glove;
                else if (!loan.base && companionSlot && pairGun(pc,glove,other,current,true)) {
                    wornPair.nativeGun=true;
                    log("glove_native_draw hand=%d slot=%d form=%08x",other,companionSlot,id(current));
                }
                return;
            }
            cancel("native holster or equipment change");
            return;
        }
        int h=loan.hand;
        auto input=host::input(h);
        if (ptr(pc,0x40)!=loan.cell) { cancel("cell change"); return; }
        if (wornFist && !loan.equipping && now-loan.lastReachSample>=200) {
            loan.lastReachSample=now;
            float physicalCm,wristCm,headToGripCm;
            if (host::fistReach(h,physicalCm,wristCm,headToGripCm) && physicalCm>=loan.reachPeakCm+3) {
                loan.reachPeakCm=physicalCm;
                log("fist_reach base=%08x hand=%d shoulder_to_pickup_cm=%.1f shoulder_to_wrist_cm=%.1f head_to_controller_cm=%.1f",
                    id(loan.base),h,physicalCm,wristCm,headToGripCm);
            }
        }
        int pickupHand=-1;
        if (loan.wearingWithOpenGrip) {
            for (int hand=0;!wornPair.twoFists && hand<2;++hand) {
                auto controller=host::input(hand);
                if (controller.tracked && controller.grip && !(gated&(1u<<hand)) && eligible(host::held(hand))) {
                    pickupHand=hand;
                    break;
                }
            }
            if (!input.grip && pickupHand<0) return;
        }
        Value mode=call(gameplay);
        if (!input.tracked || mode.type!=1 || !mode.number) {
            loan.holsterGrace.lastSlot=0;
            loan.motion.clear(); loan.holdingKeep=false; loan.armedKeep=false; return;
        }
        if (loan.wearingWithOpenGrip) {
            int touched=input.grip ? host::holsterAt(pc,h) : 0;
            if (touched && !physicalStore) {
                restoreSlot(pc,loan.base,loan.stack,loan.slot);
                call(holster);
                unequip(pc,loan.base,loan.stack);
                const auto second=wornPair.glove;
                const bool resume=wornPair.twoFists;
                cancel("put away worn fist");
                if (resume) { clearPair(); restore(pc,second); }
                host::finishFistStow(h);
                return;
            }
            if (touched && storeAtHolster(pc,touched)) {
                host::finishFistStow(h);
                return;
            }
            if (pickupHand>=0) {
                Ptr ref=host::held(pickupHand);
                if (!eligible(ref)) return;
                Equipment previous=equipment(pc);
                previous.out=true;
                previous.hand=h;
                previous.wornFistSlot=loan.slot;
                cancel("new pickup while wearing unarmed weapon");
                gated|=1u<<pickupHand;
                beginPickup(pc,ref,pickupHand,now,previous);
                return;
            }
            loan.wearingWithOpenGrip=false;
        }
        if (loan.equipping && !finishEquip(pc,now)) return;
        const int returnSlot=!input.grip && physicalStore && !wornFist ? host::returnHolsterAt(pc,h,true) : 0;
        if constexpr(host::classicEdition) {
            if (!wornFist && (!input.grip || host::explicitDrawHand()==1-h) && transferGun(pc,h,returnSlot)) return;
        }
        Vec point{},angles{},origin=field<Vec>(pc,0x30);
        bool validPoint=host::pose(h,point,angles) && (point-origin).length()<220;
        if (validPoint) loan.angles=angles;
        if (equipped(pc)==loan.base) loan.clip=physicalMagazine(pc,loan.base,loan.clip.ammo);
        Vec velocity{};
        if (validPoint) velocity=loan.motion.step(point,origin,now);
        else loan.motion.clear();
        if (!validPoint) loan.holsterGrace.lastSlot=0;
        else if (input.grip && physicalStore && !wornFist) {
            int touched=host::returnHolsterAt(pc,h,false);
            if (holsterGraceMs) loan.holsterGrace.sample(touched,now);
        }
        if (!input.grip) {
            // A Pip-Boy assignment can also replace the home while the field
            // copy is held. The exact worn stack owns a slot only if it carries its hotkey.
            if (loan.slot && hotkey(loan.stack)!=loan.slot) {
                Value owner=call(keyOwner,loan.slot);
                if (owner.type==2 && owner.object && ptr(owner.object,0x20)!=loan.base) loan.slot=0;
            }
            if (physicalStore && !wornFist) {
                if (storeAtHolster(pc,returnSlot)) return;
                if (!returnSlot) {
                    int recent=loan.holsterGrace.recent(now,holsterGraceMs);
                    DWORD age=now-loan.holsterGrace.lastTouch;
                    if (recent && storeAtHolster(pc,recent)) {
                        log("holster_grace_release hand=%d touched=%d age_ms=%lu",h,recent,age);
                        return;
                    }
                }
                log("holster_miss hand=%d home=%d touched=%d pose=%d",h,loan.slot,returnSlot,validPoint);
            }
            if (!wornFist && holdToKeep && loan.holdingKeep && input.keep && now-loan.keepSince>=keepHoldMs) {
                if (loan.slot) { restoreSlot(pc,loan.base,loan.stack,loan.slot); call(holster); }
                cancel("kept");
            }
            else if (wornFist) {
                restoreSlot(pc,loan.base,loan.stack,loan.slot);
                loan.wearingWithOpenGrip=true;
                loan.holsterGrace.lastSlot=0;
                loan.motion.clear();
                loan.holdingKeep=false;
                loan.armedKeep=!input.keep;
                log("grip_released_worn base=%08x hand=%d slot=%d",id(loan.base),h,loan.slot);
            }
            else release(pc,validPoint?&point:nullptr,velocity,now);
            return;
        }
        if (!holdToKeep) return;
        if (!input.keep) { loan.armedKeep=true; loan.holdingKeep=false; }
        if (input.keep && loan.armedKeep) {
            if (!loan.holdingKeep) { loan.keepSince=now; loan.holdingKeep=true; }
        }
        return;
    }
    if (restoring.wanted.form) return;
    followHolster(pc,now);
    if (loan.base) return;
    for (int h=0;h<2;++h) {
        auto input=host::input(h);
        if (!input.tracked || !input.grip) continue;
        if (gated&(1u<<h)) continue;
        if (!(reported&(1u<<h))) {
            Vec point{},angles{};
            if (host::pose(h,point,angles)) {
                log("first_grip hand=%d world=%.2f,%.2f,%.2f",h,point.x,point.y,point.z);
                reported|=1u<<h;
            }
        }
        Ptr ref=host::held(h);
        if constexpr(host::classicEdition) {
            ref=catchPulledWeapon(pc,h,now,ref);
        }
        if (!ref || !eligible(ref)) continue;
        Value mode=call(gameplay);
        if (mode.type!=1 || !mode.number) continue;
        gated|=1u<<h;
        beginPickup(pc,ref,h,now,equipment(pc));
        if (loan.base || pendingTake.reference) return;
    }
}
void __cdecl message(Message* msg) {
    if constexpr(host::classicEdition) bodytrace::lifecycle(msg->type,msg->data,msg->length);
    switch (msg->type) {
    case 1: case 2: case 6: case 7: case 8: case 14:
#ifdef FIELD_WEAPONS_CLASSIC
        leftfist::select(nullptr,false);
#endif
        clearPair(); pairDraw={}; pairGrips=3; pulls={};
        host::resetDrops();
        if (host::classicEdition) for (int h=0;h<2;++h) {
            host::setWornFist(h,nullptr);
            host::gripOpened(h);
        }
        nativeHomes={}; homesLoaded=false; lastHomeCheck=0;
        host::takePouchReturn(0); host::takePouchReturn(1);
        watchedReloadForm=nullptr;
        { InventoryGuard guard; pendingEmpty={}; delayedEquip={}; }
        host::forgetHolsters(); npc::reset(); loan={}; flights.clear(); pendingTake={}; restoring={}; reported=0; lastFocus=0; gated=3;
        observedWorldWeapon[0]=observedWorldWeapon[1]=0; lastInputRoute=-1;
        loaded=msg->type==14 || (msg->type==8 && msg->data); return;
    case 20:
        if (!loaded) return;
        if (!initialized) {
            initialized=true; ready=initialize();
            if (host::nativeDrops()) {
                log("version=%s host=%s ready=%d impacts=%d npc_throws=%d player_drops=TTWVR",
                    FIELD_WEAPONS_VERSION,host::version(),ready,hasContact!=nullptr,npcReady);
            } else {
                log("version=%s host=%s ready=%d impacts=%d npc_throws=%d throwable_holsters=%d physical_holstering=%d any_owned_slot=%d hold_to_keep=%d holster_grace_ms=%lu",
                    FIELD_WEAPONS_VERSION,host::version(),ready,hasContact!=nullptr,npcReady,extended,physicalStore,anyOwnedSlot,holdToKeep,holsterGraceMs);
            }
        }
        if (ready) frame();
    }
}
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n,Info* info) {
    if (!n || !info) return false;
    *info={1,"TTWVR Field Weapons",29};
    return !n->isEditor && n->runtime==0x040020d0 && n->version>=6;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n) {
    scripts=static_cast<Scripts*>(n->query(6));
    arrays=static_cast<Arrays*>(n->query(5));
    auto data=static_cast<Data*>(n->query(7));
    auto messages=static_cast<Messages*>(n->query(2));
    if (!scripts || !scripts->compile || !data || !messages) return false;
    makeRef=reinterpret_cast<MakeRef>(data->get(7));
    readRef=reinterpret_cast<ReadRef>(data->get(2));
    if constexpr(host::classicEdition) bodytrace::configure();
    return makeRef && readRef && messages->listen(n->handle(),"NVSE",message);
}
