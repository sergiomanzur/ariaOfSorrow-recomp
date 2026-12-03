#include "graphics/combat_overlay_imgui.hpp"
#include "graphics/combat_overlay.hpp"
#include "graphics/frame_interpolation.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>

namespace aria::graphics {
namespace {

ImU32 HealthBarColor(float ratio) {
    if (ratio > 0.5f) {
        const float t = (ratio - 0.5f) * 2.0f;
        const uint8_t r = static_cast<uint8_t>(240.0f * (1.0f - t) + 52.0f * t);
        const uint8_t g = static_cast<uint8_t>(200.0f * (1.0f - t) + 225.0f * t);
        return IM_COL32(r, g, 72, 245);
    }
    const float t = std::clamp(ratio * 2.0f, 0.0f, 1.0f);
    const uint8_t g = static_cast<uint8_t>(48.0f + 152.0f * t);
    return IM_COL32(238, g, 58, 245);
}

void HitboxColors(HitboxKind kind, ImU32& fillOut, ImU32& borderOut) {
    switch (kind) {
        case HitboxKind::PlayerHurt:
            fillOut   = IM_COL32(50, 232, 100, 55);
            borderOut = IM_COL32(50, 232, 100, 230);
            break;
        case HitboxKind::PlayerAttack:
            fillOut   = IM_COL32(56, 216, 255, 70);
            borderOut = IM_COL32(56, 216, 255, 245);
            break;
        case HitboxKind::EnemyHurt:
            fillOut   = IM_COL32(255, 216, 64, 52);
            borderOut = IM_COL32(255, 216, 64, 225);
            break;
        case HitboxKind::EnemyAttack:
        default:
            fillOut   = IM_COL32(255, 59, 78, 62);
            borderOut = IM_COL32(255, 59, 78, 238);
            break;
    }
}

} // namespace

void RenderCombatOverlayImGui(ImDrawList* drawList,
                              float vpX, float vpY, float vpW, float vpH,
                              int baseW, int baseH,
                              bool showEnemyHpBars,
                              bool showEnemyWeaknesses,
                              bool showHitboxes) {
    if (!drawList || baseW <= 0 || baseH <= 0) return;
    if (!showEnemyHpBars && !showHitboxes) return;

    const CombatOverlaySnapshot snap = CombatOverlay::Get().GetSnapshot();
    if (!snap.valid) return;

    const float scaleX = vpW / static_cast<float>(baseW);
    const float scaleY = vpH / static_cast<float>(baseH);
    const float extraLeftPx = (baseW > 240) ? static_cast<float>(baseW - 240) * 0.5f : 0.0f;

    const ImVec2 vpMin(vpX, vpY);
    const ImVec2 vpMax(vpX + vpW, vpY + vpH);
    ImFont* font = ImGui::GetFont();
    auto& interp = FrameInterpolation::Get();
    const bool interpOn = interp.IsEnabled();
    const float interpAlpha = interpOn ? interp.ComputeAlpha() : 1.0f;

    drawList->PushClipRect(vpMin, vpMax, true);

    // 1. Real-Time Hitbox / Hurtbox Viewer
    if (showHitboxes) {
        const float borderThick = std::max(1.25f, 0.45f * scaleX);
        for (const auto& box : snap.hitboxes) {
            ImU32 fill = 0, border = 0;
            HitboxColors(box.kind, fill, border);
            const Vec2f delta = interpOn ? interp.GetEntitySubframeOffset(box.entitySlot, interpAlpha) : Vec2f{0.0f, 0.0f};
            const ImVec2 pMin(
                vpX + (extraLeftPx + static_cast<float>(box.left) + delta.x) * scaleX,
                vpY + (static_cast<float>(box.top) + delta.y) * scaleY);
            const ImVec2 pMax(
                vpX + (extraLeftPx + static_cast<float>(box.right + 1) + delta.x) * scaleX,
                vpY + (static_cast<float>(box.bottom + 1) + delta.y) * scaleY);
            drawList->AddRectFilled(pMin, pMax, fill);
            drawList->AddRect(pMin, pMax, border, 0.0f, 0, borderThick);
        }

        // Compact Hitbox Legend in top-left corner of viewport
        if (font) {
            const float legendFont = std::clamp(5.2f * scaleY, 11.0f, 18.0f);
            const ImVec2 lMin(vpX + 8.0f, vpY + 8.0f);
            const float pad = 5.0f;
            const char* legendText = "HITBOXES [H]  P-Hurt  P-Atk  E-Hurt  E-Atk";
            const ImVec2 sz = font->CalcTextSizeA(legendFont, FLT_MAX, 0.0f, legendText);
            const ImVec2 lMax(lMin.x + sz.x + pad * 2.0f + 44.0f, lMin.y + sz.y + pad * 2.0f);
            drawList->AddRectFilled(lMin, lMax, IM_COL32(10, 12, 20, 195), 4.0f);
            drawList->AddRect(lMin, lMax, IM_COL32(120, 130, 155, 160), 4.0f, 0, 1.0f);

            float cx = lMin.x + pad;
            const float cy = lMin.y + pad;
            const float dotR = std::max(3.5f, legendFont * 0.28f);
            auto drawChip = [&](ImU32 col, const char* label) {
                drawList->AddCircleFilled(ImVec2(cx + dotR, cy + sz.y * 0.5f), dotR, col);
                cx += dotR * 2.0f + 4.0f;
                drawList->AddText(font, legendFont, ImVec2(cx, cy), IM_COL32(235, 238, 245, 255), label);
                cx += font->CalcTextSizeA(legendFont, FLT_MAX, 0.0f, label).x + 8.0f;
            };
            drawList->AddText(font, legendFont, ImVec2(cx, cy), IM_COL32(180, 195, 220, 255), "HITBOXES");
            cx += font->CalcTextSizeA(legendFont, FLT_MAX, 0.0f, "HITBOXES").x + 10.0f;
            drawChip(IM_COL32(50, 232, 100, 255), "P-Hurt");
            drawChip(IM_COL32(56, 216, 255, 255), "P-Atk");
            drawChip(IM_COL32(255, 216, 64, 255), "E-Hurt");
            drawChip(IM_COL32(255, 59, 78, 255), "E-Atk");
        }
    }

    // 2. Floating Enemy HP Bars & Elemental Weakness/Resistance Tags
    if (showEnemyHpBars && font) {
        const float barW = std::clamp(30.0f * scaleX, 46.0f, 140.0f);
        const float barH = std::clamp(3.2f * scaleY, 5.0f, 12.0f);
        const float textFont = std::clamp(4.6f * scaleY, 10.0f, 18.0f);
        const float tagFont = std::clamp(4.0f * scaleY, 9.0f, 15.0f);

        for (const auto& enemy : snap.enemies) {
            const float ratio = (enemy.maxHp > 0)
                ? std::clamp(static_cast<float>(enemy.hp) / static_cast<float>(enemy.maxHp), 0.0f, 1.0f)
                : 0.0f;

            const Vec2f delta = interpOn ? interp.GetEntitySubframeOffset(enemy.entitySlot, interpAlpha) : Vec2f{0.0f, 0.0f};
            const float centerX = vpX + (extraLeftPx + static_cast<float>(enemy.screenX) + delta.x) * scaleX;
            float anchorY = vpY + (static_cast<float>(enemy.anchorTopY) + delta.y - 5.0f) * scaleY;
            anchorY = std::clamp(anchorY, vpY + barH + textFont + 6.0f, vpY + vpH - 12.0f);

            const float barX1 = std::clamp(centerX - barW * 0.5f, vpX + 4.0f, vpX + vpW - barW - 4.0f);
            const float barX2 = barX1 + barW;
            const float barY2 = anchorY;
            const float barY1 = barY2 - barH;

            // Dark pill backdrop + smooth health fill + subtle border
            drawList->AddRectFilled(ImVec2(barX1 - 1.0f, barY1 - 1.0f),
                                    ImVec2(barX2 + 1.0f, barY2 + 1.0f),
                                    IM_COL32(10, 12, 18, 225), 2.5f);
            if (ratio > 0.0f) {
                drawList->AddRectFilled(ImVec2(barX1, barY1),
                                        ImVec2(barX1 + barW * ratio, barY2),
                                        HealthBarColor(ratio), 2.0f);
            }
            drawList->AddRect(ImVec2(barX1 - 1.0f, barY1 - 1.0f),
                              ImVec2(barX2 + 1.0f, barY2 + 1.0f),
                              IM_COL32(210, 215, 225, 160), 2.5f, 0, 1.0f);

            // Compact HP numeric readout (+ soul possession indicator dot)
            char hpBuf[32];
            std::snprintf(hpBuf, sizeof(hpBuf), "%u/%u", enemy.hp, enemy.maxHp);
            const ImVec2 hpSz = font->CalcTextSizeA(textFont, FLT_MAX, 0.0f, hpBuf);
            const float labelX = barX1 + (barW - hpSz.x) * 0.5f;
            const float labelY = barY1 - hpSz.y - 1.5f;
            drawList->AddText(font, textFont, ImVec2(labelX + 1.0f, labelY + 1.0f),
                              IM_COL32(0, 0, 0, 230), hpBuf);
            drawList->AddText(font, textFont, ImVec2(labelX, labelY),
                              IM_COL32(246, 248, 255, 255), hpBuf);

            if (enemy.hasSoulDrop) {
                const ImU32 soulCol = (enemy.soulOwnedCount > 0)
                    ? IM_COL32(95, 240, 130, 255)
                    : IM_COL32(255, 95, 110, 255);
                const float r = std::max(2.5f, barH * 0.45f);
                drawList->AddCircleFilled(ImVec2(barX2 + r + 3.0f, (barY1 + barY2) * 0.5f), r, soulCol);
            }

            // Optional compact elemental Weakness (+) / Resistance (-) pills
            if (showEnemyWeaknesses && (enemy.weaknessMask != 0 || enemy.resistMask != 0)) {
                const auto weakTags = CombatOverlay::FormatAttributeTags(enemy.weaknessMask);
                const auto resTags = CombatOverlay::FormatAttributeTags(enemy.resistMask);
                std::string row;
                for (size_t i = 0; i < weakTags.size() && i < 3; ++i) {
                    if (!row.empty()) row.push_back(' ');
                    row += '+';
                    row += weakTags[i].shortCode;
                }
                for (size_t i = 0; i < resTags.size() && i < 2; ++i) {
                    if (!row.empty()) row.push_back(' ');
                    row += '-';
                    row += resTags[i].shortCode;
                }
                if (!row.empty()) {
                    const ImVec2 tagSz = font->CalcTextSizeA(tagFont, FLT_MAX, 0.0f, row.c_str());
                    const float tx = std::clamp(centerX - tagSz.x * 0.5f, vpX + 4.0f, vpX + vpW - tagSz.x - 4.0f);
                    const float ty = barY2 + 2.0f;
                    drawList->AddRectFilled(ImVec2(tx - 2.5f, ty - 1.0f),
                                            ImVec2(tx + tagSz.x + 2.5f, ty + tagSz.y + 1.0f),
                                            IM_COL32(12, 14, 22, 195), 2.0f);
                    // Draw each token with its elemental color
                    float px = tx;
                    auto drawTokens = [&](const std::vector<AttributeTag>& tags, char prefix, size_t maxN) {
                        for (size_t i = 0; i < tags.size() && i < maxN; ++i) {
                            std::string tok;
                            tok.push_back(prefix);
                            tok += tags[i].shortCode;
                            drawList->AddText(font, tagFont, ImVec2(px, ty), tags[i].rgba, tok.c_str());
                            px += font->CalcTextSizeA(tagFont, FLT_MAX, 0.0f, tok.c_str()).x +
                                  font->CalcTextSizeA(tagFont, FLT_MAX, 0.0f, " ").x;
                        }
                    };
                    drawTokens(weakTags, '+', 3);
                    drawTokens(resTags, '-', 2);
                }
            }
        }
    }

    drawList->PopClipRect();
}

} // namespace aria::graphics
