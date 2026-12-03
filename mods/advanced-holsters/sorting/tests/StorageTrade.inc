// Isolated in-game fixture. No test code or spawned references ship in the release.
Ptr childNamed(Ptr parent, const std::string &name) {
    for (Ptr node = read<Ptr>(parent, 4); node; node = read<Ptr>(node)) {
        auto tile = read<Ptr>(node, 8);
        const char *tileName = read<const char *>(tile, 0x20);
        if (tileName && name == tileName) return tile;
    }
    return nullptr;
}

bool tradeLayoutQA(bool vendor) {
    Ptr menu = read<Ptr>(vendor ? (void *)0x11d8fa4 : (void *)0x11d93f8);
    Ptr branch = childNamed(read<Ptr>(menu, 4), "NOGLOW_BRANCH");
    Ptr bar = childNamed(branch, "TTWVRTrade");
    if (!bar) return false;
    float x = layoutTrait(bar, 0xfa1), y = layoutTrait(bar, 0xfa2);
    float right = x, bottom = y;
    bool buttons = true;
    int buttonCount = 0;
    for (auto name : {"Left", "Order", "Right"}) {
        Ptr button = childNamed(bar, name), label = childNamed(button, "button_text");
        if (!button || !label) return false;
        if (layoutTrait(button, 0xfa3) == 0) continue;
        ++buttonCount;
        float start = x + layoutTrait(button, 0xfa1);
        float width = layoutTrait(button, 0xfb1), height = layoutTrait(button, 0xfb0);
        float inkWidth = layoutTrait(label, 0xfb1), inkHeight = layoutTrait(label, 0xfb0);
        float inset = layoutTrait(label, 0xfa1);
        buttons &= start >= right && inset >= 0 && inkWidth > 0 && inkWidth <= width + 1 &&
                   inkHeight > 0 && inkHeight <= height && width - inkWidth <= 17;
        right = start + width;
        bottom = std::max(bottom, y + height);
    }
    auto bracket = childNamed(branch, vendor ? "BM_BottomBracket" : "CM_BottomBracket");
    if (!bracket) return false;
    float footer = layoutTrait(bracket, 0xfa2) + layoutTrait(bracket, 0xfb0);
    float actionsBottom = 0;
    auto actions = childNamed(branch, vendor ? "BM_ButtonRect" : "CM_ButtonRect");
    for (Ptr node = read<Ptr>(actions, 4); node; node = read<Ptr>(node)) {
        Ptr action = read<Ptr>(node, 8);
        actionsBottom = std::max(actionsBottom, layoutTrait(actions, 0xfa2) + layoutTrait(action, 0xfa2) + layoutTrait(action, 0xfb0));
    }
    int painted = 0, hiddenPainted = 0, overlaps = 0;
    for (int side : {0, 1}) {
        std::string prefix = std::string(vendor ? "BM_" : "CM_") + (side ? "Container" : "Items");
        if (!childNamed(branch, prefix + "Rect")) return false;
        std::vector<std::pair<float, float>> rows;
        Ptr list = menu + (vendor ? 0xa8 : 0x98) + side * 0x30;
        for (Ptr n = list + 4; n; n = read<Ptr>(n, 4)) {
            Ptr row = read<Ptr>(n), tile = read<Ptr>(row);
            if (!tile || layoutTrait(tile, 0xfa3) <= 0) continue;
            if (row[8]) ++hiddenPainted;
            float top = layoutTrait(tile, 0xfa2);
            rows.emplace_back(top, top + layoutTrait(tile, 0xfb0));
        }
        std::sort(rows.begin(), rows.end());
        for (size_t i = 1; i < rows.size(); ++i)
            if (rows[i].first < rows[i - 1].second - 1.f) ++overlaps;
        painted += int(rows.size());
    }
    char msg[220];
    std::snprintf(msg, sizeof msg, "QA %s toolbar y=%.1f..%.1f footer=%.1f label_fit=%d painted=%d hidden_painted=%d row_overlaps=%d",
                  vendor ? "vendor" : "chest", y, bottom, footer, buttons, painted, hiddenPainted, overlaps);
    log(msg);
    return y >= footer && y > actionsBottom && bottom <= 960 && buttons && buttonCount == 3 && painted > 0 && !hiddenPainted && !overlaps;
}

