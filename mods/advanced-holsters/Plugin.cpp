// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <chrono>
#include <filesystem>
#include <fstream>
#include "GameReach.h"
#include "Controls.h"
#include "HostLayout.h"
#include "WheelCleanup.h"
#include "../../shared/ControllerPoll.h"

namespace {
using Ptr = unsigned char *;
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
struct Value {
    union {
        double number{};
        Ptr form;
    };
    unsigned char type{};
};
static_assert(sizeof(Value) == 16 && sizeof(Ptr) == 4);
struct Scripts {
    bool(__cdecl *call)(void *, void *, void *, Value *, unsigned char, ...);
    void *params, *extract, *format, *callAlt;
    void *(__cdecl *compile)(const char *);
};
Scripts *scripts;
Ptr host;
const holsters::HostLayout *layout{};
bool loaded{}, installed{}, attempted{}, inputs{}, refreshed{};
DWORD loadTime{};
std::atomic<bool> ready{};
std::array<Ptr, 8> forms{}; // Game-thread records only. Never retain an inventory stack across frames.
std::array<std::atomic<unsigned>, 8> publishedForms{};
std::array<void *, 8> readers{}, writers{}, erasers{};
void *modeQuery{}, *flareQuery{}, *canteenQuery{};
void *kitQuery{}, *kitSlotQuery{};
Ptr kitToken{};
std::atomic<int> kitSlot{-1};
unsigned revision{};
Ptr flareToken{}, canteenTool{};
using FlareProvider = bool(__cdecl *)();
FlareProvider flareProvider{};
void log(const char *msg, int slot = -1, unsigned form = 0) {
    if (auto f = std::fopen("TTWVRAdvancedHolsters.log", "a")) {
        std::fprintf(f, "%lu %s slot=%d form=%08x\n", GetTickCount(), msg, slot + 1, form);
        std::fclose(f);
    }
}
template <class T> T at(const void *base, unsigned offset = 0) {
    T v{};
    if (base)
        std::memcpy(&v, static_cast<const unsigned char *>(base) + offset, sizeof v);
    return v;
}
template <class F> F fn(unsigned rva) { return reinterpret_cast<F>(host + rva); }
template <class... Args> Value call(void *script, Args... args) {
    Value result{};
    if (script)
        scripts->call(script, nullptr, nullptr, &result, sizeof...(args), args...);
    return result;
}
bool slotOK(int slot) { return unsigned(slot) < forms.size(); }
bool supported(Ptr form) {
    unsigned type = at<unsigned char>(form, 4);
    return type == 0x28 || type == 0x2f || type == 0x18;
}
const char *nameOf(Ptr form) {
    if (!form)
        return "Empty";
    auto name = fn<const char *(__cdecl *)(Ptr, int)>(layout->menu.formName)(form, 0x34);
    return name && *name ? name : "Item";
}
void notify(int slot, const char *name) {
    char message[160];
    std::snprintf(message, sizeof message, "ALT %d  %s", slot + 1, name);
    using Notify = bool(__cdecl *)(const char *, unsigned, const char *, const char *, float, unsigned char);
    reinterpret_cast<Notify>(0x7052f0)(message, 0, nullptr, nullptr, 1.2f, 0);
}
bool alternateAllowed(int slot) { return slotOK(slot) && kitSlot.load() != slot; }
bool isKitItem(Ptr form) { return kitToken && form && (form == kitToken || at<unsigned>(form, 12) == 0x0a); }
void updateKitSlot() {
    if (!kitToken)
        return;
    Value result = call(kitSlotQuery, kitToken);
    if (result.type != 1)
        return;
    const int slot = int(result.number) - 1;
    if (kitSlot.exchange(slot) != slot)
        ++revision;
}
bool bind(int slot, Ptr form) {
    if (!slotOK(slot))
        return false;
    updateKitSlot(); // An inventory assignment can arrive between two game ticks.
    if (!alternateAllowed(slot)) {
        notify(slot, "Reserved for bobby pins");
        return false;
    }
    if (isKitItem(form)) {
        notify(slot, "Assign bobby pins as a regular favorite");
        return false;
    }
    if (!supported(form))
        return false;
    bool clear = forms[slot] == form;
    if (!clear && form == flareToken && !flareProvider) {
        notify(slot, "Install the Field Lights holster bridge");
        return false;
    }
    if (clear)
        call(erasers[slot]);
    else
        call(writers[slot], form);
    Value saved = call(readers[slot]);
    Ptr value = saved.type == 2 ? saved.form : nullptr;
    if (value != (clear ? nullptr : form))
        return false;
    forms[slot] = value;
    publishedForms[slot] = at<unsigned>(value, 12);
    ++revision;
    log(clear ? "alternate_cleared" : "alternate_assigned", slot, at<unsigned>(value, 12));
    notify(slot, nameOf(value));
    return true;
}
bool compileScripts() {
    for (unsigned i = 0; i < forms.size(); ++i) {
        char buf[260];
        std::snprintf(
            buf, sizeof buf,
            "begin Function {}\n SetFunctionValue (player.AuxVarGetRef \"_AdvancedHolster%u\")\nend", i + 1);
        readers[i] = scripts->compile(buf);
        std::snprintf(
            buf, sizeof buf,
            "ref item\nbegin Function {item}\n player.AuxVarSetRef \"_AdvancedHolster%u\" item\nend", i + 1);
        writers[i] = scripts->compile(buf);
        std::snprintf(buf, sizeof buf, "begin Function {}\n player.AuxVarErase \"_AdvancedHolster%u\"\nend",
                      i + 1);
        erasers[i] = scripts->compile(buf);
        if (!readers[i] || !writers[i] || !erasers[i])
            return false;
    }
    modeQuery = scripts->compile("begin Function {}\n SetFunctionValue (GetActiveMenuMode)\nend");
    flareQuery =
        scripts->compile("begin Function {}\n if IsModLoaded \"TTWVRFieldLights.esp\"\n  SetFunctionValue "
                         "(GetFormFromMod \"TTWVRFieldLights.esp\" \"809\")\n endif\nend");
    canteenQuery = scripts->compile(R"(begin Function {}
 if IsModLoaded "TTWVRPhysicalCanteen.esp"
  SetFunctionValue (GetFormFromMod "TTWVRPhysicalCanteen.esp" "800")
 endif
end)");
    kitQuery = scripts->compile("begin Function {}\n if IsModLoaded \"TTWVRLockKit.esp\"\n  SetFunctionValue "
                                "(GetFormFromMod \"TTWVRLockKit.esp\" \"800\")\n endif\nend");
    // Physical Lockpicking represents the bobby pin by this hidden favorite.
    kitSlotQuery = scripts->compile(R"(ref token
int slot
begin Function {token}
 SetFunctionValue 0
 let slot := 1
 while slot <= 8
  if eval (GetHotkeyItem slot) == token
   SetFunctionValue slot
   return
  endif
  let slot += 1
 loop
end)");
    return modeQuery && flareQuery && canteenQuery && kitQuery && kitSlotQuery;
}
void refresh() {
    for (unsigned i = 0; i < forms.size(); ++i) {
        auto v = call(readers[i]);
        forms[i] = (v.type == 2 && supported(v.form)) ? v.form : nullptr;
        publishedForms[i] = at<unsigned>(forms[i], 12);
    }
    auto kit = call(kitQuery);
    kitToken = kit.type == 2 ? kit.form : nullptr;
    updateKitSlot();
    auto tool = call(canteenQuery);
    canteenTool = tool.type == 2 ? tool.form : nullptr;
    auto v = call(flareQuery);
    flareToken = v.type == 2 ? v.form : nullptr;
    auto fl = GetModuleHandleW(L"TTWVRFieldLights.dll");
    flareProvider = fl ? reinterpret_cast<FlareProvider>(
                             reinterpret_cast<uintptr_t>(GetProcAddress(fl, "FieldLightsAdvancedSlotsV1")))
                       : nullptr;
}

std::mutex inputMutex;
#include "GestureGame.inc"
holsters::Hand hands[2];
// Identify the physical grip that drew an alternate. A later grab of another
// copy of the same weapon must receive ordinary TTWVR release behavior.
std::atomic<unsigned> gripSequence[2]{};
struct AlternateDraw {
    Ptr form{};
    unsigned grip{};
};
AlternateDraw heldAlternates[2]; // Game thread only.
holsters::Touch touches[2];
float touchStrength = .65f;
bool nativeHoverReplaced{}; // Game thread only.
DWORD stamp{};
std::atomic<DWORD> hovering[2]{};
bool raw(int hand, bool bank) {
    std::lock_guard guard(inputMutex);
    return unsigned(hand) < 2 && GetTickCount() - stamp < 250 &&
           (bank ? hands[hand].selected() : hands[hand].trigger);
}
bool menuModifier() { return ready && (raw(0, false) || raw(1, false)); }
using Pulse = void(__thiscall *)(void *, bool, float, float);
template <int Backend> struct Input {
    static inline Pulse pulse;
    static void process(void *self, Ptr frame, bool ok) {
        std::unique_lock guard(inputMutex);
        DWORD now = GetTickCount();
        if (now - stamp >= 250) {
            hands[0] = {};
            hands[1] = {};
            touches[0] = {};
            touches[1] = {};
        }
        stamp = now;
        int entered[2]{-1,-1};
        const bool gestures=gesture::enabled && ready;
        if (gestures && gesture::playing) gesture::sample(frame,ok,entered);
        for (int h = 0; h < 2; ++h) {
            bool valid = ok && frame && frame[0x12c] && frame[0x5c + h * 64] && frame[0x5d + h * 64];
            if (!gestures) entered[h] = touches[h].poll(valid && ready, now);
            auto nearTime = hovering[h].load();
            const bool wasGripping = hands[h].grip;
            const bool glove=gestures && gesture::playing && gesture::glovePriority(h);
            hands[h].sample(valid, at<float>(frame, 0x110 + 4 * h), at<float>(frame, 0x118 + 4 * h),
                            gestures ? gesture::playing && !glove && alternateAllowed(gesture::model.hands[h].contact) : ready && nearTime && now - nearTime < 150);
            if (glove) hands[h].mute=false;
            if (hands[h].grip && !wasGripping)
                ++gripSequence[h];
            if (valid && ready && hands[h].mute)
                std::memset(frame + 0x110 + 4 * h, 0, 4);
        }
        guard.unlock();
        for (int h = 0; h < 2; ++h) {
            if (entered[h] >= 0 && pulse && touchStrength > 0.f) {
                pulse(self, h != 0, touchStrength, .045f);
#ifdef HOLSTER_GAME_TEST
                log(h ? "TEST touch pulse right" : "TEST touch pulse left", entered[h]);
#endif
            }
        }
    }
    using Reader = ttwvr::ControllerPoll<unsigned char, process>;
};
struct Gesture {
    int slot = -1;
    bool alternate{};
    unsigned grip{};
};
Gesture pulls[2];
thread_local int scope = -1, candidateHand = -1;
struct Scope {
    int prior;
    explicit Scope(int h) : prior(scope) { scope = h; }
    ~Scope() { scope = prior; }
};

struct SlotItem {
    Ptr form{}, extra{};
    int count{};
    unsigned char worn{}, weapon{}, pad[2]{};
    Ptr entry{};
};
struct InventoryRow {
    Ptr form{}, entry{}, extra{};
    int count{};
    unsigned char flags[4]{};
};
static_assert(sizeof(SlotItem) == 20 && sizeof(InventoryRow) == 20);
using Resolve = bool(__cdecl *)(Ptr, int, SlotItem *);
using FindRow = bool(__cdecl *)(Ptr, Ptr, Ptr, InventoryRow *);
using Nearby = int(__cdecl *)(float, float, float, float *, float, int);
using Gate = bool(__cdecl *)(Ptr, int, int);
using Action = void(__cdecl *)(int, int, Ptr, Ptr, unsigned, unsigned, unsigned, unsigned, unsigned,
                               unsigned);
Action actionNext{};
using WristAssign = void(__cdecl *)(Ptr, int);
using PauseAssign = void(__thiscall *)(Ptr, Ptr);
WristAssign wristNext{};
PauseAssign pauseNext[2]{};

bool altResolve(Ptr pc, int slot, SlotItem *out) {
    *out = {};
    if (!slotOK(slot))
        return false;
    Ptr form = forms[slot];
    if (!supported(form) || form == flareToken)
        return false;
    // TTWVR's WristBoy uses the same inventory walker. Prefer a plain stack,
    // then ask for a live extended stack if all copies carry extra data.
    auto find = fn<FindRow>(layout->menu.findRow);
    InventoryRow row{};
    if (!find(pc, form, nullptr, &row)) {
        auto extra = at<Ptr>(pc + 0x44, 4);
        while (extra && extra[4] != 0x15)
            extra = at<Ptr>(extra, 8);
        auto changes = at<Ptr>(extra, 12);
        bool found = false;
        for (Ptr n = at<Ptr>(changes); n && !found; n = at<Ptr>(n, 4)) {
            auto entry = at<Ptr>(n);
            if (at<Ptr>(entry, 8) != form)
                continue;
            for (Ptr s = at<Ptr>(entry); s; s = at<Ptr>(s, 4))
                if (auto stack = at<Ptr>(s); stack && find(pc, form, stack, &row)) {
                    found = true;
                    break;
                }
            break;
        }
        if (!found)
            return false;
    }
    if (row.form != form || !row.entry || row.count <= 0)
        return false;
    out->form = form;
    out->extra = row.extra;
    out->entry = row.entry;
    out->count = row.count;
    out->weapon = form[4] == 0x28;
    out->worn = row.extra && fn<bool(__cdecl *)(Ptr)>(layout->menu.worn)(row.extra);
    return true;
}
bool resolve(int hand, Ptr pc, int slot, SlotItem *out) {
    if (ready && unsigned(hand) < 2 && alternateAllowed(slot) && pulls[hand].slot == slot &&
        pulls[hand].alternate)
        return altResolve(pc, slot, out);
    return fn<Resolve>(layout->holster.resolve)(pc, slot, out);
}
bool __cdecl early(Ptr pc, int slot, SlotItem *out) {
    if (!resolve(candidateHand, pc, slot, out))
        return false;
    // This call only previews a weapon by equipping it inside the holster.
    // The canteen can finish that animation before a slow pull crosses the rim,
    // causing TTWVR to classify the drawing hand as already occupied.
    if (ready && alternateAllowed(slot) && forms[slot] && canteenTool && out->form == canteenTool) {
        *out = {};
        return false;
    }
    return true;
}
bool __cdecl scoped(Ptr pc, int slot, SlotItem *out) { return resolve(scope, pc, slot, out); }
int __cdecl candidate(float x, float y, float z, float *distance, float tolerance, int h) {
    int slot = fn<Nearby>(layout->holster.nearPoint)(x, y, z, distance, tolerance, h);
    if (gesture::enabled) slot=gesture::claim(h,slot);
    candidateHand = h;
    if (unsigned(h) < 2) {
        const unsigned sequence = gripSequence[h].load();
        // A second candidate query on this squeeze must not erase the bank
        // before TTWVR dispatches the already accepted draw.
        if (slot >= 0 || !gesture::enabled || pulls[h].grip != sequence)
            pulls[h] = {slot, ready && alternateAllowed(slot) && raw(h, true), sequence};
    }
    return slot;
}
int __cdecl nearbyGesture(float x,float y,float z,float* distance,float tolerance,int h) {
    if (!gesture::enabled || !gesture::playing)
        return fn<Nearby>(layout->holster.nearPoint)(x,y,z,distance,tolerance,h);
    int slot=gesture::nearby(h);
    if (slot>=0 && distance) *distance=0.f;
    return slot;
}
bool __cdecl gate(Ptr pc, int slot, int h) {
    Scope s(h);
    bool accepted=fn<Gate>(layout->holster.gate)(pc,slot,h);
    gesture::event(h,"native_gate",slot,accepted);
    return accepted;
}
void __cdecl draw(int h, int slot, Ptr frame, Ptr pc, unsigned a, unsigned b, unsigned c, unsigned d,
                  unsigned e, unsigned f) {
    Scope s(h);
    auto alternate =
        ready && unsigned(h) < 2 && alternateAllowed(slot) && pulls[h].slot == slot && pulls[h].alternate;
    // TTWVR remembers a consumed aid item here to rebind it later. That retry
    // is for primary favorites only. Keep its original state across an ALT draw.
    auto retry = reinterpret_cast<Ptr *>(host + layout->state.retry);
    Ptr prior = alternate ? retry[slot] : nullptr;
    const unsigned grip = unsigned(h) < 2 ? gripSequence[h].load() : 0;
    actionNext(h, slot, frame, pc, a, b, c, d, e, f);
    gesture::event(h,alternate?"draw_alt_dispatch":"draw_main_dispatch",slot,unsigned(h)<2?at<int>(host,layout->state.handSlots+4*h)+1:0);
    if (layout->release.drop && unsigned(h) < 2) {
        heldAlternates[h] = {};
        if (alternate && at<BYTE>(forms[slot], 4) == 0x28 &&
            at<int>(host, layout->state.handSlots + h * sizeof(int)) == slot)
            heldAlternates[h] = {forms[slot], grip};
    }
    if (alternate) {
        retry[slot] = prior;
        log("alternate_pull", slot, at<unsigned>(forms[slot], 12));
    }
    if (unsigned(h) < 2)
        pulls[h] = {};
}
bool returningAlternate(int hand, Ptr form) {
    return ready && form && unsigned(hand) < 2 && heldAlternates[hand].form == form &&
           heldAlternates[hand].grip == gripSequence[hand].load();
}
// On 1.2 and later, releasing either hand can assign a weapon to an empty main slot or
// turn it into a world pickup. Let the native stow continue for ALT weapons.
int __cdecl fillEmpty(Ptr pc, int hand, Ptr form, int primary) {
    if (returningAlternate(hand, form))
        return -1;
    return fn<decltype(&fillEmpty)>(layout->release.fillEmpty)(pc, hand, form, primary);
}
bool __cdecl dropWeapon(Ptr pc, int hand, Ptr form, int slot, Ptr node) {
    if (returningAlternate(hand, form))
        return false;
    return fn<decltype(&dropWeapon)>(layout->release.drop)(pc, hand, form, slot, node);
}
void __cdecl wrist(Ptr pc, int slot) {
    Ptr selected = at<Ptr>(host, layout->state.selectedForm);
    if (menuModifier() && slotOK(slot) && !isKitItem(selected)) {
        bind(slot, selected);
        return;
    }
    wristNext(pc, slot);
}
template <int Site> void __fastcall pause(Ptr wheel, void *, Ptr entry) {
    auto slot = at<int>(wheel, 0x28);
    Ptr selected = at<Ptr>(entry, 8);
    if (menuModifier() && at<unsigned char>(wheel, 0x24) && slotOK(slot) && !isKitItem(selected)) {
        bind(slot, selected);
        wheel[0x24] = 0; // The native commit consumes the highlighted selection once.
        return;
    }
    pauseNext[Site](wheel, entry);
}
const char *inventoryIcon(Ptr form) {
    auto image = form ? reinterpret_cast<Ptr(__cdecl *)(Ptr)>(0x479430)(form) : nullptr;
    return image ? reinterpret_cast<const char *(__cdecl *)(Ptr)>(0x479540)(image) : nullptr;
}

// Native InventoryMenu::hotKeyWheel. The HUD and WristBoy use different wheels.
struct PauseWheel {
    Ptr tile, slots[8];
    unsigned char hasSelection, padding[3];
    int lastSlot;
    unsigned selectedSlotTrait, selectedTextTrait;
};
static_assert(sizeof(PauseWheel) == 0x34);
constexpr unsigned tileString = 0xfc4;
using GetString = const char *(__thiscall *)(Ptr, unsigned);
using SetString = void(__thiscall *)(Ptr, unsigned, const char *, bool);
using GetFloat = float(__thiscall *)(Ptr, unsigned);
using SetInt = void(__thiscall *)(Ptr, unsigned, int);
const char *tileText(Ptr tile, unsigned trait) {
    auto text = reinterpret_cast<GetString>(0xa011f0)(tile, trait);
    return text ? text : "";
}
void setTileText(Ptr tile, unsigned trait, const char *text) {
    reinterpret_cast<SetString>(0xa01350)(tile, trait, text, true);
}
struct SlotFace {
    std::string label, icon;
    int assigned{};
};
struct PauseBank {
    Ptr root{};
    unsigned revision{};
    std::array<SlotFace, 8> main, alt;
} pauseBank;

void updatePauseWheel(bool inPauseInventory) {
    auto menu = at<Ptr>(reinterpret_cast<void *>(0x11d9ea4));
    auto wheel = menu ? reinterpret_cast<PauseWheel *>(menu + 0xe8) : nullptr;
    if (pauseBank.root && (!wheel || pauseBank.root != wheel->tile))
        pauseBank = {};
    if (!wheel || !wheel->tile)
        return;
    bool visible = inPauseInventory &&
                   reinterpret_cast<bool(__thiscall *)(PauseWheel *)>(0x701740)(wheel);
    Ptr selectedEntry = at<Ptr>(reinterpret_cast<void *>(0x11d9ea8));
    bool alternate = visible && menuModifier() && !isKitItem(at<Ptr>(selectedEntry, 8));
    if (!alternate && !pauseBank.root)
        return;

    using Trait = unsigned(__cdecl *)(const char *);
    static const auto icon = reinterpret_cast<Trait>(0xa01860)("_HotKeyIcon");
    static const auto assigned = reinterpret_cast<Trait>(0xa01860)("_HotKeyAssigned");
    bool entering = !pauseBank.root;
    bool changed = entering || revision != pauseBank.revision;
    auto getFloat = reinterpret_cast<GetFloat>(0xa011b0);
    auto setInt = reinterpret_cast<SetInt>(0x700320);
    for (int slot = 0; slot < 8; ++slot) {
        Ptr tile = wheel->slots[slot];
        if (!tile) // Some menu layouts use this position for ammo switching.
            continue;
        if (entering)
            pauseBank.main[slot] = {tileText(tile, tileString), tileText(tile, icon),
                                    int(getFloat(tile, assigned))};
        if (alternate && changed) {
            bool reserved = !alternateAllowed(slot);
            Ptr form = reserved ? kitToken : forms[slot];
            auto path = inventoryIcon(form);
            auto &face = pauseBank.alt[slot];
            face.label = std::string("ALT  ") + (reserved ? "Reserved for bobby pins" : nameOf(form));
            face.icon = path && *path ? std::string("Interface\\Icons\\") + path : "";
            face.assigned = !face.icon.empty();
        }
        const auto &face = alternate ? pauseBank.alt[slot] : pauseBank.main[slot];
        // Fallout can repopulate an open wheel after a confirmation.
        if (face.label != tileText(tile, tileString))
            setTileText(tile, tileString, face.label.c_str());
        if (face.icon != tileText(tile, icon))
            setTileText(tile, icon, face.icon.c_str());
        if (face.assigned != int(getFloat(tile, assigned)))
            setInt(tile, assigned, face.assigned);
    }
    if (!alternate) {
        // Re-read current regular favorites, including changes made by another addon.
        reinterpret_cast<void(__thiscall *)(PauseWheel *)>(0x7017b0)(wheel);
    }
    int highlight = int(getFloat(wheel->tile, wheel->selectedSlotTrait));
    Ptr highlighted = slotOK(highlight) ? wheel->slots[highlight] : nullptr;
    const char *caption = highlighted ? tileText(highlighted, tileString) :
                          alternate ? "Alternate holsters" : "";
    if (std::strcmp(caption, tileText(wheel->tile, wheel->selectedTextTrait)))
        setTileText(wheel->tile, wheel->selectedTextTrait, caption);
    if (alternate) {
        pauseBank.root = wheel->tile;
        pauseBank.revision = revision;
    } else {
        pauseBank = {};
    }
}
using Preview = void(__cdecl *)(Ptr, int, char *, unsigned *);
void __cdecl preview(Ptr pc, int slot, char *name, unsigned *icon) {
    if (!menuModifier() || !slotOK(slot)) {
        fn<Preview>(layout->menu.slotPreview)(pc, slot, name, icon);
        return;
    }
    if (!alternateAllowed(slot)) {
        std::snprintf(name, 64, "%d  Reserved for bobby pins", slot + 1);
        std::memset(icon, 0, 12);
        return;
    }
    Ptr form = forms[slot];
    std::snprintf(name, 64, "ALT %d  %.52s", slot + 1, nameOf(form));
    std::memset(icon, 0, 12);
    if (!form)
        return;
    auto path = inventoryIcon(form);
    if (!path || !*path)
        return;
    char full[300];
    std::snprintf(full, sizeof full, "Interface\\Icons\\%s", path);
    icon[2] = fn<unsigned(__cdecl *)(const char *, unsigned *, unsigned *)>(layout->menu.loadIcon)(full, icon, icon + 1);
}

bool executable(void *p) {
    MEMORY_BASIC_INFORMATION m{};
    return VirtualQuery(p, &m, sizeof m) && m.State == MEM_COMMIT && (m.Protect & 0xf0) &&
           !(m.Protect & PAGE_GUARD);
}
bool identify() {
    host = reinterpret_cast<Ptr>(GetModuleHandleW(L"TTWVR.dll"));
    if (!host)
        return false;
    auto nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(host + at<unsigned>(host, 0x3c));
    if (at<unsigned short>(host) != IMAGE_DOS_SIGNATURE || nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386)
        return false;
    auto validStore = [](const holsters::Backend &backend) {
        const unsigned char store[]{0x88, backend.validityRegister, 0x2c, 0x01, 0, 0};
        return std::memcmp(host + backend.validityStore, store, sizeof store) == 0;
    };
    for (const auto &entry : holsters::hostLayouts) {
        if (nt->FileHeader.TimeDateStamp == entry.timestamp && nt->OptionalHeader.SizeOfImage == entry.imageSize &&
            validStore(entry.xr) && validStore(entry.vr)) {
            layout = &entry;
            return true;
        }
    }
    return false;
}
template <int B> bool connect(const holsters::Backend &backend) {
    auto table = reinterpret_cast<void **>(host + backend.table);
    auto pulse = table[layout->pulseSlot];
    if (pulse == host + backend.pulseThunk || pulse == host + backend.pulseBody)
        Input<B>::pulse = reinterpret_cast<Pulse>(pulse);
    else
        log(B == 0 ? "touch_haptics_unavailable_openxr" : "touch_haptics_unavailable_openvr");
    bool ok = Input<B>::Reader::installStandard(table);
    if constexpr (B == 0)
        if (ok) Input<B>::Reader::installFrameGen(host, table, [](const char *line) { log(line); });
    return ok;
}
struct Hook {
    Ptr site, original, replacement;
    const wchar_t *chain = nullptr;
    Ptr before{};
};
template <class T> Ptr address(T p) { return reinterpret_cast<Ptr>(p); }
bool patch(Hook &h, Ptr from, Ptr to) {
    DWORD old, ignored;
    if (!VirtualProtect(h.site, 5, PAGE_EXECUTE_READWRITE, &old))
        return false;
    bool ok = h.site[0] == 0xe8 && h.site + 5 + at<int>(h.site, 1) == from;
    if (ok) {
        auto d = static_cast<unsigned>(uintptr_t(to) - uintptr_t(h.site + 5));
        std::memcpy(h.site + 1, &d, 4);
        FlushInstructionCache(GetCurrentProcess(), h.site, 5);
    }
    VirtualProtect(h.site, 5, old, &ignored);
    return ok;
}
bool writeCode(Ptr site, const void *bytes, size_t size) {
    DWORD previous, ignored;
    if (!VirtualProtect(site, size, PAGE_EXECUTE_READWRITE, &previous))
        return false;
    std::memcpy(site, bytes, size);
    FlushInstructionCache(GetCurrentProcess(), site, size);
    VirtualProtect(site, size, previous, &ignored);
    return true;
}
// TTWVR 1.3.4 pulses once when the hand reaches a new zone. The same pulse
// also reports weapon and magazine contact, so clear only the holster result.
bool replaceHoverEdge(Ptr compare) {
    // cmp edi,[zones+esi*4]; je same; mov eax,edi; mov [zones+esi*4],edi;
    // shr eax,31; xor al,1 (true when the new zone is a holster)
    const unsigned char load[]{0x3b, 0x3c, 0xb5};
    const unsigned char changed[]{0x74, 0x0e, 0x8b, 0xc7, 0x89, 0x3c, 0xb5};
    const unsigned char entered[]{0xc1, 0xe8, 0x1f, 0x34, 0x01};
    const unsigned char silent[]{0x30, 0xc0}; // xor al,al
    if (std::memcmp(compare, load, sizeof load) || at<Ptr>(compare, 3) != host + layout->hoverZones ||
        std::memcmp(compare + 7, changed, sizeof changed) || at<Ptr>(compare, 14) != host + layout->hoverZones ||
        std::memcmp(compare + 18, entered, sizeof entered))
        return false;
    return writeCode(compare + 21, silent, sizeof silent);
}
// TTWVR 1.2 records the nearest zone for each hand, then sends a 100 ms pulse
// every 90 ms. Keep its zone detection and skip only that periodic output.
bool replaceNativeHover() {
    Ptr compare = host + layout->hoverComparison;
    if (compare[1] == 0x3c)
        return replaceHoverEdge(compare);
    Ptr check = compare + 0x26;
    const unsigned char zoneCompare[]{0x3b, 0x1c, 0xb5};
    const unsigned char skipIfOutside[]{0x85, 0xdb, 0x78, 0x5f};
    const unsigned char timer[]{0x83, 0xf9, 0x5a, 0x72, 0x3e};
    const unsigned char pulseCall[]{0xff, 0x92, 0xbc, 0, 0, 0};
    if (std::memcmp(compare, zoneCompare, sizeof zoneCompare) ||
        at<Ptr>(compare, 3) != host + layout->hoverZones ||
        std::memcmp(check, skipIfOutside, sizeof skipIfOutside) ||
        std::memcmp(check + 0x20, timer, sizeof timer) ||
        std::memcmp(check + 0x4f, pulseCall, sizeof pulseCall))
        return false;
    const unsigned char skip = 0xeb; // All zones skip to the next hand, including occupied holsters.
    return writeCode(check + 2, &skip, sizeof skip);
}
// The HUD and inventory share Fallout's wheel refresh. Both finish painting
// the eight slots before walking their temporary table to destroy the entries.
#ifdef HOLSTER_GAME_TEST
unsigned wheelCleanupVisits{};
#endif
Ptr __fastcall wheelEntryForCleanup(Ptr *entries, int slot) {
    bool shared{};
    Ptr entry = holsters::takeWheelEntry(entries, slot, shared);
#ifdef HOLSTER_GAME_TEST
    ++wheelCleanupVisits;
#endif
    static std::atomic_flag reported = ATOMIC_FLAG_INIT;
    if (shared && !reported.test_and_set())
        log("wheel_shared_entry_released_once", slot);
    return entry;
}

bool installWheelCleanup(Ptr game) {
    Ptr site = game + 0x30197d;
    constexpr unsigned char original[]{
        0x8b, 0x55, 0xd8, 0x8b, 0x45, 0xe4, 0x8b, 0x0c, 0x90,
        0x89, 0x4d, 0xd0, 0x8b, 0x55, 0xd0, 0x89, 0x55, 0xd4};
    constexpr unsigned char loopTest[]{0x83,0x7d,0xd8,0x08,0x7d,0x30};
    constexpr unsigned char release[]{0x83,0x7d,0xd4,0x00,0x74,0x0f,0x6a,0x01,
                                      0x8b,0x4d,0xd4,0xe8,0x41,0x40,0xd4,0xff};
    if (std::memcmp(site - sizeof loopTest, loopTest, sizeof loopTest) ||
        std::memcmp(site, original, sizeof original) ||
        std::memcmp(site + sizeof original, release, sizeof release))
        return false;
    unsigned char replacement[]{
        0x8b, 0x4d, 0xe4,                   // ecx = temporary entry table
        0x8b, 0x55, 0xd8,                   // edx = cleanup index (0..7)
        0xe8, 0, 0, 0, 0,                   // wheelEntryForCleanup
        0x89, 0x45, 0xd0, 0x89, 0x45, 0xd4, // original two entry locals
        0x90};
    static_assert(sizeof replacement == sizeof original);
    auto delta = std::uint32_t(uintptr_t(&wheelEntryForCleanup) - uintptr_t(site + 11));
    std::memcpy(replacement + 7, &delta, sizeof delta);
    DWORD previous, ignored;
    if (!VirtualProtect(site, sizeof replacement, PAGE_EXECUTE_READWRITE, &previous))
        return false;
    std::memcpy(site, replacement, sizeof replacement);
    FlushInstructionCache(GetCurrentProcess(), site, sizeof replacement);
    VirtualProtect(site, sizeof replacement, previous, &ignored);
    return true;
}
// Only used for the verified TTWVR 1.2 and 1.3.4 draw loops. The pending draw normally
// waits until the palm leaves the old sphere. A recognized grip already
// completes the gesture. On a miss skip the legacy over-shoulder fallback.
// Both branches are on the same code page and are changed together.
bool gestureBranches(bool apply) {
    const auto& sites=layout->gesture;
    if (!sites.rim) return false;
    Ptr rim=host+sites.rim, miss=host+sites.miss, next=host+sites.next;
    // comiss xmm0,xmm1; jae inside; cmp byte [ebp+28h],0
    constexpr BYTE compare[]{0x0f,0x2f,0xc1,0x0f,0x83}, playing[]{0x80,0x7d,0x28,0};
    // test slot,slot; js miss; cmp byte [esp+vr],0
    constexpr BYTE negative[]{0x0f,0x88}, active[]{0x80,0x7c,0x24};
    if (std::memcmp(rim-3,compare,sizeof compare) || std::memcmp(rim+6,playing,sizeof playing) ||
        miss[-2]!=0x85 || (miss[-1]!=0xc0 && miss[-1]!=0xc9) || std::memcmp(miss,negative,sizeof negative) ||
        std::memcmp(miss+6,active,sizeof active) || miss[10] || next[0]!=0x47) return false;
    if (!apply) return true;
    DWORD old,ignored;
    size_t size=miss+6-rim;
    if (!VirtualProtect(rim,size,PAGE_EXECUTE_READWRITE,&old)) return false;
    std::memset(rim,0x90,6);
    int delta=int(next-(miss+6));
    std::memcpy(miss+2,&delta,4);
    FlushInstructionCache(GetCurrentProcess(),rim,size);
    VirtualProtect(rim,size,old,&ignored);
    return true;
}
bool install() {
    auto game = reinterpret_cast<Ptr>(GetModuleHandleW(nullptr));
    std::vector<Hook> hooks = {
        {host + layout->calls.candidate, host + layout->holster.nearPoint, address(candidate)},
        {host + layout->calls.gateFirst, host + layout->holster.gate, address(gate)},
        {host + layout->calls.gateSecond, host + layout->holster.gate, address(gate)},
        {host + layout->calls.early, host + layout->holster.resolve, address(early)},
        {host + layout->calls.drawResolve, host + layout->holster.resolve, address(scoped)},
        {host + layout->calls.gateResolve, host + layout->holster.resolve, address(scoped)},
        {host + layout->calls.slotResolve, host + layout->holster.resolve, address(scoped)},
        {host + layout->calls.equipResolve, host + layout->holster.resolve, address(scoped)},
        {host + layout->calls.preview, host + layout->menu.slotPreview, address(preview)},
        {host + layout->calls.draw, host + layout->holster.draw, address(draw), L"TTWVRFieldWeapons.dll"},
        {host + layout->calls.wrist, host + layout->menu.assign, address(wrist), L"TTWVRPhysicalLockpicking.dll"},
        {game + 0x38059d, game + 0x3019e0, address(pause<0>), L"TTWVRPhysicalLockpicking.dll"},
        {game + 0x381d25, game + 0x3019e0, address(pause<1>), L"TTWVRPhysicalLockpicking.dll"},
    };
    if (layout->release.drop) {
        for (auto site : layout->release.fillCalls)
            hooks.push_back({host + site, host + layout->release.fillEmpty, address(fillEmpty)});
        for (auto site : layout->release.dropCalls)
            hooks.push_back({host + site, host + layout->release.drop, address(dropWeapon)});
    }
    bool enableReach=gesture::requested && gestureBranches(false) && gesture::prepare();
    if (gesture::requested && !enableReach) log("gesture_inactive_check_layout_and_profile");
    if (enableReach) {
        // Keep add-ons that call nearHand, and native slot return/lookups, on
        // the same numbered slot as the draw. Leave menu editing native.
        hooks.push_back({host+layout->test.nearCall,host+layout->holster.nearPoint,address(nearbyGesture)});
        for (auto site:layout->gesture.lookups)
            hooks.push_back({host+site,host+layout->holster.nearPoint,address(nearbyGesture)});
    }
    for (auto &h : hooks) {
        if (h.site[0] != 0xe8) {
            log("incompatible_call");
            return false;
        }
        h.before = h.site + 5 + at<int>(h.site, 1);
        if (h.before != h.original) {
            MEMORY_BASIC_INFORMATION m{};
            if (!h.chain || !VirtualQuery(h.before, &m, sizeof m) || !GetModuleHandleW(h.chain) ||
                m.AllocationBase != GetModuleHandleW(h.chain) || !executable(h.before)) {
                log("unrecognized_addon_call");
                return false;
            }
        }
    }
    actionNext = reinterpret_cast<Action>(hooks[9].before);
    wristNext = reinterpret_cast<WristAssign>(hooks[10].before);
    pauseNext[0] = reinterpret_cast<PauseAssign>(hooks[11].before);
    pauseNext[1] = reinterpret_cast<PauseAssign>(hooks[12].before);
    for (auto &h : hooks)
        if (!patch(h, h.before, h.replacement)) {
            for (auto &previous : hooks) {
                if (&previous == &h)
                    break;
                patch(previous, previous.replacement, previous.before);
            }
            return false;
        }
    if (enableReach && gestureBranches(true)) {
        gesture::tracing=gesture::traceFile.is_open();
        gesture::enabled=true;
        log("gesture_ready slots=7,8,1,5,6,3,2,4");
    } else if (enableReach) log("gesture_inactive_pull_check");
    log(installWheelCleanup(game) ? "wheel_cleanup_ready" : "wheel_cleanup_skipped_layout_mismatch");
    if (layout->hoverComparison) {
        nativeHoverReplaced = replaceNativeHover();
        log(nativeHoverReplaced ? "native_hover_replaced" : "native_hover_layout_mismatch");
    }
    return true;
}
void reset() {
    ready = false;
    if (gesture::enabled) {gesture::setPlaying(false);gesture::flush();}
    loaded = false;
    refreshed = false;
    forms = {};
    heldAlternates[0] = {};
    heldAlternates[1] = {};
    pulls[0] = {};
    pulls[1] = {};
    flareToken = nullptr;
    canteenTool = nullptr;
    kitToken = nullptr;
    kitSlot = -1;
    for (auto &id : publishedForms)
        id = 0;
    pauseBank = {};
    ++revision;
    hovering[0] = 0;
    hovering[1] = 0;
    scope = candidateHand = -1;
    std::lock_guard guard(inputMutex);
    hands[0] = {};
    hands[1] = {};
    touches[0] = {};
    touches[1] = {};
    stamp = 0;
    if (gesture::enabled) gesture::model.clear();
}
#ifdef HOLSTER_GAME_TEST
#include "tests/Game.inc"
#endif
void __cdecl message(Message *m) {
    if (m->type == 9 || m->type == 18) {
        if (!inputs && identify()) {
            bool xr = connect<0>(layout->xr), vr = connect<1>(layout->vr);
            inputs = xr || vr;
        }
        return;
    }
    if (m->type == 1 || m->type == 2 || m->type == 6 || m->type == 7) {
        reset();
        return;
    }
    if (m->type == 8 || m->type == 14) {
        reset();
        loaded = m->type == 14 || m->data;
        loadTime = GetTickCount();
        return;
    }
    if (m->type != 20 || !loaded || GetTickCount() - loadTime < 1200)
        return;
    if (!attempted) {
        attempted = true;
        installed = inputs && compileScripts() && install();
        log(installed ? "ready 1.3.4-r1" : "inactive (host or script mismatch)");
    }
    if (!installed)
        return;
    if (!refreshed) {
        refresh();
        refreshed = true;
        ready = true;
    }
    static DWORD polled{};
    auto now = GetTickCount();
    if (now - polled < 36)
        return;
    polled = now;
    auto mode = call(modeQuery);
    bool inInventory = mode.type == 1 && mode.number == 1002;
    static DWORD lastKitCheck{};
    static bool wasEditing{};
    bool editing = inInventory || host[layout->state.wheel];
    if (kitToken && (editing || wasEditing || now - lastKitCheck >= 250)) {
        updateKitSlot();
        lastKitCheck = now;
    }
    wasEditing = editing;
    updatePauseWheel(inInventory && !host[layout->state.wheel]);
    bool play = mode.type == 1 && (mode.number == 0 || mode.number == 1004) && !host[layout->state.wheel] &&
                !host[layout->state.edit + 8] && !host[layout->state.edit + 24];
    Ptr pc = at<Ptr>(reinterpret_cast<void *>(0x11dea3c));
    if (gesture::enabled) {
        gesture::setPlaying(play && pc,pc);
        static DWORD lastFlush{};
        if (now-lastFlush>=400) { gesture::flush(); lastFlush=now; }
    }
#ifdef HOLSTER_GAME_TEST
    static const bool checkWheel = GetFileAttributesA("Data\\HolsterWheelQA.flag") != INVALID_FILE_ATTRIBUTES;
    if (play)
        exercise(pc);
    if (checkWheel)
        exercisePauseWheel(pc, inInventory);
#endif
    static int announced[2]{-1, -1};
    for (int h = 0; h < 2; ++h) {
        bool occupied = (host[layout->state.primaryHeld] && at<int>(host, layout->state.primaryHand) == h) ||
                        (host[layout->state.secondaryHeld] && at<int>(host, layout->state.secondaryHand) == h);
        int nearest = play && pc ? (gesture::enabled ? gesture::nearby(h) :
              fn<int(__cdecl *)(Ptr, int)>(layout->holster.nearHand)(pc,h)) : -1;
        {
            std::lock_guard guard(inputMutex);
            if (play && pc) {
                int zone = slotOK(nearest) ? nearest : -1;
                if (zone < 0 && nativeHoverReplaced) {
                    // The native hover pass also recognizes two unnumbered zones.
                    int native = at<int>(host, layout->hoverZones + sizeof(int) * h);
                    if (native == 8 || native == 9)
                        zone = native;
                }
                touches[h].locate(zone, GetTickCount());
            } else
                touches[h] = {};
        }
        int slot = occupied ? -1 : nearest;
        hovering[h] = alternateAllowed(slot) ? now : 0;
        int label = alternateAllowed(slot) && raw(h, false) ? slot : -1;
        if (label >= 0 && label != announced[h])
            notify(label, nameOf(forms[label]));
        announced[h] = label;
    }
}
} // namespace

