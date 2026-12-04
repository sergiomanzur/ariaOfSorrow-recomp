#include "ui/save_state_browser_ui.hpp"

#if defined(GBARECOMP_RUNTIME_UI)
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <string>

#include <SDL.h>
#include <imgui.h>

#include "config/config_system.hpp"
#include "gameplay/qol_system.hpp"
#include "state/save_state_browser.hpp"
#include "ui/settings_rows.hpp"

namespace aria::ui {
namespace {

struct ThumbGpuCache {
    SDL_Renderer* renderer = nullptr;
    uint64_t generation = 0;
    std::array<SDL_Texture*, aria::state::SaveStateBrowser::kSlotCount> textures{};
    std::array<int, aria::state::SaveStateBrowser::kSlotCount> widths{};
    std::array<int, aria::state::SaveStateBrowser::kSlotCount> heights{};

    SDL_Renderer* DiscoverRenderer() {
        if (renderer) return renderer;
        SDL_Window* win = SDL_GetKeyboardFocus();
        if (!win) win = SDL_GetMouseFocus();
        if (!win) {
            for (Uint32 id = 1; id <= 16; ++id) {
                win = SDL_GetWindowFromID(id);
                if (win) break;
            }
        }
        if (win) renderer = SDL_GetRenderer(win);
        return renderer;
    }

    void Clear() {
        for (auto& t : textures) {
            if (t) {
                SDL_DestroyTexture(t);
                t = nullptr;
            }
        }
        widths.fill(0);
        heights.fill(0);
        generation = 0;
    }

