// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Reach.h"
#include <sstream>
#include <string>
namespace reach {
constexpr int profileRoutes=3;
inline bool readPoint(std::istream& in,Point& p) {
    return bool(in>>p.x>>p.y>>p.z) && std::isfinite(length(p));
}
// A single mislabeled crossing can win on path shape even when the other
// two routes end on the opposite side. Keep every recording for repair.
inline void checkChestLabels(std::vector<Example>& examples) {
    constexpr int leftChest=3, rightChest=4;
    for (auto& sample:examples) {
        sample.conflictsWithOtherChest=false;
        if (sample.slot!=leftChest && sample.slot!=rightChest) continue;
        const Example *own[2]{};
        unsigned ownCount=0, oppositeNear=0;
        for (const auto& other:examples) {
            if (other.hand!=sample.hand || (other.slot!=leftChest && other.slot!=rightChest)) continue;
            if (other.slot!=sample.slot) {
                if (length(sample.stroke.end-other.stroke.end)<.075f) ++oppositeNear;
            } else if (other.route!=sample.route && ownCount<2) own[ownCount++]=&other;
        }
        if (ownCount==2 && oppositeNear>=2 &&
            length(own[0]->stroke.end-own[1]->stroke.end)<.12f &&
            length(sample.stroke.end-own[0]->stroke.end)>.15f &&
            length(sample.stroke.end-own[1]->stroke.end)>.15f)
            sample.conflictsWithOtherChest=true;
    }
}
inline std::vector<Example> readProfile(std::istream& in) {
    std::string line;
    std::array<std::array<std::array<bool,profileRoutes>,slots>,2> found{};
    std::vector<Example> loaded;
    while (std::getline(in,line)) {
        std::istringstream row(line);
        Example e{}; size_t count{};
        if (!(row>>e.hand>>e.slot>>e.route) || !allowed(e.hand,e.slot) ||
            e.route<0 || e.route>=profileRoutes || found[e.hand][e.slot][e.route] ||
            !readPoint(row,e.start) || !readPoint(row,e.stroke.end) ||
            length(e.start)>2 || length(e.stroke.end)>2 || !(row>>count) || !count || count>maxSteps) return {};
        e.stroke.offsets.resize(count);
        for (size_t i=0;i<count;++i)
            if (!readPoint(row,e.stroke.offsets[i]) || length(e.stroke.offsets[i])>.05f*float(i+1)+.001f) return {};
        row>>std::ws;
        if (!row.eof()) return {};
        found[e.hand][e.slot][e.route]=true;
        loaded.push_back(std::move(e));
    }
    if (!in.eof()) return {};
    for (int h=0;h<2;++h) for (int s=0;s<slots;++s)
        if (allowed(h,s) && !std::all_of(found[h][s].begin(),found[h][s].end(),[](bool v){return v;})) return {};
    checkChestLabels(loaded);
    return loaded;
}
}
