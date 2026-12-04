// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "Clap.h"
#include "../../../shared/ControllerPoll.h"
#include "AreaInput.h"
#include "Storage.h"
#include <cstddef>
#include <cstring>

struct Value { union { double num; BYTE* form; }; BYTE type; };
struct Scripts { bool (__cdecl* call)(void*,void*,void*,Value*,unsigned char,...);
    void *params, *extract, *format, *alt; void* (__cdecl* compile)(const char*); };
static_assert(sizeof(Value)==16 && offsetof(Value,type)==8 && sizeof(void*)==4);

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

void logLine(const char* line) { files.log(line); }
void inputWindow(ULONGLONG deadline) {
    AcquireSRWLockExclusive(&lock);
    if (!deadline) { clap = {}; pending = 0; }
    inputUntil = deadline;
    ReleaseSRWLockExclusive(&lock);
}
void observe(void*, Frame* frame, bool ok) {
    const auto now = GetTickCount64();
    AcquireSRWLockExclusive(&lock);
    if (!inputUntil || now > inputUntil) { clap = {}; pending = 0; }
    else {
        bool tracked = ok && frame && frame->valid;
        float squared = 0;
        if (tracked) {
            const auto& left = frame->hands[0].grip;
            const auto& right = frame->hands[1].grip;
            tracked = left.valid && left.tracked && right.valid && right.tracked &&
                frame->triggers[0] < .5f && frame->triggers[1] < .5f &&
                frame->grips[0] < .8f && frame->grips[1] < .8f;
            for (int i=0; i<3; ++i) {
                const float delta = left.xyz[i] - right.xyz[i];
                squared += delta * delta;
            }
        }
        if (clap.sample(now, squared, tracked)) pending = now;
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
bool connect() {
    auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(L"TTWVR.dll"));
    if (!base) return false;
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || nt->FileHeader.TimeDateStamp != 0x6b0f3ded ||
        nt->OptionalHeader.SizeOfImage != 0x20eb000 ||
        !target(base,0xcb44,0xe9,0xac870) || !target(base,0x4d1512,0xe8,0xcb44) ||
        !target(base,0x6e2dd8,0xe8,0xcb44) || std::memcmp(base+0x6e2ddd,"\x80\xb8\x2f\x01\x00\x00\x00",7) ||
        std::memcmp(base+0x4d1528,"\x38\x8a\x2f\x01\x00\x00",6) ||
        std::memcmp(base+0xb5290,"\x88\x91\x2f\x01\x00\x00",6) ||
        std::memcmp(base+0x87c647,"\x88\x87\x2c\x01\x00\x00",6) ||
        std::memcmp(base+0x8543d4,"\x88\x86\x2c\x01\x00\x00",6)) return false;
    auto config = reinterpret_cast<BYTE* (__cdecl*)()>(base + 0xcb44)();
    if (!config || config[0x12f] > 1) return false;
    canPlay = scripts->compile("int m\nbegin Function {}\n let m := GetActiveMenuMode\n SetFunctionValue (eval (m == 0 || m == 1004) && player.GetDead == 0)\nend");
    if (!canPlay || !files.read(choices)) return false;
    auto xr = reinterpret_cast<void**>(base+0xddc9c0);
    bool xrReady = XR::installStandard(xr) && XR::installFrameGen(base,xr,logLine);
    bool vrReady = VR::installStandard(reinterpret_cast<void**>(base+0xddcb88));
    if (!xrReady) logLine("OpenXR controller adapter incomplete.");
    if (!vrReady) logLine("OpenVR controller adapter unavailable.");
    if (!xrReady && !vrReady) return false;
    rt = config + 0x12f;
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
    inputWindow(0);
    if (haveBaseline && rt && (*rt != 0) == lastSetting) setLive(baseline);
    haveBaseline = false;
    current = {}; lastCell = candidate = nullptr; nextCheck = candidateSince = 0;
}
void tick() {
    const auto now = GetTickCount64();
    if (now < nextCheck) return;
    nextCheck = now + 90;
    if (!gameActive()) { inputWindow(0); candidate = nullptr; return; }
    auto player = *reinterpret_cast<BYTE**>(0x11dea3c);
    auto cell = player ? field<BYTE*>(player,0x40) : nullptr;
    if (!cell) { inputWindow(0); candidate = nullptr; return; }
    if (!haveBaseline || (*rt != 0) != lastSetting) {
        baseline = lastSetting = *rt != 0;
        haveBaseline = true;
    }
    if (cell != lastCell) {
        inputWindow(0);
        if (candidate != cell) { candidate = cell; candidateSince = now; return; }
        if (now-candidateSince < 160) return;
        current = describe(cell);
        lastCell = cell;
        auto previous = choices.find(current.id);
        if (previous != choices.end() && previous->second.area.group.empty() && !current.group.empty() &&
            !files.save(current,std::nullopt,choices)) logLine("Could not upgrade legacy area lighting metadata.");
        auto d = choose(choices,current,baseline);
        setLive(d.enabled);
        logLine(("area=" + current.id + " name=" + current.name + " source=" + d.reason + " RT=" + (d.enabled?"On":"Off")).c_str());
    }
    candidate = lastCell;
    if (current.id.empty()) { inputWindow(0); return; }
    AcquireSRWLockExclusive(&lock);
    auto event = pending; pending = 0;
    if (!inputUntil || now > inputUntil) { clap = {}; event = 0; }
    inputUntil = now+300;
    ReleaseSRWLockExclusive(&lock);
    if (!event || GetTickCount64()-event > 300) return;
    const bool value = !*rt;
    if (files.save(current,value,choices)) {
        setLive(value);
        logLine(("double clap saved " + current.id + " " + current.name + (value?" RT=On":" RT=Off")).c_str());
        notice(value ? "Ray tracing ON - area saved" : "Ray tracing OFF - area saved");
    } else {
        logLine("Double clap: map write failed. Previous map preserved.");
        notice("Ray tracing area could not be saved");
    }
}
}
extern "C" bool rtAreaStart(void* scriptInterface) {
    scripts = static_cast<Scripts*>(scriptInterface);
    return scripts && scripts->call && scripts->compile && files.locate();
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
            logLine(ready ? "RT Area Map ready." : "RT Area Map unavailable. Check TTWVR 1.2, script interface and map format.");
        }
        if (ready) tick();
        break;
    }
}
