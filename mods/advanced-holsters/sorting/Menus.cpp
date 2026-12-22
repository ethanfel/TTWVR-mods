// SPDX-License-Identifier: GPL-3.0-only
#include "Runtime.h"
#include <cstdio>
#include <atomic>
#include <cstddef>
#include <climits>
#include <vector>
#include "../../../shared/ControllerPoll.h"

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
constexpr unsigned containerAddress = 0x11d93f8, barterAddress = 0x11d8fa4;
struct MenuLayout {
    unsigned timestamp, imageSize;
    unsigned tab, page, mode, wheel;
    unsigned collect, collectCalls[2];
    unsigned paint, paintCalls[3];
    unsigned category, categoryCall; // category is zero when the tab change is inlined
    unsigned xrTable, vrTable, destroyRows;
};
constexpr MenuLayout layouts[] = {
    // TTWVR 1.3.4
    {0x6b28607c, 0x220d000, 0x14471e4, 0x14472d0, 0x14471e0, 0x1447205,
     0x8e630, {0x956a9, 0xac88d}, 0x9b8b0, {0x8db6c, 0x8ff73, 0x997bc},
     0, 0xac5ba, 0xad0ca0, 0xad0e3c, 0x890c0},
    // TTWVR 1.2, 1.1.9 and 1.1.8
    {0x6b0f3ded, 0x20eb000, 0x153e274, 0x153e360, 0x153e270, 0x153e295,
     0x12ee10, {0x1362d4, 0x14f86c}, 0x14196, {0x12dccc, 0x130873, 0x13a71e},
     0x14eb50, 0x14e8c5, 0xddc9c0, 0xddcb88, 0x248cf},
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
template<int Backend> void processGrip(void *, Ptr frame, bool ok) {
    bool held = false;
    if (ok && frame && frame[0x12c]) {
        for (int h = 0; h < 2; ++h)
            held |=
                frame[0x5c + 64 * h] && frame[0x5d + 64 * h] && read<float>(frame, 0x118 + 4 * h) > .65f;
    }
    gripTime = held ? GetTickCount() : 0;
}
// Grip and a direction changes the order or filter and stays in the category.
int chooseCategory(int next) {
    const int current = wristTab();
    DWORD stamp = gripTime.load();
    if (stamp && GetTickCount() - stamp < 180 && wristItems() &&
        !read<Ptr>((void *)containerAddress) && !read<Ptr>((void *)barterAddress)) {
        bool order = next == (current + 1) % 5;
        change(current, order);
        next = current;
    }
    return next;
}
void __cdecl wristCategory(int next) {
    reinterpret_cast<Tab>(host + layout->category)(chooseCategory(next));
}
// TTWVR 1.3.4 has the change inside its input update: mov ecx,5; idiv ecx.
// EAX holds current + direction + 5 and the code continues with EDX only.
int __cdecl inlinedCategory(int sum) { return chooseCategory(sum % 5); }
__attribute__((naked)) void inlinedCategoryCall() {
    __asm__ volatile("pushl %%eax\n\tcall %P0\n\taddl $4, %%esp\n\tmovl %%eax, %%edx\n\tret"
                     :: "i"(inlinedCategory));
}
constexpr unsigned char tabStep[]{0xb9, 5, 0, 0, 0, 0xf7, 0xf9};
bool knownTabStep() {
    return layout->category || !std::memcmp(host + layout->categoryCall, tabStep, sizeof tabStep);
}
bool replaceTabStep() {
    Ptr site = host + layout->categoryCall;
    DWORD old, ignored;
    if (!knownTabStep() || !VirtualProtect(site, sizeof tabStep, PAGE_EXECUTE_READWRITE, &old))
        return false;
    unsigned char call[sizeof tabStep]{0xe8, 0, 0, 0, 0, 0x66, 0x90};
    auto delta = uintptr_t(inlinedCategoryCall) - uintptr_t(site + 5);
    std::memcpy(call + 1, &delta, 4);
    std::memcpy(site, call, sizeof call);
    FlushInstructionCache(GetCurrentProcess(), site, sizeof call);
    VirtualProtect(site, sizeof tabStep, old, &ignored);
    return true;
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

struct TradeMenu {
    unsigned singleton, leftFilter, leftList;
    uintptr_t compare;
};
constexpr TradeMenu container{containerAddress, 0x8c, 0x98, 0x75d130};
constexpr TradeMenu barter{barterAddress, 0x9c, 0xa8, 0x72f070};
// The menu supplies the native predicate independently for each pane.
template<const TradeMenu &T, int Side> struct PaneFilter {
    Ptr list{};
    Predicate predicate{};
};
template<const TradeMenu &T, int Side> PaneFilter<T, Side> paneFilter{};
thread_local Predicate nativeTradeFilter{};
thread_local int filteringTab = -1;
bool __cdecl hideTradeRow(Ptr entry) {
    if (nativeTradeFilter(entry))
        return true;
    std::lock_guard guard(stateLock);
    return active && !keep(read<Ptr>(entry, 8), filteringTab);
}
template<const TradeMenu &T, int Side>
void __fastcall filterTrade(Ptr list, void *, Predicate original) {
    paneFilter<T, Side> = {list, original};
    Ptr menu = read<Ptr>(reinterpret_cast<void *>(T.singleton));
    int tab = menu ? read<int>(menu, T.leftFilter + Side * 4) - 1 : -1;
    auto apply = reinterpret_cast<void(__thiscall *)(Ptr, Predicate)>(0x730bb0);
    if (!original || (tab != sorting::Aid && tab != sorting::Misc)) {
        apply(list, original);
        return;
    }
    // Some UI mods supply their own predicate for a particular pane or refresh.
    auto previous = nativeTradeFilter;
    int previousTab = filteringTab;
    nativeTradeFilter = original;
    filteringTab = tab;
    apply(list, hideTradeRow);
    nativeTradeFilter = previous;
    filteringTab = previousTab;
}
bool isOffered(Ptr tile) {
    auto trait = read<unsigned>((void *)0x11d8fb4);
    return reinterpret_cast<bool(__thiscall *)(Ptr, unsigned)>(0xa01230)(tile, trait);
}

template<const TradeMenu &T, int Side>
int __cdecl compareTrade(Ptr left, Ptr right) {
    auto original = reinterpret_cast<Compare>(T.compare);
    Ptr a = read<Ptr>(left, 4), b = read<Ptr>(right, 4);
    if (!a || !b)
        return original(left, right);
    if constexpr (&T == &barter) {
        // Preserve the native grouping for items already offered in the transaction.
        if (isOffered(read<Ptr>(left)) != isOffered(read<Ptr>(right)))
            return original(left, right);
    }
    {
        std::lock_guard guard(stateLock);
        if (active && choices.order && !(Side == 1 && choices.order == sorting::Recent)) {
            double x = score(read<Ptr>(a, 8), read<int>(a, 4));
            double y = score(read<Ptr>(b, 8), read<int>(b, 4));
            if (x != y)
                return x > y ? -1 : 1;
        }
    }
    return original(left, right);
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
    // A distinct callback per backend keeps their downstream methods separate.
    using Reader = ttwvr::ControllerPoll<unsigned char, processGrip<Backend>>;
    auto table = reinterpret_cast<void **>(host + rva);
    bool ok = Reader::installStandard(table);
    if constexpr (Backend == 0)
        if (ok) Reader::installFrameGen(host, table, log);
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
int tradeTab(bool vendor, int side) {
    const auto &t = vendor ? barter : container;
    Ptr menu = read<Ptr>(reinterpret_cast<void *>(t.singleton));
    return menu ? read<int>(menu, t.leftFilter + side * 4) - 1 : -1;
}
namespace {
using MenuClick = void(__thiscall *)(Ptr, int, Ptr);
using Hover = void(__thiscall *)(Ptr, int, Ptr);
MenuClick stockClick[2]{};

Ptr tradeChild(Ptr parent, const char *name) {
    for (Ptr node = read<Ptr>(parent, 4); node; node = read<Ptr>(node)) {
        Ptr tile = read<Ptr>(node, 8);
        const char *tileName = read<const char *>(tile, 0x20);
        if (tileName && std::strcmp(tileName, name) == 0) return tile;
    }
    return nullptr;
}

Ptr visibleEntry(Ptr list, Ptr tile) {
    if (!tile) return nullptr;
    for (Ptr node = list + 4; node; node = read<Ptr>(node, 4)) {
        Ptr row = read<Ptr>(node);
        if (row && !row[8] && read<Ptr>(row) == tile) return read<Ptr>(row, 4);
    }
    return nullptr;
}

constexpr const char *footerNames[]{"Left", "Order", "Right"};
constexpr int footerIDs[]{29583, 29585, 29584};

Ptr footerBar(Ptr menu) {
    return tradeChild(tradeChild(read<Ptr>(menu, 4), "NOGLOW_BRANCH"), "TTWVRTrade");
}

Ptr footerButton(Ptr bar, int index) {
    Ptr tile = tradeChild(bar, footerNames[index]);
    auto visible = reinterpret_cast<bool(__thiscall *)(Ptr, unsigned)>(0xa01230);
    return tile && visible(tile, 0xfa3) ? tile : nullptr;
}

template<bool Vendor> void __fastcall tradeClick(Ptr menu, void *, int id, Ptr clicked) {
    const auto &t = Vendor ? barter : container;
    auto next = stockClick[Vendor];
    constexpr int rowID = Vendor ? 23 : 20;
    if (id != rowID || read<Ptr>(reinterpret_cast<void *>(t.singleton)) != menu) {
        next(menu, id, clicked);
        return;
    }
    // A VR confirm can name the highlighted list row while the cursor is on
    // a footer control. Dispatch the single click to the visible control.
    Ptr ui = read<Ptr>((void *)0x11d8a80);
    Ptr pointer = read<Ptr>(ui, 0xcc);
    if (pointer) {
        Ptr bar = footerBar(menu);
        for (int i = 0; i < 3; ++i) {
            if (pointer == footerButton(bar, i)) {
                next(menu, footerIDs[i], pointer);
                return;
            }
        }
    }

    // Fallout transfers the global action entry from the active pane. The
    // click can arrive before hover has updated either, especially across panes.
    Ptr left = menu + t.leftList, right = left + 0x30;
    Ptr focus = read<Ptr>(menu, t.leftList + 0x60);
    if (!clicked && (focus == left || focus == right)) clicked = read<Ptr>(focus, 0x10);
    for (auto list : {left, right}) {
        Ptr entry = visibleEntry(list, clicked);
        if (!entry) continue;
        Ptr *selection = reinterpret_cast<Ptr *>(t.singleton + 4);
        if (list != focus || read<Ptr>(list, 0x10) != clicked || *selection != entry) {
            auto hover = read<Hover>(read<Ptr>(menu), 0x10);
            if (list != focus) hover(menu, (Vendor ? 0 : 21) + int(list == right), nullptr);
            read<bool(__thiscall *)(Ptr, Ptr)>(read<Ptr>(list))(list, clicked);
            hover(menu, rowID, clicked);
        }
        if (read<Ptr>(menu, t.leftList + 0x60) == list && *selection == entry)
            next(menu, id, clicked);
        return;
    }
    // A filtered or removed row has no valid stock transfer.
}

template<const TradeMenu &T, int Side> void reorderPane(Ptr menu) {
    Ptr list = menu + T.leftList + Side * 0x30;
    auto saved = paneFilter<T, Side>;
    if (saved.list != list) return;
    filterTrade<T, Side>(list, nullptr, saved.predicate);
    read<void(__thiscall *)(Ptr, Compare)>(read<Ptr>(list), 0x20)(list, compareTrade<T, Side>);
}
} // namespace

// Called after JIP registers our callbacks. Ordinary clicks continue through
// the previous handler, including JIP and other mods' menu events.
bool installTradeClicks() {
    constexpr unsigned vtables[]{0x10721ac, 0x10706ec};
    void *clicks[]{reinterpret_cast<void *>(tradeClick<false>), reinterpret_cast<void *>(tradeClick<true>)};
    constexpr unsigned span = 4;
    DWORD protection[2]{};
    for (int i = 0; i < 2; ++i) {
        if (!VirtualProtect(reinterpret_cast<void *>(vtables[i] + 0xc), span, PAGE_READWRITE, &protection[i])) {
            if (i) {
                DWORD ignored;
                VirtualProtect(reinterpret_cast<void *>(vtables[0] + 0xc), span, protection[0], &ignored);
            }
            return false;
        }
    }
    for (int i = 0; i < 2; ++i) {
        auto table = reinterpret_cast<void **>(vtables[i]);
        if (table[3] != clicks[i]) {
            stockClick[i] = reinterpret_cast<MenuClick>(table[3]);
            table[3] = clicks[i];
        }
    }
    for (int i = 1; i >= 0; --i) {
        DWORD ignored;
        VirtualProtect(reinterpret_cast<void *>(vtables[i] + 0xc), span, protection[i], &ignored);
    }
    return true;
}

void refreshTrade(bool vendor) {
    const auto &t = vendor ? barter : container;
    Ptr menu = read<Ptr>(reinterpret_cast<void *>(t.singleton));
    if (!menu) return;
    Ptr left = menu + t.leftList, right = left + 0x30;
    Ptr list = read<Ptr>(menu, t.leftList + 0x60);
    bool focused = list == left || list == right;
    Ptr tile = focused ? read<Ptr>(list, 0x10) : nullptr;
    if (vendor) {
        reorderPane<barter, 0>(menu);
        reorderPane<barter, 1>(menu);
    } else {
        reorderPane<container, 0>(menu);
        reorderPane<container, 1>(menu);
    }
    if (!focused) return;
    if (!visibleEntry(list, tile)) tile = nullptr;
    auto vtbl = read<Ptr>(list);
    read<bool(__thiscall *)(Ptr, Ptr)>(vtbl)(list, tile);
    if (tile) {
        read<void(__thiscall *)(Ptr)>(vtbl, 0x10)(list);
        read<Hover>(read<Ptr>(menu), 0x10)(menu, vendor ? 23 : 20, tile);
    } else {
        *reinterpret_cast<Ptr *>(t.singleton + 4) = nullptr;
        read<Hover>(read<Ptr>(menu), 0x14)(menu, vendor ? 23 : 20, nullptr);
    }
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
    if (layout->category)
        sites.push_back({host + layout->categoryCall, 0xe8, uintptr_t(host + layout->category), uintptr_t(wristCategory)});
    for (auto addr : {0x78028d, 0x780893, 0x783213})
        sites.push_back({reinterpret_cast<Ptr>(addr), 0x68, 0x782620, uintptr_t(hidden)});
    for (auto addr : {0x7830f7, 0x783246})
        sites.push_back({reinterpret_cast<Ptr>(addr), 0x68, 0x7824e0, uintptr_t(compare)});
    if (!knownTabStep() || !install(sites))
        return false;
    if (!layout->category && !replaceTabStep())
        log("WristBoy grip input unavailable: category step");
    sites.clear();
    // Wrap the list operation so the native predicate (including JIP's vendor
    // eligibility) runs first on both initial population and category changes.
    for (auto addr : {0x75c138, 0x75c9ec})
        sites.push_back({Ptr(addr), 0xe8, 0x730bb0, uintptr_t(filterTrade<container, 0>)});
    for (auto addr : {0x75c1e6, 0x75ca41})
        sites.push_back({Ptr(addr), 0xe8, 0x730bb0, uintptr_t(filterTrade<container, 1>)});
    for (auto addr : {0x72da2a, 0x72e1cc})
        sites.push_back({Ptr(addr), 0xe8, 0x730bb0, uintptr_t(filterTrade<barter, 0>)});
    for (auto addr : {0x72dad8, 0x72e215})
        sites.push_back({Ptr(addr), 0xe8, 0x730bb0, uintptr_t(filterTrade<barter, 1>)});
    sites.push_back({Ptr(0x75c9f1), 0x68, container.compare, uintptr_t(compareTrade<container, 0>)});
    sites.push_back({Ptr(0x75ca46), 0x68, container.compare, uintptr_t(compareTrade<container, 1>)});
    sites.push_back({Ptr(0x72e1d1), 0x68, barter.compare, uintptr_t(compareTrade<barter, 0>)});
    sites.push_back({Ptr(0x72e21a), 0x68, barter.compare, uintptr_t(compareTrade<barter, 1>)});
    tradeEnabled = install(sites);
    if (!tradeEnabled)
        log("trade sorting inactive: unsupported trade menu layout");
    if (!install({{Ptr(0x727a66), 0xe8, 0x576260, uintptr_t(recipeInventory)},
                  {Ptr(0x727f7d), 0xe8, 0x576260, uintptr_t(recipeInventory)},
                  {Ptr(0x728534), 0xe8, 0x5a8080, uintptr_t(storageConfirm)}}))
        log("home storage inactive: unsupported recipe menu layout");
    bool xr = attachPoll<0>(layout->xrTable), vr = attachPoll<1>(layout->vrTable);
    if (!xr || !vr)
        log("WristBoy grip input unavailable on one or both backends");
    return true;
}
} // namespace pip