// Drive the same list selection and hover callbacks used by Fallout's trade screens.
Ptr highlightTradeItem(Ptr menu, bool vendor, bool right, Ptr item = nullptr) {
    Ptr list = menu + (vendor ? 0xa8 : 0x98) + (right ? 0x30 : 0);
    using Hover = void(__thiscall *)(Ptr, int, Ptr);
    auto hover = read<Hover>(read<Ptr>(menu), 0x10);
    for (Ptr node = list + 4; node; node = read<Ptr>(node, 4)) {
        Ptr row = read<Ptr>(node), entry = read<Ptr>(row, 4), form = read<Ptr>(entry, 8);
        if (!form || row[8] || (item ? form != item : (form[4] != 0x1f || read<int>(entry, 4) != 1)))
            continue;
        Ptr tile = read<Ptr>(row);
        hover(menu, (vendor ? 0 : 21) + int(right), nullptr);
        read<bool(__thiscall *)(Ptr, Ptr)>(read<Ptr>(list))(list, tile);
        hover(menu, vendor ? 23 : 20, tile);
        return form;
    }
    return nullptr;
}

bool tradeTargets(Ptr menu, bool vendor, bool right, Ptr form) {
    Ptr list = menu + (vendor ? 0xa8 : 0x98) + (right ? 0x30 : 0);
    if (list != read<Ptr>(menu, vendor ? 0x108 : 0xf8)) return false;
    Ptr action = read<Ptr>(vendor ? (void *)0x11d8fa8 : (void *)0x11d93fc);
    Ptr selected = read<Ptr>(list, 0x10);
    if (!form) return !selected && !action;
    for (Ptr node = list + 4; node; node = read<Ptr>(node, 4)) {
        Ptr row = read<Ptr>(node);
        if (row && !row[8] && selected && read<Ptr>(row) == selected)
            return action && action == read<Ptr>(row, 4) && read<Ptr>(action, 8) == form;
    }
    return false;
}
void activateTradeItem(Ptr menu, bool vendor, bool right) {
    Ptr list = menu + (vendor ? 0xa8 : 0x98) + (right ? 0x30 : 0);
    read<void(__thiscall *)(Ptr, int, Ptr)>(read<Ptr>(menu), 0xc)(menu, vendor ? 23 : 20, read<Ptr>(list, 0x10));
}

