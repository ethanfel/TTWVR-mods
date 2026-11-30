// Invoked only by the isolated game fixture, with real inventory entries.
bool checkWrist(Ptr pc) {
    auto caller = [](int rva) {
        Ptr site = host + rva;
        return reinterpret_cast<Builder>(site + 5 + read<int>(site, 1));
    };
    bool ok = true;
    auto destroy = reinterpret_cast<void(__thiscall *)(Rows *)>(host + layout->destroyRows);
    using Stack = std::pair<Ptr, Ptr>;
    std::vector<Stack> allAid, medicine;
    for (auto [tab, filter] : {std::pair{2, 0}, std::pair{2, 1}, std::pair{3, 1}, std::pair{3, 2},
                               std::pair{2, 1}, std::pair{2, 0}}) {
        std::vector<Stack> observed;
        reinterpret_cast<Tab>(host + layout->category)(tab);
        choices.aid = tab == 2 ? filter : 0;
        choices.misc = tab == 3 ? filter : 0;
        choices.order = sorting::StackWeight;
        Rows a{}, b{};
        caller(layout->collectCalls[0])(pc, nullptr, &a);
        caller(layout->collectCalls[1])(pc, nullptr, &b);
        int size = a.begin ? int(a.end - a.begin) : 0;
        ok &= size > 0 && b.begin && b.end - b.begin == size;
        for (int i = 0; i < size && b.begin && i < b.end - b.begin; ++i) {
            ok &= a.begin[i].name[0] != '\0';
            observed.emplace_back(a.begin[i].entry, a.begin[i].extra);
            ok &= a.begin[i].form == b.begin[i].form && a.begin[i].extra == b.begin[i].extra &&
                  a.begin[i].entry == b.begin[i].entry && keep(a.begin[i].form, tab);
            if (i)
                ok &= score(a.begin[i - 1].form, a.begin[i - 1].count) >=
                      score(a.begin[i].form, a.begin[i].count);
        }
        if (tab == 2) {
            auto &expected = filter ? medicine : allAid;
            if (expected.empty())
                expected = observed;
            else
                ok &= observed == expected;
        }
        char line[180];
        std::snprintf(line, sizeof line, "QA WristBoy tab=%d filter=%d rows=%d first=%s equal=%d", tab,
                      filter, size, size ? a.begin[0].name : "empty", ok);
        log(line);
        destroy(&a);
        destroy(&b);
    }
    choices = {};
    auto tabSite = host + layout->categoryCall;
    auto step = reinterpret_cast<Tab>(tabSite + 5 + read<int>(tabSite, 1));
    reinterpret_cast<Tab>(host + layout->category)(sorting::Aid);
    gripTime = GetTickCount();
    step(3);
    gripTime = GetTickCount();
    step(1);
    ok &= choices.order == sorting::ItemWeight && choices.aid == 1 && wristTab() == sorting::Aid;
    gripTime = 0;
    step(3);
    ok &= wristTab() == sorting::Misc;
    choices = {};
    std::vector<unsigned> pixels(512 * 384, 0xff000000);
    const float green[3]{0, 1, 0};
    drawLegend(pixels.data(), 512, 384, green, 1.f, sorting::Aid, choices);
    size_t written = std::count_if(pixels.begin(), pixels.end(), [](unsigned p) { return p != 0xff000000; });
    ok &= written > 100;
    log(ok ? "QA WristBoy grip navigation and controls legend passed"
           : "QA FAIL WristBoy navigation or legend");
    return ok;
}
