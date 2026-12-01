/* Personal reset values for TTWVR 1.1.9 and Fallout New Vegas 1.4.0.525. */
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t nvseVersion, runtimeVersion, editorVersion, isEditor;
    void *registerCommand, *setOpcodeBase;
    void *(*queryInterface)(uint32_t);
    uint32_t (*getPluginHandle)(void);
    void *registerTypedCommand;
    const char *(*getRuntimeDirectory)(void);
} NVSEInterface;

typedef struct { uint32_t version; const char *name; uint32_t pluginVersion; } PluginInfo;
typedef struct { const char *sender; uint32_t type, length; void *data; } Message;
typedef struct {
    uint32_t version;
    bool (*registerListener)(uint32_t, const char *, void (*)(Message *));
} Messaging;

/* StartMenu::UserOption in the 32-bit game. */
typedef struct {
    void *vtable;
    const char *label;
    void *callback;
    uint32_t menus;
    const char *templateName;
    uint32_t current, reset, type, count;
} UserOption;
_Static_assert(offsetof(UserOption, reset) == 0x18, "Unexpected StartMenu layout");

typedef struct {
    const char *name;
    int first, step, count;
    const char *choices[4];
} Setting;
static const Setting settings[] = {
    {"Resolution", 100, 5, 36}, {"Upscaler", 0, 0, 2, {"FSR", "DLSS"}},
    {"Upscaler Level", 0, 0, 3, {"Performance", "Balanced", "Quality"}},
    {"Ray Tracing", 0, 0, 2, {"Off", "On"}}, {"Frame Gen", 0, 0, 2, {"Off", "On"}},
    {"Sharpness", 0, 5, 21}, {"Fov Render", 0, 5, 21},
    {"Full Body", 0, 0, 2, {"Off", "On"}}, {"VR Scenes", 0, 0, 2, {"Off", "On"}},
    {"Turning", 0, 0, 2, {"Snap", "Smooth"}}, {"Turn Speed", 0, 5, 21},
    {"Loot Menu", 0, 0, 4, {"Both", "Left", "Right", "Off"}},
    {"UI Scale", 0, 5, 21}, {"UI Opacity", 0, 5, 21},
    {"Experimental Gore", 0, 0, 2, {"Off", "On"}}, {"HUD", 0, 0, 2, {"Off", "On"}},
    {"Spectator View", 0, 0, 2, {"Left Eye", "Right Eye"}},
    {"Voice", 0, 0, 2, {"Off", "On"}}
};
enum { numSettings = sizeof(settings) / sizeof(settings[0]) };
static int preset[numSettings];
static char iniPath[MAX_PATH], logPath[MAX_PATH];
static UserOption **slots;
static UserOption *previousFirst, *previousLast;
static int previousFirstDefault;
static bool initialized, appliedOnce, mismatchReported;

static void logStatus(const char *text, const char *mode) {
    FILE *log = fopen(logPath, mode);
    if (log) { fprintf(log, "%s\n", text); fclose(log); }
}

static int decode(const Setting *s, const char *text) {
    if (!s->step) {
        for (int i = 0; i < s->count; i++)
            if (_stricmp(text, s->choices[i]) == 0) return i;
        return -1;
    }
    if (!strcmp(s->name, "Fov Render") && !_stricmp(text, "Off")) return 0;
    char *end;
    long n = strtol(text, &end, 10);
    if (end == text || (*end && strcmp(end, "%")) ||
        n < s->first || n > s->first + (s->count - 1) * s->step ||
        (n - s->first) % s->step) return -1;
    return (n - s->first) / s->step;
}

static bool loadPreset(const char *path) {
    char text[64];
    for (int i = 0; i < numSettings; i++) {
        if (!GetPrivateProfileStringA("VR", settings[i].name, "", text, sizeof(text), path)) return false;
        preset[i] = decode(&settings[i], text);
        if (preset[i] < 0) return false;
    }
    return true;
}

