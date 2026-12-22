/* Isolated x86 behavior test. Pass a stock TTWVR 1.2 or 1.3.4 DLL and the add-on DLL. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "RTIntensity.c"
#include <assert.h>

static bool edit;
static unsigned scriptRequests;
static bool scriptsAvailable;
static void *fakeScripts(unsigned interfaceId) {
    assert(interfaceId == 6);
    ++scriptRequests;
    static void *slots[6] = {0};
    slots[0] = slots[5] = (void *)fakeScripts;
    return scriptsAvailable ? slots : NULL;
}
static UserOption storage[4];
static size_t allocated;
static UserOption *rowItems[12];
static UserOption *relocated[12];
static bool shouldGrow = true;
static void *fakeAlloc(size_t n) {
    assert(n == sizeof(UserOption) && allocated < 4);
    return &storage[allocated++];
}
static void fakeConstruct(UserOption *row, const char *name, OptionCallback cb,
                          unsigned mask, unsigned type, unsigned n, unsigned flags, ...) {
    assert(type == slider && mask == menuMask && n == 30 && flags == 0 && name[0]);
    row->label = name; row->menus = mask;
    /* Emulate the native constructor independently of the addon's field declarations. */
    memcpy((BYTE *)row + 0x2c, &cb, sizeof cb);
    row->type = type; row->count = n;
}
static void __thiscall fakeAppend(Options *list, UserOption **item) {
    if (shouldGrow) {
        memcpy(relocated, list->items, list->count * sizeof *list->items);
        list->items = relocated;
        shouldGrow = false;
    }
    list->items[list->count++] = *item;
}
static bool fakeEditing(void) { return edit; }
static char displayed[32];
static void fakeRefresh(UserOption *row, const char *name) {
    assert(row == registered);
    snprintf(displayed, sizeof displayed, "%s", name);
}
int main(int argc, char **argv) {
    assert(argc == 3);
    HMODULE addon = LoadLibraryA(argv[2]);
    assert(addon);
    typedef bool (*Query)(const NVSE *, PluginInfo *);
    Query query = (Query)(void *)GetProcAddress(addon, "NVSEPlugin_Query");
    assert(query && GetProcAddress(addon, "NVSEPlugin_Load"));
    PluginInfo info = {0};
    NVSE nvse = {.runtimeVersion = 0x040020d0u};
    assert(query(&nvse, &info) && info.pluginVersion == 8);
    nvse.isEditor = 1;
    assert(!query(&nvse, &info));
    FreeLibrary(addon);
    HMODULE host = LoadLibraryExA(argv[1], NULL, DONT_RESOLVE_DLL_REFERENCES);
    assert(host && bindHost((BYTE *)host));
    assert(*menu.gain == 1.0f);
    assert((BYTE *)menu.gain == (BYTE *)host + activeHost->gain);
    if (activeHost->busy) {
        /* The edit test needs a real open menu, so only its two host flags are checked here. */
        assert(menu.editing == editing134 && menuBusy == (BYTE *)host + 0x1a95508 && menuForced == menuBusy + 1);
    }
    BYTE header[1024] = {0};
    assert(!bindHost(NULL) && !bindHost(header));
    assert(indexFor(0.65f) == 12 && indexFor(1.0f) == 19);
    assert(indexFor(NAN) == 19 && indexFor(5.0f) == 29 && indexFor(0.01f) == 0);

    UserOption first = {0}, rt = {.label = "Ray Tracing", .menus = menuMask}, next = {0};
    UserOption *anchor = NULL;
    Options list = {.items = rowItems, .count = 3, .capacity = 12};
    rowItems[0] = &first; rowItems[1] = &rt; rowItems[2] = &next;
    menu.options = &list; menu.rayTracing = &anchor;
    menu.alloc = fakeAlloc; menu.construct = fakeConstruct; menu.append = fakeAppend;
    menu.editing = fakeEditing;
    menu.refresh = fakeRefresh;
    char dir[MAX_PATH];
    assert(GetTempPathA(MAX_PATH, dir) && GetTempFileNameA(dir, "rti", 0, iniPath));
    /* A missing switch or explicit zero requires no scripting interface.
       An unavailable optional interface must leave the slider operational. */
    Message init = {.type = 18};
    queryInterface = fakeScripts;
    for (unsigned mode = 0; mode < 3; ++mode) {
        if (mode) assert(WritePrivateProfileStringA("AreaMap", "Enabled", mode == 1 ? "0" : "1", iniPath));
        attempted = initialized = false;
        onMessage(&init);
        assert(initialized && !areaMapEnabled && scriptRequests == (mode == 2));
    }
    scriptsAvailable = true;
    attempted = initialized = false;
    onMessage(&init);
    assert(initialized && areaMapEnabled && scriptRequests == 2);
    assert(!flareEnabled && WritePrivateProfileStringA("Lighting","KeepFlareBrightness","1",iniPath));
    attempted = initialized = false;
    onMessage(&init);
    assert(initialized && areaMapEnabled && flareEnabled && scriptRequests == 4);
    menu.options = &list; menu.rayTracing = &anchor;
    menu.alloc = fakeAlloc; menu.construct = fakeConstruct; menu.append = fakeAppend;
    menu.editing = fakeEditing; menu.refresh = fakeRefresh;
    updateMenu();
    assert(allocated == 0);
    setGain(0.65f); loadSavedGain(); assert(*menu.gain == 0.65f);
    anchor = &rt; updateMenu();
    assert(registered && allocated == 1 && list.count == 4 && list.items == relocated);
    assert(list.items[0] == &first && list.items[1] == &rt && list.items[2] == registered && list.items[3] == &next);
    assert(registered->current == 12 && registered->reset == 19 && !strcmp(registered->label, "RT Lighting 65%"));
    registered->current = 14; onSlider(registered);
    assert(registered->current == 12 && *menu.gain == 0.65f);
    edit = true;
    registered->current = 19; onSlider(registered);
    assert(*menu.gain == 1.0f);
    registered->current = 12; onSlider(registered);
    assert(*menu.gain == 0.65f && GetPrivateProfileIntA("Lighting", "IntensityPercent", 0, iniPath) == 65);
    setGain(0.85f); updateMenu();
    assert(registered->current == 16 && !strcmp(displayed, "RT Lighting 85%") && allocated == 1);
    loadSavedGain(); assert(*menu.gain == 0.65f);
    updateMenu();
    for (unsigned i = 0; i < count; ++i) {
        registered->current = i; onSlider(registered);
        assert(indexFor(*menu.gain) == i && registered->current == i);
        char expected[32];
        snprintf(expected, sizeof expected, "RT Lighting %u%%", (i + 1) * 5);
        assert(!strcmp(registered->label, expected) && !strcmp(displayed, expected));
    }
    registered->current = UINT32_MAX; onSlider(registered);
    assert(registered->current == 29 && *menu.gain == 1.5f);
    for (int opening = 0; opening < 100; ++opening) {
        edit = false;
        onSlider(registered);
        for (int frame = 0; frame < 60; ++frame) updateMenu();
        assert(allocated == 1 && list.count == 4 && list.items[2] == registered);
    }
    list.items[2] = &next;
    list.items[3] = registered;
    updateMenu();
    assert(allocated == 1 && position == 3 && list.count == 4);
    list.items[2] = registered; list.items[3] = &next;
    updateMenu();
    assert(allocated == 1 && list.count == 4);
    list.items[2] = &next; list.count = 3;
    updateMenu();
    assert(allocated == 2 && list.count == 4 && list.items[2] == registered);
    assert(WritePrivateProfileStringA("Lighting", "IntensityPercent", "bogus", iniPath));
    loadSavedGain(); assert(*menu.gain == 1.5f);
    assert(DeleteFileA(iniPath));
    FreeLibrary(host);
    puts("PASS: single slider across 100 simulated opens and 6000 updates, row reordering and rebuild, all 30 slider values and persistence.");
    return 0;
}
