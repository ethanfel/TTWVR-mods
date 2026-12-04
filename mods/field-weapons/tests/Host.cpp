// SPDX-License-Identifier: GPL-3.0-only
// Run once per installed TTWVR.dll in a fresh 32-bit process.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../src/Host.h"
#include "../src/Game.h"
#include "../src/HostLayout.h"
#include <cassert>
#include <cstdio>
#include <cstring>

namespace {
using Poll = bool (__thiscall*)(void*,host::Ptr);
using TimedPoll = bool (__thiscall*)(void*,int64_t,host::Ptr);
constexpr int64_t expectedTime=0x1234abcd87654321LL;
int calls,timedCalls;
unsigned char timedFrame[0x130]{};
bool result;
bool __fastcall precedingPoll(void*,void*,host::Ptr) {
    ++calls;
    return result;
}
bool __fastcall precedingTimedPoll(void* self,void*,int64_t displayTime,host::Ptr frame) {
    assert(self==&timedCalls && displayTime==expectedTime && frame==timedFrame);
    ++timedCalls;
    return result;
}
void writeBytes(void* address,const void* bytes,unsigned length) {
    DWORD old,discard;
    assert(VirtualProtect(address,length,PAGE_EXECUTE_READWRITE,&old));
    std::memcpy(address,bytes,length);
    assert(VirtualProtect(address,length,old,&discard));
    FlushInstructionCache(GetCurrentProcess(),address,length);
}
}

// Run the original conditional jump in this disposable process. A return at each
// successor stands in for the rest of the game. EBP points at a mock reload frame.
extern "C" void exercisePouch(void* site,void* frame,int inside);
asm("_exercisePouch: pushl %ebp; movl 12(%esp),%ebp; movl 8(%esp),%edx;"
    "cmpl $0,16(%esp); call *%edx; popl %ebp; ret");

// Enter the real 1.2 release sequence after the native code resolves the pouch
// center into EAX. Its distance call cleans up six earlier arguments as well.
extern "C" int releaseMagazineAt(void* site,void* frame,const Vec* pouch);
asm("_releaseMagazineAt: pushl %ebp; movl 12(%esp),%ebp; movl 8(%esp),%edx;"
    "movl 16(%esp),%eax; pushl $.LpouchExit; subl $24,%esp; jmp *%edx;"
    ".LpouchExit: popl %ebp; ret");

void testMagazineDistances(host::Ptr base) {
    constexpr unsigned site=0x3f9ac3;
    unsigned char frame[0x2300]{},ammo[0x10]{},gun[0x10]{};
    auto top=frame+sizeof frame;
    auto ammoPtr=ammo;
    ammo[4]=0x29;
    const unsigned id=0x4485;
    std::memcpy(ammo+0xc,&id,4);
    std::memcpy(top-0x1894,&ammoPtr,4);
    const Vec pouch{50,20,10},inside{51,20,10},outside{100,20,10},dock{50,36,10};
    const float units=8.f;
    std::memcpy(top-0x1840,&units,4);
    std::memcpy(top-0x1db4,&dock,sizeof dock);
    const unsigned char radiusOne[]{0xd9,0xe8,0xc3}; // fld1, ret
    writeBytes(base+0x3dd320,radiusOne,sizeof radiusOne);
    const unsigned char accepted[]{0xb8,1,0,0,0,0xc3},dropped[]{0x31,0xc0,0xc3};
    writeBytes(base+site+6,dropped,sizeof dropped);
    writeBytes(base+site+6+0x82,accepted,sizeof accepted);
    *reinterpret_cast<host::Ptr*>(base+0x1cfa894)=gun;
    auto release=[&](bool field, Vec hand, Vec magazine, int count, bool accepted) {
        *reinterpret_cast<host::Ptr*>(base+0x19187f8)=field ? gun : nullptr;
        auto& rounds=*reinterpret_cast<int*>(base+0x1cfaa20);
        rounds=count;
        std::memcpy(top-0x1960,&hand,sizeof hand);
        std::memcpy(top-0x199c,&magazine,sizeof magazine);
        assert(releaseMagazineAt(base+0x3f9a69,top,&pouch)==int(accepted));
        assert(host::takePouchReturn(0)==(accepted && count ? id : 0));
        assert(host::takePouchReturn(0)==0 && rounds==count);
    };
    release(true,outside,inside,7,true);
    release(true,outside,dock,7,true);
    release(true,inside,outside,7,true);
    release(true,outside,outside,7,false);
    release(true,outside,{58,20,10},7,false); // exactly at native radius
    release(true,outside,inside,0,true);
    release(false,outside,inside,7,false);
    release(false,inside,outside,7,true);
    *reinterpret_cast<host::Ptr*>(base+0x1cfa894)=nullptr;
}

