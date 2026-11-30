// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace holsters {
struct Backend {
    unsigned table, validityStore, pulseThunk, pulseBody;
    unsigned char validityRegister;
};
struct MenuFunctions {
    unsigned formName, findRow, worn, slotPreview, loadIcon, assign;
};
struct HolsterFunctions {
    unsigned nearPoint, nearHand, gate, resolve, draw;
};
struct CallSites {
    unsigned candidate, gateFirst, gateSecond, early, drawResolve, gateResolve, slotResolve, equipResolve, preview, draw, wrist;
};
struct Globals {
    unsigned retry, selectedForm, wheel, edit, primaryHeld, primaryHand, secondaryHeld, secondaryHand;
};
struct TestLayout {
    unsigned nearCall, assignFavorite, pose, manager, handSlots, centers;
};
struct HostLayout {
    unsigned timestamp, imageSize, pulseSlot;
    Backend xr, vr;
    MenuFunctions menu;
    HolsterFunctions holster;
    CallSites calls;
    Globals state;
    TestLayout test;
};
inline constexpr HostLayout hostLayouts[] = {
    {0x6b0b6d02, 0x208a000, 47,
     {0xd82bd0, 0x846367, 0x4615, 0x832820, 0x87}, {0xd82d98, 0x81e694, 0x27930, 0x81bc20, 0x86},
     {0x149c60, 0x12f0c0, 0x14fcd0, 0x1496a0, 0x3e8b, 0x1483e0},
     {0x23e420, 0x23e590, 0x239df0, 0x69c4, 0x240280},
     {0x239736, 0x239757, 0x2394b0, 0x2397ba, 0x2402c1, 0x239e45, 0x23f5ba, 0x36b35d, 0x131a8c, 0x23951e, 0x14dba0},
     {0x18bd19c, 0x14e3fb0, 0x14e3f95, 0x12d1000, 0x17d1f3d, 0x12cded8, 0x17d200c, 0x17d2010},
     {0x23e6f8, 0x147ce0, 0x869070, 0x201bcd8, 0x12d0fcc, 0x18bd0a8}},
    {0x6b07a53e, 0x1ffa000, 28,
     {0xcf62e8, 0x8302bb, 0x45c0, 0x81d8c0, 0x86}, {0xcf6450, 0x80b0f4, 0x275d9, 0x808680, 0x86},
     {0x148a50, 0x12def0, 0x14ea00, 0x148490, 0x3e40, 0x1471e0},
     {0x23cab0, 0x23cbd0, 0x238370, 0x6929, 0x23e7c0},
     {0x237cc3, 0x237ce4, 0x237a40, 0x237d47, 0x23e801, 0x2383c5, 0x23db5a, 0x36917d, 0x1308bc, 0x237aab, 0x14c90d},
     {0x182ff3c, 0x1456e20, 0x1456e05, 0x1244000, 0x1744d05, 0x1240ed8, 0x1744dd4, 0x1744dd8},
     {0x23cd38, 0x146ae0, 0x84d1b0, 0x1f8cbe0, 0x1243fcc, 0x182fe48}},
};
} // namespace holsters
