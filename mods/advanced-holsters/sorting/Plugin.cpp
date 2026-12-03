// SPDX-License-Identifier: GPL-3.0-only
#include "Runtime.h"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#ifdef SORTING_GAME_TEST
#include <vector>
#endif

namespace pip {
Ptr host{};
sorting::Catalog catalog;
sorting::Choices choices;
std::mutex stateLock;
std::unordered_map<unsigned, unsigned> recency;
bool active{}, tradeEnabled{};
namespace {
struct NVSE {
    unsigned version, runtime, editorVersion, editor;
    void *add, *opcode;
    void *(__cdecl *query)(unsigned);
    unsigned(__cdecl *handle)();
};
struct Info {
    unsigned version;
    const char *name;
    unsigned build;
};
struct Message {
    const char *sender;
    unsigned type, length;
    void *data;
};
struct Messages {
    unsigned version;
    bool(__cdecl *listen)(unsigned, const char *, void(__cdecl *)(Message *));
};
struct Result {
    double number{};
    unsigned char type{};
};
struct Scripts {
    bool(__cdecl *call)(void *, void *, void *, Result *, unsigned char, ...);
    void *params, *extract, *format, *callAlt;
    void *(__cdecl *compile)(const char *);
};
static_assert(sizeof(Result) == 16);
Scripts *scripts{};
void *init{}, *poll{}, *display{}, *tradeUI{}, *checkChest{}, *getStamp{}, *setStamp{};
bool inGame{}, attempted{}, installed{}, baseline{}, exactEvents{};
unsigned sequence{};
std::unordered_map<unsigned, int> counts;
int lastLabels = -1;
constexpr const char *ini = ".\\Data\\NVSE\\Plugins\\TTWVRAdvancedSorting.ini";
Ptr player() { return read<Ptr>((void *)0x11dea3c); }
template <class... Args> int call(void *udf, Args... args) {
    Result r{};
    if (!udf || !scripts->call(udf, nullptr, nullptr, &r, sizeof...(args), args...) || r.type != 1)
        return 0;
    return int(r.number);
}
void *fileScript(const char *name) {
    std::string file = std::string("Data/NVSE/user_defined_functions/TTWVRSort/") + name + ".txt";
    std::ifstream input(file);
    if (!input) {
        log(file.c_str());
        return nullptr;
    }
    std::string src((std::istreambuf_iterator<char>(input)), {});
    auto udf = scripts->compile(src.c_str());
    if (!udf)
        log(file.c_str());
    return udf;
}
void indexForms() {
    Ptr map = read<Ptr>((void *)0x11c54c0);
    Ptr buckets = read<Ptr>(map, 8);
    sorting::Catalog found;
    auto magazine =
        scripts->compile("ref item\nbegin Function {item}\n SetFunctionValue (IsSkillMagazine item)\nend");
    for (unsigned i = 0; buckets && i < read<unsigned>(map, 4); ++i)
        for (Ptr n = read<Ptr>(buckets, 4 * i); n; n = read<Ptr>(n)) {
            auto f = read<Ptr>(n, 8);
            if (!f)
                continue;
            if (f[4] == 0x2f && call(magazine, f))
                found.magazines.insert(read<unsigned>(f, 12));
            else if (f[4] == 0x29) {
                if (auto casing = read<Ptr>(f, 0xbc))
                    found.cases.insert(read<unsigned>(casing, 12));
            } else if (f[4] == 0x6a) {
                for (Ptr node = f + 0x3c; node; node = read<Ptr>(node, 4))
                    if (Ptr input = read<Ptr>(read<Ptr>(node), 4))
                        found.components.insert(read<unsigned>(input, 12));
            }
        }
    std::lock_guard guard(stateLock);
    catalog = std::move(found);
}
void sampleInventory() {
    auto pc = player();
    if (!pc)
        return;
    Ptr extra = read<Ptr>(pc + 0x44, 4);
    while (extra && extra[4] != 0x15)
        extra = read<Ptr>(extra, 8);
    if (!extra)
        return;
    std::unordered_map<unsigned, int> now;
    const unsigned savedSequence = call(getStamp, pc);
    const bool sync = !baseline || savedSequence != sequence;
    sequence = std::max(sequence, savedSequence);
    for (Ptr node = read<Ptr>(read<Ptr>(extra, 12)); node; node = read<Ptr>(node, 4)) {
        Ptr entry = read<Ptr>(node), form = read<Ptr>(entry, 8);
        if (!form)
            continue;
        auto id = read<unsigned>(form, 12);
        int count = read<int>(entry, 4);
        now[id] = count;
        auto prior = counts.find(id);
        bool gained = baseline && count > (prior != counts.end() ? prior->second : 0);
        if (!gained && !sync)
            continue;
        unsigned stamp = call(getStamp, form);
        unsigned cached{};
        {
            std::lock_guard guard(stateLock);
            auto i = recency.find(id);
            if (i != recency.end())
                cached = i->second;
        }
        // Some scripted grants bypass the acquisition event. Only synthesize a
        // timestamp if the event did not already advance this particular item.
        if (gained && stamp <= cached) {
            stamp = ++sequence;
            call(setStamp, form, static_cast<int>(stamp));
        }
        if (stamp && stamp != cached) {
            std::lock_guard guard(stateLock);
            recency[id] = stamp;
        }
    }
    if (sequence > savedSequence)
        call(setStamp, pc, static_cast<int>(sequence));
    counts = std::move(now);
    baseline = true;
}
bool initialize() {
    host = reinterpret_cast<Ptr>(GetModuleHandleW(L"TTWVR.dll"));
    if (!host)
        return false;
    init = fileScript("Init");
    poll = fileScript("Poll");
    display = fileScript("Display");
    tradeUI = fileScript("Trade");
    getStamp = scripts->compile("ref item\nbegin Function {item}\n SetFunctionValue (AuxVarGetFlt "
                                "\"_TTWVRSortArrival\" 0 item)\nend");
    setStamp = scripts->compile("ref item\nint serial\nbegin Function {item, serial}\n SetFunctionValue "
                                "(AuxVarSetFlt \"_TTWVRSortArrival\" serial 0 item)\nend");
    if (!init || !poll || !display || !getStamp || !setStamp || !installMenus())
        return false;
    choices.order = std::clamp(int(GetPrivateProfileIntA("Inventory", "Order", 0, ini)), 0, 3);
    choices.aid = std::clamp(int(GetPrivateProfileIntA("Inventory", "Aid", 0, ini)), 0, 4);
    choices.misc = std::clamp(int(GetPrivateProfileIntA("Inventory", "Misc", 0, ini)), 0, 3);
    checkChest = scripts->compile("ref box\nbegin Function {box}\n if box.GetLocked || box.GetDisabled\n  return\n endif\n SetFunctionValue 1\nend");
    auto index = [](const char *master) {
        auto body = std::string("begin Function {}\n SetFunctionValue (GetModIndex \"") + master + "\")\nend";
        auto script = scripts->compile(body.c_str());
        Result value{};
        return script && scripts->call(script, nullptr, nullptr, &value, 0) && value.type == 1
                   ? int(value.number) : -1;
    };
    if (checkChest)
        configureStorage(int(GetPrivateProfileIntA("Crafting", "StorageRadius", 384, ini)),
                         index("Fallout3.esm"), index("OldWorldBlues.esm"));
    else log("home storage inactive: container access check unavailable");
    indexForms();
    return true;
}
void reset() {
    std::lock_guard guard(stateLock);
    active = false;
    resetStorage();
    baseline = false;
    sequence = 0;
    counts.clear();
    recency.clear();
    lastLabels = -1;
    clearGrip();
}
#ifdef SORTING_GAME_TEST
#include "tests/Game.inc"
#include "tests/StorageTrade.inc"
#endif
void message(Message *m) {
    if (!m)
        return;
    if (m->type == 1 || m->type == 2 || m->type == 6 || m->type == 7) {
        inGame = false;
        reset();
        return;
    }
    if (m->type == 8 || m->type == 14) {
        reset();
        inGame = m->type == 14 || m->data;
        return;
    }
    if (m->type == 4 && active) {
        sampleInventory();
        return;
    }
    if (m->type != 20 || !inGame)
        return;
    if (!attempted) {
        attempted = true;
        installed = initialize();
        log(installed ? "ready 1.2.0-r5" : "inactive: unsupported menu layout or missing scripts");
    }
    if (!installed)
        return;
    static DWORD next{};
    const auto now = GetTickCount();
    if (baseline && LONG(now - next) < 0)
        return;
    next = now + 120;
    if (!baseline) {
        exactEvents = call(init) == 2;
        if (tradeEnabled && !installTradeClicks()) {
            tradeEnabled = false;
            log("trade controls unavailable: click handlers could not be installed");
        }
        log(exactEvents ? "acquisitions: ShowOff" : "acquisitions: inventory changes");
    }
    sampleInventory();
    {
        std::lock_guard guard(stateLock);
        active = true;
    }
    if (!read<Ptr>((void *)0x11d8e90)) resetStorage();
    int event = call(poll);
#ifdef SORTING_GAME_TEST
    if (GetFileAttributesA("Data\\SortingTradeQA.flag") != INVALID_FILE_ATTRIBUTES)
        storageTradeQA(event);
    else qa(event);
#endif
    if (event == 1008 || event == 1053) {
        lastLabels = -1;
        if (!tradeEnabled || !tradeUI) return;
        bool vendor = event == 1053;
        int left = tradeTab(vendor, 0), right = tradeTab(vendor, 1);
        sorting::Choices c;
        { std::lock_guard guard(stateLock); c = choices; }
        int label = (((left + 1) * 8 + right + 1) * 5 + c.aid) * 16 + c.misc * 4 + c.order;
        int action = call(tradeUI, event, left, right, label, sorting::filterName(left, c.filter(left)),
                          sorting::filterName(right, c.filter(right)), sorting::orderName(c.order));
        if (action >= 1 && action <= 3) {
            change(action == 2 ? right : left, action == 3, false);
            refreshTrade(vendor);
        }
        return;
    }
    if (!event) {
        lastLabels = -1;
        return;
    }
    auto menu = read<Ptr>((void *)0x11d9ea4);
    if (!menu)
        return;
    int tab = read<int>(menu, 0x84);
    if (event == 2 || event == 3) {
        change(tab, event == 3);
        refreshPause();
    }
    int filter, order;
    {
        std::lock_guard guard(stateLock);
        filter = choices.filter(tab);
        order = choices.order;
    }
    int label = tab * 32 + filter * 4 + order;
    if (lastLabels != label) {
        call(display, tab, filter, order);
        lastLabels = label;
    }
}
} // namespace
bool usableStorage(Ptr ref) { return call(checkChest, ref) == 1; }
void log(const char *message) {
    if (auto f = std::fopen("TTWVRAdvancedSorting.log", "a")) {
        std::fprintf(f, "%lu %s\n", GetTickCount(), message);
        std::fclose(f);
    }
}
void change(int tab, bool order, bool notify) {
    std::lock_guard guard(stateLock);
    if (!active)
        return;
    choices.cycle(tab, order);
    if (order || tab == sorting::Aid || tab == sorting::Misc) {
        std::string value = std::to_string(order ? choices.order : choices.filter(tab));
        WritePrivateProfileStringA("Inventory",
                                   order                 ? "Order"
                                   : tab == sorting::Aid ? "Aid"
                                                         : "Misc",
                                   value.c_str(), ini);
    }
    if (!notify)
        return;
    char notice[120];
    std::snprintf(notice, sizeof notice, "Show: %s    Order: %s",
                  sorting::filterName(tab, choices.filter(tab)), sorting::orderName(choices.order));
    reinterpret_cast<bool(__cdecl *)(const char *, unsigned, const char *, const char *, float,
                                     unsigned char)>(0x7052f0)(notice, 0, nullptr, nullptr, 2.f, 0);
}
bool keep(Ptr form, int tab) {
    int filter = choices.filter(tab);
    if (!filter)
        return true;
    if (!form)
        return tab == sorting::Misc && filter == 3; // Native keyring entry.
    auto type = form[4];
    return filter == catalog.group(tab, read<unsigned>(form, 12), type,
                                   type == 0x2f ? read<int>(form, 0xa0) : -1, type == 0x2f ? form[0xbc] : 0);
}
double score(Ptr form, int count) {
    if (!form)
        return 0;
    if (choices.order == sorting::Recent) {
        auto it = recency.find(read<unsigned>(form, 12));
        return it == recency.end() ? 0 : it->second;
    }
    unsigned offset{};
    switch (form[4]) {
    case 0x18:
    case 0x1a:
        offset = 0x64;
        break;
    case 0x19:
    case 0x28:
        offset = 0x90;
        break;
    case 0x1e:
    case 0x67:
        offset = 0x88;
        break;
    case 0x1f:
    case 0x2e:
        offset = 0x80;
        break;
    case 0x29:
        offset = 0xb8;
        break;
    case 0x2f:
        offset = 0x98;
        break;
    }
    return sorting::rank(choices.order, offset ? read<float>(form, offset) : 0, count, 0);
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE *n, Info *info) {
    if (!n || !info)
        return false;
    *info = {1, "TTWVR Advanced Sorting", 1020005};
    return !n->editor && n->runtime == 0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE *n) {
    scripts = static_cast<Scripts *>(n->query(6));
    auto msg = static_cast<Messages *>(n->query(2));
    return scripts && scripts->compile && scripts->call && msg && msg->listen(n->handle(), "NVSE", message);
}
} // namespace pip