void testPouch(host::Ptr base,unsigned magSite,unsigned spareSite,int offset,
               unsigned magazineRounds,unsigned spareRounds) {
    assert(host::observePouchReturns());
    unsigned char frame[0x2000]{}, ammo[0x10]{};
    // Independent expectations from each host's magazine/spare drop arguments.
    auto ammoPtr=ammo;
    std::memcpy(frame+sizeof frame-offset,&ammoPtr,sizeof ammoPtr);
    ammo[4]=0x29;
    unsigned id=0x4241;
    std::memcpy(ammo+0xc,&id,4);
    for (unsigned kind=0;kind<2;++kind) {
        unsigned site=kind ? spareSite : magSite;
        auto rounds=reinterpret_cast<int*>(base+(kind ? spareRounds : magazineRounds));
        const unsigned char ret=0xc3;
        writeBytes(base+site+6,&ret,1);
        writeBytes(base+site+6+(kind?0xe4:0x82),&ret,1);
        for (int count : {0,7}) for (int inside : {0,1}) {
            *rounds=count;
            exercisePouch(base+site,frame+sizeof frame,inside);
            assert(host::takePouchReturn(kind)==(inside && count ? id : 0));
            assert(host::takePouchReturn(kind)==0 && *rounds==count);
        }
    }
}

void testChamber(host::Ptr base,const host::detail::ReloadLayout* reload) {
    static unsigned char pistol{};
    auto tracks=[](host::Ptr gun) { return gun==&pistol; };
    if (!reload) { assert(!host::installChamberCheck(tracks)); return; }
    host::Ptr sites[]{base+reload->fireCheck,base+reload->dryCheck};
    int original[2];
    for (int i=0;i<2;++i) std::memcpy(&original[i],sites[i]+1,4);
    const int foreign=original[1]+1;
    writeBytes(sites[1]+1,&foreign,4);
    assert(!host::installChamberCheck(tracks) && !std::memcmp(sites[0]+1,&original[0],4));
    writeBytes(sites[1]+1,&original[1],4);
    assert(host::installChamberCheck(tracks) && host::installChamberCheck(tracks));

    // Isolate the host's existing veto from the additional check in this mock process.
    const unsigned char allow[]{0x30,0xc0,0xc3}, veto[]{0xb0,0x01,0xc3};
    auto native=base+reload->veto;
    unsigned char saved[sizeof allow];
    std::memcpy(saved,native,sizeof saved);
    auto active=reinterpret_cast<host::Ptr*>(base+reload->gun);
    auto mag=reinterpret_cast<host::Ptr*>(base+reload->magazine);
    auto slide=reinterpret_cast<host::Ptr*>(base+reload->slide);
    *mag=*slide=&pistol;
    base[reload->active]=1;
    *reinterpret_cast<int*>(base+reload->rounds)=8;
    for (auto site:sites) {
        int rel;
        std::memcpy(&rel,site+1,4);
        auto blocked=reinterpret_cast<bool (__cdecl*)()>(site+5+rel);
        writeBytes(native,allow,sizeof allow);
        *active=&pistol;
        base[reload->chambered]=0;
        assert(blocked());
        base[reload->chambered]=1;
        assert(!blocked());
        base[reload->chambered]=0;
        base[reload->openBolt]=1;
        assert(!blocked()); // open-bolt profile
        base[reload->openBolt]=0;
        base[reload->cylinder]=1;
        assert(!blocked()); // cylinder tracks individual chambers
        base[reload->cylinder]=0;
        *reinterpret_cast<int*>(base+reload->magazineState)=4;
        assert(!blocked()); // native magazine ejection
        *reinterpret_cast<int*>(base+reload->magazineState)=0;
        *slide=nullptr;
        assert(!blocked()); // no physical slide
        *slide=&pistol;
        *active=base;
        assert(!blocked()); // another gun is active
        *active=nullptr;
        assert(!blocked());
        writeBytes(native,veto,sizeof veto);
        assert(blocked()); // original veto always wins
    }
    writeBytes(native,saved,sizeof saved);
    *active=*mag=*slide=nullptr;
    base[reload->active]=0;
}

