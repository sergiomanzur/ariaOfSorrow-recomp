#include "graphics/hd_ui_system.hpp"
#include "config/config_system.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "graphics/hd_font_renderer.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace aria::graphics {
namespace {

ImU32 DialogueSpanColor(uint8_t colorIndex) {
    // Text_SetForegroundColor indices from text_window.c (CMD 0x08)
    switch (colorIndex) {
        case 2:  return IM_COL32(255, 224, 128, 255); // Warm gold highlight
        case 3:  return IM_COL32(140, 220, 255, 255); // Arcane cyan
        case 4:  return IM_COL32(255, 130, 140, 255); // Crimson warning
        case 5:  return IM_COL32(150, 245, 165, 255); // Emerald accent
        default: return IM_COL32(246, 246, 252, 255); // Crisp white
    }
}

} // namespace

void HdUiSystem::OnWriteString(uint16_t tileX, uint16_t tileY, uint8_t tileInfo,
                               const char* str, uint64_t currentFrame) {
    if (!str || str[0] == '\0') return;

    std::string text(str);
    bool hasNonSpace = false;
    for (char c : text) {
        if (c != ' ' && c != '\t') {
            hasNonSpace = true;
            break;
        }
    }
    if (!hasNonSpace) return;

    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& item : m_activeTexts) {
        if (item.tileX == tileX && item.tileY == tileY) {
            item.text = text;
            item.tileInfo = tileInfo;
            item.lastSeenFrame = currentFrame;
            item.isDialogue = (tileY >= 12 && text.length() > 10);
            return;
        }
    }

    CapturedText newText;
    newText.tileX = tileX;
    newText.tileY = tileY;
    newText.tileInfo = tileInfo;
    newText.text = std::move(text);
    newText.lastSeenFrame = currentFrame;
    newText.isDialogue = (tileY >= 12 && newText.text.length() > 10);
    m_activeTexts.push_back(std::move(newText));
}

void HdUiSystem::OnTextWindowBegin(int32_t textId, uint64_t currentFrame) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lastBeginTextId = textId;
    m_lastDialogueFrame = currentFrame;
}

void HdUiSystem::OnTextWindowClose() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_dialogue = DialogueSnapshot{};
    m_lastBeginTextId = -1;
}

void HdUiSystem::SyncDialogueFromGuest(const uint8_t* ewram, size_t ewramSize,
                                       const uint8_t* rom, size_t romSize,
                                       uint64_t currentFrame) {
    DialogueSnapshot parsed;
    const bool active = HdDialogueParser::ExtractFromGuest(ewram, ewramSize, rom, romSize, parsed);
    std::lock_guard<std::mutex> lock(m_mutex);
    if (active) {
        m_dialogue = std::move(parsed);
        m_lastDialogueFrame = currentFrame;
    } else {
        m_dialogue = DialogueSnapshot{};
    }
}

