// SPDX-License-Identifier: GPL-3.0-only
// Run the 32-bit fixture with a locally installed TTWVR 1.1.9, 1.2 or 1.3.4 DLL as its argument.
#include "../ControllerPoll.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
using Frame = unsigned char;
using Standard = bool (__thiscall*)(void*, Frame*);
using Timed = bool (__thiscall*)(void*, std::int64_t, Frame*);
constexpr std::int64_t displayTime = 0x1234567887654321LL;
Frame sample[0x130]{};
int device, standardCalls, timedCalls, firstCalls, secondCalls;
bool valid = true;

bool __fastcall standardDevice(void* self, void*, Frame* frame) {
    assert(self == &device && frame == sample);
    ++standardCalls;
    return valid;
}
bool __fastcall timedDevice(void* self, void*, std::int64_t time, Frame* frame) {
    assert(self == &device && time == displayTime && frame == sample);
    ++timedCalls;
    return valid;
}
void first(void*, Frame* frame, bool ok) {
    assert(ok == valid && frame == sample);
    ++firstCalls;
    if (ok) ++frame[0];
}
void second(void*, Frame* frame, bool ok) {
    assert(ok == valid && frame == sample);
    ++secondCalls;
    if (ok) {
        assert(frame[0] == 1);
        ++frame[0];
    }
}
void write(void* dest, const void* src, size_t size) {
    DWORD old, ignored;
    assert(VirtualProtect(dest, size, PAGE_EXECUTE_READWRITE, &old));
    std::memcpy(dest, src, size);
    assert(VirtualProtect(dest, size, old, &ignored));
}
}
int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    auto base = reinterpret_cast<BYTE*>(LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES));
    assert(base);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    const ttwvr::ScheduledInputLayout* layout = nullptr;
    for (const auto& candidate : ttwvr::scheduledInputLayouts)
        if (candidate.timestamp == nt->FileHeader.TimeDateStamp && candidate.imageSize == nt->OptionalHeader.SizeOfImage)
            layout = &candidate;
    assert(layout);
    auto xr = reinterpret_cast<void**>(base + layout->xrTable);
    auto vr = reinterpret_cast<void**>(base + (layout->timestamp == 0x6b28607c ? 0xad0e3c :
                                                  layout->timestamp == 0x6b0f3ded ? 0xddcb88 : 0xd82d98));
    const unsigned slot = layout->timedSlot;
    auto originalVR = vr[slot];
    void* standard = reinterpret_cast<void*>(standardDevice);
    void* timed = reinterpret_cast<void*>(timedDevice);
    write(xr+6, &standard, sizeof standard);
    write(xr+slot, &timed, sizeof timed);
    using A = ttwvr::ControllerPoll<Frame, first>;
    using B = ttwvr::ControllerPoll<Frame, second>;
    auto log = [](const char* line) { std::puts(line); };
    assert(A::installStandard(xr));
    assert(!A::installFrameGen(base, vr, log) && vr[slot] == originalVR);

    BYTE* signature = base + layout->timedCall;
    BYTE saved = *signature, bad = 0;
    write(signature, &bad, 1);
    assert(!A::installFrameGen(base, xr, log) && xr[slot] == timed);
    reinterpret_cast<Standard>(xr[6])(&device, sample);
    assert(firstCalls == 1);
    write(signature, &saved, 1);
    assert(A::installFrameGen(base, xr, log));
    assert(B::installStandard(xr) && B::installFrameGen(base, xr, log));
    assert(A::installStandard(xr) && A::installFrameGen(base, xr, log));

    auto regular = reinterpret_cast<Standard>(xr[6]);
    auto scheduled = reinterpret_cast<Timed>(xr[slot]);
    sample[0x12c] = 1;
    const auto check = [&](bool schedule, bool selected) {
        int oldA = firstCalls, oldB = secondCalls, oldStd = standardCalls, oldTimed = timedCalls;
        sample[0] = 0;
        bool result = schedule ? scheduled(&device, displayTime, sample) : regular(&device, sample);
        assert(result == valid && standardCalls == oldStd + !schedule && timedCalls == oldTimed + schedule);
        assert(firstCalls == oldA + selected && secondCalls == oldB + selected);
        assert(sample[0] == (selected && valid ? 2 : 0));
    };
    auto& mode = base[layout->manager+layout->modeOffset];
    for (bool frameGen : {false, true, false}) {
        mode = frameGen;
        for (bool success : {true, false}) {
            valid = success;
            check(false, !frameGen);
            check(true, frameGen);
        }
    }
    assert(vr[slot] == originalVR);
    std::puts("PASS controller ABI, signature fallback, two chained readers, off/on/off and invalid samples");
    return 0;
}