unsigned char nativeRecord[0x128]{};
int updates;
bool __cdecl fakeNativeTick(host::Ptr record,double time) {
    assert(record==nativeRecord && time==14.25);
    ++updates;
    return updates%2!=0;
}
void testNative(host::Ptr base) {
    auto site=base+0x4d7422;
    unsigned char wrong=0xcc,expected=*site;
    writeBytes(site,&wrong,1);
    assert(!host::connect() && !host::nativeDrops());
    writeBytes(site,&expected,1);
    assert(host::connect() && host::connect() && host::nativeDrops());
    assert(!std::strcmp(host::version(),"1.2"));
    unsigned char jump[]={0xe9,0,0,0,0};
    auto native=base+0x4d5ed0;
    unsigned rel=reinterpret_cast<uintptr_t>(fakeNativeTick)-reinterpret_cast<uintptr_t>(native+5);
    std::memcpy(jump+1,&rel,sizeof rel);
    writeBytes(native,jump,sizeof jump);
    int dst;
    std::memcpy(&dst,site+1,4);
    auto tick=reinterpret_cast<bool (__cdecl*)(host::Ptr,double)>(site+5+dst);
    unsigned ids[]={0xff000123,0x434f};
    Vec velocity{0,140,0};
    double born=13.0;
    std::memcpy(nativeRecord,ids,sizeof ids);
    std::memcpy(nativeRecord+0x14,&velocity,sizeof velocity);
    std::memcpy(nativeRecord+0x50,&born,sizeof born);
    std::memcpy(nativeRecord+0x58,&born,sizeof born);
    assert(tick(nativeRecord,14.25) && !tick(nativeRecord,14.25));
    host::DropBatch events;
    assert(host::drainDrops(events)==1 && host::drainDrops(events)==0 && updates==2);
    assert(events[0].reference==ids[0] && events[0].base==ids[1] && events[0].velocity.y==2.f);
    auto pickup=[](host::Ptr,bool) {};
    auto restore=[](host::Ptr,host::Ptr,host::Ptr) { return true; };
    auto restoreSite=base+0x26221b, takeSite=base+0x88fe36;
    host::Ptr sites[]={takeSite,restoreSite,base+0x4d391e,base+0x132226};
    unsigned char saved[4][5];
    for (unsigned i=0;i<4;++i) std::memcpy(saved[i],sites[i],5);
    for (unsigned i=0;i<4;++i) {
        writeBytes(sites[i],&wrong,1);
        assert(!host::observeNativeInventory(pickup,restore));
        writeBytes(sites[i],saved[i],1);
        for (unsigned j=0;j<4;++j) assert(!std::memcmp(sites[j],saved[j],5));
    }
    assert(host::observeNativeInventory(pickup,restore));
    std::memcpy(&dst,restoreSite+1,4);
    assert(restoreSite+5+dst==reinterpret_cast<host::Ptr>(+restore));
    testPouch(base,0x3f9ac3,0x3fc55c,0x1894,0x1cfaa20,0x1cfab5c);
    testMagazineDistances(base);
    std::puts("TTWVR 1.2 native release, field magazine distances and both ammo-pouch paths passed");
}

