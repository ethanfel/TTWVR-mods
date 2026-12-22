/* TTWVR 1.2 and 1.3.4 / Fallout New Vegas 1.4.0.525, Windows x86. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "area-map/AreaInput.h"
#include "FlareLight.h"

typedef struct UserOption UserOption;
typedef void (__cdecl *OptionCallback)(UserOption *);
struct UserOption {
    void *vtable;
    const char *label;
    void (__cdecl *followupOption)(void);
    uint32_t menus;
    const char *templateName;
    uint32_t current, reset, type, count;
    uint32_t buttonWidth;
    const char **valueNames;
    OptionCallback onSelection;
};
typedef struct {
    void *vtable;
    UserOption **items;
    uint32_t count, capacity;
} Options;
_Static_assert(sizeof(UserOption) == 0x30 && offsetof(UserOption, current) == 0x14, "x86 StartMenu layout");
_Static_assert(offsetof(UserOption, onSelection) == 0x2c, "x86 UserOption selection callback");
_Static_assert(offsetof(Options, count) == 8, "x86 options array");

typedef struct {
    uint32_t nvseVersion, runtimeVersion, editorVersion, isEditor;
    void *registerCommand, *setOpcodeBase;
    void *(*queryInterface)(uint32_t);
    uint32_t (*getPluginHandle)(void);
    void *registerTypedCommand;
    const char *(*getRuntimeDirectory)(void);
} NVSE;
typedef struct { uint32_t version; const char *name; uint32_t pluginVersion; } PluginInfo;
typedef struct { const char *sender; uint32_t type, length; void *data; } Message;
typedef struct {
    uint32_t version;
    bool (*listen)(uint32_t, const char *, void (*)(Message *));
} Messaging;

typedef void *(__cdecl *Alloc)(size_t);
typedef void (__cdecl *Construct)(UserOption *, const char *, OptionCallback, unsigned, unsigned, unsigned, unsigned, ...);
typedef void (__thiscall *Append)(Options *, UserOption **);
typedef bool (__cdecl *Editing)(void);
typedef void (__cdecl *Refresh)(UserOption *, const char *);
typedef struct {
    Options *options;
    UserOption **rayTracing;
    volatile float *gain;
    Alloc alloc;
    Construct construct;
    Append append;
    Editing editing;
    Refresh refresh;
} Menu;
static Menu menu;
static char iniPath[MAX_PATH], logPath[MAX_PATH];
static char label[32];
static UserOption *registered;
static uint32_t position;
static float lastGain;
static bool initialized, attempted, appendFailed;
static void *(*queryInterface)(uint32_t);
static bool areaMapEnabled;
static bool flareEnabled;
enum { menuMask = 0x40000000, slider = 2, step = 5, count = 30, defaultIndex = 19 };

static void logLine(const char *text) {
    FILE *f = fopen(logPath, "a");
    if (f) { fprintf(f, "%s\n", text); fclose(f); }
}
static unsigned indexFor(float value) {
    if (!isfinite(value)) return defaultIndex;
    if (value <= 0.05f) return 0;
    if (value >= 1.50f) return count - 1;
    return (unsigned)(value * 20.0f + 0.5f) - 1;
}
static void formatLabel(unsigned index) {
    snprintf(label, sizeof label, "RT Lighting %u%%", (index + 1) * step);
}
static void syncRow(UserOption *row, float value) {
    row->current = indexFor(value);
    formatLabel(row->current);
    lastGain = value;
}
static void setGain(float value) {
    LONG bits;
    memcpy(&bits, &value, sizeof bits);
    InterlockedExchange((volatile LONG *)menu.gain, bits);
}
static void savePercent(unsigned percent) {
    char text[8];
    snprintf(text, sizeof text, "%u", percent);
    if (!WritePrivateProfileStringA("Lighting", "IntensityPercent", text, iniPath))
        logLine("Could not save IntensityPercent. The change still applies to this session.");
}
static void loadSavedGain(void) {
    char text[16], *end;
    DWORD length = GetPrivateProfileStringA("Lighting", "IntensityPercent", "", text, sizeof text, iniPath);
    if (!length || length >= sizeof text - 1) return;
    long percent = strtol(text, &end, 10);
    if (*end || percent < step || percent > count * step || percent % step) return;
    setGain((float)percent / 100.0f);
}

/* Native slider callbacks also run when the menu refreshes its rows. Only the
   edit path is allowed to change the renderer or persist a preference. */
static void __cdecl onSlider(UserOption *row) {
    if (!row || row != registered) return;
    float live = *menu.gain;
    if (!menu.editing() || row->current >= count) {
        syncRow(row, live);
        return;
    }
    unsigned percent = (row->current + 1) * step;
    if (row->current != indexFor(live)) {
        live = (float)percent / 100.0f;
        setGain(live);
        savePercent(percent);
    }
    syncRow(row, live);
    menu.refresh(row, label);
}

