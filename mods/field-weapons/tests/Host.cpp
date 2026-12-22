// SPDX-License-Identifier: GPL-3.0-only
// Run once per installed TTWVR.dll in a fresh 32-bit process.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "../src/Host.h"
#include "../src/Game.h"
#include "../src/HostLayout.h"
#ifdef FIELD_WEAPONS_HOST_TEST
#include "../src/LeftFist.h"
#endif
#include <cassert>
#include <cstdio>
#include <cstring>

// The original routine that a test runs inside its own frame when 1.3.4 has it inline.
extern "C" void exerciseVatsMenu(void* site,void* controls,void* pad);
asm(R"(
_exerciseVatsMenu:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp), %edx
    movl 24(%esp), %esi
    movl 28(%esp), %edi
    subl $0x204, %esp
    movl $.LvatsMenuDone, (%esp)
    movl $0, 0x18(%esp)
    movl $0, 0x1c(%esp)
    movl $0, 0x20(%esp)
    movl $0, 0x24(%esp)
    movl %edi, 0x1f0(%esp)
    movl $0x2000, %ebp
    pushl $0
    jmp *%edx
.LvatsMenuDone:
    movl 0x1ec(%esp), %edi
    movl 0x14(%esp), %eax
    movl %eax, (%edi)
    movl 0x18(%esp), %eax
    movl %eax, 4(%edi)
    addl $0x200, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
)");

namespace {
const host::detail::NativeLayout* native;
// Functions that only the test replaces, and the drop arguments read from each host.
struct Expected {
    unsigned timestamp, resolveSlot, holsterGate, vrManager, slotMark, settingsPointer, vatsMenu, vatsMenuEnd;
    int ammo; unsigned spans[2], magazineRounds, spareRounds;
};
constexpr Expected expectedHosts[]{
    {0x6b0f3ded,0x69f6,0x25b050,0x17102,0x31f20,0,0,0,0x1894,{0x82,0xe4},0x1cfaa20,0x1cfab5c},
    {0x6b28607c,0x964b0,0x181860,0x5f4780,0x92d10,0x1319c90,0x5ea8dc,0x5ea9fe,0x1a18,{0xad,0x122},0x1a8540c,0x1a85564}};
const Expected* expected;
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
               unsigned magazineRounds,unsigned spareRounds,unsigned magazineSpan=0x82,unsigned spareSpan=0xe4) {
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
        writeBytes(base+site+6+(kind?spareSpan:magazineSpan),&ret,1);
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
    auto site=base+native->dropTick.site;
    unsigned char wrong=0xcc,originalByte=*site;
    writeBytes(site,&wrong,1);
    assert(!host::connect() && !host::nativeDrops());
    writeBytes(site,&originalByte,1);
    assert(host::connect() && host::connect() && host::nativeDrops());
    assert(!std::strcmp(host::version(),native->version));
    unsigned char jump[]={0xe9,0,0,0,0};
    auto hostTick=base+native->dropTick.target;
    unsigned rel=reinterpret_cast<uintptr_t>(fakeNativeTick)-reinterpret_cast<uintptr_t>(hostTick+5);
    std::memcpy(jump+1,&rel,sizeof rel);
    writeBytes(hostTick,jump,sizeof jump);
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
    host::Ptr sites[]={base+native->take.site,base+native->restore.site,base+native->remove.site,
                       base+native->removedSlot.site,base+native->restoreHolstered.site};
    const unsigned hooks=native->restoreHolstered.site ? 5 : 4;
    unsigned char saved[5][5];
    for (unsigned i=0;i<hooks;++i) std::memcpy(saved[i],sites[i],5);
    for (unsigned i=0;i<hooks;++i) {
        writeBytes(sites[i],&wrong,1);
        assert(!host::observeNativeInventory(pickup,restore));
        writeBytes(sites[i],saved[i],1);
        for (unsigned j=0;j<hooks;++j) assert(!std::memcmp(sites[j],saved[j],5));
    }
    assert(host::observeNativeInventory(pickup,restore));
    for (unsigned i=1;i<hooks;i+=3) { // both restore calls
        std::memcpy(&dst,sites[i]+1,4);
        assert(sites[i]+5+dst==reinterpret_cast<host::Ptr>(+restore));
    }
    testPouch(base,native->pouch.branches[0],native->pouch.branches[1],expected->ammo,expected->magazineRounds,
              expected->spareRounds,expected->spans[0],expected->spans[1]);
    if (native->pouch.handDistanceOnly) testMagazineDistances(base);
    std::printf("TTWVR %s native release%s and both ammo-pouch paths passed\n",native->version,
                native->pouch.handDistanceOnly ? ", field magazine distances" : "");
}