/* TTWVR owns the row objects and their label strings. Slider labels also display their current value. */
static int rowIndex(const UserOption *row) {
    if (!row || row->menus != 0x40000000u || !row->label) return -1;
    for (int i = 0; i < numSettings; i++) {
        const Setting *s = &settings[i];
        if (row->type != (s->step ? 2u : 0u) || row->count != (uint32_t)s->count) continue;
        size_t n = strlen(s->name);
        if (!strncmp(row->label, s->name, n) &&
            (row->label[n] == '\0' || (s->step && row->label[n] == ' '))) return i;
    }
    return -1;
}

static bool applyDefaults(UserOption *const *rows) {
    UserOption *matched[numSettings] = {0};
    for (int i = 0; i < numSettings; i++) {
        int key = rowIndex(rows[i]);
        if (key < 0 || matched[key]) return false;
        matched[key] = rows[i];
    }
    for (int i = 0; i < numSettings; i++) matched[i]->reset = preset[i];
    return true;
}

static bool findMenu(void) {
    HMODULE mod = GetModuleHandleA("TTWVR.dll");
    if (!mod) return false;
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)mod;
    const IMAGE_NT_HEADERS32 *pe = (const IMAGE_NT_HEADERS32 *)((const char *)mod + dos->e_lfanew);
    /* Scope the table layout to the installed 1.1.9 build. */
    if (pe->Signature != IMAGE_NT_SIGNATURE || pe->FileHeader.TimeDateStamp != 0x6B0B6D02u ||
        pe->OptionalHeader.SizeOfImage != 0x0208A000u) return false;
    slots = (UserOption **)((uintptr_t)mod + 0x01CB27C8u);
    return true;
}

static void onMessage(Message *msg) {
    enum { postPostLoad = 9, deferredInit = 18, mainGameLoop = 20 };
    if (msg->type == postPostLoad || msg->type == deferredInit) {
        if (!initialized) {
            initialized = findMenu() && loadPreset(iniPath);
            if (initialized) logStatus("Preset loaded. Waiting for the VR menu rows.", "w");
            else if (msg->type == deferredInit) logStatus("Build or preset unrecognized. VR defaults were left alone.", "w");
        }
    }
    if (!initialized || msg->type != mainGameLoop || !slots[0] || !slots[numSettings-1]) return;
    if (slots[0] == previousFirst && slots[numSettings-1] == previousLast &&
        (int)slots[0]->reset == previousFirstDefault) return;
    if (applyDefaults(slots)) {
        if (!appliedOnce) logStatus("Applied the personal reset values to all 18 VR menu rows.", "a");
        appliedOnce = true;
        previousFirst = slots[0];
        previousLast = slots[numSettings-1];
        previousFirstDefault = (int)slots[0]->reset;
    } else if (!mismatchReported) {
        logStatus("The VR rows do not match the expected layout. No values were applied.", "a");
        mismatchReported = true;
    }
}

__declspec(dllexport) bool NVSEPlugin_Query(const NVSEInterface *nvse, PluginInfo *info) {
    info->version = 1;
    info->name = "TTWVR Personal VR Defaults";
    info->pluginVersion = 1;
    return nvse && !nvse->isEditor && nvse->runtimeVersion == 0x040020D0u;
}

__declspec(dllexport) bool NVSEPlugin_Load(const NVSEInterface *nvse) {
    Messaging *messaging = (Messaging *)nvse->queryInterface(2);
    const char *dir = nvse->getRuntimeDirectory();
    if (!messaging || messaging->version < 4 || !dir) return false;
    size_t len = strlen(dir);
    const char *sep = len && (dir[len-1] == '\\' || dir[len-1] == '/') ? "" : "\\";
    int written = snprintf(iniPath, sizeof(iniPath), "%s%sData\\NVSE\\Plugins\\TTWVRPersonalDefaults.ini", dir, sep);
    if (written < 0 || written >= (int)sizeof(iniPath)) return false;
    written = snprintf(logPath, sizeof(logPath), "%s%sTTWVRPersonalDefaults.log", dir, sep);
    if (written < 0 || written >= (int)sizeof(logPath)) return false;
    return messaging->registerListener(nvse->getPluginHandle(), "NVSE", onMessage);
}
