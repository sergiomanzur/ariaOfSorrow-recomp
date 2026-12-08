#include "ui/title_settings_menu_ui.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <imgui.h>

#include "host_window.h"
#include "ui/title_settings_menu.hpp"

namespace aria::ui {
namespace {

// Cleanroom 6x7 pixel-serif uppercase glyphs for "SETTINGS" matching the
// 8px vertical band and proportions of Aria of Sorrow's title menu sprites.
struct PixelGlyph {
    char ch;
    uint8_t width;
    uint8_t rows[7]; // bit (width-1) = leftmost pixel
};

constexpr PixelGlyph kGlyphs[] = {
    {'S', 6, {0b011110, 0b110001, 0b110000, 0b011110, 0b000011, 0b100011, 0b011110}},
    {'E', 6, {0b111111, 0b110000, 0b110000, 0b111110, 0b110000, 0b110000, 0b111111}},
    {'T', 6, {0b111111, 0b001100, 0b001100, 0b001100, 0b001100, 0b001100, 0b001100}},
    {'I', 4, {0b1111,   0b0110,   0b0110,   0b0110,   0b0110,   0b0110,   0b1111}},
    {'N', 6, {0b110011, 0b111011, 0b111111, 0b110111, 0b110011, 0b110011, 0b110011}},
    {'G', 6, {0b011110, 0b110001, 0b110000, 0b110111, 0b110011, 0b110011, 0b011110}},
};

const PixelGlyph* FindGlyph(char c) {
    for (const auto& g : kGlyphs) {
        if (g.ch == c) return &g;
    }
    return nullptr;
}

ImU32 LerpRowColor(int row, bool selected, float alpha) {
    // Matches Aria of Sorrow's actual Title Screen menu lettering:
    //   Selected (GAME START): crisp pure white with bright royal-blue outline.
    //   Unselected (SOUL TRADE): muted cool steel-grey with dark navy outline.
    const float t = static_cast<float>(row) / 6.0f;
    float r, g, b;
    if (selected) {
        r = 1.00f - 0.03f * t;
        g = 1.00f - 0.02f * t;
        b = 1.00f;
    } else {
        r = 0.62f - 0.14f * t;
        g = 0.67f - 0.14f * t;
        b = 0.78f - 0.12f * t;
    }
    return IM_COL32(
        static_cast<int>(std::clamp(r, 0.0f, 1.0f) * 255.0f),
        static_cast<int>(std::clamp(g, 0.0f, 1.0f) * 255.0f),
        static_cast<int>(std::clamp(b, 0.0f, 1.0f) * 255.0f),
        static_cast<int>(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
}

} // namespace

void RenderTitleSettingsMenuOverlay(float vpX, float vpY, float vpW, float vpH,
                                    int baseW, int baseH, bool runtimeUiOpen) {
    if (runtimeUiOpen) return;
    const TitleSettingsRenderState state = TitleSettingsMenu::Get().GetRenderState();
    if (!state.visible || state.fadeAlpha <= 0.01f ||
        vpW <= 0.0f || vpH <= 0.0f || baseW <= 0 || baseH <= 0) {
        return;
    }

    const float sx = vpW / static_cast<float>(baseW);
    const float sy = vpH / static_cast<float>(baseH);
    const float extraLeft = static_cast<float>(baseW - 240) * 0.5f;

    // Native TitleScreenMenu_Draw (game_modes.c:1828-1846) draws sprites with
    // py = -8, height = 8:
    //   count == 2 -> GAME START [124..132), SOUL TRADE [133..141),
    //                 SETTINGS   [142..150), (c) KONAMI [152..160).
    //   count == 3 -> GAME START [120..128), SOUL TRADE [129..137),
    //                 SPECIAL    [138..146), SETTINGS   [146.5..152.0).
    const float slidePx = static_cast<float>(state.slideOffset) / 65536.0f;
    const int rowIdx = static_cast<int>(state.nativeCount);
    const float gbaCenterX = extraLeft + 120.0f + ((rowIdx & 1) ? -slidePx : slidePx);
    const bool compact = (state.nativeCount >= 3);
    const float pixelW = 1.0f;
    const float pixelH = compact ? (4.6f / 7.0f) : (6.0f / 7.0f);
    const float gbaTopY = compact ? 146.7f : 143.0f;

    constexpr const char* kLabel = "SETTINGS";
    constexpr float kLetterSpacing = 1.5f;
    float totalGbaW = 0.0f;
    for (const char* p = kLabel; *p; ++p) {
        if (const PixelGlyph* g = FindGlyph(*p)) {
            totalGbaW += static_cast<float>(g->width) * pixelW;
            if (*(p + 1)) totalGbaW += kLetterSpacing;
        }
    }

    const float gbaStartX = gbaCenterX - totalGbaW * 0.5f;
    const float screenX0 = vpX + gbaStartX * sx;
    const float screenY0 = vpY + gbaTopY * sy;
    const float screenW = totalGbaW * sx;
    const float screenH = 7.0f * pixelH * sy;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(vpX, vpY), ImVec2(vpX + vpW, vpY + vpH), true);

    const float alpha = state.fadeAlpha;
    const ImU32 outlineCol = state.selected
        ? IM_COL32(20, 72, 245, static_cast<int>(alpha * 255.0f))
        : IM_COL32(20, 30, 68, static_cast<int>(alpha * 245.0f));

    // Pass 1: Crisp 1 GBA-pixel outline (matching GAME START / SOUL TRADE sprites).
    float cursorGbaX = gbaStartX;
    for (const char* p = kLabel; *p; ++p) {
        const PixelGlyph* g = FindGlyph(*p);
        if (!g) continue;
        for (int row = 0; row < 7; ++row) {
            const uint8_t bits = g->rows[row];
            for (int col = 0; col < g->width; ++col) {
                if ((bits & (1u << (g->width - 1 - col))) == 0) continue;
                const float px = vpX + (cursorGbaX + col * pixelW) * sx;
                const float py = vpY + (gbaTopY + row * pixelH) * sy;
                const float pw = std::max(1.0f, pixelW * sx);
                const float ph = std::max(1.0f, pixelH * sy);
                dl->AddRectFilled(
                    ImVec2(px - sx, py - sy * pixelH),
                    ImVec2(px + pw + sx, py + ph + sy * pixelH),
                    outlineCol);
            }
        }
        cursorGbaX += static_cast<float>(g->width) * pixelW + kLetterSpacing;
    }

    // Pass 2: Bright letter foreground pixels.
    cursorGbaX = gbaStartX;
    for (const char* p = kLabel; *p; ++p) {
        const PixelGlyph* g = FindGlyph(*p);
        if (!g) continue;
        for (int row = 0; row < 7; ++row) {
            const uint8_t bits = g->rows[row];
            const ImU32 fgCol = LerpRowColor(row, state.selected, alpha);
            for (int col = 0; col < g->width; ++col) {
                if ((bits & (1u << (g->width - 1 - col))) == 0) continue;
                const float px = vpX + (cursorGbaX + col * pixelW) * sx;
                const float py = vpY + (gbaTopY + row * pixelH) * sy;
                const float pw = std::max(1.0f, pixelW * sx);
                const float ph = std::max(1.0f, pixelH * sy);
                dl->AddRectFilled(ImVec2(px, py), ImVec2(px + pw, py + ph), fgCol);
            }
        }
        cursorGbaX += static_cast<float>(g->width) * pixelW + kLetterSpacing;
    }

    dl->PopClipRect();

    // Direct touch / mouse click on "SETTINGS" opens the Settings Overlay.
    if (!runtimeUiOpen && state.fadeAlpha >= 0.99f) {
        ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse) {
            const float padX = 12.0f * sx;
            const float padY = 4.0f * sy;
            const ImVec2 mp = io.MousePos;
            if (mp.x >= screenX0 - padX && mp.x <= screenX0 + screenW + padX &&
                mp.y >= screenY0 - padY && mp.y <= screenY0 + screenH + padY) {
                TitleSettingsMenu::Get().RequestSelectAndOpen();
                gbarecomp::HostWindow::request_open_active_runtime_ui();
            }
        }
    }
}

} // namespace aria::ui
