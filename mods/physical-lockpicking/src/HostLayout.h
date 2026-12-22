// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <string_view>

namespace locks {
// Offsets are relative to the loaded TTWVR.dll. Select a layout only after
// identifying the complete host file, including the known Linux renderer variants.
struct HostLayout {
  struct Backend { unsigned table, poll, pollBody, pulse, pulseBody; };
  struct Call { unsigned site, target; };
  struct Holsters { unsigned bones, hands, bindings, positions, enabled, ready, units, editors, anchorStride; };
  struct WristInventory { unsigned gate, tab, selection; Call commit; uint8_t acceptOffset = 0x36; };

  const char *version;
  Holsters holsters;
  Backend openVR, openXR;
  unsigned dispatch; // Zero selects controller-table chaining on hosts without an aligned dispatch site.
  Call endFrame, center, restoreHand, sleeve;
  unsigned lootSites[3], lootPreference;
  Call autoWrist, hover;
  WristInventory inventory;
  unsigned pulseSlot = 28;
  // Hosts that inline the preferences accessor load this pointer at each loot site.
  unsigned lootPreferencePointer = 0;
};

inline constexpr HostLayout host116{
    "1.1.6",
    {0x10c9d7c, 0x15f6fd0, 0x101cd50, 0x15f7f38, 0x15f7fb8, 0x10cadcc, 0x10ce970, 0x101ce24, 20},
    {0xad7e40, 0x38b4, 0x6b46e0, 0x225de, 0x6b1ef0},
    {0xad7cd8, 0x2335d, 0x6d8e70, 0x3edb, 0x6c71a0}, 0x6e43f8,
    {0x6c4d34, 0x21bd9}, {0x221573, 0x21f4f0}, {0x211945, 0x1ee4e0}, {0x1fe0c5, 0x20eca0},
    {0x1262db, 0x1264a0, 0x13a4aa}, 0xb172, {0x100fa6, 0x2545}, {0x136b3e, 0x11ca70},
    {0x13c49a, 0x122e7b4, 0x122e7f0, {0x13ea9d, 0x139f10}}};

inline constexpr HostLayout host117{
    "1.1.7",
    {0x10e5efc, 0x1613b30, 0x1038d78, 0x1614a98, 0x1614b18, 0x10e6f4c, 0x10eaaf8, 0x1038e4c, 20},
    {0xaf36d0, 0x38e6, 0x6cb930, 0x22868, 0x6c9140},
    {0xaf3568, 0x23600, 0x6f00d0, 0x3f0d, 0x6de400}, 0x6fb698,
    {0x6dbf94, 0x21e5e}, {0x2288c3, 0x226840}, {0x218c85, 0x1f5820}, {0x205405, 0x215fe0},
    {0x12713b, 0x127300, 0x13b32a}, 0xb235, {0x101aa6, 0x255e}, {0x1379be, 0x11d5a0},
    {0x13d31a, 0x124a954, 0x124a990, {0x13fd4d, 0x13ad90}}};

inline constexpr HostLayout host118{
    "1.1.8",
    {0x12f237c, 0x182eee0, 0x1243e88, 0x182fe48, 0x182fec8, 0x12f33cc, 0x12f6f78, 0x1244000, 32},
    {0xcf6450, 0x3ef9, 0x80ae70, 0x275d9, 0x808680},
    {0xcf62e8, 0x28506, 0x82f4f0, 0x45c0, 0x81d8c0}, 0x83c3b8,
    {0x81b457, 0x26a44}, {0x23b496, 0x238420}, {0x22a955, 0x2074f0}, {0x2170d5, 0x227cb0},
    {0x13352b, 0x1336f0, 0x14788a}, 0xc9af, {0x10bcd6, 0x2892}, {0x143e0e, 0x129740},
    {0x149eda, 0x1456de4, 0x1456e20, {0x14c90d, 0x1471e0}}};

inline constexpr HostLayout host119{
    "1.1.9",
    {0x137f4ec, 0x18bc140, 0x12d0e88, 0x18bd0a8, 0x18bd128, 0x138053c, 0x13840e8, 0x12d1000, 32},
    {0xd82d98, 0x3f44, 0x81e410, 0x27930, 0x81bc20},
    {0xd82bd0, 0x2888a, 0x8482e0, 0x4615, 0x832820}, 0,
    {0x82f832, 0x26d87}, {0x23ced6, 0x239ea0}, {0x22c3b5, 0x208f50}, {0x218b35, 0x229710},
    {0x1346fb, 0x1348c0, 0x148a9a}, 0xcab3, {0x10ce96, 0x28bf}, {0x144ffe, 0x12a900},
    {0x14b102, 0x14e3f74, 0x14e3fb0, {0x14dba0, 0x1483e0}, 0x39}, 47};

inline constexpr HostLayout host120{
    "1.2",
    {0x13d97d4, 0x1916c18, 0x132b000, 0x19186d0, 0x1918750, 0x13da824, 0x13de3d8, 0x132b17c, 32},
    {0xddcb88, 0x3f62, 0x854150, 0x27b06, 0x851960},
    {0xddc9c0, 0x28a6a, 0x87e5c0, 0x4638, 0x868560}, 0,
    {0x865576, 0x26f4e}, {0x25e9d6, 0x25b100}, {0x24c625, 0x227a00}, {0x23768e, 0x249970},
    {0x13912b, 0x1392f0, 0x14d93a}, 0xcb44, {0x10eb96, 0x28ce}, {0x149e4e, 0x12e940},
    {0x14ffa2, 0x153e274, 0x153e2b0, {0x152a40, 0x14d230}, 0x39}, 47};

inline constexpr HostLayout host134{
    "1.3.4",
    {0x1319ca4, 0x17458a8, 0xfe6e20, 0x17479e0, 0x1747a60, 0x131ad0c, 0x131dc30, 0xfe6fa0, 32},
    {0xad0e3c, 0x5ae550, 0x5ae550, 0x5ac7d0, 0x5ac7d0},
    {0xad0ca0, 0x5db6d0, 0x5db6d0, 0x5c3520, 0x5c3520}, 0,
    {0x5bb254, 0x6143e0}, {0x184aa3, 0x181930}, {0x1739b5, 0x153f50}, {0x1612d1, 0x171260},
    {0x9775f, 0x97aff, 0xaaa81}, 0x45880, {0x7ac7b, 0x2576b0}, {0xa77ee, 0x8e4c0},
    {0xad3c1, 0x14471e4, 0x1447220, {0xaca58, 0xaa4e0}, 0x39}, 52, 0x1319c90};

// Only the pre-Frame-Gen renderers use the addon's legacy motion shader packages.
inline constexpr bool needsLegacyMotionShaders(const HostLayout *host) {
  return host == &host116 || host == &host117 || host == &host118;
}

inline const HostLayout *identifyHost(std::string_view sha256) {
  if (sha256 == "06987f465a103dece6ea6664d0e2888df1818ae4f8ec6a042122d217c132820b" ||
      sha256 == "d2276b6b7f96e3ce0e0c55a3fd88a82c440ec039c1bba33f52ecf5c677e80a6d") return &host134;
  if (sha256 == "31625212d1d9e9a70f427d18435bdc1cf38b7f7c6c5079795f9b21b3fdfc6950" ||
      sha256 == "1b208884eacb75c316357a6fca572d2670a6a596e63fe7a32bf8d9e4d79162d6" ||
      sha256 == "a965327c208a9cb5e47a8df6476078e72df24ca9c775f21574d390007e0c16e4" ||
      sha256 == "a5198b0e839f2f718407415bac67b744e5d5ea930680bb218e680efabab1f6f4") return &host120;
  if (sha256 == "1cffc5d2387d9745cfb5fd52512071bb5b58533e39be7d79ca3a5813d876624d" ||
      sha256 == "312423a1d4c8cef7ad0255b1b8d7ba0a4e66096813097dc3885d1e35e503413c" ||
      sha256 == "3e9b583ac65dfbfe17b1d01ab4275ac2c79ca0fdcdeeb3b7ab467c9bd8784554" ||
      sha256 == "b5340e6c569d4105ea5af8bdb17b4581f0f7dafc0c53dccd5ad91175f0b7027b") return &host119;
  if (sha256 == "34a4e692927e331e317be993e5a73c17695634a5442e7f85bd9b3ce547c7ff0d" ||
      sha256 == "ec59aa4b8eb143dad7b0950415aa6b94020d66034749141aafc65cd56d370b39" ||
      sha256 == "ec33def19bafa1ef753a2a33c2509af9948dfa58952cd79ab81c9cb209c8a40c" ||
      sha256 == "5262d92f1e64a5374a702dffd8b779285c49e49091d9582a8fbd5cade3d99805") return &host118;
  if (sha256 == "119a085a5b0101f0618b8e076a421b4b89e30d72d9b6eae874f4e5af7bd3fb27" ||
      sha256 == "ae7dc0d7ba94651af0ccd729122f623d3dbdf0b85c6c787838c04bbc721135d6") return &host117;
  if (sha256 == "503266c4f4c2350b357c8c15021d8bde28973254745d9302b8e3cfde66489a27" ||
      sha256 == "63712922499b2155a3d2c6f54abbdfc1eaf95d08712b937c6276d6a8ae0d774d") return &host116;
  return nullptr;
}
} // namespace locks
