// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <cstdint>
#include <initializer_list>
#include <cstring>
#include <cstddef>

namespace walk {
// Prefix of TTWVR 1.2's virtual XINPUT_STATE followed by its active flag.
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

// The long left-stick click toggles this Boolean. The movement resolver tests
// it before substituting its remembered direction for the current stick.
inline unsigned char* findDirectionHold(unsigned char* host) {
    auto flag=host+0x207eb60;
    const auto refersToFlag=[&](const unsigned char* operand) {
        unsigned char* referenced=nullptr;
        std::memcpy(&referenced,operand,sizeof(referenced));
        return referenced==flag;
    };
    constexpr unsigned char toggle[]{0x0f,0x94,0x05};
    constexpr unsigned char test[]{0x80,0x3d};
    constexpr unsigned char skipSavedDirection[]{0x0f,0x84,0xd9,0,0,0};
    if (std::memcmp(host+0x88efff,toggle,sizeof(toggle)) || !refersToFlag(host+0x88f002) ||
        std::memcmp(host+0x88f134,test,sizeof(test)) || !refersToFlag(host+0x88f136) ||
        host[0x88f13a]!=0 || std::memcmp(host+0x88f143,skipSavedDirection,sizeof(skipSavedDirection))) return nullptr;
    return flag;
}

inline VirtualPad* findVirtualPad(unsigned char* host) {
    // Both readers check context+E18 and copy 16 bytes at context+DF8.
    constexpr unsigned char check[]{0x80,0xb8,0x18,0x0e,0,0,0,0x74,0x15,0xe8};
    constexpr unsigned char copy[]{0x0f,0x10,0x80,0xf8,0x0d,0,0,0x33,0xc0,0x0f,0x11,0x06};
    for (const auto offset:{0x268125,0x268195}) {
        const auto reader=host+offset;
        if (std::memcmp(reader,check,sizeof(check)) || std::memcmp(reader+14,copy,sizeof(copy))) return nullptr;
        std::int32_t displacement;
        std::memcpy(&displacement,reader+10,sizeof(displacement));
        if (reader+14+displacement!=host+0x17102) return nullptr;
    }
    constexpr unsigned char compareLeft[]{0x3b,0x86,0x0c,0x0e,0,0};
    constexpr unsigned char updateRevision[]{0xff,0x86,0x14,0x0e,0,0,0x66,0x0f,0xd6,0x86,0x08,0x0e,0,0};
    constexpr unsigned char publishRevision[]{0x8b,0x86,0x14,0x0e,0,0,0x89,0x86,0xf8,0x0d,0,0};
    if (std::memcmp(host+0x8918a9,compareLeft,sizeof(compareLeft)) ||
        std::memcmp(host+0x8918c0,updateRevision,sizeof(updateRevision)) ||
        std::memcmp(host+0x8918d4,publishRevision,sizeof(publishRevision))) return nullptr;
    const auto context=reinterpret_cast<unsigned char* (__cdecl*)()>(host+0x17102)();
    return context ? reinterpret_cast<VirtualPad*>(context+0xdf8) : nullptr;
}
}
