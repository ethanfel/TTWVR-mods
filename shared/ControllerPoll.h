// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace ttwvr {
// Both methods return the same controller frame. TTWVR selects its
// gameplay sample using the VR manager's scheduled-input flag. Other polls
// can still occur while that flag is set.
struct ScheduledInputLayout {
    DWORD timestamp, imageSize;
    unsigned xrTable, modeCheck, timedCall, manager;
};
inline constexpr ScheduledInputLayout scheduledInputLayouts[] = {
    {0x6b0f3ded, 0x20eb000, 0xddc9c0, 0x88ca90, 0x88cc5f, 0x207a5f8},
    {0x6b0b6d02, 0x208a000, 0xd82bd0, 0x856390, 0x85655f, 0x201bcd8},
};

template<class Frame, void (*process)(void*, Frame*, bool)>
class ControllerPoll {
    using Standard = bool (__thiscall*)(void*, Frame*);
    using Scheduled = bool (__thiscall*)(void*, std::int64_t, Frame*);
    using Logger = void (*)(const char*);
    static inline Standard nextStandard{};
    static inline Scheduled nextScheduled{};
    static inline std::atomic<const volatile BYTE*> mode{};
    static inline Logger logger{};
    static inline std::atomic<bool> seen[2]{};

    static void report(bool timed, Frame* frame, bool valid) {
        if (valid && frame && reinterpret_cast<const BYTE*>(frame)[0x12c] &&
            !seen[timed].load(std::memory_order_relaxed) && !seen[timed].exchange(true) && logger)
            logger(timed ? "controller_input path=frame_gen" : "controller_input path=standard");
    }
    static bool __fastcall standard(void* self, void*, Frame* frame) {
        const bool ok = nextStandard(self, frame);
        auto flag = mode.load();
        if (!flag || !*flag) {
            if (flag) report(false, frame, ok);
            process(self, frame, ok);
        }
        return ok;
    }
    static bool __fastcall scheduled(void* self, void*, std::int64_t displayTime, Frame* frame) {
        const bool ok = nextScheduled(self, displayTime, frame);
        auto flag = mode.load();
        if (flag && *flag) {
            report(true, frame, ok);
            process(self, frame, ok);
        }
        return ok;
    }
    template<class Method, class Wrapper>
    static bool attach(void** slot, void* expected, Method& next, Wrapper wrapper) {
        // A later add-on may already wrap us. Never put our handler back on top.
        if (next) return true;
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(expected, &page, sizeof page) || page.State != MEM_COMMIT ||
            (page.Protect & PAGE_GUARD) ||
            !(page.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return false;
        DWORD old, ignored;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) return false;
        next = reinterpret_cast<Method>(expected);
        bool ok = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(wrapper), expected) == expected;
        VirtualProtect(slot, sizeof(*slot), old, &ignored);
        if (!ok) next = nullptr;
        return ok;
    }
public:
    // The caller validates the standard backend and frame layout before installation.
    static bool installStandard(void** table, void* expected) {
        return attach(table + 6, expected, nextStandard, standard);
    }
    static bool installStandard(void** table) { return installStandard(table, table[6]); }

    static bool installFrameGen(BYTE* base, void** table, Logger log) {
        if (nextScheduled) return true;
        if (!base || !table || !nextStandard) return false;
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
            nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return false;
        const ScheduledInputLayout* layout = nullptr;
        for (const auto& entry : scheduledInputLayouts) {
            if (nt->FileHeader.TimeDateStamp == entry.timestamp && nt->OptionalHeader.SizeOfImage == entry.imageSize)
                layout = &entry;
        }
        if (!layout) return false;

        constexpr BYTE timedCall[]{0x52,0xff,0x74,0x24,0x4c,0x8b,0x01,0xff,0x74,0x24,0x4c,
                                   0x8b,0x80,0x90,0,0,0,0xff,0xd0};
        constexpr BYTE modeCheck[]{0x38,0x9d,0x10,0x02,0,0,0x0f,0x84,0x29,0x02,0,0};
        bool ok = false;
        if (table == reinterpret_cast<void**>(base + layout->xrTable) &&
            !std::memcmp(base + layout->modeCheck, modeCheck, sizeof modeCheck) &&
            !std::memcmp(base + layout->timedCall, timedCall, sizeof timedCall)) {
            logger = log;
            mode.store(base + layout->manager + 0x210);
            ok = attach(table + 36, table[36], nextScheduled, scheduled);
            if (!ok) mode.store(nullptr);
        }
        if (log) log(ok ? "controller_input frame_gen=installed" : "controller_input frame_gen=unavailable");
        return ok;
    }
};
}
