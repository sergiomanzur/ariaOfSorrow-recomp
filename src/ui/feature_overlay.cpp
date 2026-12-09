#include "ui/feature_overlay.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

#include <imgui.h>

#include "audio/audio_system.hpp"
#include "config/config_system.hpp"
#include "gameplay/achievement_system.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "gameplay/qol_system.hpp"
#include "graphics/frame_interpolation.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "graphics/hd_font_renderer.hpp"
#include "mods/mod_manager.hpp"
#include "net/soul_trade_net.hpp"
#include "platform/accessibility_deck.hpp"
#include "platform/diagnostics.hpp"
#include "platform/rom_picker.hpp"
#include "ui/castle_tracker_ui.hpp"
#include "ui/rom_picker_ui.hpp"
#include "ui/save_state_browser_ui.hpp"
#include "ui/settings_rows.hpp"

namespace aria::ui {
namespace {

const char* ConnectionStateLabel(aria::net::LinkConnectionState st) {
    switch (st) {
        case aria::net::LinkConnectionState::Disconnected: return "Disconnected";
        case aria::net::LinkConnectionState::Listening:    return "Listening (Waiting for Peer)";
        case aria::net::LinkConnectionState::Connecting:   return "Connecting...";
        case aria::net::LinkConnectionState::Connected:    return "Connected";
        case aria::net::LinkConnectionState::Error:        return "Error";
    }
    return "Unknown";
}

const char* SoulTypeLabel(uint8_t t) {
    switch (t) {
        case 0: return "Red (Bullet)";
        case 1: return "Blue (Guardian)";
        case 2: return "Yellow (Enchant)";
        default: return "Unknown";
    }
}

} // namespace

void RenderFeatureOverlayMenu(const uint8_t* ewram, size_t ewramSize) {
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (!cfg.developer.showQuickOverlay) return;

    const float uiScale = aria::platform::AccessibilityAndDeck::Get().GetUiScale();
    const float textScale = aria::platform::AccessibilityAndDeck::Get().GetTextScale();
    const bool highContrast = cfg.accessibility.highContrastMode;

#if defined(__ANDROID__)
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    const float androidFontScale = std::max(textScale, 1.45f);
    ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(disp.x * 0.92f, disp.y * 0.88f), ImGuiCond_FirstUseEver);
#else
    ImGui::SetNextWindowSize(ImVec2(580.0f * uiScale, 440.0f * uiScale), ImGuiCond_FirstUseEver);
#endif
    ImGui::SetNextWindowBgAlpha(highContrast ? 0.98f : 0.92f);
    if (highContrast) {
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.95f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.03f, 0.05f, 0.98f));
    }

    bool open = cfg.developer.showQuickOverlay;
    if (!ImGui::Begin("AriaRecomp Feature Overlay [F10]", &open)) {
        ImGui::End();
        if (highContrast) ImGui::PopStyleColor(2);
        if (!open) {
            cfg.developer.showQuickOverlay = false;
            SaveAndPushConfig();
        }
        return;
    }
#if defined(__ANDROID__)
    ImGui::SetWindowFontScale(androidFontScale);
#else
    ImGui::SetWindowFontScale(textScale);