void HdUiSystem::RenderOverlay(ImDrawList* drawList,
                               float vpX, float vpY, float vpW, float vpH,
                               int baseW, int baseH,
                               uint64_t currentFrame,
                               bool hdFonts,
                               bool hdDialogueBox) {
    if (!drawList || baseW <= 0 || baseH <= 0 || (!hdFonts && !hdDialogueBox)) {
        return;
    }

    const float scaleX = vpW / static_cast<float>(baseW);
    const float scaleY = vpH / static_cast<float>(baseH);
    const float extraLeftPx = (baseW > 240) ? static_cast<float>(baseW - 240) * 0.5f : 0.0f;

    DialogueSnapshot dlg;
    std::vector<CapturedText> textsCopy;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_activeTexts.erase(
            std::remove_if(m_activeTexts.begin(), m_activeTexts.end(),
                           [currentFrame](const CapturedText& item) {
                               return (currentFrame > item.lastSeenFrame + 45);
                           }),
            m_activeTexts.end());
        dlg = m_dialogue;
        textsCopy = m_activeTexts;
    }

    ImFont* font = ImGui::GetFont();
    auto& ttfRenderer = HdFontRenderer::Get();
    if (hdFonts) {
        ttfRenderer.SyncActiveFont();
    }
    const bool useRealTtf = hdFonts && ttfRenderer.HasActiveFont();

    auto measureTxt = [&](const std::string& s, float sizePx) -> ImVec2 {
        if (useRealTtf) {
            return ttfRenderer.MeasureText(s, sizePx);
        }
        return font ? font->CalcTextSizeA(sizePx, FLT_MAX, 0.0f, s.c_str()) : ImVec2(0.0f, sizePx);
    };
    auto drawTxt = [&](const std::string& s, const ImVec2& pos, float sizePx,
                       ImU32 col, ImU32 shadowCol, float shadowOff, float maxRightX = 0.0f) {
        if (useRealTtf) {
            ttfRenderer.DrawText(drawList, s, pos, sizePx, col, shadowCol, shadowOff, maxRightX);
        } else if (font) {
            if ((shadowCol & 0xFF000000u) != 0u) {
                drawList->AddText(font, sizePx, ImVec2(pos.x + shadowOff, pos.y + shadowOff),
                                  shadowCol, s.c_str());
            }
            drawList->AddText(font, sizePx, pos, col, s.c_str());
        }
    };

    // 1. True Story Dialogue Panel (verified from text_window.c:395-410)
    // GBA win0H = 8..232, win0V = 124 +/- (opening * 32 / 36) -> 92..156.
    // Character sprite portrait sits in GBA x = 8..42; we intentionally draw
    // strictly inside x = 42..232 so the original portrait stays crisp & visible!
    if (dlg.active && dlg.openingAmount > 0) {
        const float openRatio = std::clamp(static_cast<float>(dlg.openingAmount) / 36.0f, 0.0f, 1.0f);
        const float halfH = 32.0f * openRatio;
        const float boxLeftGba = extraLeftPx + 42.0f;
        const float boxRightGba = extraLeftPx + 232.0f;
        const float boxTopGba = 124.0f - halfH;
        const float boxBottomGba = 124.0f + halfH;

        const ImVec2 boxMin(vpX + boxLeftGba * scaleX, vpY + boxTopGba * scaleY);
        const ImVec2 boxMax(vpX + boxRightGba * scaleX, vpY + boxBottomGba * scaleY);
        const float rounding = std::max(3.0f, 2.0f * scaleX);

        if (hdDialogueBox) {
            // Sleek gothic obsidian backdrop + layered gold frame
            drawList->AddRectFilled(boxMin, boxMax, IM_COL32(10, 13, 24, 244), rounding);
            drawList->AddRect(boxMin, boxMax, IM_COL32(205, 178, 108, 220), rounding, 0,
                              std::max(1.5f, 0.6f * scaleX));
            const ImVec2 innerMin(boxMin.x + 2.0f, boxMin.y + 2.0f);
            const ImVec2 innerMax(boxMax.x - 2.0f, boxMax.y - 2.0f);
            if (innerMax.x > innerMin.x && innerMax.y > innerMin.y) {
                drawList->AddRect(innerMin, innerMax, IM_COL32(95, 80, 48, 140), rounding * 0.7f, 0, 1.0f);
            }
        } else if (hdFonts) {
            // Clean dark mask covering only the low-res bitmap text area
            drawList->AddRectFilled(boxMin, boxMax, IM_COL32(8, 10, 18, 238), 2.0f);
        }

        // Only draw speaker name & lines once the box is mostly open
        if (hdFonts && openRatio >= 0.75f && (useRealTtf || font)) {
            float packGlyphScale = 1.0f;
            {
                std::filesystem::path customTtf;
                float customSizePx = 22.0f;
                float customScale = 1.0f;
                if (HdAssetPackManager::Get().GetActiveCustomFont(customTtf, customSizePx, customScale)) {
                    packGlyphScale = customScale;
                } else {
                    uint32_t bmpTex = 0; int gw = 0, gh = 0, fc = 32; float bs = 1.0f;
                    if (HdAssetPackManager::Get().GetActiveBitmapFont(bmpTex, gw, gh, fc, bs)) {
                        packGlyphScale = bs;
                    }
                }
            }
            const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
            const float userFontScale = useRealTtf ? std::clamp(cfg.graphics.customTtfSizePx / 24.0f, 0.65f, 2.0f) : 1.0f;
            const float textScale = std::clamp(cfg.accessibility.textScale, 0.75f, 1.5f) *
                                    packGlyphScale * userFontScale;
            const float padX = 5.5f * scaleX;
            const float nameFontSize = std::clamp(8.5f * scaleY * textScale, 12.0f, 44.0f);
            const float bodyFontSize = std::clamp(9.8f * scaleY * textScale, 14.0f, 50.0f);
            const float lineStep = 13.5f * scaleY;

            // Speaker Nameplate (GBA row 12 -> y = 96..108)
            float textStartY = boxMin.y + 5.0f * scaleY;
            if (!dlg.speakerName.empty()) {
                const ImVec2 namePos(boxMin.x + padX, boxMin.y + 3.0f * scaleY);
                const ImVec2 nameSize = measureTxt(dlg.speakerName, nameFontSize);
                if (hdDialogueBox) {
                    const ImVec2 pillMin(namePos.x - 3.0f * scaleX, namePos.y - 1.0f * scaleY);
                    const ImVec2 pillMax(namePos.x + nameSize.x + 4.0f * scaleX,
                                         namePos.y + nameSize.y + 1.5f * scaleY);
                    drawList->AddRectFilled(pillMin, pillMax, IM_COL32(36, 28, 52, 235), 3.0f);
                    drawList->AddRect(pillMin, pillMax, IM_COL32(215, 185, 110, 180), 3.0f, 0, 1.0f);
                }
                drawTxt(dlg.speakerName, namePos, nameFontSize,
                        IM_COL32(248, 218, 132, 255), IM_COL32(0, 0, 0, 230), 1.0f);

                // Subtle separator hairline beneath nameplate
                const float sepY = namePos.y + nameSize.y + 2.5f * scaleY;
                drawList->AddLine(ImVec2(boxMin.x + padX, sepY),
                                  ImVec2(boxMax.x - padX, sepY),
                                  IM_COL32(180, 155, 95, 110), 1.0f);
                textStartY = sepY + 2.5f * scaleY;
            }

            // Body dialogue lines with color spans
            const float clipMaxX = boxMax.x - padX;
            drawList->PushClipRect(boxMin, boxMax, true);
            for (size_t li = 0; li < dlg.lines.size(); ++li) {
                float curX = boxMin.x + padX;
                const float curY = textStartY + static_cast<float>(li) * lineStep;
                if (curY + bodyFontSize * 0.5f > boxMax.y) break;

                for (const auto& span : dlg.lines[li].spans) {
                    if (span.text.empty()) continue;
                    const ImU32 col = DialogueSpanColor(span.colorIndex);
                    drawTxt(span.text, ImVec2(curX, curY), bodyFontSize,
                            col, IM_COL32(0, 0, 0, 230), 1.2f, clipMaxX);
                    const ImVec2 sz = measureTxt(span.text, bodyFontSize);
                    curX += sz.x;
                    if (curX >= clipMaxX) break;
                }
            }
            drawList->PopClipRect();

            // Animated advance chevron when waiting for A press (textWindowState == 1)
            if (dlg.waitingForInput) {
                const float bob = std::sin(static_cast<float>(currentFrame) * 0.18f) * (1.8f * scaleY);
                const float cx = boxMax.x - 8.0f * scaleX;
                const float cy = boxMax.y - 7.5f * scaleY + bob;
                const float triW = 3.5f * scaleX;
                const float triH = 3.0f * scaleY;
                drawList->AddTriangleFilled(
                    ImVec2(cx - triW, cy - triH),
                    ImVec2(cx + triW, cy - triH),
                    ImVec2(cx, cy + triH),
                    IM_COL32(255, 222, 115, 245));
            }
        }
    }

    // 2. Legacy BgCmdBuffer_WriteString overlay (debug menus, map percentage)
    if (!hdFonts || textsCopy.empty() || dlg.active) {
        return;
    }

    bool dialogueActive = false;
    float dialogueTopY = vpY + vpH;
    float dialogueBottomY = vpY;

    for (const auto& item : textsCopy) {
        if (item.isDialogue) {
            dialogueActive = true;
            const float lineY = vpY + (item.tileY * 8.0f) * scaleY;
            dialogueTopY = std::min(dialogueTopY, lineY - 6.0f);
            dialogueBottomY = std::max(dialogueBottomY, lineY + 16.0f * scaleY);
        }
    }

    if (hdDialogueBox && dialogueActive && dialogueBottomY > dialogueTopY) {
        const float boxX1 = vpX + (extraLeftPx + 16.0f) * scaleX;
        const float boxX2 = vpX + (extraLeftPx + 224.0f) * scaleX;
        const ImVec2 boxMin(boxX1, dialogueTopY);
        const ImVec2 boxMax(boxX2, dialogueBottomY + 8.0f);
        drawList->AddRectFilled(boxMin, boxMax, IM_COL32(14, 18, 30, 230), 6.0f);
        drawList->AddRect(boxMin, boxMax, IM_COL32(195, 175, 115, 180), 6.0f, 0, 1.5f);
    }

    const float legacyFontPx = std::clamp(8.0f * scaleY, 12.0f, 36.0f);
    for (const auto& item : textsCopy) {
        const float posX = vpX + (extraLeftPx + item.tileX * 8.0f) * scaleX;
        const float posY = vpY + (item.tileY * 8.0f) * scaleY;

        ImU32 textColor = IM_COL32(245, 245, 252, 255);
        if (item.tileInfo & 0x01) {
            textColor = IM_COL32(255, 220, 120, 255);
        } else if (item.tileInfo & 0x02) {
            textColor = IM_COL32(140, 210, 255, 255);
        }

        drawTxt(item.text, ImVec2(posX, posY), legacyFontPx,
                textColor, IM_COL32(0, 0, 0, 220), 1.0f);
    }
}

void HdUiSystem::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_activeTexts.clear();
    m_dialogue = DialogueSnapshot{};
    m_lastBeginTextId = -1;
}

size_t HdUiSystem::GetActiveTextCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_activeTexts.size();
}

DialogueSnapshot HdUiSystem::GetDialogueSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_dialogue;
}

} // namespace aria::graphics
