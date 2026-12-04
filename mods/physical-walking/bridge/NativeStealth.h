// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "PaceStealth.h"
#include <atomic>
#include <cstring>
#include <windows.h>

namespace nativeStealth {
inline std::atomic<std::uint64_t> sample{0};
inline bool installed = false; // Set before the first gameplay poll.

// Retail 1.4.0.525 detection formula. The caller owns the detector/target
// pair. The formula owns the sight and crouch inputs, and has just stored
// the armor- and running-adjusted movement sound at frame - 0x44.
extern "C" __attribute__((used,noinline)) inline void __cdecl
walkingFootstepScale(unsigned char* frame) {
    const auto current = sample.load(std::memory_order_relaxed);
    if (!current || *reinterpret_cast<const unsigned*>(frame + 4) != 0x8a1532 ||
        *reinterpret_cast<const int*>(frame + 0x14) || frame[0x30]) return;
    const auto caller = *reinterpret_cast<unsigned char**>(frame);
    const auto target = *reinterpret_cast<void**>(caller + 0x0c);
    if (!target || target != *reinterpret_cast<void**>(0x11dea3c)) return;
    const float gain = walk::PaceStealth::multiplier(current, GetTickCount64());
    if (gain < 1.f) *reinterpret_cast<float*>(frame - 0x44) *= gain;
}

// At this site the x87 stack is empty. Preserve the integer registers and
// flags, then replay the original action-sound setting lookup's first MOV.
__attribute__((naked,noinline)) inline void footstepSite() {
    __asm__ volatile(
        "pushfl\n\tpushl %eax\n\tpushl %edx\n\tpushl %ebp\n\t"
        "call _walkingFootstepScale\n\taddl $4, %esp\n\t"
        "popl %edx\n\tpopl %eax\n\tpopfl\n\t"
        "movl $0x11cd080, %ecx\n\tret");
}

inline bool install() {
    auto site = reinterpret_cast<unsigned char*>(0x6431ef);
    constexpr unsigned char soundBoundary[]{
        0xd9,0x45,0xbc, 0xd8,0x4d,0x94, 0xd9,0x5d,0xbc,
        0xb9,0x80,0xd0,0x1c,0x01, 0xe8,0x27,0x0c,0xdc,0xff};
    constexpr unsigned char callerTail[]{0x8b,0x55,0xf0,0x52};
    constexpr unsigned char callerCleanup[]{0x83,0xc4,0x64,0x89,0x45,0xf8};
    if (std::memcmp(site-9, soundBoundary, sizeof(soundBoundary)) ||
        std::memcmp(reinterpret_cast<void*>(0x8a1529),callerTail,sizeof(callerTail)) ||
        std::memcmp(reinterpret_cast<void*>(0x8a1532),callerCleanup,sizeof(callerCleanup))) return false;
    DWORD old, ignored;
    if (!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old)) return false;
    const std::uint32_t delta = reinterpret_cast<std::uintptr_t>(&footstepSite) -
                                reinterpret_cast<std::uintptr_t>(site + 5);
    site[0] = 0xe8;
    std::memcpy(site+1,&delta,sizeof(delta));
    FlushInstructionCache(GetCurrentProcess(),site,5);
    VirtualProtect(site,5,old,&ignored);
    return true;
}
}