    void SyncFromBrowser() {
        auto& browser = aria::state::SaveStateBrowser::Get();
        const uint64_t gen = browser.GetThumbnailGeneration();
        if (gen == generation) return;

        Clear();
        generation = gen;

        SDL_Renderer* ren = DiscoverRenderer();
        if (!ren) return;

        for (int slot = 1; slot <= aria::state::SaveStateBrowser::kSlotCount; ++slot) {
            aria::state::SaveSlotThumbnailRgba cpu;
            if (!browser.GetSlotThumbnail(slot, cpu)) continue;
            SDL_Texture* tex = SDL_CreateTexture(
                ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, cpu.width, cpu.height);
            if (!tex) continue;
            SDL_UpdateTexture(tex, nullptr, cpu.rgba.data(), cpu.width * 4);
            SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
            textures[static_cast<size_t>(slot - 1)] = tex;
            widths[static_cast<size_t>(slot - 1)] = cpu.width;
            heights[static_cast<size_t>(slot - 1)] = cpu.height;
        }
    }
};

ThumbGpuCache& GetThumbCache() {
    static ThumbGpuCache cache;
    return cache;
}

// Dispatches a synthetic Shift+F1..F9 (save) or F1..F9 (load) SDL_KEYDOWN so
// gbarecomp's own safe outer-loop save/load handler executes at the exact
// dispatch boundary without modifying gbarecomp internals.
void TriggerEngineSlotHotkey(int slot, bool isSave) {
    if (slot < 1 || slot > 9) return;
    SDL_Event ev{};
    ev.type = SDL_KEYDOWN;
    ev.key.state = SDL_PRESSED;
    ev.key.repeat = 0;
    ev.key.keysym.sym = static_cast<SDL_Keycode>(SDLK_F1 + (slot - 1));
    ev.key.keysym.scancode = SDL_GetScancodeFromKey(ev.key.keysym.sym);
    ev.key.keysym.mod = isSave ? KMOD_LSHIFT : KMOD_NONE;
    SDL_PushEvent(&ev);
}

} // namespace

void RenderSaveStateBrowserContents(const uint8_t* ewram, size_t ewramSize, bool& outConfigChanged) {
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    auto& browser = aria::state::SaveStateBrowser::Get();
    auto& cache = GetThumbCache();
    cache.SyncFromBrowser();

    // Top control strip
    if (ImGui::Checkbox("Capture Live Thumbnails", &cfg.saveStates.generateThumbnails)) {
        browser.SetGenerateThumbnails(cfg.saveStates.generateThumbnails);
        outConfigChanged = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh Slots")) {
        browser.RefreshSlots();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!cfg.gameplay.allowSaveAnywhere);
    if (ImGui::Button("Save Native SRAM Now [Ctrl+S]")) {
        aria::gameplay::QolSystem::Get().RequestSaveAnywhere();
    }
    ImGui::EndDisabled();

    const auto qolTel = aria::gameplay::QolSystem::Get().GetTelemetry();
    if (!qolTel.lastSaveStatus.empty()) {
        ImGui::TextColored(ImVec4(0.55f, 0.92f, 0.65f, 1.0f), "SRAM Save: %s (Manual: %llu | Auto: %llu)",
                           qolTel.lastSaveStatus.c_str(),
                           static_cast<unsigned long long>(qolTel.manualSaves),
                           static_cast<unsigned long long>(qolTel.autoSaves));
    } else {
        ImGui::TextDisabled("Slots 1-9 map directly to Shift+F1..F9 (Save) and F1..F9 (Load); Slot 10 is menu-managed.");
    }

    ImGui::Separator();

    const auto slots = browser.GetAllSlots();
    if (ImGui::BeginChild("##SaveStateSlotGrid", ImVec2(0.0f, 0.0f), false)) {
        if (ImGui::BeginTable("##SaveSlotsTable", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_PadOuterX)) {
            for (const auto& s : slots) {
                ImGui::TableNextColumn();
                ImGui::PushID(s.slot);

                const bool isSelected = (cfg.saveStates.currentSlot == s.slot - 1);
                if (isSelected) {
                    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.95f, 0.80f, 0.25f, 1.0f));
                }

                if (ImGui::BeginChild("##SlotCard", ImVec2(0.0f, 134.0f), true,
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    // Header row
                    if (s.slot <= 9) {
                        ImGui::TextColored(s.exists ? ImVec4(0.96f, 0.84f, 0.36f, 1.0f)
                                                    : ImVec4(0.55f, 0.58f, 0.65f, 1.0f),
                                           "Slot %d  [F%d]", s.slot, s.slot);
                    } else {
                        ImGui::TextColored(s.exists ? ImVec4(0.96f, 0.84f, 0.36f, 1.0f)
                                                    : ImVec4(0.55f, 0.58f, 0.65f, 1.0f),
                                           "Slot %d  [Menu]", s.slot);
                    }
                    if (s.inBossFight) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "[BOSS]");
                    }
                    if (s.exists && !s.timestampUtc.empty()) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("%s", s.timestampUtc.c_str());
                    }

                    // Left: live GPU screenshot thumbnail (or clean placeholder)
                    const ImVec2 thumbSize(126.0f, 84.0f);
                    SDL_Texture* tex = cache.textures[static_cast<size_t>(s.slot - 1)];
                    if (s.exists && tex != nullptr) {
                        ImGui::Image(reinterpret_cast<ImTextureID>(tex), thumbSize);
                    } else {
                        const ImVec2 p0 = ImGui::GetCursorScreenPos();
                        const ImVec2 p1(p0.x + thumbSize.x, p0.y + thumbSize.y);
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        dl->AddRectFilled(p0, p1, IM_COL32(16, 18, 28, 235), 4.0f);
                        dl->AddRect(p0, p1, IM_COL32(75, 82, 102, 180), 4.0f);
                        const char* placeholder = s.exists ? "No Preview" : "Empty Slot";
                        const ImVec2 ts = ImGui::CalcTextSize(placeholder);
                        dl->AddText(ImVec2(p0.x + (thumbSize.x - ts.x) * 0.5f,
                                           p0.y + (thumbSize.y - ts.y) * 0.5f),
                                    IM_COL32(140, 145, 165, 220), placeholder);
                        ImGui::Dummy(thumbSize);
                    }

                    // Right: Aria metadata + editable note + action buttons
                    ImGui::SameLine();
                    ImGui::BeginGroup();
                    if (s.exists && s.hasMetadata) {
                        ImGui::Text("%s (Rm %u)", s.areaName.c_str(), static_cast<unsigned>(s.roomId));
                        ImGui::Text("%s (%s) Lv.%u | HP %d/%u",
                                    s.character.c_str(), s.difficulty.c_str(),
                                    static_cast<unsigned>(s.level), s.hp, static_cast<unsigned>(s.maxHp));
                        ImGui::TextDisabled("Souls %.1f%% | Map %.1f%% | %s",
                                            static_cast<float>(s.soulTenths) * 0.1f,
                                            static_cast<float>(s.mapTenths) * 0.1f,
                                            aria::state::SaveStateBrowser::FormatPlaytime(s.playtimeFrames).c_str());
                    } else if (s.exists) {
                        ImGui::TextUnformatted("Saved State (.state file)");
                        ImGui::TextDisabled("%.1f KB (no metadata yet)",
                                            static_cast<float>(s.stateFileBytes) / 1024.0f);
                    } else {
                        ImGui::TextDisabled("No state saved in this slot.");
                    }

                    char noteBuf[96]{};
                    std::snprintf(noteBuf, sizeof(noteBuf), "%s", s.note.c_str());
                    ImGui::SetNextItemWidth(155.0f);
                    if (ImGui::InputTextWithHint("##Note", "Add note...", noteBuf, sizeof(noteBuf),
                                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
                        browser.SetSlotNote(s.slot, noteBuf);
                    }

                    // Buttons
                    if (s.slot <= 9) {
                        if (ImGui::SmallButton("Save")) {
                            cfg.saveStates.currentSlot = s.slot - 1;
                            browser.SaveSlotSidecar(s.slot, ewram, ewramSize);
                            TriggerEngineSlotHotkey(s.slot, true);
                            outConfigChanged = true;
                        }
                        ImGui::SameLine();
                        ImGui::BeginDisabled(!s.exists);
                        if (ImGui::SmallButton("Load")) {
                            cfg.saveStates.currentSlot = s.slot - 1;
                            TriggerEngineSlotHotkey(s.slot, false);
                            outConfigChanged = true;
                        }
                        ImGui::EndDisabled();
                    } else {
                        ImGui::TextDisabled("Use Esc -> Save/Load");
                    }

                    if (s.exists) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Delete")) {
                            browser.DeleteSlot(s.slot);
                        }
                    }
                    ImGui::EndGroup();
                }
                ImGui::EndChild();

                if (isSelected) {
                    ImGui::PopStyleColor();
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
}