static void updateMenu(void) {
    Options *list = menu.options;
    UserOption *anchor = *menu.rayTracing;
    if (!anchor || !list->items || !list->count || list->count > 2048 || appendFailed) return;

    /* Only dereference registered after proving it still belongs to the live list. */
    if (registered && position < list->count && list->items[position] == registered &&
        registered->onSelection == onSlider) {
        float value = *menu.gain;
        if (value != lastGain) {
            syncRow(registered, value);
            menu.refresh(registered, label);
        }
        return;
    }

    uint32_t anchorAt = list->count;
    for (uint32_t i = 0; i < list->count; ++i) {
        if (list->items[i] == anchor) anchorAt = i;
        if (registered && list->items[i] == registered && registered->onSelection == onSlider) {
            position = i;
            return;
        }
    }
    if (anchorAt == list->count || anchor->menus != menuMask ||
        !anchor->label || strcmp(anchor->label, "Ray Tracing")) return;

    /* Use the game's allocator, constructor and growing append operation, as
       TTWVR does for Sharpness. The engine owns the row after insertion. */
    UserOption *row = menu.alloc(sizeof *row);
    if (!row) return;
    float live = *menu.gain;
    formatLabel(indexFor(live));
    menu.construct(row, label, onSlider, menuMask, slider, count, 0u);
    row->reset = defaultIndex;
    syncRow(row, live);
    uint32_t oldCount = list->count;
    menu.append(list, &row);
    if (list->count != oldCount + 1 || list->items[oldCount] != row) {
        appendFailed = true;
        logLine("Native option insertion failed. Slider registration stopped.");
        return;
    }
    position = anchorAt + 1;
    memmove(list->items + position + 1, list->items + position, (oldCount - position) * sizeof row);
    list->items[position] = registered = row;
    logLine("Added RT Lighting below Ray Tracing.");
}

/* 1.3.4 folds the settings-menu edit test into each row callback. The same test,
   using the host's two state bytes and the open menu. */
static const BYTE *menuBusy, *menuForced;
static bool __cdecl editing134(void) {
    const BYTE *open = *(const BYTE **)0x11daac0;
    return open && !*menuBusy && (*menuForced || (open[0x1a8] & 0x20));
}

typedef struct {
    const char *version;
    DWORD timestamp, imageSize;
    uint32_t slider, constructor, append, gainStore, gain, rayTracing, editing, refresh, busy, forced;
} Host;
static const Host hosts[] = {
    {"1.3.4", 0x6b28607c, 0x220d000, 0x326c4c, 0x326c65, 0x3274e8, 0x4d812a, 0x1313dd8, 0x1a95500,
     0x327f83, 0x328d30, 0x1a95508, 0x1a95509},
    {"1.2", 0x6b0f3ded, 0x20eb000, 0x4cfef3, 0x4cff0c, 0x4d0678, 0x6dce2c, 0x13d1178, 0x1d0deb8,
     0x4d24f0, 0x4d2040, 0, 0},
};
static const Host *activeHost;

static bool refersTo(const BYTE *operand, const BYTE *target) {
    const BYTE *address;
    memcpy(&address, operand, sizeof address);
    return address == target;
}
/* Validate the exact release and its registration / gain paths before using
   private addresses. No host instructions or menu entries are replaced. */
