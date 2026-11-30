// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace host::detail {
struct GrabSlot { unsigned active, hand, object; };
struct ReloadLayout {
    unsigned capture, remember, restore, find, slot;
    unsigned restoreFindCall, saveSlotCall, slotThunk, currentKey;
    unsigned veto, fireCheck, dryCheck;
    unsigned active, gun, magazine, slide, openBolt, cylinder, chambered, magazineState, rounds;
};
struct Layout {
    const char* version;
    unsigned timestamp, imageSize;
    unsigned xrTable, vrTable, xrValidStore, vrValidStore;
    GrabSlot primary, secondary;
    unsigned take, draw, drawHand, physicalPose, manager;
    unsigned holsterActionCall, holsterAction, handSlots, nearestHolster;
    unsigned magazineReturn, spareReturn;
    unsigned char xrStoreModRM, takePush;
    const ReloadLayout* reload;
    // Scheduled OpenXR input in 1.1.9, selected by a byte on the VR manager.
    unsigned timedDispatch{}, timedMode{};
};
inline constexpr ReloadLayout reload118{
    0x3a9ad0, 0x3b8f30, 0x39a9a0, 0x3a1f50, 0x23a000,
    0x39a9c6, 0x3b8c0d, 0x2f63a, 0x124c05c,
    0x399d50, 0x39c512, 0x39ce2f,
    0x1c11f3d, 0x1c11fa4, 0x1c11f8c, 0x1c11f90, 0x1c120f7, 0x1c12930, 0x124bf58, 0x1c1212c, 0x1c12130};
inline constexpr ReloadLayout reload119{
    0x3acf70, 0x3bd590, 0x39de50, 0x3a53f0, 0x23b9b0,
    0x39de76, 0x3bd26d, 0x2fa59, 0x12d9064,
    0x39d200, 0x39f9c2, 0x3a02df,
    0x1c9f1bd, 0x1c9f224, 0x1c9f20c, 0x1c9f210, 0x1c9f377, 0x1c9fbb0, 0x12d8f60, 0x1c9f3ac, 0x1c9f3b0};
inline constexpr Layout layouts[] = {
    {"1.1.9", 0x6b0b6d02, 0x208a000,
     0xd82bd0, 0xd82d98, 0x846333, 0x81e694,
     {0x17d1f3d,0x12cded8,0x17d2d18}, {0x17d200c,0x17d2010,0x17d2014},
     0x1ddf10, 0x239000, 0x12d0e84, 0x869070, 0x201bcd8, 0x23951e, 0x240280, 0x12d0fcc, 0x23e590, 0x3d739b, 0x3d9ef2, 0x81, 0x57, &reload119, 0x85656a, 0x210},
    {"1.1.8", 0x6b07a53e, 0x1ffa000,
     0xcf62e8, 0xcf6450, 0x8302bb, 0x80b0f4,
     {0x1744d05,0x1240ed8,0x1745ae0}, {0x1744dd4,0x1744dd8,0x1744ddc},
     0x1dc4a0, 0x237590, 0x1243e84, 0x84d1b0, 0x1f8cbe0, 0x237aab, 0x23e7c0, 0x1243fcc, 0x23cbd0, 0x3d2132, 0x3d4c80, 0x86, 0x56, &reload118},
    {"1.1.7", 0x6afa9b4f, 0x1d84000,
     0xaf3568, 0xaf36d0, 0x6f0e9b, 0x6cbbb4,
     {0x1538805,0x1035e60,0x15395e0}, {0x15388d4,0x15388d8,0x15388dc},
     0x1cd9e0, 0x2259b0, 0x1038d74, 0x70acb0, 0x1d1fab0, 0x225ecb, 0x22a440, 0x1038e1c, 0x229680, 0x3b4a4c, 0x3b729e, 0x86, 0x56, nullptr},
};
}