void RenderStandaloneSaveStateBrowserWindow(const uint8_t* ewram, size_t ewramSize) {
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (!cfg.saveStates.showSaveStateBrowser) return;

    const float uiScale = std::clamp(cfg.accessibility.uiScale, 0.75f, 2.0f);
    const float textScale = std::clamp(cfg.accessibility.textScale, 0.75f, 2.0f);
    const bool highContrast = cfg.accessibility.highContrastMode;

    ImGui::SetNextWindowSize(ImVec2(760.0f * uiScale, 540.0f * uiScale), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(highContrast ? 0.98f : 0.93f);
    if (highContrast) {
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.95f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.03f, 0.05f, 0.98f));
    }

    bool open = cfg.saveStates.showSaveStateBrowser;
    bool changed = false;
    if (ImGui::Begin("Visual Save-State Browser [F12]", &open)) {
        ImGui::SetWindowFontScale(textScale);
        RenderSaveStateBrowserContents(ewram, ewramSize, changed);
    }
    ImGui::End();
    if (highContrast) ImGui::PopStyleColor(2);

    if (!open) {
        cfg.saveStates.showSaveStateBrowser = false;
        changed = true;
    }
    if (changed) {
        SaveAndPushConfig();
    }
}

void ShutdownSaveStateBrowserUi() {
    GetThumbCache().Clear();
}

} // namespace aria::ui
#endif