void testClassicOwnership(host::Ptr base,const host::detail::Layout& layout) {
    // The test process has no Fallout player. Supply only the two host getters
    // called by this dispatch, with the same ABI as the real DLL.
    static unsigned char settings[0x660],form[0x140],ref[0x90];
    auto getSettings=[]() -> host::Ptr { return settings; };
    auto heldForm=[](int) -> host::Ptr { return form; };
    auto jump=[&](unsigned site,uintptr_t to) {
        unsigned char bytes[5]={0xe9};
        unsigned rel=to-reinterpret_cast<uintptr_t>(base+site+5);
        std::memcpy(bytes+1,&rel,4);
        writeBytes(base+site,bytes,5);
    };
    const auto& at=native->classic;
    jump(native->settings,reinterpret_cast<uintptr_t>(+getSettings));
    if (expected->settingsPointer) *reinterpret_cast<host::Ptr*>(base+expected->settingsPointer)=settings;
    jump(at.candidate.target,reinterpret_cast<uintptr_t>(+heldForm));
    settings[0x54]=1;
    auto menu=base+at.settingsMenu.site;
    const unsigned char invalid=0xcc,original=menu[0];
    writeBytes(menu,&invalid,1);
    assert(!host::enableClassicDrops() && settings[0x54]==1);
    writeBytes(menu,&original,1);
    auto stowPush=base+at.autoStow.site-1;
    const unsigned char originalPush=*stowPush;
    writeBytes(stowPush,&invalid,1);
    assert(!host::enableClassicDrops() && settings[0x54]==1);
    writeBytes(stowPush,&originalPush,1);
    assert(host::enableClassicDrops() && settings[0x54]==0);
    auto favourites=reinterpret_cast<host::Ptr*>(base+at.favourites);
    auto remembered=reinterpret_cast<host::Ptr*>(base+at.remembered);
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
    auto haptics=base+at.leftHanded[1].site;
    unsigned char originalCall=*haptics;
    writeBytes(haptics,&invalid,1);
    assert(!host::enableWornMelee() && dest(at.drawnWeapon.site)==base+at.drawnWeapon.target &&
           dest(at.leftHanded[0].site)==base+at.leftHanded[0].target);
    writeBytes(haptics,&originalCall,1);
    assert(host::enableWornMelee() && dest(at.leftHanded[0].site)==dest(at.leftHanded[1].site));
    auto nativeDrawn=[](int kind) { return kind==1; };
    static bool nativeLeft;
    auto nativeHand=[]() { return nativeLeft; };
    jump(at.drawnWeapon.target,reinterpret_cast<uintptr_t>(+nativeDrawn));
    jump(at.leftHanded[0].target,reinterpret_cast<uintptr_t>(+nativeHand));
    auto active=reinterpret_cast<bool (__cdecl*)(int)>(dest(at.drawnWeapon.site));
    auto meleeLeft=reinterpret_cast<bool (__cdecl*)()>(dest(at.leftHanded[0].site));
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
    jump(at.impact.target,reinterpret_cast<uintptr_t>(+hit));
    jump(at.impactEntry.target,reinterpret_cast<uintptr_t>(+entryForSecond));
    reinterpret_cast<decltype(+hit)>(dest(at.impact.site))(&actor,&target,6,&a,&b,2,1,&c,3);
    assert(calls==1 && reinterpret_cast<decltype(+entryForSecond)>(dest(at.impactEntry.site))()==&secondEntry);

    static int stows{};
    auto putAway=[](host::Ptr) { ++stows; return true; };
    jump(at.autoStow.target,reinterpret_cast<uintptr_t>(+putAway));
    auto autoStow=reinterpret_cast<bool (__cdecl*)(host::Ptr)>(dest(at.autoStow.site));
    unsigned char pc[0x70]{},process[0x120]{},entry[12]{},other[12]{};
    auto link=[](host::Ptr p,host::Ptr to) { std::memcpy(p,&to,sizeof to); };
    link(pc+0x68,process); link(process+0x114,entry); link(entry+8,form);
    // Use the real gate, bank-resolved inventory row, pull and commit call
    // sites. Stand in only for game inventory, audio and actor equipment.
#ifdef FIELD_WEAPONS_HOST_TEST
    game::testPlayer=pc;
    leftfist::useTestModels();
#endif
    // Drive the real VATS menu routine and its entry-release latch. The left
    // trigger may queue only when the glove is the actual equipped weapon.
    unsigned char controls[0x2000]{},pad[16]{};
    // 1.3.4 runs the same routine inline. Enter it at the call that precedes it.
    static auto menuInput=at.vatsMenu.site ?
        reinterpret_cast<void (__thiscall*)(host::Ptr,host::Ptr)>(dest(at.vatsMenu.site)) : nullptr;
    if (!menuInput) {
        auto stopHaptics=[](int hand) { assert(!hand); };
        jump(at.vatsMenuBegin.target,reinterpret_cast<uintptr_t>(+stopHaptics));
        const unsigned char ret=0xc3;
        writeBytes(base+expected->vatsMenuEnd,&ret,1);
    }
    const unsigned ready=at.triggerReady;
    auto sample=[&](float left,float right) {
        std::memcpy(controls+0x170,&left,sizeof left);
        std::memcpy(controls+0x174,&right,sizeof right);
        std::memset(pad,0,sizeof pad);
        if (menuInput) menuInput(controls,pad);
        else exerciseVatsMenu(base+expected->vatsMenu,controls,pad);
        assert(game::field<float>(controls,0x170)==left && game::field<float>(controls,0x174)==right);
        return pad[3];
    };
    const float threshold=.25f;
    std::memcpy(settings+at.triggerThreshold,&threshold,sizeof threshold);
    controls[0x182]=1;
    host::setWornFist(0,form);
    assert(sample(.9f,0)==0 && !controls[ready]); // held before opening
    assert(sample(0,.9f)==0 && controls[ready] && (pad[0]&0x10));
    assert(sample(.8f,0)==204);
    link(entry+8,other); // paired gun remains the native VATS weapon
    assert(sample(.8f,0)==0 && sample(0,1)==255);
    link(entry+8,form);

    // Check precisely which kind/hand the world-VATS trigger selector sees.
    // Replace the outer gameplay poll in this standalone process only.
    static int (__cdecl* triggerKind)();
    static bool (__cdecl* triggerLeft)();
    triggerKind=reinterpret_cast<decltype(triggerKind)>(dest(at.triggerKind.site));
    triggerLeft=reinterpret_cast<decltype(triggerLeft)>(dest(at.triggerLeft.site));
    static int gameKind,observedKind;
    static bool observedLeft;
    auto readKind=[]() { return gameKind; };
    jump(at.triggerKind.target,reinterpret_cast<uintptr_t>(+readKind));
    struct Probe {
        static void __fastcall poll(host::Ptr,host::Ptr,float dt,host::Ptr,host::Ptr) {
            assert(dt==1.f/64);
            observedKind=triggerKind(); observedLeft=triggerLeft();
        }
    };
    jump(at.worldVats.target,reinterpret_cast<uintptr_t>(Probe::poll));
    auto worldRoutine=reinterpret_cast<void (__thiscall*)(host::Ptr,float,host::Ptr,host::Ptr)>(dest(at.worldVats.site));
    auto sampleWorld=[&]() { worldRoutine(controls,1.f/64,pad,pad); };
    nativeLeft=false;
    sampleWorld();
    assert(observedLeft && observedKind==1 && !triggerLeft() && triggerKind()==0);
    link(entry+8,other); gameKind=3;
    sampleWorld();
    assert(!observedLeft && observedKind==3);
    link(entry+8,form); gameKind=0;
    host::setWornFist(0,nullptr);
    host::setWornFist(1,form);
    controls[ready]=0;
    assert(sample(0,.8f)==0 && sample(0,0)==0 && sample(0,.8f)==204);
    sampleWorld();
    assert(!observedLeft && observedKind==0);
    host::setWornFist(1,nullptr);
    std::puts("Classic: VATS left-glove trigger, release latch and right-hand gun fallback passed");

    static unsigned char companion[0x140],manager[0x60],frame[0x40];
    companion[4]=0x28;
    static int resolvedSlot,drawHand,equips;
    static bool permitDraw,rowWorn;
    static unsigned char extraCopy[32];
    static host::Ptr rowForm=companion;
    auto resolveSlot=[](host::Ptr,int slot,host::Ptr row) {
        resolvedSlot=slot;
        std::memset(row,0,20);
        std::memcpy(row,&rowForm,sizeof rowForm);
        host::Ptr extra=extraCopy;
        std::memcpy(row+4,&extra,sizeof extra);
        row[0xc]=rowWorn;
        row[0xd]=1;
        return true;
    };
    auto prepare=[]() ->host::Ptr { return manager; };
    auto mark=[](host::Ptr) {};
    auto originalHand=[](int) { return false; };
    auto secondary=[](int,host::Ptr) { return false; };
    auto equip=[](host::Ptr,host::Ptr) { ++equips; return true; };
    auto draw=[](int hand,host::Ptr weapon) { assert(weapon==companion); drawHand=hand; return permitDraw; };
    jump(expected->resolveSlot,reinterpret_cast<uintptr_t>(+resolveSlot));
    jump(expected->vrManager,reinterpret_cast<uintptr_t>(+prepare));
    jump(expected->slotMark,reinterpret_cast<uintptr_t>(+mark));
    jump(at.handAvailable.target,reinterpret_cast<uintptr_t>(+originalHand));
    jump(at.allowWeapon.target,reinterpret_cast<uintptr_t>(+secondary));
    jump(at.previewEquip.target,reinterpret_cast<uintptr_t>(+equip));
    jump(at.drawNative.target,reinterpret_cast<uintptr_t>(+draw));
    static bool allowPull;
    static unsigned gripMask;
    auto update=[](host::Ptr,host::Ptr,int,bool,host::Ptr,const unsigned char* grips,unsigned lo,unsigned hi,bool allow) {
        assert(lo==23 && hi==42);
        allowPull=allow; gripMask=grips[0]+2*grips[1];
    };
    jump(at.holsterUpdate.target,reinterpret_cast<uintptr_t>(+update));
    auto tickHolsters=reinterpret_cast<decltype(+update)>(dest(at.holsterUpdate.site));
    auto handGate=reinterpret_cast<decltype(+originalHand)>(dest(at.handAvailable.site));
    auto gate=reinterpret_cast<bool (__cdecl*)(host::Ptr,int,int)>(base+expected->holsterGate);
    auto preview=reinterpret_cast<decltype(+equip)>(dest(at.previewEquip.site));
    auto pull=reinterpret_cast<void (__cdecl*)(int,int,host::Ptr,host::Ptr,int,int,int,int,int,int)>(dest(layout.holsterActionCall));
    for (int hand:{0,1}) {
        int before=stows;
        host::setWornFist(hand,form);
        assert(!autoStow(pc) && stows==before);
        int free=1-hand;
        assert(handGate(free) && !handGate(hand));
        if (at.supportHand.site) {
            auto supporting=[](int) { return true; };
            jump(at.supportHand.target,reinterpret_cast<uintptr_t>(+supporting));
            auto supports=reinterpret_cast<decltype(+supporting)>(dest(at.supportHand.site));
            assert(!supports(free) && supports(hand));
        }
        const unsigned char both[]{1,1};
        auto& pending=*reinterpret_cast<int*>(base+at.pendingPulls+8*free);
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
        // Real holster gate and commit, including two copies of the same form.
        // Leave the primary equipped and transfer the resolved secondary stack.
        static unsigned char modelList[0x20],gloveAddon[0x10];
        static const char mesh[]="Weapons\\Hand2Hand\\PowerFistRigid.NIF";
        const unsigned addonId=0x44947;
        std::memcpy(gloveAddon+0xc,&addonId,sizeof addonId);
        link(modelList+0x18,gloveAddon);
        for (auto glove:{form,companion}) {
            glove[4]=0x28;
            const char* path=mesh;
            std::memcpy(glove+0x40,&path,sizeof path);
            link(glove+0xe4,modelList);
        }
        for (auto second:{companion,form}) {
            rowForm=second;
            auto beforeEquips=equips;
            drawHand=-1;
            assert(gate(pc,6,free) && !gate(pc,6,hand));
            pull(free,6,frame,pc,0,1,0,0,0,0);
            auto request=host::takeFistPull();
            assert(request.form==second && request.primary==form && request.stack==extraCopy &&
                   request.slot==7 && request.hand==free && game::equipped(pc)==form);
            assert(equips==beforeEquips && drawHand==-1 && !host::takeFistPull().form);
            rowWorn=true;
            pull(free,6,frame,pc,0,1,0,0,0,0);
            assert(!host::takeFistPull().form && equips==beforeEquips);
            rowWorn=false;
        }
        rowForm=companion;
#ifdef FIELD_WEAPONS_HOST_TEST
        assert(host::pairFist(free,companion,form));
        static unsigned char changes[24],data[12],node[8],offEntry[12];
        changes[4]=0x15;
        link(pc+0x48,changes); link(changes+12,data); link(data,node);
        link(node,offEntry); link(offEntry+8,companion);
        unsigned char tracked[0x130]{};
        tracked[0x12c]=tracked[0x5c]=tracked[0x5d]=tracked[0x9c]=tracked[0x9d]=1;
        result=true;
        auto poll=reinterpret_cast<Poll*>(base+layout.xrTable)[6];
        assert(poll(nullptr,tracked));
        auto nativeClassify=[](host::Ptr,int) {};
        jump(at.classify.target,reinterpret_cast<uintptr_t>(+nativeClassify));
        auto classify=reinterpret_cast<decltype(+nativeClassify)>(dest(at.classify.site));
        *reinterpret_cast<int*>(base+at.colliderCount)=4;
        auto roles=reinterpret_cast<int*>(base+at.colliderKinds);
        for (int i=0;i<4;++i) {
            *reinterpret_cast<int*>(base+at.colliders+36*i)=i;
            roles[i]=i;
        }
        classify(pc,0);
        assert(roles[hand]==0 && roles[free]==1 && roles[2]==2 && roles[3]==3);
        static auto readEntry=reinterpret_cast<host::Ptr (__cdecl*)()>(dest(at.impactEntry.site));
        static int hitKind;
        static host::Ptr hitEntry;
        auto recordHit=[](host::Ptr,host::Ptr,int,const Vec*,const Vec*,int,int,const Vec*,int kind) {
            hitKind=kind;
            hitEntry=kind==3 ? readEntry() : nullptr;
        };
        jump(at.impact.target,reinterpret_cast<uintptr_t>(+recordHit));
        auto impact=reinterpret_cast<decltype(+recordHit)>(dest(at.impact.site));
        impact(pc,&target,0,&a,&b,0,0,&c,roles[free]);
        assert(hitKind==3 && hitEntry==offEntry && readEntry()==&secondEntry);
        impact(pc,&target,0,&a,&b,0,0,&c,roles[hand]);
        assert(hitKind==0 && !hitEntry && game::equipped(pc)==form);
        assert(host::pairFist(0,nullptr,nullptr));
        link(pc+0x48,nullptr);
#endif
        link(companion+0x40,nullptr);
        link(entry+8,other);
        assert(autoStow(pc) && stows==before+1);
        assert(!handGate(free) && preview(pc,nullptr));
        host::setWornFist(hand,nullptr);
        link(entry+8,form);
        assert(autoStow(pc) && stows==before+2);
    }
    std::puts("Classic: two Power Fists, both draw orders and each hand's punch entry passed");
    std::puts("Classic: MFC Cluster, Frag Grenade, Ripper and rifle glove-side draw checks passed for both hands");
    auto toggle=reinterpret_cast<void (__thiscall*)(host::Ptr,int)>(dest(at.settingsMenu.site));
    toggle(settings,1);
    assert(settings[0x54]==0);
    auto candidate=reinterpret_cast<host::Ptr (__cdecl*)(int)>(dest(at.candidate.site));
    ref[4]=0x3a; form[4]=0x28;
    *reinterpret_cast<host::Ptr*>(ref+0x20)=form;
    base[native->primary.active]=1;
    *reinterpret_cast<int*>(base+native->primary.hand)=0;
    *reinterpret_cast<host::Ptr*>(base+native->primary.object)=ref;
    assert(candidate(0)==nullptr && candidate(1)==form);
    form[4]=0x29;
    assert(candidate(0)==form); // ammo and other non-weapons use native dispatch
    form[4]=0x28; form[9]=4;
    assert(candidate(0)==form); // quest weapon
    base[native->primary.active]=0;
}

