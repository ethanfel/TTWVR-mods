// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstddef>
#include "Axis.h"
#include "Trip.h"
#include "PhysicalGait.h"
#include "OriginalSettings.h"
#include "PhysicalJump.h"
#include "NativeSprint.h"
#include "NativeStealth.h"
#include "StuckStick.h"
#include "VirtualPad.h"
#include <chrono>
#include <string>

// xNVSE interfaces used by the other TTWVR addons.
struct NVSE { unsigned version, runtime, editor, isEditor; void *add, *opcode;
    void* (__cdecl* query)(unsigned); unsigned (__cdecl* handle)(); };
struct Info { unsigned version; const char* name; unsigned build; };
struct Message { const char* sender; unsigned type, length; void* data; };
struct Messages { unsigned version; bool (__cdecl* listen)(unsigned,const char*,void (__cdecl*)(Message*)); };
struct Value { double number{}; unsigned char type{}; };
static_assert(sizeof(Value) == 16);
struct Scripts { bool (__cdecl* call)(void*,void*,void*,Value*,unsigned char,...);
    void *params,*extract,*format,*callAlt; void* (__cdecl* compile)(const char*); };

namespace rack { void enableForGame(); }
namespace {
struct Pose { float xyz[3], quat[4]; unsigned char valid, tracked, pad[2]; };
struct Frame {
    Pose head;
    struct { Pose aim, grip; } hands[2];
    struct { Pose eye; float fov[4]; } eyes[2];
    float sticks[4], triggers[2], grips[2];
    unsigned char buttons[12], valid, pad[3];
};
static_assert(sizeof(Frame)==0x130 && offsetof(Frame,sticks)==0x100 && offsetof(Frame,valid)==0x12c);
struct ControllerLayout {
    const char* version;
    unsigned timestamp, imageSize, xrTable, leftStickRead, validStore, wheelOpen, unitsPerMetre, drawHand;
    unsigned char validStoreModRM;
    const nativeSprint::Layout* sprint;
    unsigned timedPollDispatch=0;
    const walk::PadLayout* pad=nullptr;
    unsigned timedPollSlot=36;
};
constexpr ControllerLayout builds[]={
    {"1.3.4",0x6b28607c,0x220d000,0xad0ca0,0x5d3b2b,0x5d9c6d,0x1447205,0x131dc30,0xfe6e1c,0x87,&nativeSprint::v134,0x5e5eee,&walk::pad134,41},
    {"1.2",0x6b0f3ded,0x20eb000,0xddc9c0,0x87686b,0x87c647,0x153e295,0x13de3d8,0x132affc,0x87,&nativeSprint::v120,0x88cc5f,&walk::pad120},
    {"1.1.7",0x6afa9b4f,0x1d84000,0xaf3568,0x6e979b,0x6f0e9b,0x124a975,0x10eaaf8,0x1038d74,0x86,nullptr},
    {"1.1.8",0x6b07a53e,0x1ffa000,0xcf62e8,0x828cbb,0x8302bb,0x1456e05,0x12f6f78,0x1243e84,0x86,&nativeSprint::v118},
    {"1.1.9",0x6b0b6d02,0x208a000,0xd82bd0,0x840a7b,0x846367,0x14e3f95,0x13840e8,0x12d0e84,0x87,&nativeSprint::v119,0x85655f},
};
unsigned char* host;
const ControllerLayout* layout=nullptr;
Scripts* scripts;
void* gameplay;
void* jumpAction=nullptr;
walk::PhysicalJump jump; // Input thread, under inputLock.
std::atomic<ULONGLONG> jumpUntil{};
SOCKET input=INVALID_SOCKET;
walk::Axis axis;
walk::PhysicalGait headGait;
walk::OriginalWalking original;
walk::OriginalOptions originalOptions;
walk::VirtualPad* virtualPad=nullptr;
unsigned char* directionHold=nullptr;
bool suppressAutoWalk=true;
walk::StuckStick stuckStick; // Protected by inputLock.
ULONGLONG nextReleaseLog=0;
walk::SprintOwnership sprintOwnership; // Game thread only.
std::atomic<ULONGLONG> sprintUntil{};
std::atomic<float> sprintFraction{};
bool sprintControls=false;
using SprintToggle=bool (__cdecl*)();
SprintToggle toggleSprint=nullptr;
walk::CombinedGait combined;
walk::Mode walkingMode=walk::Mode::Original;
ULONGLONG nextModeRead=0;
const char* modeName(walk::Mode m) {
    if (m==walk::Mode::Original) return "Original";
    return m==walk::Mode::Physical ? "Physical" : m==walk::Mode::Combined ? "Combined" : "Webcam";
}
SRWLOCK inputLock=SRWLOCK_INIT;
std::atomic<ULONGLONG> gameUntil{}, traceUntil{};
// Both the game and input threads can extend the same diagnostic window.
void extendTrace(ULONGLONG until) {
    auto previous=traceUntil.load();
    while (previous<until && !traceUntil.compare_exchange_weak(previous,until)) {}
}
std::atomic<float> lastApplied{};
std::atomic<bool> loaded{false};
bool attempted=false, ready=false;
DWORD nextTrace=0;
walk::Trip trip;
ULONGLONG nextTripReport=0;
int publishedMetres=-1, publishedHand=-1;
struct WorldWindow {
    unsigned samples=0, stationary=0;
    ULONGLONG longestInterval=0;
} worldWindow; // Game thread only.

void updateTrip(const unsigned char* player, bool playing, ULONGLONG now) {
    // FalloutNV 1.4.0.525: TESObjectREFR::parentCell and TESObjectCELL::worldSpace.
    auto cell=playing && player ? *reinterpret_cast<const unsigned char* const*>(player+0x40) : nullptr;
    if (cell) {
        auto world=*reinterpret_cast<const unsigned char* const*>(cell+0xc0);
        const auto pos=reinterpret_cast<const float*>(player+0x30);
        const float scale=*reinterpret_cast<const float*>(host+layout->unitsPerMetre);
        const auto space=reinterpret_cast<std::uintptr_t>(world ? world : cell);
        if (now>=traceUntil.load()) worldWindow={};
        if (now<traceUntil.load() && lastApplied.load()>.20f && trip.space==space &&
            now>trip.previousMs && now-trip.previousMs<=500) {
            ++worldWindow.samples;
            if (std::hypot(pos[0]-trip.previousX,pos[1]-trip.previousY)<.05f) ++worldWindow.stationary;
            worldWindow.longestInterval=std::max<ULONGLONG>(worldWindow.longestInterval,now-trip.previousMs);
        }
        const double speed=trip.sample(space,pos[0],pos[1],scale,now);
        // Keep sampling through a moving player's stop, even after the stick trace expires.
        if (walkingMode==walk::Mode::Original && lastApplied.load()==0.f && speed>.15)
            extendTrace(now+400);
    } else trip.interrupt();

    if (now<nextTripReport) return;
    nextTripReport=now+500;
    const int metres=static_cast<int>(trip.metres);
    const int hand=*reinterpret_cast<const int*>(host+layout->drawHand)==0 ? 0 : 1;
    if (metres==publishedMetres && hand==publishedHand) return;
    constexpr char tmp[]="WebcamWalkTrip.tmp";
    auto file=std::fopen(tmp,"wb");
    if (!file) return;
    const bool written=std::fprintf(file,"1\t%d\t%d\n",metres,hand)>0;
    const bool closed=std::fclose(file)==0;
    if (written && closed && MoveFileExA(tmp,"WebcamWalkTrip.tsv",MOVEFILE_REPLACE_EXISTING)) {
        publishedMetres=metres;
        publishedHand=hand;
    } else DeleteFileA(tmp);
}

struct InputSample {
    float x=0, y=0, requested=0;
    bool tracked=false, playing=false, wheel=false, neutral=true;
    unsigned long long remaining=0, pollTick=0;
    float applied=0, headQuat[4]{};
    float outputX=0, outputY=0;
    bool headTracked=false, leftTracked=false;
    float headY=0, physicalPace=0, selectedPace=0;
    float headX=0, headZ=0;
};
InputSample details;
struct PollWindow {
    unsigned polls=0, neutral=0, ineligible=0;
    float minY=1, maxY=-1;
} pollWindow; // Protected by inputLock.
using Poll = bool (__thiscall*)(void*,Frame*);
Poll nextPoll;
using TimedPoll = bool (__thiscall*)(void*,std::int64_t,Frame*);
TimedPoll nextTimedPoll;
void log(const char* fmt,...) {
    FILE* f=std::fopen("Data/NVSE/Plugins/TTWVRWebcamWalk.log","ab");
    if (!f) return;
    std::fprintf(f,"tick=%llu ",GetTickCount64());
    va_list a; va_start(a,fmt); std::vfprintf(f,fmt,a); va_end(a);
    std::fputc('\n',f); std::fclose(f);
}
std::uint64_t wallUs() {
    FILETIME f; GetSystemTimePreciseAsFileTime(&f);
    ULARGE_INTEGER ticks; ticks.LowPart=f.dwLowDateTime; ticks.HighPart=f.dwHighDateTime;
    return (ticks.QuadPart-116444736000000000ULL)/10;
}
bool openReceiver() {
    WSADATA w{};
    if (WSAStartup(MAKEWORD(2,2),&w)) return false;
    input=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    BOOL exclusive=TRUE;
    sockaddr_in address{}; address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK); address.sin_port=htons(walk::port);
    u_long nonblocking=1;
    if(input!=INVALID_SOCKET &&
       !setsockopt(input,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)) &&
       !bind(input,reinterpret_cast<sockaddr*>(&address),sizeof(address)) &&
       !ioctlsocket(input,FIONBIO,&nonblocking)) return true;
    if(input!=INVALID_SOCKET) closesocket(input);
    input=INVALID_SOCKET; WSACleanup(); return false;
}
void processFrame(bool ok,Frame* f,bool timed) {
    AcquireSRWLockExclusive(&inputLock);
    // Log the first delivered frame from each path, even if the player is still.
    static bool seen[2]{};
    if (ok && f && f->valid && !seen[timed]) {
        seen[timed]=true;
        log("walking_input path=%s",timed ? "frame_gen" : "standard");
    }
    const auto now=GetTickCount64();
    char packet[64];
    for(int i=0;input!=INVALID_SOCKET && i<32;++i) {
        int n=recv(input,packet,sizeof(packet),0);
        if(n==SOCKET_ERROR) break;
        if(n==4 && !std::memcmp(packet,"WCD1",4)) {
            extendTrace(now+4000);
        } else {
            axis.packet(packet,n,wallUs(),now);
        }
    }
    bool tracked=ok && f && f->valid && f->head.valid && f->head.tracked &&
                 f->hands[0].grip.valid && f->hands[0].grip.tracked;
    const bool wheel=host[layout->wheelOpen]!=0;
    const bool gameplayInput=gameUntil.load()>now && !wheel;
    const bool directed=walkingMode==walk::Mode::Original;
    bool eligible=tracked && gameplayInput;
    float x=f && ok ? f->sticks[0] : 0, y=f && ok ? f->sticks[1] : 0;
    const bool headReady=ok && f && f->valid && f->head.valid && f->head.tracked;
    if (walkingMode==walk::Mode::Physical || directed) eligible=headReady && gameplayInput;
    const double t=std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const double height=headReady ? walk::neckHeight(f->head.xyz[1],f->head.quat) : 0.;
    if (jumpAction) {
        if (gameplayInput && headReady && std::isfinite(height) && (directed || walkingMode==walk::Mode::Physical)) {
            const auto gripY=[&](int side) {
                const auto& grip=f->hands[side].grip;
                return grip.valid && grip.tracked ? grip.xyz[1] : NAN;
            };
            const auto gesture=jump.sample(t,height,gripY(0),gripY(1));
            const bool detected=gesture!=walk::PhysicalJump::Gesture::None;
            if (detected) jumpUntil=now+150;
            if (detected || jump.traceCandidate) {
                // Capture world Z through the jump even when starting from rest.
                extendTrace(now+900);
                const char* event=gesture==walk::PhysicalJump::Gesture::Hands ? "gesture=hands" :
                                  detected ? "gesture=head" : "candidate=rise";
                const auto& e=jump.evidence;
                log("physical_jump %s rise_ms=%.0f rise_m=%.3f above_crest_m=%.3f speed_mps=%.2f hand_lift_m=%.3f,%.3f",
                    event,e.riseTime*1000.,e.rise,e.aboveCrest,e.speed,e.leftLift,e.rightLift);
            }
        } else {
            jump.reset();
            jumpUntil=0;
        }
    }
    float physical=directed ? 0.f : static_cast<float>(headGait.sample(t,height,eligible && walkingMode!=walk::Mode::Webcam));
    auto movement=axis.apply(x,y,eligible,now);
    float chosen=axis.needsNeutral ? 0.f : axis.value;
    if (directed) {
        const auto step=original.sample(t,headReady ? f->head.xyz[1] : 0.,x,y,eligible,originalOptions);
        physical=static_cast<float>(step.intensity);
        movement=step.stick;
        chosen=std::hypot(movement.x,movement.y);
        // Bridge the vertical-velocity reversal between running steps. Centering
        // the stick, losing tracking or opening a menu cancels immediately.
        if (step.sprint) {
            sprintFraction=step.sprintFraction;
            sprintUntil=now+200;
        }
        else if (chosen<.01f) sprintUntil=0;
    } else if (walkingMode!=walk::Mode::Webcam) {
        chosen=walkingMode==walk::Mode::Physical ? physical : combined.sample(t,axis,physical,eligible,now);
        movement=walk::Axis::mix(x,y,chosen);
    }
    const float forward=directed ? chosen : (movement.y>y ? movement.y-y : 0.f);
    if (nativeStealth::installed) {
        // Physical mode also accepts the stick independently. Only quieten a
        // physical step, and use the final speed including any stick boost.
        const bool active = eligible && (directed || (walkingMode==walk::Mode::Physical && forward>0.f && chosen>0.f));
        const bool sprinting = layout->sprint && host[layout->sprint->active];
        const float pace = active && !sprinting ? std::hypot(movement.x,movement.y) : 0.f;
        nativeStealth::sample.store(walk::PaceStealth::sample(pace, std::min(now+160,gameUntil.load())),
                                    std::memory_order_relaxed);
    }
    details={x,y,axis.value,tracked,gameUntil.load()>now,wheel,
             axis.needsNeutral,axis.until>now ? axis.until-now : 0};
    details.pollTick=now;
    if (headReady) {
        details.headX=f->head.xyz[0];
        details.headY=f->head.xyz[1];
        details.headZ=f->head.xyz[2];
    }
    details.physicalPace=physical;
    details.selectedPace=chosen;
    details.applied=forward;
    details.outputX=movement.x;
    details.outputY=movement.y;
    if(ok && f && f->valid) {
        details.headTracked=f->head.valid && f->head.tracked;
        details.leftTracked=f->hands[0].grip.valid && f->hands[0].grip.tracked;
        if(details.headTracked) std::memcpy(details.headQuat,f->head.quat,sizeof(details.headQuat));
    }
    if (eligible || (directed && gameplayInput && ok && f && f->valid)) {
        f->sticks[0]=movement.x;
        f->sticks[1]=movement.y;
    }
    const bool nativeAutoWalk=directionHold && __atomic_load_n(directionHold,__ATOMIC_RELAXED)!=0;
    if (nativeAutoWalk && suppressAutoWalk && gameplayInput && tracked) {
        // Release the native direction hold at its source, leaving the button
        // event available to sprint and other TTWVR controls.
        if (__atomic_exchange_n(directionHold,0,__ATOMIC_RELAXED))
            log("direction_hold_cleared source=ttwvr");
    }
    if (virtualPad) {
        const bool centered=directed && eligible && tracked && chosen==0.f &&
            (suppressAutoWalk || !nativeAutoWalk) &&
            std::hypot(x,y)<=originalOptions.stickDeadzone && virtualPad->active;
        const LONG axes=centered ? InterlockedCompareExchange(&virtualPad->left,0,0) : 0;
        if (stuckStick.observe(now,centered,static_cast<std::uint32_t>(axes)) && virtualPad->release(axes)) {
            extendTrace(now+900);
            if (now>=nextReleaseLog) {
                nextReleaseLog=now+1000;
                log("stuck_stick_released virtual_pad=%d,%d centered_ms=%llu",
                    static_cast<short>(axes),static_cast<short>(static_cast<DWORD>(axes)>>16),now-stuckStick.since);
            }
        }
    }
    if ((walkingMode==walk::Mode::Physical || directed) && (chosen>0 || now<traceUntil.load())) {
        if (now>=traceUntil.load()) pollWindow={};
        ++pollWindow.polls;
        if (!eligible) ++pollWindow.ineligible;
        else {
            const float sent=f->sticks[1];
            if ((directed ? chosen : std::abs(sent))<.01f) ++pollWindow.neutral;
            pollWindow.minY=std::min(pollWindow.minY,sent);
            pollWindow.maxY=std::max(pollWindow.maxY,sent);
        }
    }
    if (lastApplied.exchange(forward)!=forward && (forward==0 || traceUntil.load()<now)) {
        log("axis physical=%.3f,%.3f forward=%.3f tracked=%d gameplay=%d",x,y,forward,tracked,eligible);
    }
    if (chosen>0 || (axis.value>0 && axis.until>now)) extendTrace(now+900);
    ReleaseSRWLockExclusive(&inputLock);
}
bool __fastcall poll(void* self,void*,Frame* f) {
    const bool ok=nextPoll(self,f);
    processFrame(ok,f,false);
    return ok;
}
bool __fastcall timedPoll(void* self,void*,std::int64_t displayTime,Frame* f) {
    const bool ok=nextTimedPoll(self,displayTime,f);
    processFrame(ok,f,true);
    return ok;
}

