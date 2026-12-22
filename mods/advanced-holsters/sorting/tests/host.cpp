// SPDX-License-Identifier: GPL-3.0-only
// Windows-only fixture. Map the real host in a disposable process and check
// every WristBoy site plus the replaced category step. Fallout is not started.
#include "../Menus.cpp"
#include <cstdio>

namespace pip {
Ptr host{};
sorting::Catalog catalog;
sorting::Choices choices;
std::mutex stateLock;
std::unordered_map<unsigned, unsigned> recency;
bool active{}, tradeEnabled{};
int changes{};
void log(const char *) {}
void change(int, bool, bool) { ++changes; }
bool keep(Ptr, int) { return true; }
double score(Ptr, int) { return 0; }
void drawLegend(unsigned *, int, int, const float *, float, int, sorting::Choices) {}
Ptr __fastcall recipeInventory(Ptr, void *, Ptr, int) { return nullptr; }
void storageConfirm() {}

int check(const char *path) {
    host = reinterpret_cast<Ptr>(LoadLibraryExA(path, nullptr, DONT_RESOLVE_DLL_REFERENCES));
    if (!host) return 1;
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(host + read<unsigned>(host, 0x3c));
    for (const auto &row : layouts)
        if (row.timestamp == nt->FileHeader.TimeDateStamp && row.imageSize == nt->OptionalHeader.SizeOfImage)
            layout = &row;
    if (!layout || !knownTabStep()) return 2;
    auto calls = [](unsigned site, unsigned target) {
        return host[site] == 0xe8 && host + site + 5 + read<int>(host, site + 1) == host + target;
    };
    for (auto site : layout->collectCalls) if (!calls(site, layout->collect)) return 3;
    for (auto site : layout->paintCalls) if (!calls(site, layout->paint)) return 4;
    if (layout->category) {
        if (!calls(layout->categoryCall, layout->category)) return 5;
    } else {
        if (!replaceTabStep()) return 6;
        auto run = [](int current, int direction) {
            *reinterpret_cast<int *>(host + layout->tab) = current;
            int next = current + direction + 5, unused;
            // The site is followed by nops; call the replacement it now targets.
            Ptr site = host + layout->categoryCall;
            Ptr target = site + 5 + read<int>(site, 1);
            __asm__ volatile("call *%2" : "=a"(unused), "=d"(next) : "r"(target), "0"(next) : "ecx", "memory", "cc");
            return next;
        };
        for (int tab = 0; tab < 5; ++tab)
            if (run(tab, 1) != (tab + 1) % 5 || run(tab, -1) != (tab + 4) % 5) return 7;
        gripTime = 0;
        if (changes) return 8;
    }
    if (!attachPoll<0>(layout->xrTable) || !attachPoll<1>(layout->vrTable)) return 9;
    std::puts("PASS WristBoy list, drawing, category and controller sites");
    return 0;
}
} // namespace pip
int main(int argc, char **argv) {
    int result = argc == 2 ? pip::check(argv[1]) : 1;
    if (result) std::printf("FAIL step %d\n", result);
    return result;
}
