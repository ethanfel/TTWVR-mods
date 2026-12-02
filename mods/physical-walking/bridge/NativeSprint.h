// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "OriginalWalking.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <windows.h>

namespace nativeSprint {
struct Layout {
    unsigned toggle, active, speedInstruction, recoveryCall, drainCall, debitFunction;
    unsigned minimumInstruction, entryCall, readAPFunction, speedConstant, minimumConstant;
};
inline constexpr Layout v118{
    0x40c480,0x1c17e9e,0x40b303,0x40be1f,0x40be75,0x40bbb0,
    0x40bee6,0x40c4ba,0x40afb0,0xc07b70,0xa4d9cc,
};
inline constexpr Layout v119{
    0x411ca0,0x1ca5136,0x410b23,0x41163f,0x411695,0x4113d0,
    0x411706,0x411cda,0x4107d0,0xc24ec0,0xa6a9ec,
};

inline constexpr Layout v120{
    0x436610,0x1d007be,0x435493,0x435faf,0x436005,0x435d40,
    0x436076,0x43664a,0x435140,0xc5e3c0,0xaa2a30,
};

// TTWVR's player movement and sprint charge callbacks. A manual sprint always
// sees the original multiplier, recovery clamp and AP rate.
using Debit=bool (__cdecl*)(void*,float);
inline Debit debit=nullptr;
using ReadAP=float (__cdecl*)(void*);
inline ReadAP readAP=nullptr;
inline thread_local bool freeStart=false;
inline std::atomic<float> minimumToContinue{.5f};
inline std::atomic<float> multiplier{walk::fullSprintMultiplier}, costFraction{1.f};
static_assert(std::atomic<float>::is_always_lock_free && sizeof(multiplier)==4 && alignof(decltype(multiplier))>=4);

inline void configure(bool owned=false,float effort=1.f,bool consumeAP=true) {
    const auto tuning=walk::sprintTuning(owned,effort,consumeAP);
    minimumToContinue.store(owned && !consumeAP ? std::numeric_limits<float>::lowest() : .5f,std::memory_order_relaxed);
    multiplier.store(tuning.multiplier,std::memory_order_relaxed);
    costFraction.store(tuning.costFraction,std::memory_order_relaxed);
}
// Only the addon's own toggle may start with an empty AP bar. A physical
// controller click from any other caller/thread keeps TTWVR's eligibility check.
inline bool toggle(bool (__cdecl* nativeToggle)(),bool allowEmpty) {
    freeStart=allowEmpty;
    const bool active=nativeToggle();
    freeStart=false;
    return active;
}
inline float __cdecl entryAP(void* actor) {
    return freeStart ? 1.f : readAP(actor);
}
inline bool __cdecl limitRecovery(void* actor,float amount) {
    return costFraction.load(std::memory_order_relaxed)>0.f && debit(actor,amount);
}
inline bool __cdecl charge(void* actor,float amount) {
    const float fraction=costFraction.load(std::memory_order_relaxed);
    return fraction>0.f && debit(actor,amount*fraction);
}
inline std::uint32_t address(const void* p) { return reinterpret_cast<std::uintptr_t>(p); }
inline std::uint32_t operand(const unsigned char* p) {
    std::uint32_t value;
    std::memcpy(&value,p,sizeof(value));
    return value;
}
inline void setOperand(unsigned char* p,std::uint32_t value) {
    std::memcpy(p,&value,sizeof(value));
}
// Called once on the game thread for the identified TTWVR host. Validate
// every instruction and relocated target before changing the sprint code.
inline bool install(unsigned char* host,const Layout& layout) {
    auto speed=host+layout.speedInstruction, recovery=host+layout.recoveryCall, drain=host+layout.drainCall;
    auto nativeDebit=host+layout.debitFunction;
    const unsigned char mulss[]{0xf3,0x0f,0x59,0x05};
    auto minimum=host+layout.minimumInstruction, entry=host+layout.entryCall, nativeRead=host+layout.readAPFunction;
    const unsigned char movss[]{0xf3,0x0f,0x10,0x05};
    const auto matches=[](const unsigned char* call,const unsigned char* target) {
        return call[-1]==0x56 && call[0]==0xe8 && address(call+5)+operand(call+1)==address(target);
    };
    auto constant=host+layout.speedConstant;
    if (std::memcmp(speed,mulss,sizeof(mulss)) || operand(speed+4)!=address(constant) ||
        std::memcmp(constant,&walk::fullSprintMultiplier,sizeof(float)) ||
        std::memcmp(minimum,movss,sizeof(movss)) || operand(minimum+4)!=address(host+layout.minimumConstant) ||
        *reinterpret_cast<const float*>(host+layout.minimumConstant)!=.5f ||
        !matches(recovery,nativeDebit) || !matches(drain,nativeDebit) || !matches(entry,nativeRead)) return false;

    DWORD old,unused;
    const auto span=static_cast<SIZE_T>(entry+5-speed);
    if (!VirtualProtect(speed,span,PAGE_EXECUTE_READWRITE,&old)) return false;
    debit=reinterpret_cast<Debit>(nativeDebit);
    readAP=reinterpret_cast<ReadAP>(nativeRead);
    setOperand(entry+1,reinterpret_cast<std::uintptr_t>(&entryAP)-address(entry+5));
    setOperand(minimum+4,address(&minimumToContinue));
    setOperand(speed+4,address(&multiplier));
    setOperand(recovery+1,reinterpret_cast<std::uintptr_t>(&limitRecovery)-address(recovery+5));
    setOperand(drain+1,reinterpret_cast<std::uintptr_t>(&charge)-address(drain+5));
    FlushInstructionCache(GetCurrentProcess(),speed,span);
    VirtualProtect(speed,span,old,&unused);
    return true;
}
}