template<class Method>
bool attachPoll(void** slot,Method& next,void* replacement) {
    void* previous=*slot;
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(previous,&page,sizeof(page)) || page.State!=MEM_COMMIT ||
        (page.Protect & PAGE_GUARD) ||
        !(page.Protect & (PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))) return false;
    DWORD old,ignored;
    if (!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old)) return false;
    next=reinterpret_cast<Method>(previous);
    const bool attached=InterlockedCompareExchangePointer(slot,replacement,previous)==previous;
    VirtualProtect(slot,sizeof(void*),old,&ignored);
    return attached;
}
bool connect() {
    host=reinterpret_cast<unsigned char*>(GetModuleHandleW(L"TTWVR.dll"));
    if (!host) return false;
    auto dos=reinterpret_cast<IMAGE_DOS_HEADER*>(host);
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(host+dos->e_lfanew);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE || nt->Signature!=IMAGE_NT_SIGNATURE ||
       nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;
    const unsigned char leftXY[]{0x8d,0x47,0x04,0x50,0x57,0x6a,0x00};
    for(const auto& build:builds) {
        const unsigned char frameValid[]{0x88,build.validStoreModRM,0x2c,0x01,0x00,0x00};
        if(nt->FileHeader.TimeDateStamp==build.timestamp && nt->OptionalHeader.SizeOfImage==build.imageSize &&
           !std::memcmp(host+build.leftStickRead,leftXY,sizeof(leftXY)) &&
           !std::memcmp(host+build.validStore,frameValid,sizeof(frameValid))) {
            layout=&build;
            break;
        }
    }
    if(!layout) return false;
    // The native left-click toggle checks AP. Verify the state byte used
    // by the function as well as its entry instructions before calling it.
    if (layout->sprint) {
        const auto entry=host+layout->sprint->toggle;
        const auto operand=nativeSprint::toggleState(entry,*layout->sprint);
        std::uintptr_t state=0;
        if (operand) std::memcpy(&state,operand,sizeof(state));
        if (state==reinterpret_cast<std::uintptr_t>(host+layout->sprint->active))
            toggleSprint=reinterpret_cast<SprintToggle>(entry);
    }
    gameplay=scripts->compile("int m\nbegin Function {}\n let m := GetActiveMenuMode\n SetFunctionValue (eval (m == 0 || m == 1004) && player.GetDead == 0)\nend");
    if(!gameplay) return false;
    if (layout->pad && GetPrivateProfileIntW(L"Walking",L"PhysicalJump",0,walk::gameIni)) {
        // TTWVR remaps the physical button. Ask for the logical Jump control
        // so Fallout handles its normal player-state and movement restrictions.
        jumpAction=scripts->compile(
            "begin Function {}\n"
            " if GetPlayerControlsDisabled 1 0 0 0 0 0 0\n"
            "  SetFunctionValue -1\n"
            " else\n"
            "  SetFunctionValue (TapControl 12)\n"
            " endif\nend");
        log("physical_jump control=%s",jumpAction ? "ready" : "unavailable");
    }
    walkingMode=walk::readGameMode();
    if (walkingMode==walk::Mode::Original) originalOptions=walk::readOriginalOptions(walk::gameIni);
    log("walking_mode=%s",modeName(walkingMode));
    if (!openReceiver()) log("optional_camera_receiver=unavailable");
    if (layout->pad) {
        suppressAutoWalk=GetPrivateProfileIntW(L"Walking",L"SuppressAutoWalk",1,walk::gameIni)!=0;
        directionHold=walk::findDirectionHold(host,*layout->pad);
        log("native_auto_walk suppress=%d resolver=%s",suppressAutoWalk,directionHold ? "ready" : "unavailable");
        virtualPad=walk::findVirtualPad(host,*layout->pad);
        log("stuck_stick_guard=%s",virtualPad ? "ready" : "unavailable");
    }
    // Forward the current chain so other TTWVR controller addons still see each sample.
    auto table=reinterpret_cast<void**>(host+layout->xrTable);
    if (attachPoll(table+6,nextPoll,reinterpret_cast<void*>(poll))) {
        if (layout->timedPollDispatch) {
            // Frame Gen pushes the output frame and both halves of XrTime before
            // calling the timed slot. Both paths return the same gameplay frame.
            constexpr unsigned char dispatch[]{0x52,0xff,0x74,0x24,0x4c,0x8b,0x01,
                0xff,0x74,0x24,0x4c,0x8b,0x80,0x90,0x00,0x00,0x00,0xff,0xd0};
            constexpr unsigned char dispatch134[]{0x52,0xff,0xb4,0x24,0x00,0x03,0x00,0x00,0xc6,0x44,0x24,0x17,0x01,
                0x8b,0x01,0xff,0xb4,0x24,0x00,0x03,0x00,0x00,0x8b,0x80,0xa4,0x00,0x00,0x00,0xff,0xd0};
            const auto site=host+layout->timedPollDispatch;
            const bool known=layout->timedPollSlot==41 ? !std::memcmp(site,dispatch134,sizeof(dispatch134))
                                                       : !std::memcmp(site,dispatch,sizeof(dispatch));
            const bool timed=known && attachPoll(table+layout->timedPollSlot,nextTimedPoll,reinterpret_cast<void*>(timedPoll));
            log("frame_gen_input=%s",timed ? "installed" : "unavailable");
        }
        if (toggleSprint) {
            sprintControls=nativeSprint::install(host,*layout->sprint);
            log("physical_sprint_controls=%s gradual=%d consumes_ap=%d full_pace=%.2f",
                sprintControls?"ready":"unavailable",originalOptions.gradualSprint,
                originalOptions.sprintConsumesAP,originalOptions.fullSprintPace);
        }
        return true;
    }
    if (input!=INVALID_SOCKET) { closesocket(input); input=INVALID_SOCKET; WSACleanup(); }
    return false;
}
// Retail FalloutNV 1.4.0.525. These are the game's input snapshot and current
// key bindings (OSInputGlobals), also used by JIP LN to read movement controls.
int movementKeys() {
    const auto inputGlobals=*reinterpret_cast<const unsigned char* const*>(0x11f35cc);
    if (!inputGlobals) return -1;
    const unsigned controls[]{0,1,2,3,11}; // Forward, back, left, right, Auto Move.
    int pressed=0;
    for (unsigned i=0;i<5;++i) {
        const auto key=inputGlobals[0x1b94+controls[i]];
        if (key!=0xff && (inputGlobals[0x18f8+key]&0x80)) pressed|=1<<i;
    }
    return pressed;
}

