// SPDX-License-Identifier: GPL-3.0-only
#include "Runtime.h"
#include <climits>
#include <cstdio>
#include <map>
#include <vector>

namespace pip {
namespace {
constexpr unsigned recipeMenu = 0x11d8e90;
int radius;
unsigned tenpenny, sink;
Ptr cachedMenu{}, cachedCell{};
DWORD lastScan{};
bool previewUsedStorage{};
std::vector<unsigned> chestIDs;
struct Supply {
    int count{};
    unsigned firstChest{};
};
std::unordered_map<unsigned, Supply> supplies;

Ptr form(unsigned id) {
    Ptr map = read<Ptr>((void *)0x11c54c0);
    unsigned size = read<unsigned>(map, 4);
    if (!size)
        return nullptr;
    for (Ptr n = read<Ptr>(read<Ptr>(map, 8), 4 * (id % size)); n; n = read<Ptr>(n))
        if (read<unsigned>(n, 4) == id)
            return read<Ptr>(n, 8);
    return nullptr;
}

Ptr extra(Ptr list, int type) {
    for (Ptr p = read<Ptr>(list, 4); p; p = read<Ptr>(p, 8))
        if (p[4] == type)
            return p;
    return nullptr;
}

int amount(Ptr actor, Ptr item) {
    if (!actor || !item)
        return 0;
    return std::max(0, reinterpret_cast<int(__thiscall *)(Ptr, Ptr)>(0x575610)(actor, item));
}

unsigned owner(Ptr list) { return read<unsigned>(read<Ptr>(extra(list, 0x21), 12), 12); }

bool playerOwner(unsigned id) { return id == 7 || id == 0x1b2a4; }

bool atHome(Ptr pc, Ptr cell) {
    if (!cell || !(cell[0x24] & 1))
        return false;
    unsigned id = read<unsigned>(cell, 12), who = owner(cell + 0x28);
    if (who && !playerOwner(who))
        return false;
    if (id == 0x151e3)
        return amount(pc, form(0x151e4)) > 0;
    if (id == tenpenny)
        return amount(pc, form(0x1522e)) > 0;
    if (id == 0xb8a7d)
        return amount(pc, form(0x1673df)) > 0;
    return playerOwner(who) || id == 0x10f23c || id == sink;
}

bool bench(Ptr menu, Ptr pc) {
    if (!radius || !menu || !pc || read<Ptr>(menu, 0x60) != pc)
        return false;
    const unsigned category = read<unsigned>(read<Ptr>(menu, 0x64), 12);
    return category == 0x13b2c1 || category == 0x153621;
}

bool shareable(Ptr item) {
    if (!item || (read<unsigned>(item, 8) & 0x400))
        return false;
    return item[4] == 0x1d || item[4] == 0x1f || item[4] == 0x29 || item[4] == 0x2f;
}

// A plain stack can be transferred by count. Leave individually owned or
// modified instances in storage, including mixed plain/decorated entries.
int plainAmount(Ptr chest, Ptr item) {
    Ptr changes = read<Ptr>(extra(chest + 0x44, 0x15), 12);
    for (Ptr node = read<Ptr>(changes); node; node = read<Ptr>(node, 4)) {
        Ptr entry = read<Ptr>(node);
        if (read<Ptr>(entry, 8) == item && read<Ptr>(read<Ptr>(entry)))
            return 0;
    }
    for (Ptr n = read<Ptr>(chest, 0x20) + 0x34; n; n = read<Ptr>(n, 4)) {
        Ptr entry = read<Ptr>(n);
        if (read<Ptr>(entry, 4) == item && read<Ptr>(read<Ptr>(entry, 8)))
            return 0;
    }
    return amount(chest, item);
}

void scan(Ptr menu, Ptr pc, bool force) {
    Ptr cell = read<Ptr>(pc, 0x40);
    DWORD now = GetTickCount();
    if (!force && menu == cachedMenu && cell == cachedCell && now - lastScan < 750)
        return;
    if (menu != cachedMenu || cell != cachedCell)
        previewUsedStorage = false;
    cachedMenu = menu;
    cachedCell = cell;
    lastScan = now;
    chestIDs.clear();
    supplies.clear();
    if (!atHome(pc, cell))
        return;
    std::vector<std::pair<float, unsigned>> byDistance;
    for (Ptr n = cell + 0xac; n; n = read<Ptr>(n, 4)) {
        Ptr ref = read<Ptr>(n), base = read<Ptr>(ref, 0x20);
        if (!base || base[4] != 0x1b || read<Ptr>(ref, 0x40) != cell || (read<unsigned>(ref, 8) & 0x800020) ||
            read<Ptr>(base, 0x6c) || !read<Ptr>(read<Ptr>(ref, 0x64), 0x14))
            continue;
        float dist = 0;
        for (int i = 0x30; i <= 0x38; i += 4) {
            float delta = read<float>(ref, i) - read<float>(pc, i);
            dist += delta * delta;
        }
        if (!(dist <= float(radius * radius)))
            continue;
        auto who = owner(ref + 0x44);
        if ((who && !playerOwner(who)) || !usableStorage(ref))
            continue;
        byDistance.emplace_back(dist, read<unsigned>(ref, 12));
    }
    std::sort(byDistance.begin(), byDistance.end());
    for (auto v : byDistance)
        chestIDs.push_back(v.second);
}

using Entry = Ptr(__thiscall *)(Ptr, Ptr, int);
auto nativeEntry = reinterpret_cast<Entry>(0x576260);
struct Take {
    Ptr chest, item;
    int quantity;
};
void transfer(Ptr from, Ptr to, Ptr item, int n) {
    using Move = Ptr(__thiscall *)(Ptr, Ptr, Ptr, int, bool, bool, Ptr, int, int, bool, bool);
    read<Move>(read<Ptr>(from), 0x17c)(from, item, nullptr, n, false, false, to, 0, 0, true, false);
}

bool provision(Ptr recipe, int batches) {
    auto menu = read<Ptr>((void *)recipeMenu), pc = read<Ptr>((void *)0x11dea3c);
    if (!active || !recipe || !bench(menu, pc))
        return true;
    // Keep a stale recipe preview from spending supplies after a chest is locked.
    const bool previouslyShared = cachedMenu == menu && previewUsedStorage;
    scan(menu, pc, true);
    if (chestIDs.empty() && !previouslyShared)
        return true;
    std::map<Ptr, int> needed;
    for (Ptr n = recipe + 0x3c; n; n = read<Ptr>(n, 4)) {
        Ptr ingredient = read<Ptr>(n), item = read<Ptr>(ingredient, 4);
        if (!shareable(item))
            continue;
        auto quantity = read<unsigned>(ingredient);
        if (quantity > unsigned((INT_MAX - needed[item]) / batches))
            return false;
        needed[item] += int(quantity) * batches;
    }
    std::vector<Take> plan;
    for (auto [item, quantity] : needed) {
        int missing = quantity - amount(pc, item);
        for (auto id : chestIDs) {
            if (missing <= 0)
                break;
            auto chest = form(id);
            if (!chest)
                continue;
            int take = std::min(missing, plainAmount(chest, item));
            if (take)
                plan.push_back({chest, item, take});
            missing -= take;
        }
        if (missing > 0)
            return false;
    }
    std::vector<Take> moved;
    for (const auto &step : plan) {
        int before = amount(pc, step.item);
        transfer(step.chest, pc, step.item, step.quantity);
        int received = std::clamp(amount(pc, step.item) - before, 0, step.quantity);
        if (received)
            moved.push_back({step.chest, step.item, received});
        if (received != step.quantity) {
            for (auto i = moved.rbegin(); i != moved.rend(); ++i)
                transfer(pc, i->chest, i->item, i->quantity);
            return false;
        }
    }
    return true;
}
} // namespace

#ifdef SORTING_GAME_TEST
void describeStorage(Ptr chest, Ptr item) {
    auto pc = read<Ptr>((void *)0x11dea3c), cell = read<Ptr>(pc, 0x40), base = read<Ptr>(chest, 0x20);
    char line[300];
    std::snprintf(line, sizeof line,
                  "QA storage radius=%d home=%d cell=%x owner=%x key=%d bins=%u included=%d plain=%d "
                  "actual=%d refOwner=%x script=%p flags=%x rangeZ=%.0f type=%x",
                  radius, atHome(pc, cell), read<unsigned>(cell, 12), owner(cell + 0x28),
                  amount(pc, form(0x151e4)), unsigned(chestIDs.size()),
                  int(std::count(chestIDs.begin(), chestIDs.end(), read<unsigned>(chest, 12))),
                  plainAmount(chest, item), amount(chest, item), owner(chest + 0x44), read<Ptr>(base, 0x6c),
                  read<unsigned>(chest, 8), read<float>(chest, 0x38) - read<float>(pc, 0x38), item[4]);
    log(line);
}
#endif
void configureStorage(int range, int fo3Index, int owbIndex) {
    radius = std::clamp(range, 0, 4096);
    tenpenny = unsigned(fo3Index) < 255 ? (unsigned(fo3Index) << 24) | 0x170e7 : 0;
    sink = unsigned(owbIndex) < 255 ? (unsigned(owbIndex) << 24) | 0x30af : 0;
}
void resetStorage() {
    cachedMenu = cachedCell = nullptr;
    previewUsedStorage = false;
    chestIDs.clear();
    supplies.clear();
}
Ptr __fastcall recipeInventory(Ptr pc, void *, Ptr item, int flag) {
    Ptr entry = nativeEntry(pc, item, flag), menu = read<Ptr>((void *)recipeMenu);
    if (!active || pc != read<Ptr>((void *)0x11dea3c) || !bench(menu, pc) || !shareable(item))
        return entry;
    scan(menu, pc, false);
    if (chestIDs.empty())
        return entry;
    auto [it, fresh] = supplies.try_emplace(read<unsigned>(item, 12));
    auto &supply = it->second;
    if (fresh) {
        for (auto id : chestIDs) {
            Ptr chest = form(id);
            if (!chest)
                continue;
            int available = plainAmount(chest, item);
            if (!available)
                continue;
            if (!supply.firstChest)
                supply.firstChest = id;
            supply.count += std::min(available, INT_MAX - supply.count);
        }
    }
    if (supply.count) {
        int total = std::max(0, read<int>(entry, 4));
        total += std::min(supply.count, INT_MAX - total);
        if (!entry)
            if (Ptr chest = form(supply.firstChest))
                entry = nativeEntry(chest, item, flag);
        // Both recipe callers own and destroy this display entry.
        if (entry) {
            previewUsedStorage = true;
            std::memcpy(entry + 4, &total, sizeof(total));
        }
    }
    return entry;
}

extern "C" void __cdecl sortingSupply(Ptr recipe, int *batches) {
    if (*batches > 0 && !provision(recipe, *batches)) {
        *batches = 0; // The game's existing quantity-cancel path.
        log("craft cancelled: nearby supplies changed");
    }
}
// In the verified quantity callback ECX is the selected recipe, [EBP+8]
// is the confirmed quantity. Resume the original input-list getter.
__attribute__((naked)) void storageConfirm() {
    __asm__ volatile("pushl %ecx\n\t"
                     "leal 8(%ebp), %eax\n\t"
                     "pushl %eax\n\tpushl %ecx\n\tcall _sortingSupply\n\t"
                     "addl $8, %esp\n\tpopl %ecx\n\t"
                     "movl $0x5a8080, %eax\n\tjmp *%eax");
}
} // namespace pip
