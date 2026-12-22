// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <cstdint>
#include <initializer_list>
#include <cstring>
#include <cstddef>

namespace walk {
// Prefix of TTWVR's virtual XINPUT_STATE followed by its active flag.
// The standard and extended XInput readers share this state.
struct VirtualPad {
    LONG packet;
    unsigned short buttons;
    unsigned char triggers[2];
    LONG left;
    short right[2];
    LONG previousButtonsAndTriggers;
    LONG previousLeft;
    LONG previousRight;
    LONG revision;
    unsigned char active;

    bool release(LONG expected) {
        const LONG oldPacket=InterlockedCompareExchange(&packet,0,0);
        if (!expected || InterlockedCompareExchange(&left,0,expected)!=expected) return false;
        // TTWVR compares its next report against these cached axes and publishes
        // its revision as the XInput packet number, including for a repeated direction.
        InterlockedCompareExchange(&previousLeft,0,expected);
        const LONG nextPacket=InterlockedIncrement(&revision);
        InterlockedCompareExchange(&packet,nextPacket,oldPacket);
        return true;
    }
};
static_assert(offsetof(VirtualPad,left)==8 && offsetof(VirtualPad,previousLeft)==0x14);
static_assert(offsetof(VirtualPad,revision)==0x1c && offsetof(VirtualPad,active)==0x20);

// Private addresses of the auto-walk flag and the virtual pad in one TTWVR build.
struct PadLayout {
    unsigned holdFlag, holdToggle, holdTest, holdSkip;
    unsigned char holdSkipSpan;
    unsigned readers[2], context, state, compareLeft, updateRevision, readRevision, publishRevision;
};
inline constexpr PadLayout pad120{0x207eb60,0x88efff,0x88f134,0x88f143,0xd9,
    {0x268125,0x268195},0x17102,0xdf8,0x8918a9,0x8918c0,0x8918d4,0x8918da};
inline constexpr PadLayout pad134{0x219ef10,0x5e81c3,0x5e82f8,0x5e8307,0xd5,
    {0x1946b5,0x194705},0x5f4780,0xf00,0x5eaee9,0x5eaf00,0x5eaf14,0x5eaf21};

// The long left-stick click toggles this Boolean. The movement resolver tests
// it before substituting its remembered direction for the current stick.
inline unsigned char* findDirectionHold(unsigned char* host,const PadLayout& layout) {
    auto flag=host+layout.holdFlag;
    const auto refersToFlag=[&](const unsigned char* operand) {
        unsigned char* referenced=nullptr;
        std::memcpy(&referenced,operand,sizeof(referenced));
        return referenced==flag;
    };
    constexpr unsigned char toggle[]{0x0f,0x94,0x05};
    constexpr unsigned char test[]{0x80,0x3d};
    const unsigned char skipSavedDirection[]{0x0f,0x84,layout.holdSkipSpan,0,0,0};
    const auto set=host+layout.holdToggle, check=host+layout.holdTest;
    if (std::memcmp(set,toggle,sizeof(toggle)) || !refersToFlag(set+3) ||
        std::memcmp(check,test,sizeof(test)) || !refersToFlag(check+2) || check[6]!=0 ||
        std::memcmp(host+layout.holdSkip,skipSavedDirection,sizeof(skipSavedDirection))) return nullptr;
    return flag;
}

inline VirtualPad* findVirtualPad(unsigned char* host,const PadLayout& layout) {
    // Both readers check the active flag and copy the 16-byte state from the same context.
    const auto refersTo=[&](const unsigned char* code,std::initializer_list<unsigned char> opcode,std::size_t offset) {
        const std::uint32_t expected=layout.state+static_cast<std::uint32_t>(offset);
        std::uint32_t displacement;
        std::memcpy(&displacement,code+opcode.size(),sizeof(displacement));
        return !std::memcmp(code,opcode.begin(),opcode.size()) && displacement==expected;
    };
    constexpr unsigned char inactive[]{0x00,0x74,0x15,0xe8};
    constexpr unsigned char copyOut[]{0x33,0xc0,0x0f,0x11,0x06};
    for (const auto offset:layout.readers) {
        const auto reader=host+offset;
        if (!refersTo(reader,{0x80,0xb8},offsetof(VirtualPad,active)) || std::memcmp(reader+6,inactive,sizeof(inactive)) ||
            !refersTo(reader+14,{0x0f,0x10,0x80},0) || std::memcmp(reader+21,copyOut,sizeof(copyOut))) return nullptr;
        std::int32_t displacement;
        std::memcpy(&displacement,reader+10,sizeof(displacement));
        if (reader+14+displacement!=host+layout.context) return nullptr;
    }
    const auto update=host+layout.updateRevision;
    if (!refersTo(host+layout.compareLeft,{0x3b,0x86},offsetof(VirtualPad,previousLeft)) ||
        !refersTo(update,{0xff,0x86},offsetof(VirtualPad,revision)) ||
        !refersTo(update+6,{0x66,0x0f,0xd6,0x86},offsetof(VirtualPad,previousButtonsAndTriggers)) ||
        !refersTo(host+layout.readRevision,{0x8b,0x86},offsetof(VirtualPad,revision)) ||
        !refersTo(host+layout.publishRevision,{0x89,0x86},0)) return nullptr;
    const auto context=reinterpret_cast<unsigned char* (__cdecl*)()>(host+layout.context)();
    return context ? reinterpret_cast<VirtualPad*>(context+layout.state) : nullptr;
}
}
