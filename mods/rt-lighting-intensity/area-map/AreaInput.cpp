// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "Clap.h"
#include "GainGesture.h"
#include "../../../shared/ControllerPoll.h"
#include "AreaInput.h"
#include "Storage.h"
#include <cstddef>
#include <cstring>

#include "../ScriptInterface.h"

namespace {
struct Pose { float xyz[3], quat[4]; BYTE valid,tracked,pad[2]; };
struct Frame {
    Pose head; struct { Pose aim,grip; } hands[2]; struct { Pose eye; float fov[4]; } eyes[2];
    float sticks[4], triggers[2], grips[2]; BYTE buttons[12], valid,pad[3];
};
static_assert(sizeof(Frame)==0x130 && offsetof(Frame,valid)==0x12c);
Storage files;
Map choices;
Area current;
Scripts* scripts;
void* canPlay;
volatile BYTE* rt;
bool playingSave, initialized, ready, haveBaseline, baseline, lastSetting;
BYTE *lastCell, *candidate;
ULONGLONG nextCheck, candidateSince;
SRWLOCK lock = SRWLOCK_INIT;
DoubleClap clap;
ULONGLONG inputUntil, pending;
struct Hands { ULONGLONG at = 0; float squared = 0; bool tracked = false, both = false; unsigned epoch = 0; };
Hands hands; // Sampled on the controller thread, copied under lock on the game thread.
bool handGain, chordAllowed;
unsigned clapEpoch, gainEpoch;
GainGesture gesture;
volatile float* liveGain;
void (*writeGain)(float);
float defaultGain, appliedGain, beforeGesture;

void applyGain(float value) {
    if (*liveGain != value) writeGain(value);
    appliedGain = value;
}
void cancelGain() {
    if (gesture.active() && *liveGain == appliedGain) applyGain(beforeGesture);
    gesture = {};
}

void logLine(const char* line) { files.log(line); }
void suspendInput() {
    cancelGain();
    AcquireSRWLockExclusive(&lock);
    clap = {}; pending = 0; hands = {}; chordAllowed = false; inputUntil = 0;
    ReleaseSRWLockExclusive(&lock);
}
void observe(void*, Frame* frame, bool ok) {
    const auto now = GetTickCount64();
    AcquireSRWLockExclusive(&lock);
    if (!inputUntil || now > inputUntil) { clap = {}; pending = 0; hands.tracked = false; ++hands.epoch; }
    else {
        bool tracked = ok && frame && frame->valid;
        float squared = 0;
        bool released = false, both = false;
        if (tracked) {
            const auto& left = frame->hands[0].grip;
            const auto& right = frame->hands[1].grip;
            tracked = left.valid && left.tracked && right.valid && right.tracked &&
                frame->grips[0] < .8f && frame->grips[1] < .8f;
            released = frame->triggers[0] < .5f && frame->triggers[1] < .5f;
            const float threshold = hands.both ? .45f : .65f;
            both = frame->triggers[0] >= threshold && frame->triggers[1] >= threshold;
            for (int i=0; i<3; ++i) {
                const float delta = left.xyz[i] - right.xyz[i];
                squared += delta * delta;
            }
        }
        tracked = tracked && std::isfinite(squared);
        const bool interrupted = (hands.tracked && !tracked) || (hands.both && !both) ||
                                 (hands.at && now-hands.at > 250);
        hands = {now,squared,tracked,both,hands.epoch + unsigned(interrupted)};
        if (clap.sample(now, squared, tracked && (released || (chordAllowed && both)))) {
            pending = now;
            clapEpoch = hands.epoch;
        }
    }
    ReleaseSRWLockExclusive(&lock);
}
void observeVR(void* backend, Frame* frame, bool ok) { observe(backend,frame,ok); }
using XR = ttwvr::ControllerPoll<Frame, observe>;
using VR = ttwvr::ControllerPoll<Frame, observeVR>;

template<typename T> T field(const BYTE* obj, size_t offset) {
    T value; std::memcpy(&value, obj + offset, sizeof value); return value;
}
bool target(const BYTE* base, size_t at, BYTE opcode, size_t dest) {
    return base[at] == opcode && static_cast<int64_t>(at + 5) + field<int32_t>(base, at + 1) == static_cast<int64_t>(dest);
}
struct Layout {
    const char* version;
    DWORD timestamp, imageSize;
    size_t settings, menuCall, readCall, test, store, valid[2], tables[2];
    unsigned rayTracing; // Offset of the live switch in TTWVR's settings.
};
constexpr Layout layouts[] = {
    {"1.3.4",0x6b28607c,0x220d000,0x45880,0,0x4dfc61,0x4dfc66,0x4d1ab,{0x5d9c6d,0x5ae825},{0xad0ca0,0xad0e3c},0x137},
    {"1.2",0x6b0f3ded,0x20eb000,0xcb44,0x4d1512,0x6e2dd8,0x6e2ddd,0xb5290,{0x87c647,0x8543d4},{0xddc9c0,0xddcb88},0x12f},
};
bool setting(const BYTE* code, BYTE opcode, BYTE operands, unsigned offset) {
    return code[0] == opcode && code[1] == operands && field<unsigned>(code,2) == offset;
}
bool connect() {
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(L"TTWVR.dll"));
    if (!base) return false;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386) return false;
    const Layout* host = nullptr;
    for (const auto& layout : layouts)
        if (nt->FileHeader.TimeDateStamp == layout.timestamp && nt->OptionalHeader.SizeOfImage == layout.imageSize) host = &layout;
    if (!host || !target(base,host->readCall,0xe8,host->settings) ||
        (host->menuCall && !target(base,host->menuCall,0xe8,host->settings)) ||
        !setting(base+host->test,0x80,0xb8,host->rayTracing) || base[host->test+6] ||
        !setting(base+host->store,0x88,0x91,host->rayTracing) ||
        !setting(base+host->valid[0],0x88,0x87,0x12c) ||
        !setting(base+host->valid[1],0x88,0x86,0x12c)) return false;
    auto config = reinterpret_cast<BYTE* (__cdecl*)()>(base + host->settings)();
    if (!config || config[host->rayTracing] > 1) return false;
    canPlay = scripts->compile("int m\nbegin Function {}\n let m := GetActiveMenuMode\n SetFunctionValue (eval (m == 0 || m == 1004) && player.GetDead == 0)\nend");
    if (!canPlay || !files.read(choices)) return false;
    auto xr = reinterpret_cast<void**>(base+host->tables[0]);
    bool xrReady = XR::installStandard(xr) && XR::installFrameGen(base,xr,logLine);
    bool vrReady = VR::installStandard(reinterpret_cast<void**>(base+host->tables[1]));
    if (!xrReady) logLine("OpenXR controller adapter incomplete.");
    if (!vrReady) logLine("OpenVR controller adapter unavailable.");
    if (!xrReady && !vrReady) return false;
    rt = config + host->rayTracing;
    return true;
}
bool gameActive() {
    Value value{};
    return scripts->call(canPlay,nullptr,nullptr,&value,0) && value.type==1 && value.num==1;
}
std::string formKey(const BYTE* form) {
    if (!form) return {};
    auto id = field<unsigned>(form,0xc);
    const unsigned idx = id >> 24;
    auto data = *reinterpret_cast<BYTE**>(0x11c3f2c);
    if (!data || !id || idx >= 255 || idx >= field<unsigned>(data,0x218)) return {};
    auto mod = field<BYTE*>(data,0x21c + idx * 4);
    if (!mod || mod[0x40c] != idx) return {};
    const char* name = reinterpret_cast<const char*>(mod+0x20);
    const auto length = strnlen(name,260);
    if (!length || length == 260) return {};
    std::string file(name, length);
    for (char& c : file) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    char suffix[10]; std::snprintf(suffix,sizeof suffix,"|%06X",id & 0xffffff);
    return file + suffix;
}
std::string displayName(const BYTE* form) {
    auto name = field<const char*>(form,0x1c);
    if (!name || !*name) return {};
    int length = static_cast<int>(field<unsigned short>(form,0x20));
    if (!length || length > 1024) return {};
    std::wstring wide(length,L'\0');
    int wc = MultiByteToWideChar(CP_ACP,0,name,length,wide.data(),length);
    if (!wc) return {};
    std::string bytes(wc*4,'\0');
    int n = WideCharToMultiByte(CP_UTF8,0,wide.data(),wc,bytes.data(),static_cast<int>(bytes.size()),nullptr,nullptr);
    bytes.resize(n);
    return clean(bytes);
}
Area describe(BYTE* cell) {
    Area a;
    a.interior = (cell[0x24] & 1) != 0;
    a.name = displayName(cell);
    auto lighting = field<BYTE*>(cell,0x48);
    if (a.interior) {
        a.id = formKey(cell);
        // TESObjectCELL::extraDataList and the engine's BaseExtraList::GetByType
        // on FalloutNV 1.4.0.525. ExtraCellImageSpace (0x59) holds TESImageSpace* at 0x0c.
        using GetExtra = BYTE* (__thiscall*)(BYTE*, unsigned char);
        const auto extra = reinterpret_cast<GetExtra>(0x410220)(cell+0x28,0x59);
        if (lighting && extra) {
            const auto image = formKey(field<BYTE*>(extra,0xc));
            const auto tmpl = field<BYTE*>(cell,0xd8);
            const auto tmplId = formKey(tmpl);
            if (!image.empty() && (!tmpl || !tmplId.empty())) {
                // Both spaces must use the same image, template, inherit flags and local lighting colors.
                char traits[64];
                std::snprintf(traits,sizeof traits,"%08X/%08X/%08X/%08X/%d",field<unsigned>(cell,0xdc),
                    field<unsigned>(lighting,0),field<unsigned>(lighting,4),field<unsigned>(lighting,8),!!(cell[0x24]&0x80));
                a.group = image + "/" + (tmpl ? tmplId : "local") + "/" + traits;
            }
        }
    } else {
        const auto world = field<BYTE*>(cell,0xc0);
        if (!world || !lighting) return a;
        a.group = formKey(world);
        if (a.group.empty()) return a;
        a.x = field<int>(lighting,0); a.y = field<int>(lighting,4);
        a.id = a.group + "@" + std::to_string(a.x) + "," + std::to_string(a.y);
        if (a.name.empty()) a.name = displayName(world);
    }
    return a;
}
void setLive(bool value) {
    *rt = value ? 1 : 0;
    lastSetting = value;
}
void notice(const char* text) {
    using Queue = bool (__cdecl*)(const char*, unsigned, const char*, const char*, float, bool);
    reinterpret_cast<Queue>(0x7052f0)(text,0,nullptr,nullptr,2.0f,false);
}
void resetSession() {
    suspendInput();
    if (haveBaseline && rt && (*rt != 0) == lastSetting) setLive(baseline);
    if (haveBaseline && *liveGain == appliedGain) applyGain(defaultGain);
    haveBaseline = false;
    current = {}; lastCell = candidate = nullptr; nextCheck = candidateSince = 0;
}
void areaGain(const Decision& d) {
    applyGain(d.enabled && d.gain ? d.gain/100.f : defaultGain);
}
void updateGain(const Hands& sample, ULONGLONG now) {
    if (!gesture.active()) return;
    const bool valid = *rt && sample.tracked && sample.epoch == gainEpoch && now-sample.at <= 250;
    auto result = gesture.sample(valid ? sample.at : now,std::sqrt(sample.squared),valid,sample.both);
    switch (result.action) {
    case GainGesture::Action::anchored:
        notice("RT lighting ready - closer dims, farther brightens");
        break;
    case GainGesture::Action::preview:
        applyGain(result.percent/100.f);
        break;
    case GainGesture::Action::commit:
        if (files.save(current,std::nullopt,choices,result.percent)) {
            applyGain(result.percent/100.f);
            char msg[72];
            std::snprintf(msg,sizeof msg,"RT lighting %d%% - area saved",result.percent);
            notice(msg);
            logLine((current.id + " " + msg).c_str());
        } else {
            applyGain(beforeGesture);
            notice("RT lighting could not be saved");
        }
        break;
    case GainGesture::Action::cancel:
        applyGain(beforeGesture);
        break;
    case GainGesture::Action::none: break;
    }
}
void tick() {
    const auto now = GetTickCount64();
    if (now < nextCheck) return;
    nextCheck = now + 90;
    if (!gameActive()) { suspendInput(); candidate = nullptr; return; }
    auto player = *reinterpret_cast<BYTE**>(0x11dea3c);
    auto cell = player ? field<BYTE*>(player,0x40) : nullptr;
    if (!cell) { suspendInput(); candidate = nullptr; return; }
    if (!haveBaseline || *liveGain != appliedGain) {
        gesture = {};
        defaultGain = appliedGain = *liveGain;
    }
    if (!haveBaseline || (*rt != 0) != lastSetting) {
        cancelGain();
        baseline = lastSetting = *rt != 0;
        if (haveBaseline && !current.id.empty()) {
            auto d = choose(choices,current,baseline);
            d.enabled = lastSetting;
            areaGain(d);
        }
        haveBaseline = true;
    }
    if (cell != lastCell) {
        suspendInput();
        if (candidate != cell) { candidate = cell; candidateSince = now; return; }
        if (now-candidateSince < 160) return;
        current = describe(cell);
        lastCell = cell;
        auto previous = choices.find(current.id);
        if (previous != choices.end() && previous->second.area.group.empty() && !current.group.empty() &&
            !files.save(current,std::nullopt,choices)) logLine("Could not upgrade legacy area lighting metadata.");
        auto d = choose(choices,current,baseline);
        setLive(d.enabled);
        areaGain(d);
        logLine(("area=" + current.id + " name=" + current.name + " source=" + d.reason + " RT=" + (d.enabled?"On":"Off")).c_str());
    }
    candidate = lastCell;
    if (current.id.empty()) { suspendInput(); return; }
    AcquireSRWLockExclusive(&lock);
    auto event = pending; pending = 0;
    const auto sample = hands;
    const auto eventEpoch = clapEpoch;
    chordAllowed = handGain && !*rt;
    if (!inputUntil || now > inputUntil) { clap = {}; event = 0; }
    inputUntil = now+300;
    ReleaseSRWLockExclusive(&lock);
    auto sampledNow = GetTickCount64();
    if (!event || sampledNow-event > 300) { updateGain(sample,sampledNow); return; }
    cancelGain();
    const bool value = !*rt;
    if (files.save(current,value,choices)) {
        setLive(value);
        areaGain(choose(choices,current,baseline));
        if (value && handGain && sample.epoch == eventEpoch && std::isfinite(*liveGain)) {
            beforeGesture = *liveGain;
            gainEpoch = sample.epoch;
            const int percent = int(std::lround(std::clamp(beforeGesture,.05f,1.5f)*20.f))*5;
            gesture.start(event,percent);
            updateGain(sample,sampledNow);
        }
        logLine(("double clap saved " + current.id + " " + current.name + (value?" RT=On":" RT=Off")).c_str());
        notice(value ? "Ray tracing ON - area saved" : "Ray tracing OFF - area saved");
    } else {
        logLine("Double clap: map write failed. Previous map preserved.");
        notice("Ray tracing area could not be saved");
    }
}
}
extern "C" bool rtAreaStart(void* scriptInterface, bool enableHandGain, volatile float* gain, void (*apply)(float)) {
    handGain = enableHandGain;
    liveGain = gain;
    writeGain = apply;
    scripts = static_cast<Scripts*>(scriptInterface);
    return liveGain && writeGain && scripts && scripts->call && scripts->compile && files.locate();
}
extern "C" void rtAreaMessage(unsigned type, const void* data) {
    switch (type) {
    case 1: case 2: case 6: case 7: case 8: case 14:
        resetSession();
        playingSave = type==14 || (type==8 && data != nullptr);
        break;
    case 20:
        if (!playingSave) return;
        if (!initialized) {
            initialized = true; ready = connect();
            logLine(ready ? "RT Area Map ready." : "RT Area Map unavailable. Check the TTWVR version, script interface and map format.");
        }
        if (ready) tick();
        break;
    }
}
