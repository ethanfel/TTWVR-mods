// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <map>
#include <sstream>
#include <string>

struct Area {
    std::string id, name, group;
    bool interior = true;
    int x = 0, y = 0;
};
struct Entry { Area area; bool enabled; int gain = 0; };
using Map = std::map<std::string, Entry>;
struct Decision { bool enabled; const char* reason; int gain = 0; };

inline Decision choose(const Map& choices, const Area& here, bool fallback) {
    auto exact = choices.find(here.id);
    if (exact != choices.end() && (!exact->second.enabled || exact->second.gain))
        return {exact->second.enabled, "exact", exact->second.gain};
    int consensus = -1, gain = 0;
    bool rtConflict = false, gainConflict = false;
    for (const auto& pair : choices) {
        const auto& row = pair.second;
        if (here.group.empty() || here.interior != row.area.interior || here.group != row.area.group) continue;
        if (!here.interior && (std::abs(static_cast<long long>(here.x) - row.area.x) > 1 ||
                               std::abs(static_cast<long long>(here.y) - row.area.y) > 1)) continue;
        if (consensus >= 0 && consensus != row.enabled) rtConflict = true;
        consensus = row.enabled;
        if (row.enabled && row.gain) {
            if (gain && gain != row.gain) gainConflict = true;
            gain = row.gain;
        }
    }
    if (rtConflict || gainConflict) gain = 0;
    if (exact != choices.end()) return {exact->second.enabled, "exact", gain};
    if (rtConflict) return {fallback, "conflict/default"};
    return consensus < 0 ? Decision{fallback, "default"} : Decision{consensus == 1, "similar", gain};
}

inline constexpr char mapHeader[] = "area_id\tname\ttype\tlighting_group_or_world\tx\ty\tRT";
inline std::string clean(std::string text) {
    for (char& ch : text) if (static_cast<unsigned char>(ch) < 32) ch = ' ';
    return text;
}
inline std::string encode(const Map& rows) {
    std::ostringstream stream;
    const bool withGain = std::any_of(rows.begin(),rows.end(),[](const auto& pair) { return pair.second.gain != 0; });
    stream << mapHeader << (withGain ? "\tgain_percent" : "") << '\n';
    for (const auto& kv : rows) {
        const auto& row = kv.second; const auto& a = row.area;
        stream << clean(a.id) << '\t' << clean(a.name) << '\t' << (a.interior ? "interior" : "exterior") << '\t'
               << clean(a.group) << '\t' << a.x << '\t' << a.y << '\t' << (row.enabled ? "On" : "Off");
        if (withGain) stream << '\t' << (row.gain ? std::to_string(row.gain) : "-");
        stream << '\n';
    }
    return stream.str();
}
inline bool number(const std::string& field, int& value) {
    const char* end = field.data() + field.size();
    auto result = std::from_chars(field.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end;
}
inline bool decode(const std::string& data, Map& result) {
    std::istringstream stream(data);
    std::string line;
    auto read = [&]() {
        if (!std::getline(stream, line)) return false;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    };
    if (!read()) return false;
    const bool withGain = line == std::string(mapHeader) + "\tgain_percent";
    if (!withGain && line != mapHeader) return false;
    Map parsed;
    while (read()) {
        if (line.empty()) continue;
        std::istringstream in(line);
        std::string f[7];
        for (auto& field : f) if (!std::getline(in, field, '\t')) return false;
        int gain = 0;
        if (withGain) {
            std::string field;
            if (!std::getline(in,field,'\t') || (field != "-" &&
                (!number(field,gain) || gain < 5 || gain > 150 || gain % 5))) return false;
        }
        if (!in.eof() || f[0].empty() || (f[2] != "interior" && f[2] != "exterior") ||
            (f[6] != "On" && f[6] != "Off")) return false;
        Area a{f[0], f[1], f[3], f[2] == "interior"};
        if (!number(f[4], a.x) || !number(f[5], a.y)) return false;
        parsed[a.id] = {a, f[6] == "On", gain};
    }
    result.swap(parsed);
    return true;
}