void testClassicOwnership(host::Ptr base) {
    // The test process has no Fallout player. Supply only the two host getters
    // called by this dispatch, with the same ABI as the real DLL.
    static unsigned char settings[0x60],form[0x140],ref[0x90];
    auto getSettings=[]() -> host::Ptr { return settings; };
    auto heldForm=[](int) -> host::Ptr { return form; };
    auto jump=[&](unsigned site,uintptr_t to) {
        unsigned char bytes[5]={0xe9};
        unsigned rel=to-reinterpret_cast<uintptr_t>(base+site+5);
        std::memcpy(bytes+1,&rel,4);
        writeBytes(base+site,bytes,5);
    };
    jump(0xcb44,reinterpret_cast<uintptr_t>(+getSettings));
    jump(0xcb6c,reinterpret_cast<uintptr_t>(+heldForm));
    settings[0x54]=1;
    auto menu=base+0x4d109a;
    const unsigned char invalid=0xcc,original=menu[0];
    writeBytes(menu,&invalid,1);
    assert(!host::enableClassicDrops() && settings[0x54]==1);
    writeBytes(menu,&original,1);
    auto stowPush=base+0x263999;
    const unsigned char originalPush=*stowPush;
    writeBytes(stowPush,&invalid,1);
    assert(!host::enableClassicDrops() && settings[0x54]==1);
    writeBytes(stowPush,&originalPush,1);
    assert(host::enableClassicDrops() && settings[0x54]==0);
    auto favourites=reinterpret_cast<host::Ptr*>(base+0x19187c4);
    auto remembered=reinterpret_cast<host::Ptr*>(base+0x153e338);
    favourites[5]=form; favourites[6]=form; remembered[5]=ref; remembered[6]=form;
    host::forgetReleasedFavourite(7,ref);
    assert(favourites[6]==form && remembered[6]==form);
    host::forgetReleasedFavourite(7,form);
    assert(favourites[5]==form && !favourites[6]);
    assert(remembered[5]==ref && !remembered[6]);
    favourites[5]=remembered[5]=nullptr;
    auto dest=[&](unsigned rva) {
        int relative;
        std::memcpy(&relative,base+rva+1,4);
        return base+rva+5+relative;
    };
    auto haptics=base+0x280e50;
    unsigned char originalCall=*haptics;
    writeBytes(haptics,&invalid,1);
    assert(!host::enableWornMelee() && dest(0x25bd40)==base+0x1735f &&
           dest(0x2856c6)==base+0x16aef);
    writeBytes(haptics,&originalCall,1);
    assert(host::enableWornMelee() && dest(0x2856c6)==dest(0x280e50));
    auto nativeDrawn=[](int kind) { return kind==1; };
    static bool nativeLeft;
    auto nativeHand=[]() { return nativeLeft; };
    jump(0x1735f,reinterpret_cast<uintptr_t>(+nativeDrawn));
    jump(0x16aef,reinterpret_cast<uintptr_t>(+nativeHand));
    auto active=reinterpret_cast<bool (__cdecl*)(int)>(dest(0x25bd40));
    auto meleeLeft=reinterpret_cast<bool (__cdecl*)()>(dest(0x2856c6));
    assert(!active(0) && active(1) && !meleeLeft());
    nativeLeft=true;
    assert(meleeLeft());

    // With no paired glove even a native dual-wield melee hit must retain
    // the original inventory entry and the complete contact arguments.
    static unsigned char actor, target, secondEntry;
    static Vec a{1,2,3}, b{4,5,6}, c{7,8,9};
    static int calls{};
    auto hit=[](host::Ptr pc,host::Ptr t,int limb,const Vec* p,const Vec* q,
                int power,int world,const Vec* r,int kind) {
        assert(pc==&actor && t==&target && limb==6 && p==&a && q==&b &&
               power==2 && world==1 && r==&c && kind==3);
        ++calls;
    };
    auto entryForSecond=[]()->host::Ptr { return &secondEntry; };
    jump(0x284690,reinterpret_cast<uintptr_t>(+hit));
    jump(0x1b21b,reinterpret_cast<uintptr_t>(+entryForSecond));
    reinterpret_cast<decltype(+hit)>(dest(0x289596))(&actor,&target,6,&a,&b,2,1,&c,3);
    assert(calls==1 && reinterpret_cast<decltype(+entryForSecond)>(dest(0x2846f6))()==&secondEntry);

    static int stows{};
    auto putAway=[](host::Ptr) { ++stows; return true; };
    jump(0x25e690,reinterpret_cast<uintptr_t>(+putAway));
    auto autoStow=reinterpret_cast<bool (__cdecl*)(host::Ptr)>(dest(0x26399a));
    unsigned char pc[0x70]{},process[0x120]{},entry[12]{},other[12]{};
    auto link=[](host::Ptr p,host::Ptr to) { std::memcpy(p,&to,sizeof to); };
    link(pc+0x68,process); link(process+0x114,entry); link(entry+8,form);
    // Use the real gate, bank-resolved inventory row, pull and commit call
    // sites. Stand in only for game inventory, audio and actor equipment.
#ifdef FIELD_WEAPONS_HOST_TEST
    game::testPlayer=pc;
#endif
    static unsigned char companion[0x140],manager[0x60],frame[0x40];
    companion[4]=0x28;
    static int resolvedSlot,drawHand,equips;
    static bool permitDraw;
    auto resolveSlot=[](host::Ptr,int slot,host::Ptr row) {
        resolvedSlot=slot;
        std::memset(row,0,20);
        *reinterpret_cast<host::Ptr*>(row)=companion;
        row[0xd]=1;
        return true;
    };
    auto prepare=[]() ->host::Ptr { return manager; };
    auto mark=[](host::Ptr) {};
    auto originalHand=[](int) { return false; };
    auto secondary=[](int,host::Ptr) { return false; };
    auto equip=[](host::Ptr,host::Ptr) { ++equips; return true; };
    auto draw=[](int hand,host::Ptr weapon) { assert(weapon==companion); drawHand=hand; return permitDraw; };
    jump(0x69f6,reinterpret_cast<uintptr_t>(+resolveSlot));
    jump(0x17102,reinterpret_cast<uintptr_t>(+prepare));
    jump(0x31f20,reinterpret_cast<uintptr_t>(+mark));
    jump(0x2d038,reinterpret_cast<uintptr_t>(+originalHand));
    jump(0x30ba7,reinterpret_cast<uintptr_t>(+secondary));
    jump(0x29951,reinterpret_cast<uintptr_t>(+equip));
    jump(0xbc26,reinterpret_cast<uintptr_t>(+draw));
    static bool allowPull;
    static unsigned gripMask;
    auto update=[](host::Ptr,host::Ptr,int,bool,host::Ptr,const unsigned char* grips,unsigned lo,unsigned hi,bool allow) {
        assert(lo==23 && hi==42);
        allowPull=allow; gripMask=grips[0]+2*grips[1];
    };
    jump(0x25a2e0,reinterpret_cast<uintptr_t>(+update));
    auto tickHolsters=reinterpret_cast<decltype(+update)>(dest(0x2635f8));
    auto handGate=reinterpret_cast<decltype(+originalHand)>(dest(0x25a702));
    auto gate=reinterpret_cast<bool (__cdecl*)(host::Ptr,int,int)>(base+0x25b050);
    auto preview=reinterpret_cast<decltype(+equip)>(dest(0x25a928));
    auto pull=reinterpret_cast<void (__cdecl*)(int,int,host::Ptr,host::Ptr,int,int,int,int,int,int)>(dest(0x25a64e));
    for (int hand:{0,1}) {
        int before=stows;
        host::setWornFist(hand,form);
        assert(!autoStow(pc) && stows==before);
        int free=1-hand;
        assert(handGate(free) && !handGate(hand));
        const unsigned char both[]{1,1};
        auto& pending=*reinterpret_cast<int*>(base+0x132b150+8*free);
        pending=5;
        tickHolsters(frame,pc,0,true,form,both,23,42,false);
        assert(allowPull && gripMask==(1u<<free));
        pending=-1;
        const unsigned char neither[]{0,0};
        tickHolsters(frame,pc,0,true,form,neither,23,42,false);
        assert(!allowPull && !gripMask);
        tickHolsters(frame,pc,1,true,companion,both,23,42,false);
        assert(!allowPull && gripMask==3);
        assert(!preview(pc,nullptr));
        // Slot indices are zero-based in the wheel. The mine and grenade
        // share slot 6, and the rifle and Ripper share slot 7.
        for (auto [kind,slot]:{std::pair{13,5},std::pair{10,5},std::pair{1,6},std::pair{6,6}}) {
            companion[0xf4]=static_cast<unsigned char>(kind);
            assert(gate(pc,slot,free) && !gate(pc,slot,hand) && resolvedSlot==slot);
            auto count=equips;
            permitDraw=true; drawHand=-1;
            pull(free,slot,frame,pc,0,1,0,0,0,0);
            assert(equips==count+1 && drawHand==free && host::recentFistDraw(free,companion)==slot+1);
            host::forgetHolsters();
            // The previous pull left this slot selected. A failed draw must
            // still produce no glove-pair event.
            permitDraw=false;
            pull(free,slot,frame,pc,0,1,0,0,0,0);
            assert(!host::recentFistDraw(free,companion));
        }
        companion[0xf4]=0;
        assert(!gate(pc,5,free));
        link(entry+8,other);
        assert(autoStow(pc) && stows==before+1);
        assert(!handGate(free) && preview(pc,nullptr));
        host::setWornFist(hand,nullptr);
        link(entry+8,form);
        assert(autoStow(pc) && stows==before+2);
    }
    std::puts("Classic: MFC Cluster, Frag Grenade, Ripper and rifle glove-side draw checks passed for both hands");
    auto toggle=reinterpret_cast<void (__thiscall*)(host::Ptr,int)>(dest(0x4d109a));
    toggle(settings,1);
    assert(settings[0x54]==0);
    auto candidate=reinterpret_cast<host::Ptr (__cdecl*)(int)>(dest(0x88fdc2));
    ref[4]=0x3a; form[4]=0x28;
    *reinterpret_cast<host::Ptr*>(ref+0x20)=form;
    base[0x182ca0d]=1;
    *reinterpret_cast<int*>(base+0x1328050)=0;
    *reinterpret_cast<host::Ptr*>(base+0x182d7e8)=ref;
    assert(candidate(0)==nullptr && candidate(1)==form);
    form[4]=0x29;
    assert(candidate(0)==form); // ammo and other non-weapons use native dispatch
    form[4]=0x28; form[9]=4;
    assert(candidate(0)==form); // quest weapon
    base[0x182ca0d]=0;
}

