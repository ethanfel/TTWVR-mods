// SPDX-License-Identifier: GPL-3.0-only
#include "Runtime.h"
#include <array>
#include <cstdio>
#include <string>

namespace pip {
namespace {
constexpr int width = 496, height = 14;
struct Legend {
    std::array<unsigned char, width * height> ink{};
    int key = -1;
    bool prepare(int tab, sorting::Choices choices) {
        int current = (tab * 8 + choices.filter(tab)) * 4 + choices.order;
        if (current == key)
            return true;
        char label[150];
        if (tab == sorting::Aid || tab == sorting::Misc)
            std::snprintf(label, sizeof label, "Hold grip + tab    < Show: %s     Order: %s >",
                          sorting::filterName(tab, choices.filter(tab)), sorting::orderName(choices.order));
        else
            std::snprintf(label, sizeof label, "Hold grip + next tab    Order: %s >",
                          sorting::orderName(choices.order));
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        HDC dc = CreateCompatibleDC(nullptr);
        if (!dc)
            return false;
        void *bits{};
        auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        auto font =
            CreateFontA(-14, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, "Tahoma");
        if (bitmap && font) {
            auto priorBitmap = SelectObject(dc, bitmap), priorFont = SelectObject(dc, font);
            std::memset(bits, 0, width * height * 4);
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkMode(dc, TRANSPARENT);
            TextOutA(dc, 0, -1, label, int(std::strlen(label)));
            GdiFlush();
            for (size_t i = 0; i < ink.size(); ++i)
                ink[i] = static_cast<unsigned char *>(bits)[4 * i];
            SelectObject(dc, priorFont);
            SelectObject(dc, priorBitmap);
            key = current;
        }
        if (font)
            DeleteObject(font);
        if (bitmap)
            DeleteObject(bitmap);
        DeleteDC(dc);
        return key == current;
    }
};
} // namespace
void drawLegend(unsigned *pixels, int w, int h, const float *tint, float opacity, int tab,
                sorting::Choices choices) {
    static thread_local Legend legend;
    if (!(opacity > 0) || !legend.prepare(tab, choices))
        return;
    // TTWVR's inventory canvas is 512 x 384 with an unused bottom margin.
    const int left = w * 8 / 512, top = h * 369 / 384;
    const int span = w * width / 512, rows = h * height / 384;
    auto component = [](float v) { return unsigned(std::clamp(v, 0.f, 1.f) * 255); };
    unsigned rgb = (component(tint[0]) << 16) | (component(tint[1]) << 8) | component(tint[2]);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < span; ++x) {
            unsigned alpha =
                unsigned(legend.ink[(y * height / rows) * width + x * width / span] * std::min(opacity, 1.f));
            if (!alpha)
                continue;
            auto &pixel = pixels[(top + y) * w + left + x];
            unsigned mixed = pixel & 0xff000000;
            for (int shift : {0, 8, 16})
                mixed |= ((((rgb >> shift) & 255) * alpha + ((pixel >> shift) & 255) * (255 - alpha)) / 255)
                         << shift;
            pixel = mixed;
        }
}
} // namespace pip
