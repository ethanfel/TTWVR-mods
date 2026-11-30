int grant(const char *localId, int count) {
    char code[360];
    std::snprintf(code, sizeof code,
                  "ref item\nbegin Function {}\n let item := GetFormFromMod \"FalloutNV.esm\" \"%s\"\n "
                  "player.AddItem item %d 1\n SetFunctionValue (player.GetItemCount item)\nend",
                  localId, count);
    return call(scripts->compile(code));
}
Ptr tileValue(Ptr tile, unsigned id) {
    Ptr values = read<Ptr>(tile, 0x14);
    for (unsigned n = 0; n < read<unsigned>(tile, 0x18); ++n) {
        Ptr value = read<Ptr>(values, n * 4);
        if (read<unsigned>(value) == id)
            return value;
    }
    return nullptr;
}
float layoutTrait(Ptr tile, unsigned id) {
    Ptr value = tileValue(tile, id);
    return value ? read<float>(value, 8) : -99999.f;
}
bool showsName(Ptr tile, const char *name) {
    if (!tile || !name || !*name || layoutTrait(tile, 0xfa3) == 0)
        return false;
    auto type = read<unsigned(__thiscall *)(Ptr)>(read<Ptr>(tile), 0xc);
    if (type(tile) == 0x387) {
        const char *text = read<const char *>(tileValue(tile, 0xfc4), 0xc);
        if (text && std::strstr(text, name))
            return true;
    }
    for (Ptr node = read<Ptr>(tile, 4); node; node = read<Ptr>(node))
        if (showsName(read<Ptr>(node, 8), name))
            return true;
    return false;
}
void clickSorting(bool order) {
    static auto show = scripts->compile(
        "begin Function {}\n ClickMenuButton \"InventoryMenu/GLOW_BRANCH/TTWVRSort/Show\" 1\nend");
    static auto sort = scripts->compile(
        "begin Function {}\n ClickMenuButton \"InventoryMenu/GLOW_BRANCH/TTWVRSort/Order\" 1\nend");
    call(order ? sort : show);
}
// Check what the renderer can display as well as the logical inventory rows.
using TileList = std::vector<Ptr>;
bool observeLayout(Ptr menu, const char *step, TileList &visible) {
    visible.clear();
    float previousBottom = 0;
    int visibilityErrors = 0, indexErrors = 0, spacingErrors = 0, wrongNames = 0, wrongTargets = 0;
    Ptr list = menu + 0xb8, previous = read<Ptr>(list, 0x10);
    auto select = read<bool(__thiscall *)(Ptr, Ptr)>(read<Ptr>(list));
    auto hover = reinterpret_cast<void(__thiscall *)(Ptr, int, Ptr)>(0x780ff0);
    for (Ptr node = menu + 0xbc; node; node = read<Ptr>(node, 4)) {
        Ptr row = read<Ptr>(node);
        if (!row)
            continue;
        Ptr tile = read<Ptr>(row);
        bool expected = !row[8];
        if ((layoutTrait(tile, 0xfa3) > 0) != expected)
            ++visibilityErrors;
        if (!expected)
            continue;
        float y = layoutTrait(tile, 0xfa2), height = layoutTrait(tile, 0xfb0);
        if (layoutTrait(tile, 0xfac) != float(visible.size()))
            ++indexErrors;
        if (height <= 0 || (!visible.empty() && std::fabs(y - previousBottom) > 1))
            ++spacingErrors;
        Ptr entry = read<Ptr>(row, 4);
        if (entry) {
            const char *name = reinterpret_cast<const char *(__thiscall *)(Ptr)>(0x4be2d0)(entry);
            if (!showsName(tile, name)) {
                if (wrongNames == 0) {
                    char msg[180];
                    std::snprintf(msg, sizeof msg, "QA label mismatch %s: %s", step, name ? name : "(null)");
                    log(msg);
                }
                ++wrongNames;
            }
            select(list, tile);
            hover(menu, 29, tile);
            if (read<Ptr>((void *)0x11d9ea8) != entry)
                ++wrongTargets;
        }
        previousBottom = y + height;
        visible.push_back(tile);
    }
    if (previous) {
        select(list, previous);
        hover(menu, 29, previous);
    }
    char line[220];
    std::snprintf(line, sizeof line,
                  "QA layout %s rows=%u visibility_errors=%d index_errors=%d gaps_or_overlaps=%d "
                  "wrong_names=%d wrong_targets=%d",
                  step, unsigned(visible.size()), visibilityErrors, indexErrors, spacingErrors, wrongNames,
                  wrongTargets);
    log(line);
    return !visibilityErrors && !indexErrors && !spacingErrors && !wrongNames && !wrongTargets;
}
void pauseTabForTest(Ptr menu, int tab) {
    reinterpret_cast<void(__thiscall *)(Ptr, int, Ptr)>(0x780140)(menu, 24 + tab, nullptr);
}
void qa(int event) {
    static int phase{};
    static DWORD until = GetTickCount() + 12000;
    static unsigned savedOrder{};
    static TileList allAid, medicine;
    static bool layoutOK = true;
    if (LONG(GetTickCount() - until) < 0)
        return;
    if (!phase) {
        if (!player())
            return;
        int a = grant("15169", 3), b = grant("140AA7", 12), c = grant("31944", 5);
        char line[120];
        std::snprintf(line, sizeof line, "QA quantities stim=%d case=%d scrap=%d", a, b, c);
        log(line);
        log("QA items added");
        phase = 1;
        return;
    }
    if (phase == 1) {
        if (!recency[0x15169] || !recency[0x31944]) {
            char line[140];
            std::snprintf(line, sizeof line, "QA FAIL acquisition history seq=%u event=%d stim=%u scrap=%u",
                          sequence, exactEvents, recency[0x15169], recency[0x31944]);
            log(line);
            phase = 99;
            return;
        }
        grant("15169", 1);
        if (!checkWrist(player())) {
            log("QA FAIL wrist");
            phase = 99;
            return;
        }
        log("QA waiting for PauseBoy");
        phase = 2;
        return;
    }
    if (phase == 2 && event) {
        if (recency[0x15169] <= recency[0x31944]) {
            log("QA FAIL repeat pickup");
            phase = 99;
            return;
        }
        log("QA PauseBoy open");
        call(scripts->compile(
            "begin Function {}\n ClickMenuButton \"InventoryMenu/GLOW_BRANCH/TTWVRSort/Order\" 1\nend"));
        phase = 3;
        return;
    }
    if (phase == 3 && event == 3) {
        log("QA PauseBoy order clicked");
        phase = 4;
        return;
    }
    if (phase == 4 && event) {
        auto menu = read<Ptr>((void *)0x11d9ea4);
        Ptr list = menu + 0xb8;
        int n = 0;
        for (Ptr p = list + 4; p; p = read<Ptr>(p, 4)) {
            Ptr li = read<Ptr>(p), entry = read<Ptr>(li, 4);
            if (entry && !read<unsigned char>(li, 8))
                ++n;
        }
        char line[120];
        std::snprintf(line, sizeof line, "QA PauseBoy visible=%d order=%d", n, choices.order);
        log(line);
        Ptr selected = read<Ptr>(list, 0x10), action = read<Ptr>((void *)0x11d9ea8);
        bool matched = false;
        for (Ptr node = list + 4; node; node = read<Ptr>(node, 4)) {
            Ptr row = read<Ptr>(node);
            if (row && !read<unsigned char>(row, 8) && read<Ptr>(row) == selected &&
                read<Ptr>(row, 4) == action && action)
                matched = true;
        }
        if (!n || choices.order != 1 || !matched) {
            log("QA FAIL PauseBoy selection");
            phase = 99;
            return;
        }
        log("QA PauseBoy highlighted row matches native action target");
        phase = 8;
        return;
    }
    if (phase >= 8 && phase <= 20 && event == 1) {
        Ptr menu = read<Ptr>((void *)0x11d9ea4);
        TileList rows;
        switch (phase++) {
        case 8:
            layoutOK &= observeLayout(menu, "sorted", rows);
            pauseTabForTest(menu, 2);
            break;
        case 9:
            layoutOK &= observeLayout(menu, "Aid all", allAid) && !allAid.empty();
            clickSorting(false);
            break;
        case 10:
            layoutOK &= choices.aid == 1 && observeLayout(menu, "Medicine", medicine) && !medicine.empty() &&
                        medicine.size() < allAid.size();
            pauseTabForTest(menu, 3);
            break;
        case 11:
            layoutOK &= observeLayout(menu, "Misc", rows);
            pauseTabForTest(menu, 2);
            break;
        case 12:
            layoutOK &= observeLayout(menu, "Medicine revisited", rows) && rows == medicine;
            clickSorting(false);
            break;
        case 13:
        case 14:
        case 15:
            layoutOK &=
                choices.aid == phase - 12 && observeLayout(menu, sorting::filterName(2, choices.aid), rows);
            clickSorting(false);
            break;
        case 16:
            layoutOK &= choices.aid == 0 && observeLayout(menu, "Aid all restored", rows) && rows == allAid;
            clickSorting(true);
            break;
        case 17:
        case 18:
        case 19:
            layoutOK &= choices.order == (phase - 16) % 4 &&
                        observeLayout(menu, sorting::orderName(choices.order), rows) &&
                        rows.size() == allAid.size();
            if (phase < 20)
                clickSorting(true);
            break;
        case 20:
            if (!layoutOK) {
                log("QA FAIL row identity or layout");
                phase = 99;
                break;
            }
            savedOrder = recency[0x15169];
            phase = 5;
            log("QA waiting for save");
            break;
        }
        return;
    }
    if (phase == 5 && !event && GetFileAttributesA("Data\\SortingQASaved.flag") != INVALID_FILE_ATTRIBUTES) {
        grant("31944", 1);
        phase = 6;
        return;
    }
    if (phase == 6 && recency[0x31944] > savedOrder) {
        phase = 7;
        log("QA waiting for reload");
        return;
    }
    if (phase == 7 && recency[0x15169] == savedOrder && recency[0x31944] < savedOrder) {
        log("QA PASS save-specific acquisition order restored");
        phase = 99;
    }
}