int wmain(int argc,wchar_t** argv) {
    host::ReloadState saved{};
    saved.magazine=0;
    for (int chamber : {0,1}) {
        saved.chamber=chamber;
        for (int rounds : {0,1,7}) {
            saved.live=rounds; saved.magazine=0; saved.magazineRounds=0;
            assert(saved.reconcileMagazine()==(rounds>1));
            assert(saved.live==rounds && saved.chamber==chamber);
            assert(saved.magazineRounds==(rounds>1 ? rounds-chamber : 0));
            assert(!saved.reconcileMagazine());
        }
    }
    if (argc!=2) return 2;
    auto base=reinterpret_cast<host::Ptr>(LoadLibraryW(argv[1]));
    if (!base) { std::printf("LoadLibrary failed: %lu\n",GetLastError()); return 3; }
    auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(base+dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp==0x6b0f3ded && !host::classicEdition) { testNative(base); return 0; }
    const host::detail::Layout* layout=nullptr;
    for (const auto& candidate:host::detail::layouts)
        if (candidate.timestamp==nt->FileHeader.TimeDateStamp) layout=&candidate;
    assert(layout && nt->OptionalHeader.SizeOfImage==layout->imageSize);
    const auto* reload=layout->reload;
    void** slots[]{reinterpret_cast<void**>(base+layout->xrTable)+6,
                   reinterpret_cast<void**>(base+layout->vrTable)+6};
    auto prior=reinterpret_cast<void*>(precedingPoll);
    for (auto slot : slots) writeBytes(slot,&prior,sizeof prior);

    auto scheduledSlot=reinterpret_cast<void**>(base+layout->xrTable)+36;
    auto vrScheduledSlot=reinterpret_cast<void**>(base+layout->vrTable)+36;
    auto originalVrScheduled=*vrScheduledSlot;
    auto originalScheduled=*scheduledSlot;
    auto timedPrior=reinterpret_cast<void*>(precedingTimedPoll);
    if (layout->timedMode) writeBytes(scheduledSlot,&timedPrior,sizeof timedPrior);
    auto take=base+layout->take;
    const unsigned char original=*take,invalid=0;
    writeBytes(take,&invalid,1);
    assert(!host::connect() && *slots[0]==prior && *slots[1]==prior);
    writeBytes(take,&original,1);
    assert(host::connect() && host::connect());
    assert(std::strcmp(host::version(),layout->version)==0);
    auto actionCall=base+layout->holsterActionCall;
    int originalTarget, target;
    std::memcpy(&originalTarget,actionCall+1,4);
    const int foreign=originalTarget+1;
    writeBytes(actionCall+1,&foreign,4);
    assert(!host::observeHolsters());
    std::memcpy(&target,actionCall+1,4);
    assert(target==foreign && !host::recentHolster(0) && !host::recentHolster(1));
    writeBytes(actionCall+1,&originalTarget,4);
    assert(host::observeHolsters() && host::observeHolsters());
    std::memcpy(&target,actionCall+1,4);
    assert(target!=originalTarget);
    auto exactSlot=[](host::Ptr gun) { return gun[0] ? 6 : -1; };
    assert(host::observeReloadSlots(exactSlot)==(reload!=nullptr));
    if (reload) {
        auto site=base+reload->saveSlotCall;
        int disp;
        std::memcpy(&disp,site+1,4);
        auto resolve=reinterpret_cast<int (__cdecl*)(host::Ptr)>(site+5+disp);
        unsigned char field=0,holstered=1;
        assert(resolve(&field)==-1 && resolve(&holstered)==6);
    }
    unsigned char gun[16]{},ammo[16]{};
    const unsigned gunID=0x1735d4, ammoID=0x4241;
    std::memcpy(gun+0xc,&gunID,sizeof gunID);
    std::memcpy(ammo+0xc,&ammoID,sizeof ammoID);
    host::ReloadState empty{};
    assert(host::rememberEmptyHolster(gun,ammo,1,empty)==(reload!=nullptr));
    assert(!host::rememberEmptyHolster(gun,ammo,1,empty));
    if (reload) {
        host::ReloadState loaded{};
        loaded.live=loaded.magazineRounds=7;
        assert(host::rememberReload(gun,ammo,loaded,2));
        assert(!host::rememberEmptyHolster(gun,ammo,2,empty));
        assert(!host::rememberEmptyHolster(gun,ammo,3,loaded));
        empty.magazine=0;
        assert(host::rememberEmptyHolster(gun,ammo,3,empty));
        using Find=host::Ptr (__cdecl*)(unsigned,int);
        auto find=reinterpret_cast<Find>(base+reload->find);
        auto record=find(gunID,1);
        unsigned savedAmmo{};
        host::ReloadState read{};
        assert(host::readHolsterReload(gun,2,savedAmmo,read) && savedAmmo==ammoID && read.live==7);
        // Reproduce the no-reserve records created by TTWVR itself.
        std::memset(record+8,0,4);
        assert(!host::rememberEmptyHolster(gun,ammo,2,empty)); // seven rounds still belong here
        std::memset(find(gunID,2)+8,0,4);
        assert(host::rememberEmptyHolster(gun,ammo,3,host::ReloadState{}));
        assert(host::readHolsterReload(gun,3,savedAmmo,read) && savedAmmo==ammoID && read.magazine==0);
        assert(!host::readHolsterReload(gun,4,savedAmmo,read));
    }
    testChamber(base,reload);
    const bool v119=layout->timestamp==0x6b0b6d02;
    testPouch(base,layout->magazineReturn,layout->spareReturn,
              host::classicEdition ? 0x1894 : v119 ? 0x18b8 : reload ? 0x1730 : 0x17b4,
              host::classicEdition ? 0x1cfaa20 : v119 ? 0x1c9f3b0 : reload ? 0x1c12130 : 0x19f6810,
              host::classicEdition ? 0x1cfab5c : v119 ? 0x1c9f4ec : reload ? 0x1c1226c : 0x19f694c);
    if (host::classicEdition) { testMagazineDistances(base); testClassicOwnership(base); }
    for (auto slot : slots) {
        assert(*slot!=prior);
        auto poll=reinterpret_cast<Poll>(*slot);
        for (int hand : {0,1}) {
            unsigned char frame[0x130]{};
            frame[0x12c]=1;
            frame[0x40+hand*0x40+0x1c]=frame[0x40+hand*0x40+0x1d]=1;
            float grip=.75f;
            std::memcpy(frame+0x118+hand*4,&grip,sizeof grip);
            frame[0x120+hand*5]=1;
            int before=calls;
            result=true;
            assert(poll(nullptr,frame) && calls==before+1);
            auto in=host::input(hand);
            assert(in.tracked && in.grip && in.keep && !host::input(1-hand).tracked);
            result=false;
            assert(!poll(nullptr,frame) && !host::input(hand).tracked);
        }
    }
    assert(*vrScheduledSlot==originalVrScheduled && !host::timedInputActive());
    if (layout->timedMode) {
        assert(*scheduledSlot!=timedPrior);
        auto scheduled=reinterpret_cast<TimedPoll>(*scheduledSlot);
        auto regular=reinterpret_cast<Poll>(*slots[0]);
        base[layout->manager+layout->timedMode]=1;
        assert(host::timedInputActive());
        unsigned char neutral[sizeof timedFrame]{};
        for (int hand : {0,1}) {
            std::memset(timedFrame,0,sizeof timedFrame);
            timedFrame[0x12c]=1;
            timedFrame[0x40+hand*0x40+0x1c]=timedFrame[0x40+hand*0x40+0x1d]=1;
            float grip=1.f;
            std::memcpy(timedFrame+0x118+hand*4,&grip,sizeof grip);
            timedFrame[0x120+hand*5]=1;
            int before=timedCalls;
            result=true;
            assert(scheduled(&timedCalls,expectedTime,timedFrame));
            assert(regular(nullptr,neutral)); // A regular poll must not erase the scheduled grip.
            auto held=host::input(hand);
            assert(held.tracked && held.grip && held.keep && !host::input(1-hand).tracked);
            std::memset(timedFrame+0x118+hand*4,0,sizeof grip);
            timedFrame[0x120+hand*5]=0;
            assert(scheduled(&timedCalls,expectedTime,timedFrame));
            auto released=host::input(hand);
            assert(released.tracked && !released.grip && !released.keep);
            result=false;
            assert(!scheduled(&timedCalls,expectedTime,timedFrame));
            assert(!host::input(hand).tracked && timedCalls==before+3);
        }
        base[layout->manager+layout->timedMode]=0;
        result=true;
        assert(!host::timedInputActive() && regular(nullptr,timedFrame) && host::input(1).tracked);
    } else {
        assert(*scheduledSlot==originalScheduled);
    }
    std::printf("TTWVR %s: input, reload, chamber compatibility and pouch checks passed\n",host::version());
    return 0;
}
