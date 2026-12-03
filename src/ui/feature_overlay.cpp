#include "ui/feature_overlay.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>

#include <imgui.h>

#include "audio/audio_system.hpp"
#include "config/config_system.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "graphics/frame_interpolation.hpp"
#include "mods/mod_manager.hpp"
#include "net/soul_trade_net.hpp"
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

    ImGui::SetNextWindowSize(ImVec2(540.0f, 420.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.92f);

    bool open = cfg.developer.showQuickOverlay;
    if (!ImGui::Begin("AriaRecomp Feature Overlay [F10]", &open)) {
        ImGui::End();
        if (!open) {
            cfg.developer.showQuickOverlay = false;
            SaveAndPushConfig();
        }
        return;
    }

    if (!open) {
        cfg.developer.showQuickOverlay = false;
        SaveAndPushConfig();
    }

    bool changed = false;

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

        ImGui::EndTabBar();
    }

    if (changed) {
        SaveAndPushConfig();
    }

    ImGui::End();
}

} // namespace aria::ui
