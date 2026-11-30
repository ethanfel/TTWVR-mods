// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include "Sorting.h"

namespace pip {
using Ptr = unsigned char *;
template <class T> T read(const void *p, unsigned offset = 0) {
    T result{};
    if (p)
        std::memcpy(&result, static_cast<const unsigned char *>(p) + offset, sizeof result);
    return result;
}
extern Ptr host;
extern sorting::Catalog catalog;
extern sorting::Choices choices;
extern std::mutex stateLock;
extern std::unordered_map<unsigned, unsigned> recency;
extern bool active;
void log(const char *);
void change(int tab, bool order);
bool keep(Ptr form, int tab);
double score(Ptr form, int count);
bool installMenus();
void drawLegend(unsigned *, int, int, const float *, float, int, sorting::Choices);
#ifdef SORTING_GAME_TEST
bool checkWrist(Ptr);
#endif
void refreshPause();
void clearGrip();
} // namespace pip