// Field Lights queries this on the game thread. -1 selects the regular hotkey,
// 0 represents an empty alternate. The modifier is per hand.
// -2 means ordinary holsters. Otherwise -1 is an explicit miss, 0..7 a favorite.
extern "C" __declspec(dllexport) int AdvancedGestureReturnSlotV1(int hand,int releasing) {
    return gesture::weaponReturn(hand,releasing!=0);
}
extern "C" __declspec(dllexport) int AdvancedGestureSlotV1(int hand) {
    return gesture::enabled ? gesture::nearby(hand) : -2;
}
extern "C" __declspec(dllexport) int AdvancedHolsterFormV1(int hand, int slot) {
    if (!ready || !alternateAllowed(slot) || unsigned(hand) >= 2 || !raw(hand, true))
        return -1;
    return static_cast<int>(publishedForms[slot].load());
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE *n, Info *info) {
    if (!n || !info)
        return false;
    *info = {1, "TTWVR Advanced Holsters", 1030401};
    return !n->editor && n->runtime == 0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE *n) {
    gesture::configure();
    int strength = static_cast<int>(GetPrivateProfileIntA("Haptics", "TouchStrength", 65,
        ".\\Data\\NVSE\\Plugins\\TTWVRAdvancedHolsters.ini"));
    touchStrength = (strength < 0 ? 0 : strength > 100 ? 100 : strength) / 100.f;
    scripts = static_cast<Scripts *>(n->query(6));
    auto messaging = static_cast<Messages *>(n->query(2));
    return scripts && scripts->compile && messaging && messaging->listen(n->handle(), "NVSE", message);
}