#endif

    if (!open) {
        cfg.developer.showQuickOverlay = false;
        SaveAndPushConfig();
    }

    bool changed = false;
    ImGui::PushTextWrapPos(0.0f);

    if (ImGui::BeginTabBar("##AriaFeatureTabs")) {
        // =====================================================================
        // TAB 1: P6 MODS & VFS
        // =====================================================================
        if (ImGui::BeginTabItem("Mods (P6)")) {
            if (ImGui::Checkbox("Enable Modding Engine & VFS", &cfg.mods.enableMods)) {
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload Mods")) {
                aria::mods::ModManager::Get().ScanAndLoad(std::filesystem::path(cfg.mods.modsDirectory));
                if (cfg.audio.mode == aria::config::AudioMode::Replacement) {
                    aria::audio::AudioSystem::Get().LoadMusicPack(cfg.audio.replacementMusicPack);
                }
                aria::graphics::HdAssetPackManager::Get().ScanAndLoad();
            }

            const auto modStatus = aria::mods::ModManager::Get().GetStatus();
            ImGui::Text("Mods Dir: %s  |  Discovered: %zu  |  Active: %zu  |  Errors: %zu",
                        modStatus.modsDirectory.c_str(),
                        modStatus.discoveredCount,
                        modStatus.activeCount,
                        modStatus.errorCount);
            ImGui::Text("Hooks: %zu func, %zu frame  |  State Serializers: %zu",
                        modStatus.registeredFunctionHooks,
                        modStatus.registeredFrameHooks,
                        modStatus.registeredStateSerializers);
            ImGui::Separator();

            const auto& mods = aria::mods::ModManager::Get().GetMods();
            if (mods.empty()) {
                ImGui::TextDisabled("No mod.json packages found in '%s/'.", cfg.mods.modsDirectory.c_str());
                ImGui::TextWrapped("Place folders containing mod.json + assets/ or music/ inside your mods directory.");
            } else {
                ImGui::BeginDisabled(!cfg.mods.enableMods);
                for (const auto& m : mods) {
                    bool modOn = m.enabled;
                    std::string label = m.manifest.name + " v" + m.manifest.version +
                                        " (prio " + std::to_string(m.manifest.priority) + ")##" + m.manifest.id;
                    if (ImGui::Checkbox(label.c_str(), &modOn)) {
                        cfg.mods.modEnabledOverrides[m.manifest.id] = modOn;
                        aria::mods::ModManager::Get().SetModEnabled(m.manifest.id, modOn);
                        changed = true;
                    }
                    if (!m.statusDetail.empty()) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.35f, 1.0f), "[%s]", m.statusDetail.c_str());
                    }
                }
                ImGui::EndDisabled();
            }
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 2: P8 AUDIO (OGG / FLAC / WAV)
        // =====================================================================
        if (ImGui::BeginTabItem("Audio (P8)")) {
            int mode = static_cast<int>(cfg.audio.mode);
            const char* modeItems[] = {"Authentic GBA", "Enhanced Mixer", "Replacement OST (FLAC/OGG/WAV)"};
            if (ImGui::Combo("Audio Mode", &mode, modeItems, 3)) {
                cfg.audio.mode = static_cast<aria::config::AudioMode>(mode);
                changed = true;
            }
            if (ImGui::Checkbox("Enable OGG Vorbis & FLAC Decoding", &cfg.audio.enableCompressedAudio)) {
                changed = true;
            }
            if (ImGui::Checkbox("Mute When Window Unfocused", &cfg.audio.muteOnUnfocused)) {
                changed = true;
            }
            if (ImGui::SliderFloat("Master Volume", &cfg.audio.masterVolume, 0.0f, 1.0f, "%.2f")) {
                changed = true;
            }
            if (ImGui::SliderFloat("BGM Volume", &cfg.audio.musicVolume, 0.0f, 1.0f, "%.2f")) {
                changed = true;
            }
            if (ImGui::SliderFloat("SFX Volume", &cfg.audio.sfxVolume, 0.0f, 1.0f, "%.2f")) {
                changed = true;
            }

            char packBuf[128]{};
            std::snprintf(packBuf, sizeof(packBuf), "%s", cfg.audio.replacementMusicPack.c_str());
            if (ImGui::InputText("OST Pack Folder", packBuf, sizeof(packBuf))) {
                cfg.audio.replacementMusicPack = packBuf;
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload Pack")) {
                aria::audio::AudioSystem::Get().LoadMusicPack(cfg.audio.replacementMusicPack);
            }

            const auto audSnap = aria::audio::AudioSystem::Get().GetStatusSnapshot();
            ImGui::Separator();
            ImGui::Text("Current Track: #%d %s",
                        audSnap.currentSongId,
                        audSnap.activeTrackTitle.empty() ? "(none)" : audSnap.activeTrackTitle.c_str());
            ImGui::Text("Replacement Playing: %s  |  Codec: %s  |  Indexed Tracks: %zu",
                        audSnap.replacementPlaying ? "YES" : "NO",
                        audSnap.activeTrackCodec.empty() ? "GBA Native" : audSnap.activeTrackCodec.c_str(),
                        audSnap.loadedPackTrackCount);
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 3: PRACTICE WARPER & KONAMI DEBUG MENUS
        // =====================================================================
        if (ImGui::BeginTabItem("Practice & Debug")) {
            if (ImGui::Checkbox("Enable Live Room / Boss Warper", &cfg.practice.enablePracticeTools)) {
                changed = true;
            }

            size_t presetCount = 0;
            const auto* presets = aria::gameplay::PracticeRandomizer::GetWarpPresets(presetCount);
            static bool s_resetBossFlag = true;

            ImGui::BeginDisabled(!cfg.practice.enablePracticeTools);
            if (presets && presetCount > 0) {
                int sel = std::clamp(cfg.practice.selectedWarpPreset, 0, static_cast<int>(presetCount - 1));
                if (ImGui::BeginCombo("Destination", presets[sel].name)) {
                    for (size_t i = 0; i < presetCount; ++i) {
                        const bool isSelected = (static_cast<int>(i) == sel);
                        if (ImGui::Selectable(presets[i].name, isSelected)) {
                            cfg.practice.selectedWarpPreset = static_cast<int>(i);
                            changed = true;
                        }
                        if (isSelected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                ImGui::Checkbox("Reset Boss Defeated Flag on Boss Warp", &s_resetBossFlag);
                if (ImGui::Button("Warp Now")) {
                    aria::gameplay::PracticeRandomizer::Get().RequestPresetWarp(
                        static_cast<size_t>(cfg.practice.selectedWarpPreset), s_resetBossFlag);
                }
            }
            ImGui::EndDisabled();

            ImGui::Separator();
            if (ImGui::Checkbox("Unlock Konami Developer Debug Menus", &cfg.practice.enableDebugMenus)) {
                changed = true;
            }
            ImGui::BeginDisabled(!cfg.practice.enableDebugMenus);
            auto& pr = aria::gameplay::PracticeRandomizer::Get();
            if (ImGui::Button("Master Debug")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::MasterDebugMenu); }
            ImGui::SameLine();
            if (ImGui::Button("Stage Select")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::StageSelectExit); }
            ImGui::SameLine();
            if (ImGui::Button("1967 Test")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::TestMenu1967); }

            if (ImGui::Button("2229 Debug Room")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::DebugRoom2229); }
            ImGui::SameLine();
            if (ImGui::Button("2739 Nested")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::NestedMenu2739); }
            ImGui::SameLine();
            if (ImGui::Button("4531 Events")) { pr.RequestDebugMenu(aria::gameplay::DebugMenuKind::EventMenu4531); }
            ImGui::EndDisabled();

            const auto pStat = pr.GetStatus();
            if (!pStat.lastAction.empty()) {
                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.65f, 0.92f, 0.65f, 1.0f), "Last Action: %s", pStat.lastAction.c_str());
            }
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 4: IN-PROCESS SEEDED RANDOMIZER
        // =====================================================================
        if (ImGui::BeginTabItem("Randomizer")) {
            if (ImGui::Checkbox("Enable In-Process Randomizer (Zero ROM Patching)", &cfg.randomizer.enableRandomizer)) {
                changed = true;
            }
            ImGui::BeginDisabled(!cfg.randomizer.enableRandomizer);
            int seedVal = static_cast<int>(cfg.randomizer.seed & 0x7FFFFFFFu);
            if (ImGui::InputInt("Seed", &seedVal)) {
                if (seedVal < 1) seedVal = 1;
                cfg.randomizer.seed = static_cast<uint32_t>(seedVal);
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Random Seed")) {
                const auto t = std::chrono::steady_clock::now().time_since_epoch().count();
                cfg.randomizer.seed = static_cast<uint32_t>((t ^ (t >> 17)) & 0x7FFFFFFFu);
                if (cfg.randomizer.seed == 0) cfg.randomizer.seed = 20350516u;
                changed = true;
            }
            if (ImGui::Checkbox("Randomize Regular Enemies (RoomEntity_Spawn)", &cfg.randomizer.randomizeEnemies)) {
                changed = true;
            }
            if (ImGui::Checkbox("Randomize Soul Drops (SoulPickup_Create)", &cfg.randomizer.randomizeSoulDrops)) {
                changed = true;
            }
            if (ImGui::Checkbox("Randomize Item Drops & Room Pickups", &cfg.randomizer.randomizeItemPickups)) {
                changed = true;
            }
            if (ImGui::Checkbox("Safe Logic (Preserve Bosses & Progression Key Souls)", &cfg.randomizer.safeLogic)) {
                changed = true;
            }
            ImGui::EndDisabled();

            const auto pStat = aria::gameplay::PracticeRandomizer::Get().GetStatus();
            ImGui::Separator();
            ImGui::Text("Session Shuffles: %llu enemies | %llu souls | %llu items",
                        static_cast<unsigned long long>(pStat.enemiesRandomized),
                        static_cast<unsigned long long>(pStat.soulsRandomized),
                        static_cast<unsigned long long>(pStat.itemsRandomized));
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 5: 120/144+ HZ INTERPOLATION & VISUAL OVERLAYS
        // =====================================================================
        if (ImGui::BeginTabItem("Display & Interp")) {
            if (ImGui::Checkbox("Enable 120/144+ Hz Sub-Frame Interpolation", &cfg.display.frameInterpolation)) {
                if (cfg.display.frameInterpolation && cfg.display.targetRefreshRate <= 60) {
                    cfg.display.targetRefreshRate = 120;
                }
                changed = true;
            }
            ImGui::BeginDisabled(!cfg.display.frameInterpolation);
            int hzIdx = (cfg.display.targetRefreshRate >= 240) ? 3 :
                        (cfg.display.targetRefreshRate >= 144) ? 2 :
                        (cfg.display.targetRefreshRate >= 120) ? 1 : 0;
            const char* hzLabels[] = {"60 Hz", "120 Hz", "144 Hz", "240 Hz"};
            if (ImGui::Combo("Target Refresh Rate", &hzIdx, hzLabels, 4)) {
                const int rates[] = {60, 120, 144, 240};
                cfg.display.targetRefreshRate = rates[hzIdx];
                changed = true;
            }
            ImGui::EndDisabled();

            const auto iStat = aria::graphics::FrameInterpolation::Get().GetStatus();
            ImGui::Text("Active: %s (%d Hz) | Alpha: %.2f | Moving Entities: %zu/%zu | Snaps: %llu",
                        iStat.enabled ? "ON" : "OFF",
                        iStat.targetRefreshRate,
                        iStat.currentAlpha,
                        iStat.movingEntities,
                        iStat.trackedActiveEntities,
                        static_cast<unsigned long long>(iStat.discontinuitySnaps));

            ImGui::Separator();
            ImGui::TextUnformatted("HUD & Visual Enhancements:");
            if (ImGui::Checkbox("HD Dialogue & Vector Typography", &cfg.graphics.hdDialogueBox)) {
                cfg.graphics.hdFonts = cfg.graphics.hdDialogueBox;
                changed = true;
            }
            if (ImGui::Checkbox("Floating Enemy HP Bars", &cfg.gameplay.showEnemyHpBars)) { changed = true; }
            if (ImGui::Checkbox("Enemy Elemental Weaknesses", &cfg.gameplay.showEnemyWeaknesses)) { changed = true; }
            if (ImGui::Checkbox("Real-Time Hitbox / Hurtbox Viewer [H]", &cfg.developer.showHitboxes)) { changed = true; }
            if (ImGui::Checkbox("Transparent Mini-Map [M]", &cfg.gameplay.transparentMiniMap)) { changed = true; }
            if (ImGui::Checkbox("Adaptive Widescreen Camera", &cfg.graphics.adaptiveWidescreen)) { changed = true; }
            if (ImGui::Checkbox("HD Atmospheric Backgrounds [B]", &cfg.graphics.hdBackgrounds)) { changed = true; }
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 6: ONLINE SOUL TRADE (TCP / LAN MULTI-SIO)
        // =====================================================================
        if (ImGui::BeginTabItem("Soul Trade (LAN)")) {
            if (ImGui::Checkbox("Enable Online Soul Trade over TCP/LAN", &cfg.network.enableSoulTradeNet)) {
                changed = true;
            }

            auto& net = aria::net::SoulTradeNet::Get();
            const auto netStat = net.GetStatus();

            ImGui::BeginDisabled(!cfg.network.enableSoulTradeNet);
            if (ImGui::Checkbox("Host Session (Player 0) — Uncheck for Client (Player 1)", &cfg.network.isHost)) {
                changed = true;
            }
            if (!cfg.network.isHost) {
                char ipBuf[128]{};
                std::snprintf(ipBuf, sizeof(ipBuf), "%s", cfg.network.hostAddress.c_str());
                if (ImGui::InputText("Host IP", ipBuf, sizeof(ipBuf))) {
                    cfg.network.hostAddress = ipBuf;
                    changed = true;
                }
            }
            if (ImGui::InputInt("TCP Port", &cfg.network.port)) {
                cfg.network.port = std::clamp(cfg.network.port, 1024, 65535);
                changed = true;
            }

            const bool isActive = (netStat.state == aria::net::LinkConnectionState::Connected ||
                                   netStat.state == aria::net::LinkConnectionState::Listening ||
                                   netStat.state == aria::net::LinkConnectionState::Connecting);
            if (!isActive) {
                if (ImGui::Button(cfg.network.isHost ? "Start Host" : "Connect to Host")) {
                    SaveAndPushConfig();
                    if (cfg.network.isHost) {
                        net.StartHost(static_cast<uint16_t>(cfg.network.port));
                    } else {
                        net.ConnectToHost(cfg.network.hostAddress, static_cast<uint16_t>(cfg.network.port));
                    }
                }
            } else {
                if (ImGui::Button("Disconnect")) {
                    net.Disconnect();
                }
            }

            ImGui::Separator();
            ImGui::Text("Link State: %s", ConnectionStateLabel(netStat.state));
            ImGui::Text("Packets: %llu sent / %llu recv  |  Completed Trades: %llu",
                        static_cast<unsigned long long>(netStat.packetsSent),
                        static_cast<unsigned long long>(netStat.packetsReceived),
                        static_cast<unsigned long long>(netStat.completedDirectTrades));
            if (!netStat.statusMessage.empty()) {
                ImGui::TextWrapped("Status: %s", netStat.statusMessage.c_str());
            }

            // Direct Overlay Soul Trade Exchange (also complements native Multi-SIO menu!)
            if (netStat.state == aria::net::LinkConnectionState::Connected) {
                ImGui::Separator();
                ImGui::TextUnformatted("Direct Overlay Soul Trade (or enter in-game Soul Trade menu):");
                static int s_soulType = 0;
                static int s_soulId = 0;
                const char* typeItems[] = {"Red (0..55)", "Blue (0..23)", "Yellow (0..35)"};
                const int maxIds[] = {55, 23, 35};
                ImGui::Combo("Soul Type", &s_soulType, typeItems, 3);
                s_soulId = std::clamp(s_soulId, 0, maxIds[s_soulType]);
                ImGui::SliderInt("Soul ID", &s_soulId, 0, maxIds[s_soulType]);

                const uint8_t owned = aria::net::SoulTradeNet::GetSoulCount(
                    ewram, ewramSize, static_cast<uint8_t>(s_soulType), static_cast<uint8_t>(s_soulId));
                const bool tradeable = aria::net::SoulTradeNet::IsTradeableSoul(
                    static_cast<uint8_t>(s_soulType), static_cast<uint8_t>(s_soulId));
                ImGui::Text("Owned: %u/9  |  Tradeable: %s", owned, tradeable ? "Yes" : "No (Key Soul)");

                ImGui::BeginDisabled(!tradeable || owned == 0);
                if (ImGui::Button("Send Offer")) {
                    net.SendDirectOffer(static_cast<uint8_t>(s_soulType), static_cast<uint8_t>(s_soulId));
                }
                ImGui::EndDisabled();

                if (netStat.peerOffer.valid) {
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f),
                                       "Peer Offer: %s #%u%s",
                                       SoulTypeLabel(netStat.peerOffer.soulType),
                                       netStat.peerOffer.soulId,
                                       netStat.peerOffer.confirmed ? " [CONFIRMED]" : "");
                }
                if (netStat.localOffer.valid && netStat.peerOffer.valid) {
                    if (ImGui::Button("Confirm & Swap")) {
                        net.ConfirmDirectTrade();
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel")) {
                        net.CancelDirectTrade();
                    }
                }
            }
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 7: P9 ACCESSIBILITY, STEAM DECK & DIAGNOSTICS
        // =====================================================================
        if (ImGui::BeginTabItem("Accessibility & Deck")) {
            if (ImGui::Checkbox("Reduce Flashing (Photosensitivity)", &cfg.accessibility.reduceFlashing)) { changed = true; }
            if (ImGui::Checkbox("Reduce / Disable Screen Shake", &cfg.accessibility.reduceScreenShake)) { changed = true; }
            if (ImGui::Checkbox("High-Contrast Mode", &cfg.accessibility.highContrastMode)) { changed = true; }
            if (ImGui::Checkbox("Hold-to-Turbo Attack", &cfg.accessibility.holdToTurbo)) { changed = true; }
            if (ImGui::SliderFloat("Overlay UI Scale", &cfg.accessibility.uiScale, 0.75f, 2.0f, "%.2fx")) { changed = true; }
            if (ImGui::SliderFloat("Overlay Text Scale", &cfg.accessibility.textScale, 0.75f, 2.0f, "%.2fx")) { changed = true; }

            const auto accTel = aria::platform::AccessibilityAndDeck::Get().GetTelemetry();
            ImGui::TextDisabled("Session Mitigations: %llu flashes damped | %llu shakes suppressed | %llu turbo pulses",
                                static_cast<unsigned long long>(accTel.flashesDamped),
                                static_cast<unsigned long long>(accTel.shakesSuppressed),
                                static_cast<unsigned long long>(accTel.turboPulsesInjected));

            ImGui::Separator();
            const auto deck = aria::platform::AccessibilityAndDeck::DetectSteamDeck(
                cfg.display.windowWidth, cfg.display.windowHeight);
            ImGui::Text("Platform: %s (%s)",
                        deck.isSteamDeck ? "Valve Steam Deck" : "Desktop PC",
                        deck.detectionReason.c_str());
            if (ImGui::Checkbox("Auto-Optimize on Steam Deck Launch", &cfg.accessibility.steamDeckAutoOptimize)) {
                changed = true;
            }
            static std::string s_deckNotice;
            if (ImGui::Button("Apply Steam Deck 1280x800 Preset")) {
                aria::platform::AccessibilityAndDeck::ApplySteamDeckPreset(cfg);
                s_deckNotice = "Applied Steam Deck preset (1280x800, 1.25x UI/Text, Steam Deck glyphs)";
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Export Steam Input VDF")) {
                const bool ok = aria::platform::AccessibilityAndDeck::ExportSteamInputProfile(
                    "profiles/steam_deck_aria.vdf");
                s_deckNotice = ok ? "Exported profiles/steam_deck_aria.vdf" : "Failed to export VDF";
            }

            ImGui::Separator();
            if (ImGui::Checkbox("Performance Profiler HUD [F11]", &cfg.developer.showPerfProfiler)) { changed = true; }
            if (ImGui::Checkbox("Automatic Crash Dump Logs (aria_crash.log)", &cfg.developer.enableCrashDumps)) {
                changed = true;
            }
            if (ImGui::Button("Export Diagnostic Report (aria_diagnostics.log)")) {
                const bool ok = aria::platform::Diagnostics::Get().WriteDiagnosticReport(
                    "aria_diagnostics.log", "F10 Overlay Export");
                s_deckNotice = ok ? "Exported aria_diagnostics.log" : "Failed to write diagnostic report";
            }
            if (!s_deckNotice.empty()) {
                ImGui::TextColored(ImVec4(0.55f, 0.92f, 0.65f, 1.0f), "%s", s_deckNotice.c_str());
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Handheld Display & Touch Controls:");
            const char* kFitModes[] = {
                "Fullscreen (Fit Aspect)",
                "Fullscreen (Stretch)",
                "Compact (Touch Margins)"
            };
            int fitIdx = std::clamp(static_cast<int>(cfg.display.screenScaleMode), 0, 2);
            if (ImGui::Combo("Fullscreen / Screen Fit", &fitIdx, kFitModes, 3)) {
                cfg.display.screenScaleMode = static_cast<aria::config::ScreenScaleMode>(fitIdx);
                changed = true;
            }
            const char* kTouchModes[] = {"Auto (Hide w/ Gamepad)", "Always On", "Always Off"};
            int touchIdx = std::clamp(static_cast<int>(cfg.controls.touchControlsMode), 0, 2);
            if (ImGui::Combo("Touch Controls", &touchIdx, kTouchModes, 3)) {
                cfg.controls.touchControlsMode = static_cast<aria::config::TouchControlsMode>(touchIdx);
                cfg.controls.showTouchControls = (cfg.controls.touchControlsMode != aria::config::TouchControlsMode::AlwaysOff);
                changed = true;
            }
            if (ImGui::Checkbox("Left Analog Stick Movement", &cfg.controls.analogToDpad)) {
                changed = true;
            }
            if (ImGui::Checkbox("Integer Scaling", &cfg.display.integerScaling)) {
                changed = true;
            }
            if (ImGui::Checkbox("Show Launcher on Startup", &cfg.paths.showLauncherOnLaunch)) {
                changed = true;
            }
            if (ImGui::Checkbox("Launcher Background Music", &cfg.audio.launcherMusic)) {
                changed = true;
            }

            ImGui::Separator();
            ImGui::TextUnformatted("GBA ROM Selection:");
            ImGui::TextWrapped("Current ROM: %s",
                               cfg.paths.romPath.empty()
                                   ? "(Not saved - ROM picker will open on next launch)"
                                   : cfg.paths.romPath.c_str());
            const bool pickerBusy = IsInGameRomPickerBusy();
            ImGui::BeginDisabled(pickerBusy);
            if (ImGui::Button("Select / Change ROM...")) {
                TriggerInGameRomPicker(aria::platform::RomPicker::GetExecutableDir(nullptr));
            }
            ImGui::SameLine();
            if (ImGui::Button("Prompt Picker Next Launch")) {
                cfg.paths.promptRomPickerOnLaunch = true;
                changed = true;
                s_deckNotice = "The full ROM picker will open on next launch.";
            }
            ImGui::EndDisabled();
            const std::string romStatus = GetInGameRomPickerStatusMessage();
            if (!romStatus.empty()) {
                ImGui::TextColored(InGameRomPickerStatusIsError()
                                       ? ImVec4(1.0f, 0.45f, 0.45f, 1.0f)
                                       : ImVec4(0.55f, 0.92f, 0.65f, 1.0f),
                                   "%s", romStatus.c_str());
            }
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 8: P9 IN-GAME ACHIEVEMENTS
        // =====================================================================
        if (ImGui::BeginTabItem("Achievements")) {
            if (ImGui::Checkbox("Enable Achievements Tracker", &cfg.achievements.enableAchievements)) {
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Checkbox("Show Unlock Toasts", &cfg.achievements.showUnlockToasts)) {
                changed = true;
            }

            auto& achSys = aria::gameplay::AchievementSystem::Get();
            const auto sum = achSys.GetSummary();
            if (sum.blockedByCheats) {
                ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.35f, 1.0f),
                                   "Achievements paused while Cheats are enabled.");
            }
            const float progress = (sum.totalCount > 0)
                ? static_cast<float>(sum.unlockedCount) / static_cast<float>(sum.totalCount)
                : 0.0f;
            char progBuf[96];
            std::snprintf(progBuf, sizeof(progBuf), "%zu / %zu Unlocked (%d / %d pts)",
                          sum.unlockedCount, sum.totalCount, sum.unlockedPoints, sum.totalPoints);
            ImGui::ProgressBar(progress, ImVec2(-1.0f, 0.0f), progBuf);
            ImGui::Text("Live Run Completion: Souls %.1f%%  |  Castle Map %.1f%%",
                        static_cast<float>(sum.lastSoulCompletionTenths) * 0.1f,
                        static_cast<float>(sum.lastMapCompletionTenths) * 0.1f);

            ImGui::Separator();
            if (ImGui::BeginChild("##AchList", ImVec2(0.0f, -32.0f), true)) {
                const auto list = achSys.GetAllAchievements();
                for (const auto& entry : list) {
                    if (entry.unlocked) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "[UNLOCKED +%d] %s",
                                           entry.def.points, entry.def.title);
                    } else {
                        ImGui::TextDisabled("[LOCKED +%d] %s", entry.def.points, entry.def.title);
                    }
                    ImGui::TextWrapped("    %s (%s)", entry.def.description, entry.def.category);
                }
            }
            ImGui::EndChild();

            if (ImGui::Button("Reset All Achievements")) {
                achSys.ResetProgress(false);
            }
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 9: P7 MODULAR HD ASSET PACKS
        // =====================================================================
        if (ImGui::BeginTabItem("HD Packs (P7)")) {
            auto& hdMgr = aria::graphics::HdAssetPackManager::Get();
            const auto hdSum = hdMgr.GetSummary();

            if (ImGui::Checkbox("Enable Modular HD Asset Pack Replacement", &cfg.graphics.enableHdPack)) {
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload HD Packs")) {
                hdMgr.ScanAndLoad();
            }

            if (!hdSum.availablePacks.empty()) {
                const char* preview = hdSum.activePackId.empty()
                    ? cfg.graphics.activeHdPackName.c_str()
                    : hdSum.activePackId.c_str();
                if (ImGui::BeginCombo("Active HD Pack", preview)) {
                    for (const auto& pid : hdSum.availablePacks) {
                        const bool selected = (pid == hdSum.activePackId);
                        if (ImGui::Selectable(pid.c_str(), selected)) {
                            cfg.graphics.activeHdPackName = pid;
                            hdMgr.SelectPack(pid);
                            changed = true;
                        }
                        if (selected) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
            } else {
                ImGui::TextDisabled("No modular pack.json found in '%s/' (or active P6 mods).",
                                    cfg.graphics.hdPacksDirectory.c_str());
                ImGui::TextWrapped("Run scripts/extract_rom_assets.py --rom <rom> --out <dir> --scaffold-pack default_hd to generate a hash DB & starter pack.");
            }

            ImGui::BeginDisabled(!cfg.graphics.enableHdPack);
            if (ImGui::Checkbox("Replace Sprites (Atlas & Pivot Preservation)", &cfg.graphics.hdPackSprites)) { changed = true; }
            if (ImGui::Checkbox("Mask Native GBA OAM Sprites Underneath HD Art", &cfg.graphics.hdPackMaskNativeOam)) { changed = true; }
            if (ImGui::Checkbox("Replace Backgrounds & Room Layers", &cfg.graphics.hdPackBackgrounds)) { changed = true; }
            if (ImGui::Checkbox("Replace UI & Character Portraits", &cfg.graphics.hdPackUi)) { changed = true; }
            if (ImGui::Checkbox("Use Custom Pack Fonts & Glyph Scaling", &cfg.graphics.hdPackFonts)) { changed = true; }
            if (ImGui::Checkbox("Smooth Linear Texture Filtering (OFF = Nearest)", &cfg.graphics.hdPackLinearFilter)) { changed = true; }
            ImGui::EndDisabled();

            ImGui::Separator();
            ImGui::TextUnformatted("Real TrueType (.ttf / .otf) Typography:");
            auto& fontRend = aria::graphics::HdFontRenderer::Get();
            if (ImGui::Checkbox("Enable Real TTF Custom Font Rasterization", &cfg.graphics.enableCustomTtfFont)) {
                fontRend.ForceReload();
                changed = true;
            }
            char fontPathBuf[260];
            std::strncpy(fontPathBuf, cfg.graphics.customTtfFontPath.c_str(), sizeof(fontPathBuf) - 1);
            fontPathBuf[sizeof(fontPathBuf) - 1] = '\0';
            ImGui::SetNextItemWidth(260.0f);
            if (ImGui::InputTextWithHint("TTF/OTF Path", "fonts/my_gothic.ttf (or full path)",
                                         fontPathBuf, sizeof(fontPathBuf))) {
                cfg.graphics.customTtfFontPath = fontPathBuf;
                fontRend.ForceReload();
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cycle fonts/")) {
                if (fontRend.CycleDiscoveredFont(cfg.graphics.customTtfFontPath, 1)) {
                    changed = true;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Reload Font")) {
                fontRend.ForceReload();
            }
            if (ImGui::SliderFloat("TTF Base Size (px)", &cfg.graphics.customTtfSizePx, 12.0f, 64.0f, "%.0f px")) {
                fontRend.ForceReload();
                changed = true;
            }
            const auto fStat = fontRend.GetStatus();
            if (fStat.loaded) {
                ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.62f, 1.0f),
                                   "Active Font: %s (%s, %dx%d atlas, %zu glyphs)",
                                   fStat.familyName.c_str(),
                                   fStat.isBitmap ? "Bitmap" : "TrueType",
                                   fStat.atlasWidth, fStat.atlasHeight, fStat.glyphCount);
            } else {
                ImGui::TextDisabled("Active Font: ImGui Default Fallback (place .ttf/.otf in fonts/ or pack.json)");
            }

            ImGui::Separator();
            if (ImGui::Checkbox("Dump Live OAM Assets to hd_dumps/ (Pack Authoring)", &cfg.graphics.hdPackDumpLiveAssets)) {
                changed = true;
            }

            ImGui::Separator();
            if (!hdSum.activePackName.empty()) {
                ImGui::Text("Pack: %s v%s%s%s",
                            hdSum.activePackName.c_str(),
                            hdSum.activePackVersion.c_str(),
                            hdSum.activePackAuthor.empty() ? "" : " by ",
                            hdSum.activePackAuthor.c_str());
            }
            ImGui::Text("Rules: %zu sprites | %zu backgrounds | %zu UI | Font: %s",
                        hdSum.spriteRuleCount, hdSum.backgroundRuleCount, hdSum.uiRuleCount,
                        hdSum.hasCustomFont ? "Custom TTF" : (hdSum.hasBitmapFont ? "Bitmap Atlas" : "Default"));
            ImGui::Text("Textures: %zu  |  Quads: BG=%zu Spr=%zu UI=%zu  |  Masked OAM: %zu (total %llu)  |  Dumped: %zu",
                        hdSum.loadedTextureCount,
                        hdSum.lastFrameBgQuads, hdSum.lastFrameSpriteQuads, hdSum.lastFrameUiQuads,
                        hdSum.lastFrameMaskedOam,
                        static_cast<unsigned long long>(hdSum.totalOamMasked),
                        hdSum.dumpedAssetCount);
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 10: VISUAL SAVE-STATE BROWSER (THUMBNAILS & METADATA)
        // =====================================================================
        if (ImGui::BeginTabItem("Save States")) {
            if (ImGui::Checkbox("Pop-out Standalone Browser [F12]", &cfg.saveStates.showSaveStateBrowser)) {
                changed = true;
            }
            ImGui::Separator();
            RenderSaveStateBrowserContents(ewram, ewramSize, changed);
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 11: QOL RETRY, SAVE ANYWHERE, INTRO/CUTSCENE SKIP & EXTRA CHEATS
        // =====================================================================
        if (ImGui::BeginTabItem("QoL & Retry")) {
            auto& qolSys = aria::gameplay::QolSystem::Get();
            const auto tel = qolSys.GetTelemetry();

            ImGui::TextUnformatted("Quick Loadout Presets (E / [ ] / R3 / L+Select):");
            if (ImGui::Checkbox("Enable Quick Loadout Presets", &cfg.gameplay.enableQuickLoadouts)) { changed = true; }
            ImGui::BeginDisabled(!cfg.gameplay.enableQuickLoadouts);
            const int activeIdx = qolSys.GetActiveLoadoutIndex();
            ImGui::TextDisabled("Active Preset: %c", static_cast<char>('A' + activeIdx));
            for (int s = 0; s < 3; ++s) {
                const char letter = static_cast<char>('A' + s);
                const auto& preset = qolSys.GetLoadout(s);
                char saveLabel[32], equipLabel[32];
                std::snprintf(saveLabel, sizeof(saveLabel), "Save %c", letter);
                std::snprintf(equipLabel, sizeof(equipLabel), "Equip %c%s", letter, preset.initialized ? "" : " (Empty)");
                if (ImGui::Button(saveLabel)) { qolSys.RequestSaveLoadout(s); }
                ImGui::SameLine();
                if (ImGui::Button(equipLabel)) { qolSys.RequestEquipLoadout(s); }
                if (s < 2) ImGui::SameLine();
            }
            ImGui::EndDisabled();

            ImGui::Separator();
            ImGui::TextUnformatted("Retry & Checkpoints:");
            if (ImGui::Checkbox("Death Quick Retry (Respawn at Room Entrance)", &cfg.gameplay.deathQuickRetry)) { changed = true; }
            if (ImGui::Checkbox("Boss Quick Retry (Instant Boss Arena Restart)", &cfg.gameplay.bossQuickRetry)) { changed = true; }
            if (ImGui::Button("Retry Boss / Room Checkpoint Now")) {
                qolSys.RequestQuickRetry(true);
            }
            ImGui::TextDisabled("Room Checkpoint: %s (Area %u, Rm %u)  |  Boss Checkpoint: %s (Area %u, Rm %u)",
                                tel.hasRoomCheckpoint ? "Ready" : "None",
                                static_cast<unsigned>(tel.lastRoomArea), static_cast<unsigned>(tel.lastRoomId),
                                tel.hasBossCheckpoint ? "Ready" : "None",
                                static_cast<unsigned>(tel.lastBossArea), static_cast<unsigned>(tel.lastBossRoom));
            ImGui::TextDisabled("Session Retries: %llu death | %llu boss",
                                static_cast<unsigned long long>(tel.deathRetries),
                                static_cast<unsigned long long>(tel.bossRetries));

            ImGui::Separator();
            ImGui::TextUnformatted("Native Retail SRAM Saving:");
            if (ImGui::Checkbox("Auto-Save to SRAM on Room Change", &cfg.gameplay.autoSaveOnRoomChange)) { changed = true; }
            if (ImGui::Checkbox("Allow Save Anywhere [Ctrl+S]", &cfg.gameplay.allowSaveAnywhere)) { changed = true; }
            ImGui::BeginDisabled(!cfg.gameplay.allowSaveAnywhere);
            if (ImGui::Button("Save Native SRAM Anywhere Now [Ctrl+S]")) {
                qolSys.RequestSaveAnywhere();
            }
            ImGui::EndDisabled();
            if (!tel.lastSaveStatus.empty()) {
                ImGui::TextColored(ImVec4(0.55f, 0.92f, 0.65f, 1.0f), "Last SRAM Save: %s (Manual: %llu | Auto: %llu)",
                                   tel.lastSaveStatus.c_str(),
                                   static_cast<unsigned long long>(tel.manualSaves),
                                   static_cast<unsigned long long>(tel.autoSaves));
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Pacing & Cutscenes:");
            if (ImGui::Checkbox("Skip Boot Logos & Opening Intro", &cfg.gameplay.skipIntro)) { changed = true; }
            if (ImGui::Checkbox("Skip Seen Cutscenes Automatically", &cfg.gameplay.skipSeenCutscenes)) { changed = true; }
            ImGui::TextDisabled("Seen Cutscenes Recorded: %zu  |  Auto-Skipped: %llu",
                                tel.seenCutscenesCount,
                                static_cast<unsigned long long>(tel.cutscenesSkipped));

            ImGui::Separator();
            ImGui::TextUnformatted("Extra Cheats (pauses Achievements when active):");
            if (ImGui::Checkbox("Master Cheats Gate", &cfg.cheats.enableCheats)) { changed = true; }
            ImGui::BeginDisabled(!cfg.cheats.enableCheats);
            if (ImGui::Checkbox("Freeze Enemies (Chronomage Time Stop)", &cfg.cheats.freezeEnemies)) { changed = true; }
            if (ImGui::Checkbox("Noclip (D-Pad Free-Fly)", &cfg.cheats.noclip)) { changed = true; }
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        // =====================================================================
        // TAB 12: INTERACTIVE CASTLE COMPLETIONIST MAP & BESTIARY/SOUL TRACKER
        // =====================================================================
        if (ImGui::BeginTabItem("Castle Map")) {
            RenderCastleTrackerPanel(ewram, ewramSize, true);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::PopTextWrapPos();

    if (changed) {
        SaveAndPushConfig();
    }

    ImGui::End();
    if (highContrast) ImGui::PopStyleColor(2);
}

void RenderAchievementToastHud() {
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (!cfg.achievements.enableAchievements || !cfg.achievements.showUnlockToasts) return;

    aria::gameplay::ActiveToast toast;
    if (!aria::gameplay::AchievementSystem::Get().GetActiveToast(toast)) return;

    const ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

    const float textScale = aria::platform::AccessibilityAndDeck::Get().GetTextScale();
    const float elapsed = toast.totalSec - toast.remainingSec;
    float alpha = 1.0f;
    if (elapsed < 0.35f) alpha = std::clamp(elapsed / 0.35f, 0.0f, 1.0f);
    else if (toast.remainingSec < 0.6f) alpha = std::clamp(toast.remainingSec / 0.6f, 0.0f, 1.0f);

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 18.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.92f * alpha);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;

    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.82f, 0.22f, alpha));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.07f, 0.12f, 0.94f * alpha));
    if (ImGui::Begin("##AchievementToast", nullptr, flags)) {
        ImGui::SetWindowFontScale(textScale);
        ImGui::TextColored(ImVec4(1.0f, 0.86f, 0.28f, alpha), "ACHIEVEMENT UNLOCKED  (+%d pts)", toast.points);
        ImGui::TextColored(ImVec4(0.98f, 0.98f, 1.0f, alpha), "%s", toast.title.c_str());
        ImGui::TextColored(ImVec4(0.78f, 0.80f, 0.88f, alpha), "%s", toast.description.c_str());
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

void RenderPerfProfilerHud() {
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (!cfg.developer.showPerfProfiler) return;

    const ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;

    const auto perf = aria::platform::Diagnostics::Get().GetPerfSnapshot();
    const auto crumb = aria::platform::Diagnostics::Get().GetBreadcrumb();
    const auto aud = aria::audio::AudioSystem::Get().GetStatusSnapshot();
    const auto interp = aria::graphics::FrameInterpolation::Get().GetStatus();
    const float textScale = aria::platform::AccessibilityAndDeck::Get().GetTextScale();

    ImGui::SetNextWindowPos(ImVec2(12.0f, 12.0f), ImGuiCond_Always, ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(cfg.accessibility.highContrastMode ? 0.95f : 0.80f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;

    if (ImGui::Begin("##PerfProfilerHud", nullptr, flags)) {
        ImGui::SetWindowFontScale(textScale * 0.92f);
        ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.65f, 1.0f),
                           "PERF [F11]  %.1f FPS  (1%% low: %.1f)",
                           perf.avgFps, perf.onePercentLowFps);
        ImGui::Text("Frame: %.2f ms  |  Avg: %.2f ms  |  p99: %.2f ms  |  Jank: %llu",
                    perf.lastFrameMs, perf.avgFrameMs, perf.p99FrameMs,
                    static_cast<unsigned long long>(perf.jankFrames));
        if (perf.sampleCount > 2) {
            ImGui::PlotLines("##FrameTimes", perf.orderedHistoryMs.data(),
                             static_cast<int>(perf.sampleCount), 0, nullptr,
                             0.0f, 35.0f, ImVec2(260.0f, 42.0f));
        }
        ImGui::Text("Mode:%u Sub:%u  Area:%u Room:%u  PC:0x%08X",
                    static_cast<unsigned>(crumb.gameMode),
                    static_cast<unsigned>(crumb.subMode),
                    static_cast<unsigned>(crumb.areaId),
                    static_cast<unsigned>(crumb.roomId),
                    crumb.guestPc);
        ImGui::Text("Audio:%s (#%d)  |  Interp:%s (%dHz)",
                    aud.activeTrackCodec.empty() ? "GBA" : aud.activeTrackCodec.c_str(),
                    aud.currentSongId,
                    interp.enabled ? "ON" : "OFF",
                    interp.targetRefreshRate);
    }
    ImGui::End();
}

} // namespace aria::ui