bool storageTradeQA(int event) {
    static bool geometryOK = true;
    static Ptr water{}, sale{};
    static int waterBefore{};
    static float offer{};
    static DWORD due = GetTickCount() + 10000;
    static int phase{};
    static Ptr chest{}, recipe{}, sample{}, resultItem{};
    static int cost{}, resultCount{}, carried{}, initialOutput{};
    if (LONG(GetTickCount() - due) < 0 || phase == 99)
        return true;
    due = GetTickCount() + 600;
    auto run = [](const char *body) {
        auto script = scripts->compile((std::string("begin Function {}\n") + body + "\nend").c_str());
        return call(script);
    };
    auto fail = [&](const char *why) {
        log(why);
        phase = 99;
    };
    auto lookup = [](unsigned id) -> Ptr {
        Ptr map = read<Ptr>((void *)0x11c54c0);
        unsigned size = read<unsigned>(map, 4);
        for (Ptr n = read<Ptr>(read<Ptr>(map, 8), 4 * (id % size)); n; n = read<Ptr>(n))
            if (read<unsigned>(n, 4) == id)
                return read<Ptr>(n, 8);
        return nullptr;
    };
    auto count = [](Ptr ref, Ptr item) {
        return reinterpret_cast<int(__thiscall *)(Ptr, Ptr)>(0x575610)(ref, item);
    };
    auto add = [](Ptr ref, Ptr item, int n) {
        read<void(__thiscall *)(Ptr, Ptr, Ptr, int)>(read<Ptr>(ref), 0x190)(ref, item, nullptr, n);
    };
    auto pc = player();
    Ptr menu = read<Ptr>((void *)0x11d8e90);
    if (phase == 0) {
        run("Console \"coc MegatonPlayerHouse\"");
        ++phase;
        due += 1200;
        return true;
    }
    if (phase == 1) {
        if (read<unsigned>(read<Ptr>(pc, 0x40), 12) != 0x151e3)
            return true;
        grant("151E4", 1);
        run("player.SetAV Repair 100");
        auto spawn = scripts->compile("ref box\nbegin Function {}\n let box := player.PlaceAtMe "
                                      "MetalBox01Empty 1\n SetFunctionValue box\nend");
        Result ref{};
        if (!spawn || !scripts->call(spawn, nullptr, nullptr, &ref, 0) || ref.type != 2) {
            fail("QA FAIL spawn storage");
            return true;
        }
        chest = read<Ptr>(&ref);
        recipe = lookup(0x140a67);
        Ptr out = read<Ptr>(recipe, 0x44);
        resultItem = read<Ptr>(out, 4);
        resultCount = read<int>(out);
        for (Ptr n = recipe + 0x3c; n; n = read<Ptr>(n, 4)) {
            Ptr input = read<Ptr>(n), item = read<Ptr>(input, 4);
            if (!item)
                continue;
            int quantity = read<int>(input);
            add(chest, item, quantity * 3);
            if (!sample && count(pc, item) < quantity) {
                sample = item;
                cost = quantity;
            }
            if (item != sample)
                add(pc, item, quantity * 2);
        }
        if (!sample || !resultItem) {
            fail("QA FAIL recipe fixture requires missing component");
            return true;
        }
        for (auto refobj : {pc, chest}) {
            add(refobj, lookup(0x15169), 1);
            add(refobj, lookup(0x151a3), 1);
        }
        add(pc, lookup(0x151a4), 1);
        add(pc, sample, 1);
        carried = count(pc, sample);
        initialOutput = count(pc, resultItem);
        log("QA fixture home and recipe ready");
        ++phase;
        return true;
    }
    if (phase == 2) {
        auto open = scripts->compile("ref box\nbegin Function {box}\n box.Activate player\nend");
        call(open, chest);
        ++phase;
        return true;
    }
    if (phase == 3 && event == 1008) {
        if (!run("SetFunctionValue (IsComponentLoaded \"ContainerMenu/NOGLOW_BRANCH/TTWVRTrade/Order\")"))
            return true;
        water = lookup(0x151a3);
        Ptr trade = read<Ptr>((void *)0x11d93f8);
        if (!highlightTradeItem(trade, false, true, water) || !tradeTargets(trade, false, true, water)) {
            fail("QA FAIL initial chest selection");
            return true;
        }
        waterBefore = count(pc, water);
        // Point at the footer with a stock list item still highlighted, then
        // send an ordinary confirm through Fallout's interface manager.
        Ptr ui = read<Ptr>((void *)0x11d8a80);
        Ptr bar = childNamed(childNamed(read<Ptr>(trade, 4), "NOGLOW_BRANCH"), "TTWVRTrade");
        Ptr sort = childNamed(bar, "Order"), prior = read<Ptr>(ui, 0xcc);
        *reinterpret_cast<Ptr *>(ui + 0xcc) = sort;
        reinterpret_cast<void(__thiscall *)(Ptr, int)>(0x70f6e0)(ui, 9);
        *reinterpret_cast<Ptr *>(ui + 0xcc) = prior;
        ++phase;
        return true;
    }
    if (phase == 4) {
        if (choices.order != 1) {
            fail("QA FAIL container click");
            return true;
        }
        log("QA container order clicked");
        Ptr trade = read<Ptr>((void *)0x11d93f8);
        if (!tradeTargets(trade, false, true, water) || count(pc, water) != waterBefore || count(chest, water) != 1) {
            fail("QA FAIL sorting moved chest selection or transferred stock");
            return true;
        }
        activateTradeItem(trade, false, true);
        if (count(pc, water) != waterBefore + 1 || count(chest, water) != 0) {
            fail("QA FAIL native Take did not transfer exactly the highlighted item");
            return true;
        }
        log("QA chest sort followed by native Take transferred exactly one water");
        // Recreate the Windows crash state. Dirty Water is clicked on the
        // player side while the action entry belongs to a different pane.
        Ptr dirty = lookup(0x151a4);
        int playerDirty = count(pc, dirty), chestDirty = count(chest, dirty);
        if (!highlightTradeItem(trade, false, false, dirty)) { fail("QA FAIL no Dirty Water"); return true; }
        Ptr leftTile = read<Ptr>(trade + 0x98, 0x10);
        *reinterpret_cast<Ptr *>(trade + 0xf8) = trade + 0xc8;
        read<void(__thiscall *)(Ptr, int, Ptr)>(read<Ptr>(trade), 0xc)(trade, 20, leftTile);
        if (count(pc, dirty) != playerDirty - 1 || count(chest, dirty) != chestDirty + 1) {
            fail("QA FAIL mismatched Dirty Water click"); return true;
        }
        log("QA locker: mismatched Dirty Water click transferred one from player");
        add(chest, water, 1);
        *reinterpret_cast<unsigned *>(trade + 0x8c) = 3;
        *reinterpret_cast<unsigned *>(trade + 0x90) = 3;
        reinterpret_cast<void(__thiscall *)(Ptr, Ptr)>(0x75c280)(trade, nullptr);
        phase = 40;
        return true;
    }
    if (phase == 40) {
        if (!highlightTradeItem(read<Ptr>((void *)0x11d93f8), false, true, water)) {
            fail("QA FAIL selecting water before Medicine");
            return true;
        }
        run("ClickMenuButton \"ContainerMenu/NOGLOW_BRANCH/TTWVRTrade/Right\" 1");
        phase = 41;
        return true;
    }
    if (phase == 41) {
        Ptr trade = read<Ptr>((void *)0x11d93f8);
        // Controller navigation may already have highlighted the next visible
        // medicine after the water disappeared. Its action entry must agree.
        Ptr action = read<Ptr>((void *)0x11d93fc);
        Ptr selectedForm = read<Ptr>(action, 8);
        bool ok = choices.aid == 1 && selectedForm != water && tradeTargets(trade, false, true, selectedForm);
        for (int offset : {0x98, 0xc8}) {
            bool medicine = false, waterHidden = false;
            for (Ptr n = trade + offset + 4; n; n = read<Ptr>(n, 4)) {
                Ptr row = read<Ptr>(n), entry = read<Ptr>(row, 4);
                unsigned id = read<unsigned>(read<Ptr>(entry, 8), 12);
                if (id == 0x15169)
                    medicine |= !row[8];
                if (id == 0x151a3)
                    waterHidden |= bool(row[8]);
            }
            ok &= medicine && waterHidden;
        }
        if (!ok) {
            fail("QA FAIL native chest category rows");
            return true;
        }
        geometryOK &= tradeLayoutQA(false);
        log("QA both chest panes show Stimpaks and hide water");
        Ptr filtered{};
        for (Ptr n = trade + 0xc8 + 4; n; n = read<Ptr>(n, 4)) {
            Ptr row = read<Ptr>(n);
            if (read<Ptr>(read<Ptr>(row, 4), 8) == water) filtered = read<Ptr>(row);
        }
        if (!filtered) { fail("QA FAIL missing filtered row"); return true; }
        read<void(__thiscall *)(Ptr, int, Ptr)>(read<Ptr>(trade), 0xc)(trade, 20, filtered);
        if (count(chest, water) != 1) { fail("QA FAIL filtered row transferred"); return true; }
        run("ClickMenuButton \"ContainerMenu/NOGLOW_BRANCH/TTWVRTrade/Right\" 1");
        // Fallout can change category before the queued toolbar click is polled.
        *reinterpret_cast<unsigned *>(trade + 0x90) = 4;
        phase = 42;
        return true;
    }
    if (phase == 42) {
        if (choices.aid != 1 || choices.misc != 0) {
            fail("QA FAIL stale filter changed another category");
            return true;
        }
        run("CloseActiveMenu");
        phase = 5;
        return true;
    }
    if (phase == 5) {
        run("player.ShowRecipeMenu WorkbenchRecipes");
        ++phase;
        return true;
    }
    if (phase == 6 && menu) {
        Ptr native = recipeInventory(pc, nullptr, sample, 0);
        int shown = read<int>(native, 4);
        describeStorage(chest, sample);
        if (native)
            reinterpret_cast<void(__thiscall *)(Ptr, int)>(0x4459e0)(native, 1);
        char msg[170];
        std::snprintf(msg, sizeof msg,
                      "QA home preview=%d player=%d chest=%d category=%x sourcePlayer=%d render=%d usable=%d",
                      shown, carried, count(chest, sample), read<unsigned>(read<Ptr>(menu, 0x64), 12),
                      read<Ptr>(menu, 0x60) == pc, read<Ptr>(read<Ptr>(chest, 0x64), 0x14) != nullptr,
                      usableStorage(chest));
        log(msg);
        if (shown != carried + cost * 3 || count(pc, sample) != carried) {
            fail("QA FAIL home preview");
            return true;
        }
        Ptr list = menu + 0x6c, tile{};
        for (Ptr n = list + 4; n; n = read<Ptr>(n, 4)) {
            Ptr row = read<Ptr>(n);
            if (read<Ptr>(row, 4) == recipe)
                tile = read<Ptr>(row);
        }
        if (!tile) {
            fail("QA FAIL cannot find recipe tile");
            return true;
        }
        read<bool(__thiscall *)(Ptr, Ptr)>(read<Ptr>(list))(list, tile);
        *reinterpret_cast<Ptr *>(menu + 0x9c) = list;
        *reinterpret_cast<Ptr *>(0x11d8e94) = recipe;
        auto quantity = reinterpret_cast<void(__cdecl *)(int)>(0x7284f0);
        quantity(0);
        if (count(chest, sample) != cost * 3 || count(pc, resultItem) != initialOutput) {
            fail("QA FAIL cancelled craft");
            return true;
        }
        auto lock = scripts->compile("ref box\nbegin Function {box}\n box.Lock 25\nend");
        call(lock, chest);
        quantity(2);
        if (count(chest, sample) != cost * 3 || count(pc, resultItem) != initialOutput) {
            fail("QA FAIL locked chest consumed or free output");
            return true;
        }
        auto unlock = scripts->compile("ref box\nbegin Function {box}\n box.Unlock\nend");
        call(unlock, chest);
        quantity(2);
        if (count(chest, sample) != cost + carried || count(pc, sample) != 0 ||
            count(pc, resultItem) != initialOutput + resultCount * 2) {
            fail("QA FAIL confirmed recipe quantities");
            return true;
        }
        log("QA home preview, cancel, locked chest and two-batch craft passed");
        run("CloseActiveMenu");
        ++phase;
        return true;
    }
    if (phase == 7) {
        run("CliffBriscoeREF.ShowBarterMenu 0");
        ++phase;
        return true;
    }
    if (phase == 8 && event == 1053) {
        if (!run("SetFunctionValue (IsComponentLoaded \"BarterMenu/NOGLOW_BRANCH/TTWVRTrade/Order\")"))
            return true;
        Ptr trade = read<Ptr>((void *)0x11d8fa4);
        sale = highlightTradeItem(trade, true, false);
        if (!sale || !tradeTargets(trade, true, false, sale)) {
            fail("QA FAIL initial vendor selection");
            return true;
        }
        offer = read<float>(trade, 0x84);
        // TTWVR sometimes dispatches the selected row even with the pointer
        // over Order. The footer gets that press and the offer stays untouched.
        Ptr ui = read<Ptr>((void *)0x11d8a80);
        Ptr bar = childNamed(childNamed(read<Ptr>(trade, 4), "NOGLOW_BRANCH"), "TTWVRTrade");
        Ptr prior = read<Ptr>(ui, 0xcc);
        *reinterpret_cast<Ptr *>(ui + 0xcc) = childNamed(bar, "Order");
        activateTradeItem(trade, true, false);
        *reinterpret_cast<Ptr *>(ui + 0xcc) = prior;
        ++phase;
        return true;
    }
    if (phase == 9) {
        if (choices.order != 2)
            fail("QA FAIL vendor click");
        else {
            log("QA vendor order clicked");
            Ptr trade = read<Ptr>((void *)0x11d8fa4);
            if (!tradeTargets(trade, true, false, sale) || read<float>(trade, 0x84) != offer) {
                fail("QA FAIL sorting moved vendor selection or changed offer");
                return true;
            }
            activateTradeItem(trade, true, false);
            float newOffer = read<float>(trade, 0x84);
            if (newOffer == offer) {
                fail("QA FAIL native vendor Offer");
                return true;
            }
            offer = newOffer;
            run("ClickMenuButton \"BarterMenu/NOGLOW_BRANCH/TTWVRTrade/Order\" 1");
            phase = 89;
            return true;
        }
    }
    if (phase == 89) {
        Ptr trade = read<Ptr>((void *)0x11d8fa4);
        if (!trade || choices.order != 3 || offer != read<float>(trade, 0x84)) {
            fail("QA FAIL reordering changed pending vendor offer");
            return true;
        }
        log("QA native Offer works after sorting and the pending total survives another sort");
        *reinterpret_cast<unsigned *>(trade + 0x9c) = 4;
        *reinterpret_cast<unsigned *>(trade + 0xa0) = 4;
        choices.misc = 2;
        choices.order = sorting::Recent;
        reinterpret_cast<void(__cdecl *)(int)>(0x730690)(1);
        phase = 90;
    }
    if (phase == 90 && event == 1053) {
        phase = 91;
        return true;
    }
    if (phase == 91 && event == 1053) {
        geometryOK &= tradeLayoutQA(true);
        run("CloseActiveMenu");
        phase = 10;
        return true;
    }
    if (phase == 10 && !event) {
        run("Console \"coc MegatonMoriartysSaloon\"");
        ++phase;
        due += 1500;
    } else if (phase == 11 && (read<unsigned>(read<Ptr>(pc, 0x40), 12) & 0xffffff) == 0x3a35) {
        auto setup = scripts->compile(
            "ref box\nref part\nbegin Function {part}\n let box := player.PlaceAtMe MetalBox01Empty 1\n "
            "box.AddItem part 10 1\n SetFunctionValue (box.GetItemCount part)\nend");
        if (call(setup, sample) != 10) {
            fail("QA FAIL public chest setup");
            return true;
        }
        ++phase;
    } else if (phase == 12) {
        run("player.ShowRecipeMenu WorkbenchRecipes");
        ++phase;
    } else if (phase == 13 && menu) {
        Ptr entry = recipeInventory(pc, nullptr, sample, 0);
        int shown = read<int>(entry, 4);
        if (entry)
            reinterpret_cast<void(__thiscall *)(Ptr, int)>(0x4459e0)(entry, 1);
        if (shown != count(pc, sample))
            fail("QA FAIL public workbench borrowed from storage");
        else if (!geometryOK)
            fail("QA FAIL trade menu geometry");
        else {
            log("QA PASS home storage, public exclusion and both trade menus");
            phase = 99;
        }
    }
    return true;
}