static bool bindHost(BYTE *base) {
    if (!base) return false;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    const IMAGE_NT_HEADERS32 *pe = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    if (pe->Signature != IMAGE_NT_SIGNATURE || pe->FileHeader.Machine != IMAGE_FILE_MACHINE_I386) return false;
    const Host *h = NULL;
    for (size_t i = 0; i < sizeof hosts / sizeof *hosts; ++i)
        if (pe->FileHeader.TimeDateStamp == hosts[i].timestamp && pe->OptionalHeader.SizeOfImage == hosts[i].imageSize)
            h = hosts + i;
    if (!h) return false;
    static const BYTE nativeSlider[] = {0x6a,0,0x6a,0x24,0x6a,2,0x68,0,0,0,0x40};
    static const BYTE constructor[] = {0xbe,0x50,0x63,0x7d,0,0xff,0xd6};
    static const BYTE append[] = {0xb9,0x50,0xab,0x1d,1,0xbb,0xe0,0xb2,0x7c,0};
    static const BYTE gainStore[] = {0xf3,0x0f,0x11,0x05};
    if (memcmp(base + h->slider, nativeSlider, sizeof nativeSlider) ||
        memcmp(base + h->constructor, constructor, sizeof constructor) ||
        memcmp(base + h->append, append, sizeof append) ||
        memcmp(base + h->gainStore, gainStore, sizeof gainStore) ||
        !refersTo(base + h->gainStore + 4, base + h->gain)) return false;
    const BYTE *edit = base + h->editing, *show = base + h->refresh;
    if (h->busy) {
        /* cmp busy,0; jne; mov eax,[menu]; test; je; cmp forced,0; jne; test byte [eax+1a8],20 */
        static const BYTE openMenu[] = {0xa1,0xc0,0xaa,0x1d,1,0x85,0xc0,0x0f,0x84};
        static const BYTE keyTest[] = {0xf6,0x80,0xa8,1,0,0,0x20};
        static const BYTE refreshCheck[] = {0x56,0x8b,0x35,0xc0,0xaa,0x1d,1,0x85,0xf6};
        if (edit[0] != 0x80 || edit[1] != 0x3d || !refersTo(edit + 2, base + h->busy) || edit[6] ||
            memcmp(edit + 13, openMenu, sizeof openMenu) ||
            edit[26] != 0x80 || edit[27] != 0x3d || !refersTo(edit + 28, base + h->forced) || edit[32] ||
            memcmp(edit + 35, keyTest, sizeof keyTest) ||
            memcmp(show, refreshCheck, sizeof refreshCheck)) return false;
        menuBusy = base + h->busy;
        menuForced = base + h->forced;
    } else {
        static const BYTE editCheck[] = {0xe8,0x3b,0xea,0xff,0xff,0x80,0x3d};
        static const BYTE refreshCheck[] = {0xe8,0xeb,0xee,0xff,0xff,0x85,0xc0};
        if (memcmp(edit, editCheck, sizeof editCheck) || memcmp(show, refreshCheck, sizeof refreshCheck)) return false;
    }
    activeHost = h;
    menu = (Menu){(Options *)0x11dab50, (UserOption **)(base + h->rayTracing), (volatile float *)(base + h->gain),
        (Alloc)0x401000, (Construct)0x7d6350, (Append)0x7cb2e0,
        h->busy ? editing134 : (Editing)edit, (Refresh)show};
    return true;
}

static void onMessage(Message *msg) {
    if (!msg) return;
    if (!attempted && (msg->type == 9 || msg->type == 18)) {
        BYTE *host = (BYTE *)GetModuleHandleA("TTWVR.dll");
        if (!host && msg->type != 18) return;
        attempted = true;
        initialized = bindHost(host);
        if (initialized) {
            loadSavedGain();
            if (GetPrivateProfileIntA("Lighting", "KeepFlareBrightness", 0, iniPath) == 1) {
                flareEnabled = flareLightStart(host, queryInterface(6), menu.gain, logLine);
                logLine(flareEnabled ? "Field Lights flare compensation ready." : "Field Lights flare compensation unavailable.");
            }
            if (GetPrivateProfileIntA("AreaMap", "Enabled", 0, iniPath) == 1) {
                if (GetModuleHandleW(L"TTWVRRTAreaMap.dll")) {
                    logLine("Standalone RT Area Map already loaded. It will handle the gesture.");
                } else {
                    bool handGain = GetPrivateProfileIntA("AreaMap", "HandGain", 0, iniPath) == 1;
                    areaMapEnabled = rtAreaStart(queryInterface(6), handGain, menu.gain, setGain);
                    logLine(areaMapEnabled ? "Double-clap RT area map enabled." : "RT area map initialization failed.");
                }
            }
        }
        if (initialized) {
            char line[80];
            snprintf(line, sizeof line, "TTWVR %s recognized. Waiting for native VR menu rows.", activeHost->version);
            logLine(line);
        } else logLine("Unsupported TTWVR build. Slider inactive.");
    }
    if (initialized && msg->type == 20) updateMenu();
    if (areaMapEnabled) rtAreaMessage(msg->type, msg->data);
    if (flareEnabled) flareLightMessage(msg->type, msg->data);
}
__declspec(dllexport) bool NVSEPlugin_Query(const NVSE *nvse, PluginInfo *info) {
    if (!info) return false;
    info->version = 1;
    info->name = "TTWVR RT Lighting Intensity";
    info->pluginVersion = 8;
    return nvse && !nvse->isEditor && nvse->runtimeVersion == 0x040020d0u;
}
__declspec(dllexport) bool NVSEPlugin_Load(const NVSE *nvse) {
    Messaging *messaging = (Messaging *)nvse->queryInterface(2);
    const char *dir = nvse->getRuntimeDirectory();
    if (!dir || !messaging || !messaging->listen) return false;
    size_t n = strlen(dir);
    const char *sep = n && dir[n-1] != '\\' && dir[n-1] != '/' ? "\\" : "";
    int iniSize = snprintf(iniPath, sizeof iniPath, "%s%sData\\NVSE\\Plugins\\TTWVRRTIntensity.ini", dir, sep);
    int logSize = snprintf(logPath, sizeof logPath, "%s%sTTWVRRTIntensity.log", dir, sep);
    if (iniSize < 0 || iniSize >= (int)sizeof iniPath || logSize < 0 || logSize >= (int)sizeof logPath) return false;
    queryInterface = nvse->queryInterface;
    return messaging->listen(nvse->getPluginHandle(), "NVSE", onMessage);
}
