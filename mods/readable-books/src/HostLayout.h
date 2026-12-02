// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace controller {
struct Backend {
    unsigned validStore;
    unsigned char modRM;
};
struct GrabSlot {
    unsigned active, hand, object;
};
struct Layout {
    const char* version;
    unsigned timestamp, imageSize;
    Backend xr, vr;
    GrabSlot primary, secondary;
    unsigned physicalPose, manager;
};
inline constexpr Layout builds[]={
    {"1.2",0x6b0f3ded,0x20eb000,
     {0x87c647,0x87},{0x8543d4,0x86},
     {0x182ca0d,0x1328050,0x182d7e8},{0x182cadc,0x182cae0,0x182cae4},
     0x89ff40,0x207a5f8},
    {"1.1.9",0x6b0b6d02,0x208a000,
     {0x846367,0x87},{0x81e694,0x86},
     {0x17d1f3d,0x12cded8,0x17d2d18},{0x17d200c,0x17d2010,0x17d2014},
     0x869070,0x201bcd8},
    {"1.1.8",0x6b07a53e,0x1ffa000,
     {0x8302bb,0x86},{0x80b0f4,0x86},
     {0x1744d05,0x1240ed8,0x1745ae0},{0x1744dd4,0x1744dd8,0x1744ddc},
     0x84d1b0,0x1f8cbe0},
    {"1.1.7",0x6afa9b4f,0x1d84000,
     {0x6f0e9b,0x86},{0x6cbbb4,0x86},
     {0x1538805,0x1035e60,0x15395e0},{0x15388d4,0x15388d8,0x15388dc},
     0x70acb0,0x1d1fab0},
};
struct Host {
    unsigned char* base{};
    const Layout* layout{};
    explicit operator bool() const { return layout!=nullptr; }
};
}
