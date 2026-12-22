#pragma once
#include <windows.h>

namespace wrist {
struct MenuCall {
    BYTE* site = nullptr;
    BYTE* target = nullptr;
};
struct MenuLayout {
    MenuCall draw, step, input, section, redraw;
    const int* page = nullptr;
    const int* category = nullptr;
    // TTWVR 1.3.4 folds two of these functions into their callers. The DATA
    // category wrap is then a few instructions, and the screen timer a stored time.
    BYTE* wrap = nullptr;
    long long* lastRedraw = nullptr;
    bool inlined() const { return wrap != nullptr; }
};
// cdq; mov ecx,5; idiv ecx
constexpr unsigned wrapSize = 8;
bool findMenuLayout(HMODULE module, MenuLayout& layout);
}
