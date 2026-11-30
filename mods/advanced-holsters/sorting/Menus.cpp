// SPDX-License-Identifier: GPL-3.0-only
#include "Runtime.h"
#include <cstdio>
#include <atomic>
#include <cstddef>
#include <climits>
#include <vector>

namespace pip {
namespace {
struct ItemRow {
    Ptr form, entry, extra;
    unsigned char stack[16];
    char name[64];
    int count;
    unsigned char display[64];
};
static_assert(sizeof(ItemRow) == 160 && offsetof(ItemRow, count) == 0x5c);
struct Rows {
    ItemRow *begin, *end, *capacity;
};
using Builder = void(__cdecl *)(Ptr, Ptr, Rows *);
using Tab = void(__cdecl *)(int);
using Predicate = bool(__cdecl *)(Ptr);
using Compare = int(__cdecl *)(Ptr, Ptr);
constexpr unsigned menuAddress = 0x11d9ea4;
struct MenuLayout {
    unsigned timestamp, imageSize;
    unsigned tab, page, mode, wheel;
    unsigned collect, collectCalls[2];
    unsigned paint, paintCalls[3];
    unsigned category, categoryCall;
    unsigned xrTable, vrTable, destroyRows;
};
constexpr MenuLayout layouts[] = {
    {0x6b0b6d02, 0x208a000, 0x14e3f74, 0x14e4060, 0x14e3f70, 0x14e3f95,
     0x12add0, {0x1319e4, 0x14a9cc}, 0x140a6, {0x129c8c, 0x12c753, 0x135cee},
     0x149cb0, 0x149a25, 0xd82bd0, 0xd82d98, 0x2472b},
    {0x6b07a53e, 0x1ffa000, 0x1456de4, 0x1456ed0, 0x1456de0, 0x1456e05,
     0x129c10, {0x130814, 0x1497b6}, 0x13f07, {0x128acc, 0x12b593, 0x134afe},
     0x148aa0, 0x148815, 0xcf62e8, 0xcf6450, 0x24410},
};
const MenuLayout *layout{};
int wristTab() { return read<int>(host, layout->tab); }
int pauseTab() { return read<int>(read<Ptr>((void *)menuAddress), 0x84); }
bool wristItems() {
    return !read<int>(host, layout->page) && !read<int>(host, layout->mode) && !host[layout->wheel];
}
void __cdecl build(Ptr player, Ptr selection, Rows *rows) {
    reinterpret_cast<Builder>(host + layout->collect)(player, selection, rows);
    if (!rows || !rows->begin || !wristItems())
        return;
    std::lock_guard guard(stateLock);
    const int tab = wristTab();
    if (!active || (!choices.order && !choices.filter(tab)))
        return;
    // Keep each row's entry, ExtraDataList, action flags and presentation together.
    if (choices.filter(tab))
        rows->end = std::remove_if(rows->begin, rows->end,
                                   [tab](const ItemRow &row) { return !keep(row.form, tab); });
    if (choices.order)
        std::stable_sort(rows->begin, rows->end, [](const ItemRow &a, const ItemRow &b) {
            double x = score(a.form, a.count), y = score(b.form, b.count);
            if (x != y)
                return x > y;
            return _strnicmp(a.name, b.name, sizeof a.name) < 0;
        });
}

std::atomic<DWORD> gripTime{};
using Poll = bool(__thiscall *)(void *, Ptr);
template <int Backend> struct Input {
    static inline Poll original{};
    static bool __fastcall poll(void *system, void *, Ptr frame) {
        const bool ok = original(system, frame);
        bool held = false;
        if (ok && frame && frame[0x12c]) {
            for (int h = 0; h < 2; ++h)
                held |=
                    frame[0x5c + 64 * h] && frame[0x5d + 64 * h] && read<float>(frame, 0x118 + 4 * h) > .65f;
        }
        gripTime = held ? GetTickCount() : 0;
        return ok;
    }
};
void __cdecl wristCategory(int next) {
    const int current = wristTab();
    DWORD stamp = gripTime.load();
    if (stamp && GetTickCount() - stamp < 180 && wristItems()) {
        bool order = next == (current + 1) % 5;
        change(current, order);
        next = current;
    }
    reinterpret_cast<Tab>(host + layout->category)(next);
}

bool __cdecl hidden(Ptr entry) {
    if (reinterpret_cast<Predicate>(0x782620)(entry))
        return true;
    std::lock_guard guard(stateLock);
    return active && !keep(read<Ptr>(entry, 8), pauseTab());
}
int __cdecl compare(Ptr left, Ptr right) {
    Ptr a = read<Ptr>(left, 4), b = read<Ptr>(right, 4);
    if (a && b) {
        std::lock_guard guard(stateLock);
        if (active && choices.order && unsigned(pauseTab()) < 5) {
            // The menu creates display entries with one count per displayed stack.
            double x = score(read<Ptr>(a, 8), read<int>(a, 4));
            double y = score(read<Ptr>(b, 8), read<int>(b, 4));
            if (x != y)
                return x > y ? -1 : 1;
        }
    }
    return reinterpret_cast<Compare>(0x7824e0)(left, right);
}

using Draw = void(__cdecl *)(Ptr, unsigned *, int, int, const float *, float);
void __cdecl draw(Ptr model, unsigned *pixels, int width, int height, const float *tint, float opacity) {
    reinterpret_cast<Draw>(host + layout->paint)(model, pixels, width, height, tint, opacity);
    if (!model || !pixels || !tint || width < 256 || height < 180 || width > 4096 || height > 4096 ||
        read<int>(model, 0x864) || read<int>(model, 0x238) || model[0x240] || !wristItems())
        return;
    sorting::Choices settings;
    {
        std::lock_guard guard(stateLock);
        if (!active)
            return;
        settings = choices;
    }
    int tab = read<int>(model, 0x23c);
    if (unsigned(tab) < 5)
        drawLegend(pixels, width, height, tint, opacity, tab, settings);
}

struct Patch {
    Ptr site;
    unsigned char op;
    uintptr_t expected, replacement;
};
bool install(const std::vector<Patch> &sites) {
    std::vector<DWORD> old(sites.size());
    size_t n = 0;
    for (; n < sites.size(); ++n) {
        auto &s = sites[n];
        unsigned raw = read<unsigned>(s.site, 1);
        if (*s.site != s.op || (s.op == 0xe8 ? uintptr_t(s.site + 5) + raw : raw) != s.expected ||
            !VirtualProtect(s.site, 5, PAGE_EXECUTE_READWRITE, &old[n]))
            break;
    }
    bool ok = n == sites.size();
    if (ok)
        for (auto &s : sites) {
            auto value = s.replacement - (s.op == 0xe8 ? uintptr_t(s.site + 5) : 0);
            std::memcpy(s.site + 1, &value, 4);
            FlushInstructionCache(GetCurrentProcess(), s.site, 5);
        }
    while (n) {
        --n;
        DWORD ignored;
        VirtualProtect(sites[n].site, 5, old[n], &ignored);
    }
    return ok;
}
template <int Backend> bool attachPoll(unsigned rva) {
    auto slot = reinterpret_cast<void **>(host + rva) + 6;
    auto prior = *slot;
    MEMORY_BASIC_INFORMATION m{};
    DWORD old, ignored;
    if (!VirtualQuery(prior, &m, sizeof m) || !(m.Protect & 0xf0) ||
        !VirtualProtect(slot, 4, PAGE_READWRITE, &old))
        return false;
    Input<Backend>::original = reinterpret_cast<Poll>(prior);
    bool ok = InterlockedCompareExchangePointer(slot, (void *)Input<Backend>::poll, prior) == prior;
    VirtualProtect(slot, 4, old, &ignored);
    return ok;
}
} // namespace
#ifdef SORTING_GAME_TEST
#include "tests/Rows.inc"
#endif
void refreshPause() {
    auto menu = read<Ptr>((void *)menuAddress);
    if (!menu || unsigned(pauseTab()) >= 5)
        return;
    Ptr list = menu + 0xb8;
    auto previous = read<Ptr>(list, 0x10);
    // Same inventory-specific filter and layout path Fallout uses on tab changes.
    reinterpret_cast<void(__thiscall *)(Ptr, Predicate)>(0x730bb0)(list, hidden);
    auto sort = read<void(__thiscall *)(Ptr, Compare)>(read<Ptr>(list), 0x20);
    sort(list, compare);
    // Reapply Fallout's visibility callback to hidden (-1) and visible indices.
    // Filtering recomputes indices and heights, but leaves the tile's visible trait alone.
    using RowAction = void(__cdecl *)(Ptr, Ptr);
    using VisitRows = void(__thiscall *)(Ptr, RowAction, int, int);
    reinterpret_cast<VisitRows>(0x7314c0)(list, reinterpret_cast<RowAction>(0x780c00), -1, INT_MAX);
    Ptr first = nullptr, selected = nullptr;
    for (Ptr node = list + 4; node; node = read<Ptr>(node, 4)) {
        Ptr row = read<Ptr>(node);
        if (!row || read<unsigned char>(row, 8))
            continue;
        Ptr tile = read<Ptr>(row);
        if (!first)
            first = tile;
        if (tile == previous)
            selected = tile;
    }
    if (!selected)
        selected = first;
    auto vtable = read<Ptr>(list);
    if (selected) {
        read<bool(__thiscall *)(Ptr, Ptr)>(vtable)(list, selected);
        read<void(__thiscall *)(Ptr)>(vtable, 0x10)(list);
    } else {
        Ptr empty = nullptr;
        std::memcpy(list + 0x10, &empty, sizeof empty);
    }
    // Run the game's item hover/leave path to update details and the action target.
    reinterpret_cast<void(__thiscall *)(Ptr, int, Ptr)>(0x780ff0)(menu, selected ? 29 : 30, selected);
}
void clearGrip() { gripTime = 0; }
bool installMenus() {
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(host + read<unsigned>(host, 0x3c));
    for (const auto &candidate : layouts)
        if (candidate.timestamp == nt->FileHeader.TimeDateStamp && candidate.imageSize == nt->OptionalHeader.SizeOfImage)
            layout = &candidate;
    if (!layout)
        return false;
    std::vector<Patch> sites;
    for (auto rva : layout->collectCalls)
        sites.push_back({host + rva, 0xe8, uintptr_t(host + layout->collect), uintptr_t(build)});
    for (auto rva : layout->paintCalls)
        sites.push_back({host + rva, 0xe8, uintptr_t(host + layout->paint), uintptr_t(draw)});
    sites.push_back({host + layout->categoryCall, 0xe8, uintptr_t(host + layout->category), uintptr_t(wristCategory)});
    for (auto addr : {0x78028d, 0x780893, 0x783213})
        sites.push_back({reinterpret_cast<Ptr>(addr), 0x68, 0x782620, uintptr_t(hidden)});
    for (auto addr : {0x7830f7, 0x783246})
        sites.push_back({reinterpret_cast<Ptr>(addr), 0x68, 0x7824e0, uintptr_t(compare)});
    if (!install(sites))
        return false;
    bool xr = attachPoll<0>(layout->xrTable), vr = attachPoll<1>(layout->vrTable);
    if (!xr || !vr)
        log("WristBoy grip input unavailable on one or both backends");
    return true;
}
} // namespace pip
