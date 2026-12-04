// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace holsters {
// Fallout owns this temporary eight-entry table. Once the wheel has drawn all
// slots, only the first occurrence of each entry may reach its destructor.
inline unsigned char *takeWheelEntry(unsigned char **entries, int slot, bool &shared) {
    auto entry = entries[slot];
    shared = false;
    if (entry) {
        for (int other = slot + 1; other < 8; ++other) {
            if (entries[other] == entry) {
                entries[other] = nullptr;
                shared = true;
            }
        }
    }
    return entry;
}
} // namespace holsters
