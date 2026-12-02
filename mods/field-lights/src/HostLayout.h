// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace controller {
struct Backend {
    unsigned table, validStore;
    unsigned char validStoreModRM;
};
struct GrabSlot {
    unsigned active, hand, object;
};
struct Holsters {
    unsigned basisCall, basis, center, slots, enabled, editStates, units, nearest;
};
struct Layout {
    const char* version;
    unsigned timestamp, imageSize;
    Backend xr, vr;
    GrabSlot primary, secondary;
    unsigned physicalPose, manager, glove;
    Holsters holsters;
    unsigned rtReadyCheck, rtReady;
};
inline constexpr Layout builds[]={
    {"1.2",0x6b0f3ded,0x20eb000,
     {0xddc9c0,0x87c647,0x87},{0xddcb88,0x8543d4,0x86},
     {0x182ca0d,0x1328050,0x182d7e8},{0x182cadc,0x182cae0,0x182cae4},
     0x89ff40,0x207a5f8,0x1328060,
     {0x25e968,0x260370,0x25b100,0x19186d0,0x1918750,0x132b17c,0x13de3d8,0x260090},
     0x617e7c,0x1e469e1},
    {"1.1.9",0x6b0b6d02,0x208a000,
     {0xd82bd0,0x846367,0x87},{0xd82d98,0x81e694,0x86},
     {0x17d1f3d,0x12cded8,0x17d2d18},{0x17d200c,0x17d2010,0x17d2014},
     0x869070,0x201bcd8,0x12cdee8,
     {0x23ce68,0x23e870,0x239ea0,0x18bd0a8,0x18bd128,0x12d1000,0x13840e8,0x23e590},
     0x86ba3c,0x1de9919},
    {"1.1.8",0x6b07a53e,0x1ffa000,
     {0xcf62e8,0x8302bb,0x86},{0xcf6450,0x80b0f4,0x86},
     {0x1744d05,0x1240ed8,0x1745ae0},{0x1744dd4,0x1744dd8,0x1744ddc},
     0x84d1b0,0x1f8cbe0,0x1240ee8,
     {0x23b428,0x23c300,0x238420,0x182fe48,0x182fec8,0x1244000,0x12f6f78,0x23cbd0},
     0x5e0fec,0x1d5c671},
};
struct Host {
    unsigned char* base{};
    const Layout* layout{};
    explicit operator bool() const { return layout!=nullptr; }
};
}