void __cdecl message(Message* m) {
    if(!m) return;
    switch(m->type) {
    case 9: // PostPostLoad, before AI processing starts.
        if (GetModuleHandleW(L"TTWVR.dll") && GetPrivateProfileIntW(L"Walking",L"PaceBasedStealth",0,walk::gameIni)) {
            nativeStealth::installed=nativeStealth::install();
            log("pace_based_stealth=%s",nativeStealth::installed ? "ready" : "unavailable");
        }
        return;
    case 1: case 2: case 6: case 7: case 8: case 14:
        loaded=m->type==14 || (m->type==8 && m->data); gameUntil=0;
        nativeStealth::sample.store(0,std::memory_order_relaxed);
        if (toggleSprint && sprintOwnership.owned && host[layout->sprint->active]) toggleSprint();
        nativeSprint::configure();
        trip.interrupt();worldWindow={};sprintOwnership={};
        AcquireSRWLockExclusive(&inputLock); axis={}; headGait={}; combined={}; original={}; stuckStick={}; sprintUntil=0; jumpUntil=0; jump.reset(); pollWindow={}; ReleaseSRWLockExclusive(&inputLock);
        return;
    case 20: break;
    default: return;
    }
    if(!loaded) return;
    if(!attempted) {
        attempted=true; ready=connect();
        log("adapter=%s backend=TTWVR-%s-OpenXR loopback_port=%u",ready?"ready":"unavailable",
            layout?layout->version:"unknown",walk::port);
    }
    if(!ready) return;
    const auto now=GetTickCount64();
    if (now>=nextModeRead) {
        nextModeRead=now+750;
        const auto selected=walk::readGameMode();
        AcquireSRWLockExclusive(&inputLock);
        const bool changed=selected!=walkingMode;
        if (changed) {
            nativeStealth::sample.store(0,std::memory_order_relaxed);
            walkingMode=selected; axis={}; headGait={}; combined={}; original={}; stuckStick={};
            sprintUntil=0; jumpUntil=0; jump.reset(); pollWindow={}; worldWindow={};
            if (selected==walk::Mode::Original) originalOptions=walk::readOriginalOptions(walk::gameIni);
        }
        ReleaseSRWLockExclusive(&inputLock);
        if (changed) log("walking_mode=%s",modeName(selected));
    }
    Value result;
    bool playing=scripts->call(gameplay,nullptr,nullptr,&result,0) && result.type==1 && result.number==1;
    gameUntil=playing ? now+160 : 0;
    if (!playing && nativeStealth::installed) nativeStealth::sample.store(0,std::memory_order_relaxed);
    if (jumpAction && jumpUntil.exchange(0)>now && playing && !host[layout->wheelOpen]) {
        Value accepted{};
        const bool called=scripts->call(jumpAction,nullptr,nullptr,&accepted,0) && accepted.type==1;
        const char* outcome=!called ? "unavailable" : accepted.number==1 ? "requested" :
            accepted.number==-1 ? "movement_disabled" : "unbound";
        log("physical_jump action=%s",outcome);
    }
    if (toggleSprint && (walkingMode==walk::Mode::Original || sprintOwnership.requested)) {
        const bool supported=sprintControls || (!originalOptions.gradualSprint && originalOptions.sprintConsumesAP);
        const bool want=supported && walkingMode==walk::Mode::Original && playing && now<sprintUntil.load();
        const bool wasOwned=sprintOwnership.owned;
        sprintOwnership.update(want,host[layout->sprint->active]!=0,[&] {
            return nativeSprint::toggle(toggleSprint,want && sprintControls && !originalOptions.sprintConsumesAP);
        });
        const float fraction=sprintFraction.load();
        nativeSprint::configure(sprintOwnership.owned,fraction,originalOptions.sprintConsumesAP);
        if (wasOwned!=sprintOwnership.owned)
            log("physical_sprint owned=%d fraction=%.2f consumes_ap=%d",sprintOwnership.owned,
                fraction,originalOptions.sprintConsumesAP);
    }
    auto player=*reinterpret_cast<unsigned char**>(0x11dea3c);
    updateTrip(player,playing,now);
    if(now<traceUntil.load() && static_cast<LONG>(GetTickCount()-nextTrace)>=0) {
        nextTrace=GetTickCount()+150;
        if(player) {
            float pos[3]; std::memcpy(pos,player+0x30,sizeof(pos));
            AcquireSRWLockExclusive(&inputLock);
            InputSample d=details;
            const PollWindow polls=pollWindow;
            pollWindow={};
            ReleaseSRWLockExclusive(&inputLock);
            const bool validPolls=polls.polls>polls.ineligible;
            const auto pad=reinterpret_cast<const std::int16_t*>(0x11f35b0); // cached XInput LX, LY
            const auto mover=*reinterpret_cast<const unsigned char* const*>(player+0x190);
            const auto flags=mover ? *reinterpret_cast<const unsigned*>(mover+0x94) : 0u;
            log("sample forward=%.3f gameplay=%d player=%.2f,%.2f,%.2f request=%.3f physical=%.3f,%.3f tracked=%d play_at_poll=%d wheel=%d need_neutral=%d lease_ms=%llu poll_tick=%llu head_tracked=%d left_grip_tracked=%d head_q_xyzw=%.5f,%.5f,%.5f,%.5f stick_out=%.3f,%.3f head_y=%.4f head_pace=%.3f chosen=%.3f mode=%s polls=%u neutral_polls=%u ineligible_polls=%u sent_y_range=%.3f,%.3f world_samples=%u world_still=%u world_max_dt_ms=%llu head_xz=%.4f,%.4f game_pad=%d,%d auto_move=%u bound_keys=%d mover_flags=%08x mover_present=%d",
                d.applied,playing,pos[0],pos[1],pos[2],d.requested,d.x,d.y,d.tracked,d.playing,d.wheel,d.neutral,d.remaining,
                d.pollTick,d.headTracked,d.leftTracked,d.headQuat[0],d.headQuat[1],d.headQuat[2],d.headQuat[3],d.outputX,d.outputY,d.headY,d.physicalPace,d.selectedPace,modeName(walkingMode),
                polls.polls,polls.neutral,polls.ineligible,validPolls?polls.minY:0.f,validPolls?polls.maxY:0.f,
                worldWindow.samples,worldWindow.stationary,worldWindow.longestInterval,
                d.headX,d.headZ,pad[0],pad[1],static_cast<unsigned>(player[0x652]),movementKeys(),flags,mover!=nullptr);
            worldWindow={};
        }
    }
}
}
namespace rack {
bool worldLoaded() { return loaded.load(); }
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n,Info* info) {
    if(!n || !info) return false;
    *info={1,"TTWVR Webcam Walk",walk::PhysicalGait::build};
    return !n->isEditor && n->runtime==0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n) {
    scripts=static_cast<Scripts*>(n->query(6));
    auto messages=static_cast<Messages*>(n->query(2));
    rack::enableForGame();
    log("plugin_loaded build=%u input=webcam-physical-combined-original trip=world-distance",walk::PhysicalGait::build);
    return scripts && scripts->compile && scripts->call && messages &&
           messages->listen(n->handle(),"NVSE",message);
}