#ifdef FIELD_WEAPONS_HOST_TEST
void testClassicCatchAndHandoff(host::Ptr base,const host::detail::Layout& layout) {
    using Ptr=host::Ptr;
    static Ptr image,expectedGun,expectedRef,expectedPlayer;
    static int wanted,grabCalls,drawCalls;
    static bool accept;
    static float separation;
    image=base;
    unsigned char pc[0x70]{},process[0x120]{},entry[12]{},gun[0x140]{},ref[0x80]{},other[0x80]{};
    expectedGun=gun; expectedRef=ref; expectedPlayer=pc;
    auto link=[](Ptr p,Ptr q){std::memcpy(p,&q,sizeof q);};
    link(pc+0x68,process); link(process+0x114,entry); link(entry+8,gun);
    unsigned id=0xabcd; std::memcpy(ref+0xc,&id,4);
    auto jump=[&](unsigned site,uintptr_t to) {
        unsigned char bytes[5]={0xe9}; unsigned rel=to-reinterpret_cast<uintptr_t>(base+site+5);
        std::memcpy(bytes+1,&rel,4); writeBytes(base+site,bytes,5);
    };
    auto grab=[](Ptr p,Ptr frame,int h,Ptr target) {
        assert(p==expectedPlayer && frame==image+native->classic.grabTable && h==wanted && target==expectedRef);
        ++grabCalls;
        if (accept) {
            assert(!native->classic.swapHeld || !image[native->primary.active]);
            image[native->primary.active]=1;
            std::memcpy(image+native->primary.hand,&h,sizeof h);
            std::memcpy(image+native->primary.object,&target,sizeof target);
        }
        return 1; // a return value alone cannot claim the inventory item
    };
    auto draw=[](int h,Ptr w){ assert(h==wanted && w==expectedGun); ++drawCalls; return accept; };
    struct Controller {
        static bool __fastcall pose(Ptr,Ptr,int h,int,Vec* point,float*) {
            *point={h*separation,0,0}; return true;
        }
    };
    jump(native->classic.grab,reinterpret_cast<uintptr_t>(+grab));
    jump(layout.physicalPose,reinterpret_cast<uintptr_t>(Controller::pose));
    jump(layout.draw,reinterpret_cast<uintptr_t>(+draw));
    auto poll=reinterpret_cast<Poll>(reinterpret_cast<void**>(base+layout.xrTable)[6]);
    base[layout.primary.active]=base[layout.secondary.active]=0;
    base[layout.reload->active]=0;
    for (wanted=0;wanted<2;++wanted) {
        int from=1-wanted;
        base[layout.primary.active]=base[layout.secondary.active]=0;
        link(base+native->classic.pullTargets+0xa0*wanted,ref);
        assert(host::pullingReference(wanted)==id && host::pullingReference(from)==0);
        link(base+native->classic.pullTargets+0xa0*wanted,nullptr);
        assert(!host::pullingReference(wanted));
        grabCalls=0; accept=false;
        assert(!host::catchLoose(pc,wanted,ref) && grabCalls==1);
        accept=true; assert(host::catchLoose(pc,wanted,ref) && grabCalls==2);
        assert(host::held(wanted)==ref && !host::catchLoose(pc,from,ref) && grabCalls==2);
        assert(!host::catchLoose(pc,wanted,other) && grabCalls==2);
        base[layout.primary.active]=0;
        if (native->classic.swapHeld) { // the other hand already holds something in the first slot
            base[layout.primary.active]=1;
            std::memcpy(base+layout.primary.hand,&from,4); link(base+layout.primary.object,other);
            assert(host::catchLoose(pc,wanted,ref) && grabCalls==3);
            assert(host::held(wanted)==ref && host::held(from)==other);
            base[layout.primary.active]=base[layout.secondary.active]=0;
        }

        unsigned char frame[0x130]{};
        frame[0x12c]=frame[0x5c+0x40*wanted]=frame[0x5d+0x40*wanted]=1;
        float grip=.80f; std::memcpy(frame+0x118+4*wanted,&grip,4);
        result=true; assert(poll(nullptr,frame));
        std::memcpy(base+layout.drawHand,&wanted,4); drawCalls=0;
        assert(host::handoff(pc,gun,from,true)==host::Handoff::native && !drawCalls);
        std::memcpy(base+layout.drawHand,&from,4); separation=40;
        assert(host::handoff(pc,gun,from,false)==host::Handoff::none && !drawCalls);
        separation=4; accept=false;
        assert(host::handoff(pc,gun,from,false)==host::Handoff::none && drawCalls==1);
        accept=true;
        assert(host::handoff(pc,gun,from,true)==host::Handoff::none && drawCalls==1);
        assert(host::handoff(pc,gun,from,false)==host::Handoff::atGrip && drawCalls==2);
        base[layout.reload->active]=1; link(base+layout.reload->gun,gun);
        int mag=2; std::memcpy(base+layout.reload->magazineState,&mag,4);
        assert(host::handoff(pc,gun,from,false)==host::Handoff::none && drawCalls==2);
        base[layout.reload->active]=0;
        std::memset(frame+0x118+4*wanted,0,4); assert(poll(nullptr,frame));
        assert(host::handoff(pc,gun,from,false)==host::Handoff::none && drawCalls==2);
    }
    std::puts("Classic: bidirectional handoffs, holster return priority, occupied hands, reload and exact-reference catches passed");
}
#endif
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
    for (const auto& candidate:host::detail::nativeLayouts)
        if (candidate.timestamp==nt->FileHeader.TimeDateStamp) native=&candidate;
    for (const auto& host:expectedHosts) if (host.timestamp==nt->FileHeader.TimeDateStamp) expected=&host;
    if (native && !host::classicEdition) { testNative(base); return 0; }
    const host::detail::Layout* layout=nullptr;
    for (const auto& candidate:host::detail::layouts)
        if (candidate.timestamp==nt->FileHeader.TimeDateStamp) layout=&candidate;
    assert(layout && nt->OptionalHeader.SizeOfImage==layout->imageSize);
    const auto* reload=layout->reload;
    void** slots[]{reinterpret_cast<void**>(base+layout->xrTable)+6,
                   reinterpret_cast<void**>(base+layout->vrTable)+6};
    auto prior=reinterpret_cast<void*>(precedingPoll);
    for (auto slot : slots) writeBytes(slot,&prior,sizeof prior);

    auto scheduledSlot=reinterpret_cast<void**>(base+layout->xrTable)+layout->timedMethod;
    auto vrScheduledSlot=reinterpret_cast<void**>(base+layout->vrTable)+layout->timedMethod;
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
    if (native) testPouch(base,native->pouch.branches[0],native->pouch.branches[1],expected->ammo,
                          expected->magazineRounds,expected->spareRounds,expected->spans[0],expected->spans[1]);
    else testPouch(base,layout->magazineReturn,layout->spareReturn,
              v119 ? 0x18b8 : reload ? 0x1730 : 0x17b4,
              v119 ? 0x1c9f3b0 : reload ? 0x1c12130 : 0x19f6810,
              v119 ? 0x1c9f4ec : reload ? 0x1c1226c : 0x19f694c);
    if (host::classicEdition) {
        if (native->pouch.handDistanceOnly) testMagazineDistances(base);
        testClassicOwnership(base,*layout);
    }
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
#ifdef FIELD_WEAPONS_HOST_TEST
    if (native)
        testClassicCatchAndHandoff(base,*layout);
#endif
    std::printf("TTWVR %s: input, reload, chamber compatibility and pouch checks passed\n",host::version());
    return 0;
}
