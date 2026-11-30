// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_set>

namespace sorting {
enum Order { Name, ItemWeight, StackWeight, Recent };
constexpr int Aid = 2, Misc = 3;
inline const char *orderName(int order) {
    static constexpr const char *names[]{"Name", "Heaviest item", "Heaviest stack", "Recently acquired"};
    return names[order];
}
inline const char *filterName(int tab, int filter) {
    static constexpr const char *aid[]{"All", "Medicine", "Chems", "Food & drink", "Other"};
    static constexpr const char *misc[]{"All", "Cases & hulls", "Crafting components", "Other"};
    return tab == Aid ? aid[filter] : tab == Misc ? misc[filter] : "All";
}
struct Choices {
    int order{}, aid{}, misc{};
    int filter(int tab) const { return tab == Aid ? aid : tab == Misc ? misc : 0; }
    void cycle(int tab, bool changeOrder) {
        if (changeOrder)
            order = (order + 1) % 4;
        else if (tab == Aid)
            aid = (aid + 1) % 5;
        else if (tab == Misc)
            misc = (misc + 1) % 4;
    }
};
struct Catalog {
    std::unordered_set<unsigned> cases, components, magazines;
    int group(int tab, unsigned id, int type, int equip, int flags) const {
        if (tab == Misc)
            return cases.count(id) ? 1 : components.count(id) ? 2 : 3;
        if (tab != Aid)
            return 0;
        if (type == 0x1d)
            return 3;
        if (type != 0x2f || magazines.count(id))
            return 4;
        if (equip == 11 || (flags & 4))
            return 1;
        if ((flags & 2) || equip == 12 || equip == 13)
            return 3;
        return equip == 10 ? 2 : 4;
    }
};
inline double rank(int order, float unit, int count, unsigned recent) {
    if (order == Recent)
        return recent;
    double weight = std::isfinite(unit) && unit > 0 ? unit : 0;
    return order == ItemWeight ? weight : order == StackWeight ? weight * std::max(count, 0) : 0;
}
} // namespace sorting
