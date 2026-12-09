#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>
#include <filesystem>
#include "core/rom_validator.hpp"
#include "config/config_system.hpp"
#include "audio/audio_system.hpp"
#include "audio/sdl_audio_output.hpp"
#include "gameplay/achievement_system.hpp"
#include "gameplay/castle_tracker.hpp"
#include "gameplay/cheat_system.hpp"
#include "gameplay/grant_system.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "gameplay/qol_system.hpp"
#include "mods/mod_manager.hpp"
#include "net/soul_trade_net.hpp"
#include "platform/accessibility_deck.hpp"
#include "platform/diagnostics.hpp"
#include "platform/rom_picker.hpp"
#include "state/save_state_browser.hpp"
#include "symbols/cvaos_symbols.hpp"
#include "ui/settings_rows.hpp"
#include "ui/title_settings_menu.hpp"
#include "host_window.h"
#include "runtime.h"
#include "runtime_arm.h"
#include "runtime_bus_bridge.h"
#include "gba_bus.h"

#if defined(GBARECOMP_RUNTIME_UI) || defined(__ANDROID__)
#include <SDL.h>
#if defined(__ANDROID__)
#include <SDL_system.h>
#endif
#if defined(GBARECOMP_RUNTIME_UI)
#include "imgui.h"
#include "ui/castle_tracker_ui.hpp"
#include "ui/feature_overlay.hpp"
#include "ui/rom_picker_ui.hpp"
#include "ui/save_state_browser_ui.hpp"
#include "ui/title_settings_menu_ui.hpp"
#endif
#endif

#include <cmath>
#include "graphics/adaptive_widescreen.hpp"
#include "graphics/combat_overlay.hpp"
#include "graphics/display_filters.hpp"
#include "graphics/frame_interpolation.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "graphics/hd_dialogue_parser.hpp"
#include "graphics/hd_ui_system.hpp"
#include "graphics/hd_background_system.hpp"
#if defined(GBARECOMP_RUNTIME_UI)
#include "graphics/combat_overlay_imgui.hpp"
#include "graphics/hd_asset_renderer.hpp"
#include "graphics/hd_font_renderer.hpp"
#endif

// PPU widescreen-margin pillarbox policy & tilemap provider
extern "C" int g_ws_pillarbox;
extern "C" int g_ws_pillarbox_left;
extern "C" int g_ws_pillarbox_right;
extern "C" unsigned g_ws_view_width;
extern "C" int (*g_ws_tilemap_provider)(int bg, int hw_x, int screen_y, uint16_t* out_entry);
extern "C" int g_bios_hle_fast_decomp;

static std::vector<uint8_t> g_romBuffer;
static std::filesystem::path g_exeDir;
static std::vector<uint8_t> g_iwramSnapshot(0x2100, 0);
static std::mutex g_hdQuadsMutex;
static std::vector<aria::graphics::HdDrawQuad> g_hdDrawQuads;
static uint64_t g_hdOamTransferFrame = UINT64_MAX;
static std::atomic<bool> g_windowFocused{true};
static uint64_t g_currentFrameCount = 0;
static uint8_t* g_activeEwram = nullptr;
static size_t g_activeEwramSize = 0;
static int16_t g_savedPlayerLuck = 0;
static bool g_luckTemporarilyModified = false;
static uint16_t g_lastDropEnemyId = 0xFFFF;
static bool g_inEnemyDropRewards = false;

extern "C" int AriaTilemapProviderCallback(int bg, int hw_x, int screen_y, uint16_t* out_entry) {
    return aria::graphics::AdaptiveWidescreen::Get().ProvideTilemapEntry(bg, hw_x, screen_y, out_entry);
}

void AriaFramebufferPostProcess(std::uint8_t* rgb, int width, int height) {
    const auto& gfx = aria::config::ConfigSystem::Get().GetConfig().graphics;
    if (gfx.hdBackgrounds && g_activeEwram && g_activeEwramSize >= 0x20000) {
        const bool pillarLeft = (g_ws_pillarbox != 0 || g_ws_pillarbox_left != 0);
        const bool pillarRight = (g_ws_pillarbox != 0 || g_ws_pillarbox_right != 0);
        uint8_t backdropRgb[3] = {0, 0, 0};
        const uint8_t* backdropPtr = nullptr;
        if (gba::GbaBus* bus = gbarecomp::active_bus()) {
            const uint8_t* pal = bus->pal_ptr();
            if (pal) {
                const uint16_t c = static_cast<uint16_t>(pal[0] | (pal[1] << 8));
                const uint8_t r5 = static_cast<uint8_t>(c & 0x1Fu);
                const uint8_t g5 = static_cast<uint8_t>((c >> 5) & 0x1Fu);
                const uint8_t b5 = static_cast<uint8_t>((c >> 10) & 0x1Fu);
                backdropRgb[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
                backdropRgb[1] = static_cast<uint8_t>((g5 << 3) | (g5 >> 2));
                backdropRgb[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
                backdropPtr = backdropRgb;
            }
        }
        aria::graphics::HdBackgroundSystem::Get().CompositeToFramebuffer(
            rgb, width, height, g_activeEwram, g_activeEwramSize, g_currentFrameCount,
            pillarLeft, pillarRight, backdropPtr);
    }
    aria::state::SaveStateBrowser::Get().CaptureLiveFramebuffer(rgb, width, height);
    aria::platform::AccessibilityAndDeck::Get().ApplyFramebufferHighContrast(rgb, width, height);
}

namespace {
// Logical render width for the 16:9 view.
constexpr int kView16x9Width = 284;

void AriaExtendedViewFrame(const gbarecomp::ExtendedViewFrameInfo* frame) {
    const auto& gfx = aria::config::ConfigSystem::Get().GetConfig().graphics;
    if (gfx.adaptiveWidescreen) {
        aria::graphics::AdaptiveWidescreen::Get().UpdateFrame(frame, g_activeEwram, g_activeEwramSize);
    } else {
        g_ws_pillarbox = 1;
        g_ws_pillarbox_left = 0;
        g_ws_pillarbox_right = 0;
    }
}

void AriaFunctionEntryHook(uint32_t entryPc) {
    using namespace aria::symbols::cvaos_us;

    // Verified GameModeTitleScreenUpdate (0x0800312C): handles the "SETTINGS"
    // third option below "SOUL TRADE" on the Title Screen menu.
    if (entryPc == Functions::GAME_MODE_TITLE_SCREEN_UPDATE &&
        g_activeEwram && g_activeEwramSize >= 0x20000) {
        const uint16_t bldY = bus_read_u16(ADDR_DISPLAY_BLDY);
#if defined(GBARECOMP_RUNTIME_UI)
        const bool uiOpen = gbarecomp::HostWindow::is_active_runtime_ui_open();
        if (aria::ui::TitleSettingsMenu::Get().OnTitleScreenUpdate(
                g_activeEwram, g_activeEwramSize, bldY, uiOpen)) {
            gbarecomp::HostWindow::request_open_active_runtime_ui();
        }
#else
        aria::ui::TitleSettingsMenu::Get().OnTitleScreenUpdate(
            g_activeEwram, g_activeEwramSize, bldY, false);
#endif
    }

    if (entryPc == Functions::ENEMY_DROP_REWARDS && g_activeEwram && g_activeEwramSize >= 0x20000) {
        auto& qol = aria::gameplay::QolSystem::Get();
        auto& cheats = aria::gameplay::CheatSystem::Get();
        const uint32_t enemyPtr = g_cpu.R[0];
        if (enemyPtr >= aria::symbols::EWRAM_BASE && enemyPtr < aria::symbols::EWRAM_BASE + g_activeEwramSize) {
            const uint32_t offset = enemyPtr - aria::symbols::EWRAM_BASE;
            if (offset + Ewram::ENTITY_SIZE <= g_activeEwramSize) {
                const uint8_t enemyFlags = g_activeEwram[offset + EntityOffsets::ENEMY_FLAGS];
                const uint8_t bossRush = g_activeEwram[Ewram::BOSS_RUSH_FLAGS] & 0x03u;
                const uint8_t character = g_activeEwram[Ewram::CURRENT_CHARACTER];
                const uint8_t enemyId = g_activeEwram[offset + EntityOffsets::ENEMY_ID];

                // Mirror Enemy_DropRewards early-out guards (obj_palette.c:139-145):
                // skip if already dropped (enemyFlags & 2), Boss Rush, or Julius Mode.
                if (!(enemyFlags & 0x02u) && bossRush == 0 && character == 0 &&
                    enemyId < RomTables::ENEMY_COUNT) {
                    qol.SetRecentTargetEnemy(enemyId);
                    g_lastDropEnemyId = enemyId;
                    g_inEnemyDropRewards = true;

                    const uint8_t* enemyDef = nullptr;
                    const size_t defOff = RomTables::ENEMY_DATA + static_cast<size_t>(enemyId) * RomTables::ENEMY_ENTRY_SIZE;
                    if (defOff + RomTables::ENEMY_ENTRY_SIZE <= g_romBuffer.size()) {
                        enemyDef = g_romBuffer.data() + defOff;
                    }

                    // EXP Multiplier cheat (applied before Enemy_DropRewards adds base EXP and calls
                    // Player_ApplyEarnedLevels, respecting the 1.2x EXP soul bonus and 99,999,999 cap).
                    if (cheats.GetConfig().enableCheats && cheats.GetConfig().expMultiplier > 1.0f && enemyDef) {
                        uint32_t baseExp = *reinterpret_cast<const uint16_t*>(enemyDef + 0x10);
                        const uint32_t soulFlags = *reinterpret_cast<const uint32_t*>(g_activeEwram + Ewram::SOUL_STATE_FLAGS);
                        if (soulFlags & SoulStateFlags::EXP_BONUS_1_2X) {
                            baseExp = (baseExp * 0x133u) >> 8;
                        }
                        if (baseExp > 0) {
                            uint32_t* expPtr = reinterpret_cast<uint32_t*>(g_activeEwram + Ewram::CURRENT_EXP);
                            const uint32_t bonusExp = static_cast<uint32_t>(
                                baseExp * (cheats.GetConfig().expMultiplier - 1.0f));
                            const uint64_t nextExp = static_cast<uint64_t>(*expPtr) + bonusExp;
                            *expPtr = static_cast<uint32_t>(std::min<uint64_t>(nextExp, 99999999ull));
                        }
                    }

                    // Restore any previous temporary Luck boost if multiple enemies
                    // die on the same frame before AriaEwramFrameWrite runs.
                    if (g_luckTemporarilyModified) {
                        int16_t* luckPtr = reinterpret_cast<int16_t*>(
                            g_activeEwram + aria::gameplay::qol_offsets::kPlayerLuckStat);
                        *luckPtr = g_savedPlayerLuck;
                        g_luckTemporarilyModified = false;
                    }

                    // Check if this enemy actually drops a soul (soulRate != 0 && soulIndex != 0)
                    // and Soma doesn't already hold the 9-soul cap (obj_palette.c:167).
                    const bool hasSoulDrop = enemyDef && (enemyDef[0x12] != 0) && (enemyDef[0x18] != 0);
                    const bool canGainSoul = hasSoulDrop &&
                        (qol.GetEnemySoulCount(g_activeEwram, g_activeEwramSize, enemyId) < 9);
                    if (canGainSoul) {
                        const bool guaranteeSoul =
                            (cheats.GetConfig().enableCheats && cheats.GetConfig().guaranteedSouls) ||
                            (qol.IsPitySystemEnabled() &&
                             qol.GetEnemyDryKills(enemyId) + 1 >= static_cast<uint32_t>(qol.GetConfig().soulPityThreshold));

                        if (guaranteeSoul) {
                            // Verified universal RNG seed (core.c:160):
                            // (0x56F086 * 0x3243F6AD + 0x1B0CB175) & 0xFFFFFFFF == 3 -> (3 >> 2) == 0
                            // -> Mod(0, range) == 0 < chance for every enemy & range.
                            *reinterpret_cast<uint32_t*>(g_activeEwram + Ewram::RANDOM_NUMBER) = RNG_GUARANTEED_SOUL_SEED;
                            qol.ResetPityCounter(enemyId);
                        } else {
                            if (qol.IsLuckFixEnabled()) {
                                int16_t* luckPtr = reinterpret_cast<int16_t*>(
                                    g_activeEwram + aria::gameplay::qol_offsets::kPlayerLuckStat);
                                g_savedPlayerLuck = *luckPtr;
                                g_luckTemporarilyModified = true;
                                const int32_t boosted = static_cast<int32_t>(g_savedPlayerLuck) * 8 + 512;
                                *luckPtr = static_cast<int16_t>(std::clamp(boosted, 0, 32767));
                            }
                            // Record dry kill; if SoulPickup_Create fires during this call,
                            // the hook below immediately resets the counter to 0.
                            if (qol.IsPitySystemEnabled()) {
                                qol.RecordEnemyKill(enemyId, false);
                            }
                        }
                    }
                }
            }
        }
    }

    // Verified Room_Load (0x0800F9EC): pre-center destination camera when Fast
    // Room Transitions is enabled so RoomTransition_Update / RoomFadeTransition_Update
    // skips the multi-frame 8px/frame black-screen scroll loop cleanly.
    if (entryPc == Functions::ROOM_LOAD && g_activeEwram && g_activeEwramSize >= 0x20000) {
        auto& qol = aria::gameplay::QolSystem::Get();
        if (qol.IsFastDoorTransitionsEnabled()) {
            g_bios_hle_fast_decomp = 1;
            uint16_t camX = static_cast<uint16_t>(g_cpu.R[1] & 0xFFFFu);
            uint16_t camY = static_cast<uint16_t>(g_cpu.R[2] & 0xFFFFu);
            if (qol.PrepareFastRoomLoad(g_activeEwram, g_activeEwramSize, g_cpu.R[0], camX, camY)) {
                g_cpu.R[1] = camX;
                g_cpu.R[2] = camY;
            }
        }
    }

    // Verified SoulPickup_Create (0x0804459C): resets pity counter when an enemy
    // naturally drops a soul during Enemy_DropRewards, and runs opt-in Randomizer.
    if (entryPc == Functions::SOUL_PICKUP_CREATE) {
        if (g_inEnemyDropRewards && g_lastDropEnemyId < RomTables::ENEMY_COUNT) {
            aria::gameplay::QolSystem::Get().ResetPityCounter(g_lastDropEnemyId);
            g_inEnemyDropRewards = false;
        }
        aria::gameplay::PracticeRandomizer::Get().OnSoulPickupCreate(g_cpu.R);
    }

    // Opt-in Seeded Randomizer hooks on RoomEntity_Spawn (0x0800F1FC) & Pickup_CreateItem (0x08044054)
    if (entryPc == Functions::ROOM_ENTITY_SPAWN && g_activeEwram && g_activeEwramSize >= 0x20000) {
        aria::gameplay::PracticeRandomizer::Get().OnRoomEntitySpawn(
            g_cpu.R, g_activeEwram, g_activeEwramSize, g_romBuffer.data(), g_romBuffer.size());
    } else if (entryPc == Functions::PICKUP_CREATE_ITEM) {
        aria::gameplay::PracticeRandomizer::Get().OnPickupCreateItem(g_cpu.R);
    }

    // P6 Modding Engine function entry hook dispatch (inert when mods.enableMods == false)
    aria::mods::ModManager::Get().DispatchFunctionEntry(
        entryPc, g_cpu.R, g_activeEwram, g_activeEwramSize);

    // Verified PlaySong(u16 cmd) (0x080D7910): P8 replacement OST & audio state hook
    if (entryPc == Functions::PLAY_SONG) {
        aria::audio::AudioSystem::Get().OnPlaySong(static_cast<uint16_t>(g_cpu.R[0] & 0xFFFFu));
    }

    // Verified Obj_TransferToOam (0x0803E594): P7 frame-synchronous OAM snapshot,
    // HD quad generation, and opt-in native OAM masking immediately before VBlank
    // DMA uploads gOamBuffer[start..start+127] to OAM_BASE (strictly inert when disabled).
    if (entryPc == Functions::OBJ_TRANSFER_TO_OAM) {
        const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
        if (cfg.graphics.enableHdPack || cfg.graphics.hdPackDumpLiveAssets) {
            if (gba::GbaBus* bus = gbarecomp::active_bus()) {
                uint8_t* iwram = bus->iwram_ptr();
                if (iwram) {
                    const uint16_t objFlags = *reinterpret_cast<const uint16_t*>(iwram + Iwram::OBJ_STATE + 4u);
                    if ((objFlags & 1u) != 0u) {
                        const int16_t layeredCount = *reinterpret_cast<const int16_t*>(iwram + Iwram::OBJ_STATE + 2u);
                        int start = 0;
                        if (layeredCount > 0x80 && (objFlags & 2u) != 0u) {
                            start = std::clamp<int>(layeredCount - 0x80, 0, 0x80);
                        }
                        uint8_t* shadowWindow = iwram + Iwram::OAM_BUFFER + static_cast<size_t>(start) * 8u;
                        uint8_t unmaskedOam[1024];
                        std::memcpy(unmaskedOam, shadowWindow, sizeof(unmaskedOam));

                        aria::graphics::HdFrameInput hdIn;
                        hdIn.ewram = g_activeEwram ? g_activeEwram : bus->ewram_ptr();
                        hdIn.ewramSize = g_activeEwram ? g_activeEwramSize : aria::symbols::EWRAM_SIZE;
                        hdIn.iwram = iwram;
                        hdIn.iwramSize = aria::symbols::IWRAM_SIZE;
                        hdIn.vram = bus->vram_ptr();
                        hdIn.vramSize = aria::symbols::VRAM_SIZE;
                        hdIn.oam = unmaskedOam;
                        hdIn.oamSize = sizeof(unmaskedOam);
                        hdIn.pal = bus->pal_ptr();
                        hdIn.palSize = aria::symbols::PAL_SIZE;
                        hdIn.rom = g_romBuffer.data();
                        hdIn.romSize = g_romBuffer.size();
                        hdIn.dispCnt = bus_read_u16(aria::symbols::IO_BASE + 0x0000);
                        const bool wide = (cfg.display.aspectRatio == aria::config::AspectRatioMode::Widescreen_16_9);
                        hdIn.viewWidth = wide ? 284 : 240;
                        hdIn.extraLeft = wide ? 22 : 0;
                        hdIn.frameCount = g_currentFrameCount;

                        aria::graphics::HdOamMask oamMask;
                        std::vector<aria::graphics::HdDrawQuad> built;
                        aria::graphics::HdAssetPackManager::Get().BuildFrameDrawCommands(
                            hdIn, built,
                            (cfg.graphics.enableHdPack && cfg.graphics.hdPackMaskNativeOam) ? &oamMask : nullptr);

                        if (cfg.graphics.enableHdPack && cfg.graphics.hdPackMaskNativeOam && oamMask.Any()) {
                            aria::graphics::HdAssetPackManager::ApplyOamMaskToShadowBuffer(
                                shadowWindow, sizeof(unmaskedOam), oamMask);
                        }

                        std::lock_guard<std::mutex> lock(g_hdQuadsMutex);
                        g_hdDrawQuads = std::move(built);
                        g_hdOamTransferFrame = g_currentFrameCount;
                    }
                }
            }
        }
    }

#if defined(GBARECOMP_RUNTIME_UI)
    // Verified TextWindow_Begin / TextWindow_Close (0x08067934 / 0x08067898)
    if (entryPc == Functions::TEXT_WINDOW_BEGIN) {
        aria::graphics::HdUiSystem::Get().OnTextWindowBegin(
            static_cast<int32_t>(g_cpu.R[0]), g_currentFrameCount);
    } else if (entryPc == Functions::TEXT_WINDOW_CLOSE) {
        aria::graphics::HdUiSystem::Get().OnTextWindowClose();
    }

    if ((entryPc == Functions::BG_CMD_BUFFER_WRITE_STRING ||
         entryPc == Functions::BG_CMD_BUFFER_WRITE_STRING_DUP) && g_activeEwram) {
        uint16_t tileIndex = static_cast<uint16_t>(g_cpu.R[0]);
        uint16_t rowOffset = static_cast<uint16_t>(g_cpu.R[1]);
        uint8_t tileInfo = static_cast<uint8_t>(g_cpu.R[2]);
        uint32_t strPtr = g_cpu.R[3];
        const char* str = nullptr;
        if (strPtr >= aria::symbols::EWRAM_BASE && strPtr < aria::symbols::EWRAM_BASE + g_activeEwramSize) {
            str = reinterpret_cast<const char*>(g_activeEwram + (strPtr - aria::symbols::EWRAM_BASE));
        } else if (strPtr >= aria::symbols::ROM_BASE && strPtr < 0x0A000000u && !g_romBuffer.empty() &&
                   (strPtr - aria::symbols::ROM_BASE) < g_romBuffer.size()) {
            str = reinterpret_cast<const char*>(g_romBuffer.data() + (strPtr - aria::symbols::ROM_BASE));
        }
        if (str) {
            aria::graphics::HdUiSystem::Get().OnWriteString(tileIndex, rowOffset, tileInfo, str, g_currentFrameCount);
        }
    }
#endif
}

void AriaEwramFrameWrite(std::uint8_t* ewram, std::size_t ewramSize) {
    using namespace aria::symbols::cvaos_us;

    ++g_currentFrameCount;
    g_activeEwram = ewram;
    g_activeEwramSize = ewramSize;
    g_inEnemyDropRewards = false;
    // gbarecomp::run_game() resets process-wide hooks on startup (runtime.cpp:1147-1158);
    // keep AriaRecomp's function-entry and widescreen tilemap hooks installed every frame.
    if (!g_runtime_fn_entry_hook) {
        g_runtime_fn_entry_hook = AriaFunctionEntryHook;
    }
    if (!g_ws_tilemap_provider) {
        g_ws_tilemap_provider = &AriaTilemapProviderCallback;
    }
    aria::ui::TitleSettingsMenu::Get().SyncFromFrame(ewram, ewramSize);

    // Persist in-game View Mode toggles (240 Native 3:2 <-> 284 16:9 Widescreen) across restarts.
    {
        static unsigned s_lastSyncedViewWidth = 0;
        const unsigned curWidth = g_ws_view_width;
        if (curWidth >= 240u) {
            if (s_lastSyncedViewWidth != 0u && curWidth != s_lastSyncedViewWidth) {
                auto& dCfg = aria::config::ConfigSystem::Get().GetConfig().display;
                dCfg.aspectRatio = (curWidth > 240u)
                    ? aria::config::AspectRatioMode::Widescreen_16_9
                    : aria::config::AspectRatioMode::Authentic_3_2;
#if defined(GBARECOMP_RUNTIME_UI)
                aria::ui::SaveAndPushConfig();
#endif
            }
            s_lastSyncedViewWidth = curWidth;
        }
    }

    if (g_luckTemporarilyModified) {
        int16_t* luckPtr = reinterpret_cast<int16_t*>(
            ewram + aria::gameplay::qol_offsets::kPlayerLuckStat);
        *luckPtr = g_savedPlayerLuck;
        g_luckTemporarilyModified = false;
    }

    aria::gameplay::CheatSystem::Get().ApplyFrameCheats(
        ewram, ewramSize, nullptr, 0);
    // Runs on the guest thread at a frame boundary -- the only place a write
    // to guest memory is safe. The overlay's action callback merely queues a
    // grant; this is where it lands.
    aria::gameplay::GrantSystem::Get().ApplyPending(ewram, ewramSize);

    // P6 Modding Engine per-frame patches & hooks (strictly inert when disabled)
    aria::mods::ModManager::Get().DispatchFrame(ewram, ewramSize, g_currentFrameCount);

    // Practice Room/Boss Warper & Konami Developer Debug Menu launcher
    aria::gameplay::PracticeRandomizer::Get().ApplyPending(
        ewram, ewramSize, g_romBuffer.data(), g_romBuffer.size(),
        [](aria::gameplay::DebugMenuKind kind) {
            if (kind == aria::gameplay::DebugMenuKind::DebugRoom2229) return;
            if (g_romBuffer.size() < RomTables::DEBUG_FONT_EXTRA + RomTables::DEBUG_FONT_EXTRA_SZ) return;
            auto copyToBus = [](uint32_t dstAddr, const uint8_t* src, size_t len) {
                for (size_t i = 0; i + 4 <= len; i += 4) {
                    uint32_t w = 0;
                    std::memcpy(&w, src + i, 4);
                    bus_write_u32(dstAddr + static_cast<uint32_t>(i), w);
                }
            };
            // Mirrors GameModeDebugExitUpdate stage 0 (game_modes.c:308-312) so
            // text debug menus (Master/1967/2739/4531) render crisp text from any mode.
            copyToBus(aria::symbols::PAL_BASE, g_romBuffer.data() + RomTables::DEBUG_PALETTE, RomTables::DEBUG_PALETTE_SIZE);
            copyToBus(aria::symbols::VRAM_BASE + 0x6000u, g_romBuffer.data() + RomTables::DEBUG_FONT_TILES, RomTables::DEBUG_FONT_SIZE);
            copyToBus(aria::symbols::VRAM_BASE + 0x8000u, g_romBuffer.data() + RomTables::DEBUG_FONT_EXTRA, RomTables::DEBUG_FONT_EXTRA_SZ);
            for (uint32_t i = 0; i < 0x800u; i += 4) {
                bus_write_u32(aria::symbols::VRAM_BASE + 0xE000u + i, 0);
            }
            bus_write_u16(aria::symbols::IWRAM_BASE + Iwram::UNK_03002CB0, 0x0100u); // DCNT_BG0
            bus_write_u16(aria::symbols::IWRAM_BASE + Iwram::DISPLAY_REGISTERS, 0x1C00u); // bgCnt[0]
            bus_write_u16(aria::symbols::IWRAM_BASE + Iwram::DISPLAY_BLDCNT, 0);
            bus_write_u16(aria::symbols::IWRAM_BASE + Iwram::DISPLAY_BLDY, 0);
        });

    // 120/144+ Hz Sub-Frame Interpolation snapshot capture (60 Hz logic tick)
    if (aria::graphics::FrameInterpolation::Get().IsEnabled()) {
        aria::graphics::FrameInterpolation::Get().CaptureLogicTick(ewram, ewramSize);
    }

    // Online Soul Trade (TCP/LAN Multi-SIO Link Bridge + Direct Overlay Swap)
    if (aria::config::ConfigSystem::Get().GetConfig().network.enableSoulTradeNet) {
        aria::net::GuestLinkAccess linkAcc;
        linkAcc.readIwram = [](uint32_t off, uint8_t* dst, size_t len) {
            for (size_t i = 0; i < len; ++i) {
                dst[i] = bus_read_u8(aria::symbols::IWRAM_BASE + off + static_cast<uint32_t>(i));
            }
        };
        linkAcc.writeIwram = [](uint32_t off, const uint8_t* src, size_t len) {
            for (size_t i = 0; i < len; ++i) {
                bus_write_u8(aria::symbols::IWRAM_BASE + off + static_cast<uint32_t>(i), src[i]);
            }
        };
        linkAcc.writeIo16 = [](uint32_t ioOff, uint16_t val) {
            bus_write_u16(aria::symbols::IO_BASE + ioOff, val);
        };
        aria::net::SoulTradeNet::Get().SyncGuestFrame(linkAcc, ewram, ewramSize);
    }

    auto& qol = aria::gameplay::QolSystem::Get();
    uint16_t bldCnt = bus_read_u16(aria::symbols::IWRAM_BASE + Iwram::DISPLAY_BLDCNT);
    uint16_t bldY = bus_read_u16(ADDR_DISPLAY_BLDY);
    const uint16_t origBldY = bldY;
    aria::gameplay::GuestSramAccess sramAcc;
    sramAcc.read8 = [](uint32_t off) -> uint8_t {
        return bus_read_u8(aria::symbols::SRAM_BASE + off);
    };
    sramAcc.write8 = [](uint32_t off, uint8_t val) {
        bus_write_u8(aria::symbols::SRAM_BASE + off, val);
    };
    qol.Update(ewram, ewramSize, &bldY, &sramAcc);
    {
        const bool fastTransActive =
            qol.IsFastDoorTransitionsEnabled() &&
            ewram && ewramSize >= Ewram::SUB_MODE + 1 &&
            ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::InGame) &&
            (ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::RoomTransition) ||
             ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::RoomFadeTransition) ||
             ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::RoomJump));
        g_bios_hle_fast_decomp = fastTransActive ? 1 : 0;
    }
    aria::state::SaveStateBrowser::Get().PollForNewSaves(ewram, ewramSize);

    // P9 Accessibility (Reduce Screen Shake, Reduce Flashing, Hold-to-Turbo)
    aria::platform::AccessibilityAndDeck::Get().ApplyFrameAccessibility(
        ewram, ewramSize, &bldCnt, &bldY, g_currentFrameCount);
    if (bldY != origBldY) {
        bus_write_u16(ADDR_DISPLAY_BLDY, bldY);
    }

    // P9 Performance Profiler & Crash Diagnostics breadcrumbs + Achievements polling
    {
        aria::platform::GuestBreadcrumb crumb;
        crumb.frameCount = g_currentFrameCount;
        if (ewram && ewramSize >= Ewram::EWRAM_STRUCT_END) {
            crumb.gameMode = ewram[Ewram::GAME_MODE];
            crumb.subMode = ewram[Ewram::SUB_MODE];
            crumb.areaId = ewram[Ewram::CURRENT_AREA];
            crumb.roomId = ewram[Ewram::CURRENT_ROOM];
        }
        crumb.guestPc = g_cpu.R[15];
        aria::platform::Diagnostics::Get().UpdateBreadcrumb(crumb);
        aria::platform::Diagnostics::Get().RecordHostPresent();

        const bool cheatsOn = aria::config::ConfigSystem::Get().GetConfig().cheats.AnyActiveCheat();
        aria::gameplay::AchievementSystem::Get().UpdateFromGuest(ewram, ewramSize, cheatsOn);
    }

    // P8 Audio & Replacement Soundtrack sync (independent native BGM/SFX mixer
    // and stereo WAV replacement streaming synchronized with gCurrentSong/gMPlayVolume)
    {
        aria::audio::GuestIwramAccess iwramAcc;
        iwramAcc.read8 = [](uint32_t off) -> uint8_t {
            return bus_read_u8(aria::symbols::IWRAM_BASE + off);
        };
        iwramAcc.read16 = [](uint32_t off) -> uint16_t {
            return bus_read_u16(aria::symbols::IWRAM_BASE + off);
        };
        iwramAcc.write8 = [](uint32_t off, uint8_t v) {
            bus_write_u8(aria::symbols::IWRAM_BASE + off, v);
        };
        auto& audioSys = aria::audio::AudioSystem::Get();
        audioSys.SyncGuestAudio(iwramAcc, g_windowFocused.load(std::memory_order_relaxed));
        aria::audio::SdlAudioOutput::Get().UpdatePlaybackState(audioSys.IsReplacementAudioActive());
    }

    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();

    // P7 Modular HD Asset Replacement Pipeline (strictly zero-work when disabled;
    // skipped here if Obj_TransferToOam already generated this frame's quads & OAM mask)
    if (cfg.graphics.enableHdPack || cfg.graphics.hdPackDumpLiveAssets) {
        const bool alreadyBuilt = (g_hdOamTransferFrame == g_currentFrameCount);
        if (!alreadyBuilt) {
            if (gba::GbaBus* bus = gbarecomp::active_bus()) {
                aria::graphics::HdFrameInput hdIn;
                hdIn.ewram = ewram;
                hdIn.ewramSize = ewramSize;
                hdIn.iwram = bus->iwram_ptr();
                hdIn.iwramSize = aria::symbols::IWRAM_SIZE;
                hdIn.vram = bus->vram_ptr();
                hdIn.vramSize = aria::symbols::VRAM_SIZE;
                hdIn.oam = bus->oam_ptr();
                hdIn.oamSize = aria::symbols::OAM_SIZE;
                hdIn.pal = bus->pal_ptr();
                hdIn.palSize = aria::symbols::PAL_SIZE;
                hdIn.rom = g_romBuffer.data();
                hdIn.romSize = g_romBuffer.size();
                hdIn.dispCnt = bus_read_u16(aria::symbols::IO_BASE + 0x0000);
                const bool wide = (cfg.display.aspectRatio == aria::config::AspectRatioMode::Widescreen_16_9);
                hdIn.viewWidth = wide ? 284 : 240;
                hdIn.extraLeft = wide ? 22 : 0;
                hdIn.frameCount = g_currentFrameCount;

                std::vector<aria::graphics::HdDrawQuad> built;
                aria::graphics::HdAssetPackManager::Get().BuildFrameDrawCommands(hdIn, built, nullptr);
                std::lock_guard<std::mutex> lock(g_hdQuadsMutex);
                g_hdDrawQuads = std::move(built);
            }
        }
    } else {
        std::lock_guard<std::mutex> lock(g_hdQuadsMutex);
        g_hdDrawQuads.clear();
    }

#if defined(GBARECOMP_RUNTIME_UI)
    // True HD Dialogue state sync directly from guest EWRAM + ROM
    if (cfg.graphics.hdFonts || cfg.graphics.hdDialogueBox) {
        aria::graphics::HdUiSystem::Get().SyncDialogueFromGuest(
            ewram, ewramSize, g_romBuffer.data(), g_romBuffer.size(), g_currentFrameCount);
    }
#endif

    // Combat Overlay (Enemy HP bars / Weaknesses / Hitboxes): snapshot IWRAM
    // hitbox region [0x01A48..0x020D8) only when at least one overlay is active.
    const bool wantEnemyOverlay = cfg.gameplay.showEnemyHpBars;
    const bool wantHitboxOverlay = cfg.developer.showHitboxes;
    if (wantEnemyOverlay || wantHitboxOverlay) {
        constexpr uint32_t kStart = Iwram::PLAYER_ATTACK_RECT; // 0x01A48
        constexpr uint32_t kEnd = Iwram::ENTITY_BOXES +
            static_cast<uint32_t>(Iwram::ENTITY_BOX_COUNT * Iwram::ENTITY_BOX_SIZE); // 0x020D8
        if (g_iwramSnapshot.size() < kEnd) g_iwramSnapshot.resize(kEnd, 0);
        for (uint32_t off = kStart; off < kEnd; off += 4) {
            const uint32_t w = bus_read_u32(aria::symbols::IWRAM_BASE + off);
            std::memcpy(g_iwramSnapshot.data() + off, &w, sizeof(w));
        }
        aria::graphics::CombatOverlay::Get().UpdateFromGuest(
            ewram, ewramSize, g_iwramSnapshot.data(), g_iwramSnapshot.size(),
            g_romBuffer.data(), g_romBuffer.size(),
            wantEnemyOverlay, wantHitboxOverlay);
    } else {
        aria::graphics::CombatOverlay::Get().Clear();
    }

    const bool canCycleLoadoutLive =
        (ewramSize >= 0x20000) &&
        (ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::InGame)) &&
        (ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::Playing)) &&
        (ewram[Ewram::CURRENT_CHARACTER] == 0);

#if defined(GBARECOMP_RUNTIME_UI)
    // Check Keyboard Hotkeys (conflict-free with gbarecomp's Q=SkipDialogue and L2=Rewind)
    static bool s_prevNextLoadoutKey = false;
    static bool s_prevPrevLoadoutKey = false;
    static bool s_prevMKey = false;
    static bool s_prevHKey = false;
    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    if (ks) {
        const bool nextLoadoutKey = (ks[SDL_SCANCODE_E] != 0) || (ks[SDL_SCANCODE_RIGHTBRACKET] != 0);
        if (nextLoadoutKey && !s_prevNextLoadoutKey && canCycleLoadoutLive) {
            qol.CycleLoadout(ewram, ewramSize, 1);
        }
        s_prevNextLoadoutKey = nextLoadoutKey;

        const bool prevLoadoutKey = (ks[SDL_SCANCODE_LEFTBRACKET] != 0);
        if (prevLoadoutKey && !s_prevPrevLoadoutKey && canCycleLoadoutLive) {
            qol.CycleLoadout(ewram, ewramSize, -1);
        }
        s_prevPrevLoadoutKey = prevLoadoutKey;

        const bool shiftHeld = (ks[SDL_SCANCODE_LSHIFT] != 0 || ks[SDL_SCANCODE_RSHIFT] != 0);
        bool mKey = (ks[SDL_SCANCODE_M] != 0) && !shiftHeld;
        if (mKey && !s_prevMKey) {
            auto& gpCfg = aria::config::ConfigSystem::Get().GetConfig().gameplay;
            gpCfg.transparentMiniMap = !gpCfg.transparentMiniMap;
            aria::ui::SaveAndPushConfig();
        }
        s_prevMKey = mKey;

        static bool s_prevCastleMapKey = false;
        bool castleMapKey = (ks[SDL_SCANCODE_N] != 0) || (shiftHeld && (ks[SDL_SCANCODE_M] != 0));
        if (castleMapKey && !s_prevCastleMapKey) {
            auto& gpCfg = aria::config::ConfigSystem::Get().GetConfig().gameplay;
            gpCfg.showInteractiveCastleMap = !gpCfg.showInteractiveCastleMap;
            aria::ui::SaveAndPushConfig();
        }
        s_prevCastleMapKey = castleMapKey;

        static bool s_prevBKey = false;
        bool bKey = (ks[SDL_SCANCODE_B] != 0);
        if (bKey && !s_prevBKey) {
            auto& gcfg = aria::config::ConfigSystem::Get().GetConfig().graphics;
            gcfg.hdBackgrounds = !gcfg.hdBackgrounds;
            std::cout << "[INFO] HD Background " << (gcfg.hdBackgrounds ? "ENABLED" : "DISABLED") << "\n";
        }
        s_prevBKey = bKey;

        bool hKey = (ks[SDL_SCANCODE_H] != 0);
        if (hKey && !s_prevHKey) {
            auto& dcfg = aria::config::ConfigSystem::Get().GetConfig().developer;
            dcfg.showHitboxes = !dcfg.showHitboxes;
            std::cout << "[INFO] Hitbox Viewer " << (dcfg.showHitboxes ? "ENABLED" : "DISABLED") << "\n";
        }
        s_prevHKey = hKey;

        static bool s_prevF10Key = false;
        bool f10Key = (ks[SDL_SCANCODE_F10] != 0);
        if (f10Key && !s_prevF10Key) {
            auto& dcfg = aria::config::ConfigSystem::Get().GetConfig().developer;
            dcfg.showQuickOverlay = !dcfg.showQuickOverlay;
            aria::ui::SaveAndPushConfig();
        }
        s_prevF10Key = f10Key;

        static bool s_prevF11Key = false;
        bool f11Key = (ks[SDL_SCANCODE_F11] != 0);
        if (f11Key && !s_prevF11Key) {
            auto& dcfg = aria::config::ConfigSystem::Get().GetConfig().developer;
            dcfg.showPerfProfiler = !dcfg.showPerfProfiler;
            aria::ui::SaveAndPushConfig();
        }
        s_prevF11Key = f11Key;

        static bool s_prevF12Key = false;
        bool f12Key = (ks[SDL_SCANCODE_F12] != 0);
        if (f12Key && !s_prevF12Key) {
            auto& scfg = aria::config::ConfigSystem::Get().GetConfig().saveStates;
            scfg.showSaveStateBrowser = !scfg.showSaveStateBrowser;
            aria::ui::SaveAndPushConfig();
        }
        s_prevF12Key = f12Key;

        static bool s_prevCtrlS = false;
        const bool ctrlHeld = (ks[SDL_SCANCODE_LCTRL] != 0 || ks[SDL_SCANCODE_RCTRL] != 0);
        const bool ctrlS = ctrlHeld && (ks[SDL_SCANCODE_S] != 0);
        if (ctrlS && !s_prevCtrlS &&
            aria::config::ConfigSystem::Get().GetConfig().gameplay.allowSaveAnywhere) {
            qol.RequestSaveAnywhere();
        }
        s_prevCtrlS = ctrlS;
    }

    // Check Controller Right-Stick Click (R3 without L3) for Quick Loadout Swap.
    // Uses SDL_GameControllerFromPlayerIndex(0) so we never leak SDL_GameControllerOpen
    // handles per frame, and avoids colliding with L2/LT (bound to Rewind) or L3+R3 (Settings).
    static bool s_prevR3Swap = false;
    if (SDL_GameController* pad = SDL_GameControllerFromPlayerIndex(0)) {
        const bool l3Down = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSTICK) != 0;
        const bool r3Down = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSTICK) != 0;
        const bool r3Only = r3Down && !l3Down;
        if (r3Only && !s_prevR3Swap && canCycleLoadoutLive) {
            qol.CycleLoadout(ewram, ewramSize, 1);
        }
        s_prevR3Swap = r3Down;
    } else {
        s_prevR3Swap = false;
    }
#endif

    // GBA In-Game Input Combo (L held + Select newly pressed)
    if (canCycleLoadoutLive) {
        uint16_t heldInput = *reinterpret_cast<const uint16_t*>(ewram + 0x00014);
        uint16_t newInput  = *reinterpret_cast<const uint16_t*>(ewram + 0x00016);
        // Bit 9: L, Bit 2: Select
        if ((heldInput & (1 << 9)) && (newInput & (1 << 2))) {
            qol.CycleLoadout(ewram, ewramSize, 1);
        }
    }
}

#if defined(GBARECOMP_RUNTIME_UI)
void AriaImGuiOverlayRender() {
    auto& qol = aria::gameplay::QolSystem::Get();
    g_windowFocused.store(
        SDL_GetKeyboardFocus() != nullptr || SDL_GetMouseFocus() != nullptr,
        std::memory_order_relaxed);
    ImGuiIO& io = ImGui::GetIO();
    float displayW = io.DisplaySize.x;
    float displayH = io.DisplaySize.y;
    if (displayW <= 0.0f || displayH <= 0.0f) return;

    // 1. Quick Loadout Preset Banner Notification
    if (qol.HasRecentLoadoutChange()) {
        float ratio = qol.GetNotificationRemainingRatio();
        float alpha = std::min(1.0f, ratio * 2.0f);
        ImGui::SetNextWindowPos(ImVec2(displayW * 0.5f, 20.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.85f * alpha);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.8f, 0.2f, alpha));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, alpha));
        if (ImGui::Begin("##LoadoutNotification", nullptr, flags)) {
            ImGui::TextUnformatted(qol.GetActiveLoadoutNotification().c_str());
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
    }

    const bool inGameMode = g_activeEwram && g_activeEwramSize >= 0x20000 &&
        g_activeEwram[aria::symbols::cvaos_us::Ewram::GAME_MODE] ==
            static_cast<uint8_t>(aria::symbols::cvaos_us::TopGameMode::InGame);
    const uint8_t inGameSubMode = inGameMode
        ? g_activeEwram[aria::symbols::cvaos_us::Ewram::SUB_MODE]
        : 0u;
    const bool playingSubMode = inGameMode &&
        (inGameSubMode == static_cast<uint8_t>(aria::symbols::cvaos_us::InGameSubMode::Playing));
    const bool miniMapSubMode = inGameMode &&
        (inGameSubMode == static_cast<uint8_t>(aria::symbols::cvaos_us::InGameSubMode::Playing) ||
         inGameSubMode == static_cast<uint8_t>(aria::symbols::cvaos_us::InGameSubMode::RoomTransition));

    // 2. Transparent Mini-Map Overlay (only during active exploration, never over Pause/Map menus)
    if (miniMapSubMode && qol.IsTransparentMiniMapEnabled()) {
        int playerX = 0, playerY = 0;
        std::vector<aria::gameplay::MiniMapCell> cells;
        qol.QueryLocalMiniMap(g_activeEwram, g_activeEwramSize, playerX, playerY, cells);

        ImGui::SetNextWindowPos(ImVec2(displayW - 16.0f, 16.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowBgAlpha(qol.GetConfig().miniMapOpacity);
        ImGuiWindowFlags mapFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                    ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##MiniMapOverlay", nullptr, mapFlags)) {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            constexpr float kCellSize = 10.0f;
            constexpr float kCellSpacing = 1.0f;
            constexpr float kCellPitch = kCellSize + kCellSpacing;

            const float mapWidth = 9 * kCellPitch;
            const float mapHeight = 9 * kCellPitch;
            ImGui::Dummy(ImVec2(mapWidth, mapHeight));

            // Draw subtle 9x9 background grid so the minimap frame is legible even in unmapped zones
            for (int gy = 0; gy < 9; ++gy) {
                for (int gx = 0; gx < 9; ++gx) {
                    ImVec2 gMin(p0.x + gx * kCellPitch, p0.y + gy * kCellPitch);
                    ImVec2 gMax(gMin.x + kCellSize, gMin.y + kCellSize);
                    drawList->AddRect(gMin, gMax, IM_COL32(70, 80, 105, 55), 1.5f);
                }
            }

            bool playerCellDrawn = false;
            for (const auto& cell : cells) {
                int relX = cell.x - (playerX - 4);
                int relY = cell.y - (playerY - 4);
                if (relX < 0 || relX >= 9 || relY < 0 || relY >= 9) continue;

                ImVec2 cellMin(p0.x + relX * kCellPitch, p0.y + relY * kCellPitch);
                ImVec2 cellMax(cellMin.x + kCellSize, cellMin.y + kCellSize);

                if (cell.isSaveRoom && (cell.visited || cell.revealed)) {
                    drawList->AddRectFilled(cellMin, cellMax, IM_COL32(215, 45, 55, 225), 2.0f);
                } else if (cell.isWarpRoom && (cell.visited || cell.revealed)) {
                    drawList->AddRectFilled(cellMin, cellMax, IM_COL32(225, 195, 40, 225), 2.0f);
                } else if (cell.visited) {
                    drawList->AddRectFilled(cellMin, cellMax, IM_COL32(45, 118, 230, 215), 2.0f);
                } else if (cell.revealed) {
                    drawList->AddRectFilled(cellMin, cellMax, IM_COL32(90, 95, 110, 175), 2.0f);
                }
                drawList->AddRect(cellMin, cellMax, IM_COL32(205, 225, 255, 160), 2.0f);

                if (cell.x == playerX && cell.y == playerY) {
                    playerCellDrawn = true;
                }
            }

            // Always draw the current cell highlight + player indicator at center (4, 4),
            // including in areas like Chaotic Realm / Boss Rush that don't mark mapCells.
            ImVec2 pCellMin(p0.x + 4 * kCellPitch, p0.y + 4 * kCellPitch);
            ImVec2 pCellMax(pCellMin.x + kCellSize, pCellMin.y + kCellSize);
            if (!playerCellDrawn) {
                drawList->AddRectFilled(pCellMin, pCellMax, IM_COL32(45, 118, 230, 140), 2.0f);
                drawList->AddRect(pCellMin, pCellMax, IM_COL32(230, 240, 255, 200), 2.0f);
            }
            ImVec2 center((pCellMin.x + pCellMax.x) * 0.5f, (pCellMin.y + pCellMax.y) * 0.5f);
            drawList->AddCircleFilled(center, 3.5f, IM_COL32(255, 225, 30, 255));
        }
        ImGui::End();
    }

    // 3. Enemy Soul Indicator Badge (only visible while targeting an enemy; fades out cleanly)
    if (playingSubMode && qol.IsEnemySoulIndicatorsEnabled() && qol.HasRecentEnemy()) {
        ImGui::SetNextWindowPos(ImVec2(16.0f, displayH - 16.0f), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.75f);
        ImGuiWindowFlags soulFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                     ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##SoulIndicatorOverlay", nullptr, soulFlags)) {
            uint16_t enemyId = qol.GetRecentTargetEnemy();
            int soulCount = qol.GetEnemySoulCount(g_activeEwram, g_activeEwramSize, enemyId);
            uint32_t language = *reinterpret_cast<const uint32_t*>(
                g_activeEwram + aria::symbols::cvaos_us::Ewram::LANGUAGE);
            std::string enemyName = qol.GetEnemyName(enemyId, language);
            ImGui::TextColored(ImVec4(0.8f, 0.4f, 1.0f, 1.0f), "Target: %s", enemyName.c_str());
            ImGui::SameLine();
            if (soulCount > 0) {
                ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "[Soul: %d/9]", soulCount);
            } else {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "[Soul: 0/9 Uncollected]");
            }
            if (qol.GetConfig().showEnemyWeaknesses && !g_romBuffer.empty() &&
                enemyId < aria::symbols::cvaos_us::RomTables::ENEMY_COUNT) {
                using namespace aria::symbols::cvaos_us;
                const size_t tplOff = RomTables::ENEMY_DATA +
                    static_cast<size_t>(enemyId) * RomTables::ENEMY_ENTRY_SIZE;
                if (tplOff + RomTables::ENEMY_ENTRY_SIZE <= g_romBuffer.size()) {
                    uint16_t weakMask = 0, resMask = 0;
                    std::memcpy(&weakMask, g_romBuffer.data() + tplOff + EnemyTemplateOffsets::WEAKNESS, 2);
                    std::memcpy(&resMask, g_romBuffer.data() + tplOff + EnemyTemplateOffsets::RESIST, 2);
                    const auto weaks = aria::graphics::CombatOverlay::FormatAttributeTags(weakMask);
                    const auto resists = aria::graphics::CombatOverlay::FormatAttributeTags(resMask);
                    if (!weaks.empty() || !resists.empty()) {
                        std::string line;
                        if (!weaks.empty()) {
                            line += "Weak:";
                            for (const auto& t : weaks) { line += ' '; line += t.shortCode; }
                        }
                        if (!resists.empty()) {
                            if (!line.empty()) line += "  |  ";
                            line += "Res:";
                            for (const auto& t : resists) { line += ' '; line += t.shortCode; }
                        }
                        ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.55f, 1.0f), "%s", line.c_str());
                    }
                }
            }
        }
        ImGui::End();
    }

    // 4. Authentic Physical Display Filter, Combat Overlays & HD Vector Typography
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    int baseW = (g_ws_view_width >= 240u && g_ws_view_width <= 480u)
        ? static_cast<int>(g_ws_view_width)
        : ((cfg.display.aspectRatio == aria::config::AspectRatioMode::Widescreen_16_9) ? kView16x9Width : 240);
    int baseH = 160;

    float vpX = 0.0f, vpY = 0.0f, vpW = displayW, vpH = displayH;
    int rectX = 0, rectY = 0, rectW = 0, rectH = 0;
    if (gbarecomp::HostWindow::get_active_presentation_rect(&rectX, &rectY, &rectW, &rectH)) {
        vpX = static_cast<float>(rectX);
        vpY = static_cast<float>(rectY);
        vpW = static_cast<float>(rectW);
        vpH = static_cast<float>(rectH);
    } else {
        float scale = std::min(displayW / static_cast<float>(baseW), displayH / static_cast<float>(baseH));
        if (cfg.display.integerScaling) {
            scale = std::max(1.0f, std::floor(scale));
        }
        vpW = baseW * scale;
        vpH = baseH * scale;
        vpX = (displayW - vpW) * 0.5f;
        vpY = (displayH - vpH) * 0.5f;
    }

    ImDrawList* bgDrawList = ImGui::GetBackgroundDrawList();
    ImDrawList* fgDrawList = ImGui::GetForegroundDrawList();

    // P7 Modular HD Asset Replacement Quads (native host resolution behind HUD/menus)
    if (cfg.graphics.enableHdPack) {
        std::vector<aria::graphics::HdDrawQuad> quadsCopy;
        {
            std::lock_guard<std::mutex> lock(g_hdQuadsMutex);
            quadsCopy = g_hdDrawQuads;
        }
        if (!quadsCopy.empty()) {
            aria::graphics::HdAssetRenderer::Get().RenderQuads(
                bgDrawList, quadsCopy, vpX, vpY, vpW, vpH, baseW, baseH,
                cfg.graphics.hdPackLinearFilter);
        }
    }

    if (cfg.display.displayFilter != aria::config::DisplayFilter::None) {
        aria::graphics::DisplayFilterRenderer::Get().RenderFilter(
            fgDrawList, vpX, vpY, vpW, vpH, cfg.display.displayFilter, baseW, baseH);
    }

    if (cfg.gameplay.showEnemyHpBars || cfg.developer.showHitboxes) {
        aria::graphics::RenderCombatOverlayImGui(
            fgDrawList, vpX, vpY, vpW, vpH, baseW, baseH,
            cfg.gameplay.showEnemyHpBars,
            cfg.gameplay.showEnemyWeaknesses,
            cfg.developer.showHitboxes);
    }

    if (cfg.graphics.hdFonts || cfg.graphics.hdDialogueBox) {
        aria::graphics::HdUiSystem::Get().RenderOverlay(
            fgDrawList, vpX, vpY, vpW, vpH, baseW, baseH, g_currentFrameCount,
            cfg.graphics.hdFonts, cfg.graphics.hdDialogueBox);
    }

    aria::ui::RenderTitleSettingsMenuOverlay(
        vpX, vpY, vpW, vpH, baseW, baseH,
        gbarecomp::HostWindow::is_active_runtime_ui_open());

    // 5. Interactive Quick Feature Overlay [F10], Performance Profiler [F11], Visual Save-State Browser [F12], Interactive Castle Map [N / Shift+M], and Achievement Toasts
    aria::ui::PollInGameRomPicker(g_exeDir);
    aria::ui::RenderPerfProfilerHud();
    aria::ui::RenderAchievementToastHud();
    aria::ui::RenderStandaloneSaveStateBrowserWindow(g_activeEwram, g_activeEwramSize);
    aria::ui::RenderCastleTrackerWindow(g_activeEwram, g_activeEwramSize);
    aria::ui::RenderFeatureOverlayMenu(g_activeEwram, g_activeEwramSize);
}
#endif
} // namespace

namespace {
void EnsureCleanroomBiosExists(const std::string& path) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::vector<uint8_t> data(16384, 0);
    *reinterpret_cast<uint32_t*>(&data[0x00]) = 0xEA000006; // b 0x20
    *reinterpret_cast<uint32_t*>(&data[0x04]) = 0xEAFFFFFE; // b .
    *reinterpret_cast<uint32_t*>(&data[0x08]) = 0xEA000007; // b 0x2C (SWI)
    *reinterpret_cast<uint32_t*>(&data[0x0C]) = 0xEAFFFFFE; // b .
    *reinterpret_cast<uint32_t*>(&data[0x10]) = 0xEAFFFFFE; // b .
    *reinterpret_cast<uint32_t*>(&data[0x14]) = 0x00000000;
    *reinterpret_cast<uint32_t*>(&data[0x18]) = 0xEA000004; // b 0x30 (IRQ)
    *reinterpret_cast<uint32_t*>(&data[0x1C]) = 0xEAFFFFFE; // b .

    // Reset code -> branch to Cartridge Entry (0x08000000)
    *reinterpret_cast<uint32_t*>(&data[0x20]) = 0xE59F0000; // ldr r0, [pc] (0x28)
    *reinterpret_cast<uint32_t*>(&data[0x24]) = 0xE12FFF10; // bx r0
    *reinterpret_cast<uint32_t*>(&data[0x28]) = 0x08000000; // Cartridge entry

    // SWI return stub at 0x2C
    *reinterpret_cast<uint32_t*>(&data[0x2C]) = 0xE1B0F00E; // movs pc, lr

    // IRQ Handler at 0x30
    *reinterpret_cast<uint32_t*>(&data[0x30]) = 0xE92D500F; // push {r0-r3, r12, lr}
    *reinterpret_cast<uint32_t*>(&data[0x34]) = 0xE59F3010; // ldr r3, [pc, #16] -> loads 0x4C (0x03007FFC)
    *reinterpret_cast<uint32_t*>(&data[0x38]) = 0xE5933000; // ldr r3, [r3]
    *reinterpret_cast<uint32_t*>(&data[0x3C]) = 0xE1A0E00F; // mov lr, pc (LR = 0x44)
    *reinterpret_cast<uint32_t*>(&data[0x40]) = 0xE12FFF13; // bx r3 (jump to user handler)
    *reinterpret_cast<uint32_t*>(&data[0x44]) = 0xE8BD500F; // pop {r0-r3, r12, lr}
    *reinterpret_cast<uint32_t*>(&data[0x48]) = 0xE25EF004; // subs pc, lr, #4
    *reinterpret_cast<uint32_t*>(&data[0x4C]) = 0x03007FFC; // pointer literal 0x03007FFC

    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
}
} // namespace

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
// Launcher state — the config, the cleanroom BIOS and its sidecar — belongs
// next to the executable, not in the working directory. See RomPicker::GetExecutableDir.
std::filesystem::path ExecutableDir(const char* argv0) {
    return aria::platform::RomPicker::GetExecutableDir(argv0);
}

std::string ToAbsolute(const std::string& path) {
    return aria::platform::RomPicker::ToAbsolutePath(path);
}

void ShowErrorMessageBox(const std::string& title, const std::string& message) {
    aria::platform::RomPicker::ShowErrorDialog(title, message);
}

bool PromptForVerifiedRomBlockingFallback(const std::filesystem::path& exeDir,
                                          std::string& outRomPath,
                                          aria::core::RomValidationResult& outValidation) {
    using aria::platform::NativePickerStatus;
    using aria::platform::RomPicker;
    const std::filesystem::path staging = exeDir / RomPicker::kAndroidStagingName;

    for (;;) {
        const auto picked = RomPicker::PickRomNativeBlocking(
            "Select Castlevania: Aria of Sorrow (USA) GBA ROM", exeDir, staging);

        if (picked.status == NativePickerStatus::Cancelled) {
            ShowErrorMessageBox(
                "AriaRecomp - ROM Required",
                "No ROM file was selected.\n\nAriaRecomp requires a legally dumped ROM of Castlevania: Aria of Sorrow (USA, Game Boy Advance) to run."
            );
            return false;
        }
        if (picked.status == NativePickerStatus::Unavailable ||
            picked.status == NativePickerStatus::Error) {
            const std::string detail = picked.errorMessage.empty()
                ? "No native file picker is available on this platform."
                : picked.errorMessage;
            ShowErrorMessageBox(
                "AriaRecomp - ROM Required",
                detail + "\n\nLaunch with --rom <path/to/rom.gba> or place your legally dumped Castlevania: Aria of Sorrow (USA).gba next to the executable."
            );
            return false;
        }
        if (picked.status != NativePickerStatus::Selected || picked.path.empty()) {
            return false;
        }

        const auto validation = aria::core::RomValidator::ValidateFile(picked.path);
        if (!validation.isValid) {
            RomPicker::CleanupTemporaryImport(picked.path, picked.isTemporaryImport);
            ShowErrorMessageBox(
                "AriaRecomp - Invalid ROM",
                validation.errorMessage + "\n\nPlease select a valid Castlevania: Aria of Sorrow (USA v1.0) .gba ROM."
            );
            continue;
        }

        std::string finalPath;
        std::string finalizeErr;
        if (!RomPicker::FinalizePickedRom(picked.path, picked.isTemporaryImport, exeDir,
                                          finalPath, finalizeErr)) {
            RomPicker::CleanupTemporaryImport(picked.path, picked.isTemporaryImport);
            ShowErrorMessageBox("AriaRecomp - ROM Import Failed", finalizeErr);
            continue;
        }

        outRomPath = finalPath;
        outValidation = validation;
        return true;
    }
}

bool AriaCustomTcpCommand(std::string_view req, std::string& out) {
    auto contains = [&](const char* tok) {
        return req.find(tok) != std::string_view::npos;
    };

    if (contains("\"get_game_state\"")) {
        if (!g_activeEwram || g_activeEwramSize < 0x20000) {
            out = "{\"ok\":false,\"error\":\"EWRAM not initialized\"}";
            return true;
        }
        using namespace aria::symbols::cvaos_us;
        uint8_t level = g_activeEwram[Ewram::CURRENT_LEVEL];
        int16_t hp = *reinterpret_cast<const int16_t*>(g_activeEwram + Ewram::CURRENT_HP);
        int16_t mp = *reinterpret_cast<const int16_t*>(g_activeEwram + Ewram::CURRENT_MP);
        uint16_t maxHp = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::MAX_HP);
        uint16_t maxMp = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::MAX_MP);
        uint16_t str = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::BASE_STATS + 0);
        uint16_t con = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::BASE_STATS + 2);
        uint16_t intStat = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::BASE_STATS + 4);
        uint16_t lck = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::BASE_STATS + 6);
        int16_t atk = *reinterpret_cast<const int16_t*>(g_activeEwram + Ewram::CURRENT_ATK);
        int16_t def = *reinterpret_cast<const int16_t*>(g_activeEwram + Ewram::CURRENT_DEF);
        uint32_t exp = *reinterpret_cast<const uint32_t*>(g_activeEwram + Ewram::CURRENT_EXP);
        uint32_t gold = *reinterpret_cast<const uint32_t*>(g_activeEwram + Ewram::CURRENT_GOLD);
        uint8_t weapon = g_activeEwram[Ewram::EQUIPPED_WEAPON];
        uint8_t redSoul = g_activeEwram[Ewram::EQUIPPED_RED_SOUL];
        uint8_t blueSoul = g_activeEwram[Ewram::EQUIPPED_BLUE_SOUL];
        uint8_t yellowSoul = g_activeEwram[Ewram::EQUIPPED_YELLOW_SOUL];
        uint8_t armor = g_activeEwram[Ewram::EQUIPPED_ARMOR];
        uint8_t accessory = g_activeEwram[Ewram::EQUIPPED_ACCESSORY];
        uint16_t totalSouls = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::TOTAL_SOULS);
        bool invincibility = (*reinterpret_cast<const uint32_t*>(g_activeEwram + Ewram::SOUL_STATE_FLAGS) &
                              SoulStateFlags::INVINCIBLE_GUARD) != 0;
        uint8_t area = g_activeEwram[Ewram::CURRENT_AREA];
        uint8_t room = g_activeEwram[Ewram::CURRENT_ROOM];
        uint8_t subMode = g_activeEwram[Ewram::SUB_MODE];
        uint16_t song = *reinterpret_cast<const uint16_t*>(g_activeEwram + Ewram::CURRENT_SONG);

        int ownedWeapons = 0;
        for (size_t i = 0; i < 0x3B; ++i) {
            if (g_activeEwram[0x132B4 + i] > 0) ++ownedWeapons;
        }

        int ownedItems = 0;
        for (size_t i = 0; i < 0x20; ++i) {
            if (g_activeEwram[0x13294 + i] > 0) ++ownedItems;
        }

        int activeEnemies = 0;
        for (size_t i = EntitySlots::OBJECT_FIRST; i <= EntitySlots::OBJECT_LAST; ++i) {
            uint32_t off = Ewram::ENTITY_ARRAY + static_cast<uint32_t>(i * Ewram::ENTITY_SIZE);
            if (off + Ewram::ENTITY_SIZE <= g_activeEwramSize) {
                uint32_t uf = *reinterpret_cast<const uint32_t*>(g_activeEwram + off + EntityOffsets::UPDATE_FUNC);
                uint8_t eid = g_activeEwram[off + EntityOffsets::ENEMY_ID];
                uint16_t ehp = *reinterpret_cast<const uint16_t*>(g_activeEwram + off + EntityOffsets::HP);
                if (uf != 0 && eid < RomTables::ENEMY_COUNT && ehp > 0) ++activeEnemies;
            }
        }

        char buf[640];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"level\":%u,\"hp\":%d,\"mp\":%d,\"max_hp\":%u,\"max_mp\":%u,"
            "\"str\":%u,\"con\":%u,\"int\":%u,\"lck\":%u,\"atk\":%d,\"def\":%d,\"exp\":%u,\"gold\":%u,"
            "\"weapon\":%u,\"red_soul\":%u,\"blue_soul\":%u,\"yellow_soul\":%u,"
            "\"armor\":%u,\"accessory\":%u,\"total_souls\":%u,\"invincibility\":%s,"
            "\"area\":%u,\"room\":%u,\"sub_mode\":%u,\"song\":%u,"
            "\"owned_weapons\":%d,\"owned_items\":%d,\"active_enemies\":%d}",
            level, hp, mp, maxHp, maxMp, str, con, intStat, lck, atk, def, exp, gold,
            weapon, redSoul, blueSoul, yellowSoul, armor, accessory, totalSouls,
            invincibility ? "true" : "false", area, room, subMode, song,
            ownedWeapons, ownedItems, activeEnemies);
        out = buf;
        return true;
    }

    if (contains("\"trigger_grant\"")) {
        auto& gs = aria::gameplay::GrantSystem::Get();
        if (contains("\"bullet_souls\"")) gs.Request(aria::gameplay::GrantKind::BulletSouls);
        else if (contains("\"guardian_souls\"")) gs.Request(aria::gameplay::GrantKind::GuardianSouls);
        else if (contains("\"enchant_souls\"")) gs.Request(aria::gameplay::GrantKind::EnchantSouls);
        else if (contains("\"ability_souls\"")) gs.Request(aria::gameplay::GrantKind::AbilitySouls);
        else if (contains("\"weapons\"")) gs.Request(aria::gameplay::GrantKind::Weapons);
        else if (contains("\"armor\"")) gs.Request(aria::gameplay::GrantKind::ArmorAndAccessories);
        else if (contains("\"consumables\"")) gs.Request(aria::gameplay::GrantKind::Consumables);
        else if (contains("\"reveal_map\"")) gs.Request(aria::gameplay::GrantKind::RevealMap);
        else if (contains("\"level_up_one\"")) gs.Request(aria::gameplay::GrantKind::LevelUpOne);
        out = "{\"ok\":true}";
        return true;
    }

    if (contains("\"set_level\"")) {
        size_t pos = req.find("\"level\"");
        if (pos != std::string_view::npos) {
            size_t colon = req.find(':', pos);
            if (colon != std::string_view::npos) {
                int lvl = std::atoi(req.data() + colon + 1);
                if (lvl >= 1 && lvl <= 99) {
                    aria::gameplay::GrantSystem::Get().RequestSetLevel(lvl);
                    out = "{\"ok\":true,\"target_level\":" + std::to_string(lvl) + "}";
                    return true;
                }
            }
        }
        out = "{\"ok\":false,\"error\":\"invalid level\"}";
        return true;
    }

    if (contains("\"set_cheat\"")) {
        auto& cheats = aria::gameplay::CheatSystem::Get();
        auto cfg = cheats.GetConfig();
        cfg.enableCheats = true;
        if (contains("\"infinite_hp\"")) {
            cfg.infiniteHP = !contains("\"value\": false") && !contains("\"value\":false");
        }
        if (contains("\"infinite_mp\"")) {
            cfg.infiniteMP = !contains("\"value\": false") && !contains("\"value\":false");
        }
        if (contains("\"invincibility\"")) {
            cfg.invincibility = !contains("\"value\": false") && !contains("\"value\":false");
        }
        if (contains("\"one_hit_kill\"")) {
            cfg.oneHitKill = !contains("\"value\": false") && !contains("\"value\":false");
        }
        if (contains("\"guaranteed_souls\"")) {
            cfg.guaranteedSouls = !contains("\"value\": false") && !contains("\"value\":false");
        }
        if (contains("\"exp_multiplier\"")) {
            size_t pos = req.find("\"value\"");
            if (pos != std::string_view::npos) {
                size_t colon = req.find(':', pos);
                if (colon != std::string_view::npos) {
                    cfg.expMultiplier = static_cast<float>(std::atof(req.data() + colon + 1));
                }
            }
        }
        cheats.SetConfig(cfg);
        out = "{\"ok\":true}";
        return true;
    }

    if (contains("\"set_qol\"")) {
        auto& qol = aria::gameplay::QolSystem::Get();
        auto cfg = qol.GetConfig();
        auto boolValFor = [&](const char* key) -> bool {
            const std::string k = std::string("\"") + key + "\"";
            if (contains((k + ": false").c_str()) || contains((k + ":false").c_str())) return false;
            if (contains("\"value\": false") || contains("\"value\":false")) return false;
            return true;
        };
        if (contains("\"quick_loadouts\"")) {
            cfg.enableQuickLoadouts = boolValFor("quick_loadouts");
        }
        if (contains("\"fix_luck\"")) {
            cfg.fixLuckStat = boolValFor("fix_luck");
        }
        if (contains("\"soul_pity\"")) {
            cfg.farmPitySystem = boolValFor("soul_pity");
        }
        if (contains("\"transparent_minimap\"")) {
            cfg.transparentMiniMap = boolValFor("transparent_minimap");
        }
        if (contains("\"soul_indicators\"")) {
            cfg.enemySoulIndicators = boolValFor("soul_indicators");
        }
        if (contains("\"fast_doors\"")) {
            cfg.fastDoorTransitions = boolValFor("fast_doors");
        }
        if (contains("\"fast_text\"")) {
            cfg.fastText = boolValFor("fast_text");
        }
        qol.SetConfig(cfg);
        out = "{\"ok\":true}";
        return true;
    }

    if (contains("\"set_graphics\"")) {
        auto& gfx = aria::config::ConfigSystem::Get().GetConfig().graphics;
        if (contains("\"hd_background\"")) {
            bool val = true;
            if (contains("\"hd_background\": false") || contains("\"hd_background\":false") ||
                contains("\"value\": false") || contains("\"value\":false")) {
                val = false;
            }
            gfx.hdBackgrounds = val;
        }
        out = "{\"ok\":true,\"hd_background\":" + std::string(gfx.hdBackgrounds ? "true" : "false") + "}";
        return true;
    }

    if (contains("\"cycle_loadout\"")) {
        if (g_activeEwram && g_activeEwramSize >= 0x20000) {
            auto& qol = aria::gameplay::QolSystem::Get();
            qol.CycleLoadout(g_activeEwram, g_activeEwramSize, 1);
            out = "{\"ok\":true,\"active_slot\":" + std::to_string(qol.GetActiveLoadoutIndex()) +
                  ",\"has_notification\":" + (qol.HasRecentLoadoutChange() ? "true" : "false") +
                  ",\"notification\":\"" + qol.GetActiveLoadoutNotification() + "\"}";
            return true;
        }
        out = "{\"ok\":false,\"error\":\"EWRAM not ready\"}";
        return true;
    }

    if (contains("\"save_loadout\"")) {
        if (g_activeEwram && g_activeEwramSize >= 0x20000) {
            int slot = 0;
            size_t pos = req.find("\"slot\"");
            if (pos != std::string_view::npos) {
                size_t colon = req.find(':', pos);
                if (colon != std::string_view::npos) slot = std::atoi(req.data() + colon + 1);
            }
            auto& qol = aria::gameplay::QolSystem::Get();
            const bool ok = qol.SaveLoadoutSlot(g_activeEwram, g_activeEwramSize, slot);
            out = "{\"ok\":" + std::string(ok ? "true" : "false") +
                  ",\"slot\":" + std::to_string(slot) +
                  ",\"notification\":\"" + qol.GetActiveLoadoutNotification() + "\"}";
            return true;
        }
        out = "{\"ok\":false,\"error\":\"EWRAM not ready\"}";
        return true;
    }

    if (contains("\"equip_loadout\"")) {
        if (g_activeEwram && g_activeEwramSize >= 0x20000) {
            int slot = 0;
            size_t pos = req.find("\"slot\"");
            if (pos != std::string_view::npos) {
                size_t colon = req.find(':', pos);
                if (colon != std::string_view::npos) slot = std::atoi(req.data() + colon + 1);
            }
            auto& qol = aria::gameplay::QolSystem::Get();
            const bool ok = qol.EquipLoadoutSlot(g_activeEwram, g_activeEwramSize, slot);
            out = "{\"ok\":" + std::string(ok ? "true" : "false") +
                  ",\"active_slot\":" + std::to_string(qol.GetActiveLoadoutIndex()) +
                  ",\"notification\":\"" + qol.GetActiveLoadoutNotification() + "\"}";
            return true;
        }
        out = "{\"ok\":false,\"error\":\"EWRAM not ready\"}";
        return true;
    }

    if (contains("\"qol_status\"")) {
        auto& qol = aria::gameplay::QolSystem::Get();
        uint16_t enemyId = 0;
        size_t pos = req.find("\"enemy_id\"");
        if (pos != std::string_view::npos) {
            size_t colon = req.find(':', pos);
            if (colon != std::string_view::npos) enemyId = static_cast<uint16_t>(std::atoi(req.data() + colon + 1));
        }
        int px = 0, py = 0;
        std::vector<aria::gameplay::MiniMapCell> cells;
        if (g_activeEwram && g_activeEwramSize >= 0x20000) {
            qol.QueryLocalMiniMap(g_activeEwram, g_activeEwramSize, px, py, cells);
        }
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"active_loadout\":%d,\"has_loadout_notif\":%s,"
            "\"has_recent_enemy\":%s,\"dry_kills\":%u,\"pity_threshold\":%d,"
            "\"minimap_enabled\":%s,\"minimap_x\":%d,\"minimap_y\":%d,\"minimap_cells\":%zu}",
            qol.GetActiveLoadoutIndex(),
            qol.HasRecentLoadoutChange() ? "true" : "false",
            qol.HasRecentEnemy() ? "true" : "false",
            qol.GetEnemyDryKills(enemyId),
            qol.GetConfig().soulPityThreshold,
            qol.IsTransparentMiniMapEnabled() ? "true" : "false",
            px, py, cells.size());
        out = buf;
        return true;
    }

    if (contains("\"audio_status\"")) {
        const auto snap = aria::audio::AudioSystem::Get().GetStatusSnapshot();
        auto jsonEsc = [](const std::string& s) {
            std::string r;
            r.reserve(s.size());
            for (char c : s) {
                if (c == '"' || c == '\\') r.push_back('\\');
                if (static_cast<unsigned char>(c) >= 0x20) r.push_back(c);
            }
            return r;
        };
        char buf[512];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"mode\":%d,\"song_id\":%d,\"bgm_player\":%d,"
            "\"paused\":%s,\"replacement_playing\":%s,\"pack_tracks\":%zu,"
            "\"pack\":\"%s\",\"title\":\"%s\"}",
            static_cast<int>(snap.mode), snap.currentSongId, snap.bgmPlayerIndex,
            snap.guestPaused ? "true" : "false",
            snap.replacementPlaying ? "true" : "false",
            snap.loadedPackTrackCount,
            jsonEsc(snap.activePackName).c_str(),
            jsonEsc(snap.activeTrackTitle).c_str());
        out = buf;
        return true;
    }

    if (contains("\"dialogue_state\"")) {
        aria::graphics::DialogueSnapshot dlg;
        if (g_activeEwram && g_activeEwramSize >= 0x20000 && !g_romBuffer.empty()) {
            aria::graphics::HdDialogueParser::ExtractFromGuest(
                g_activeEwram, g_activeEwramSize, g_romBuffer.data(), g_romBuffer.size(), dlg);
        }
        auto jsonEsc = [](const std::string& s) {
            std::string r;
            r.reserve(s.size());
            for (char c : s) {
                if (c == '\n') { r += "\\n"; continue; }
                if (c == '"' || c == '\\') r.push_back('\\');
                if (static_cast<unsigned char>(c) >= 0x20) r.push_back(c);
            }
            return r;
        };
        out = "{\"ok\":true,\"active\":" + std::string(dlg.active ? "true" : "false") +
              ",\"waiting\":" + std::string(dlg.waitingForInput ? "true" : "false") +
              ",\"opening\":" + std::to_string(dlg.openingAmount) +
              ",\"speaker\":\"" + jsonEsc(dlg.speakerName) +
              "\",\"text\":\"" + jsonEsc(dlg.plainText) + "\"}";
        return true;
    }

    if (contains("\"combat_overlay\"")) {
        using namespace aria::symbols::cvaos_us;
        aria::graphics::CombatOverlaySnapshot snap;
        if (g_activeEwram && g_activeEwramSize >= 0x20000) {
            constexpr uint32_t kStart = Iwram::PLAYER_ATTACK_RECT;
            constexpr uint32_t kEnd = Iwram::ENTITY_BOXES +
                static_cast<uint32_t>(Iwram::ENTITY_BOX_COUNT * Iwram::ENTITY_BOX_SIZE);
            std::vector<uint8_t> iwramCopy(kEnd, 0);
            for (uint32_t off = kStart; off < kEnd; off += 4) {
                const uint32_t w = bus_read_u32(aria::symbols::IWRAM_BASE + off);
                std::memcpy(iwramCopy.data() + off, &w, sizeof(w));
            }
            aria::graphics::CombatOverlay::ExtractSnapshot(
                g_activeEwram, g_activeEwramSize, iwramCopy.data(), iwramCopy.size(),
                g_romBuffer.data(), g_romBuffer.size(), true, true, snap);
        }
        char buf[160];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"valid\":%s,\"enemy_count\":%zu,\"hitbox_count\":%zu}",
            snap.valid ? "true" : "false", snap.enemies.size(), snap.hitboxes.size());
        out = buf;
        return true;
    }

    if (contains("\"mod_status\"")) {
        const auto s = aria::mods::ModManager::Get().GetStatus();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"enabled\":%s,\"discovered\":%zu,\"active\":%zu,\"errors\":%zu,\"hooks\":%zu}",
            s.enabled ? "true" : "false", s.discoveredCount, s.activeCount, s.errorCount,
            s.registeredFunctionHooks + s.registeredFrameHooks);
        out = buf;
        return true;
    }

    if (contains("\"practice_status\"")) {
        const auto s = aria::gameplay::PracticeRandomizer::Get().GetStatus();
        char buf[320];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"practice\":%s,\"debug_menus\":%s,\"randomizer\":%s,\"seed\":%u,"
            "\"warps\":%llu,\"debug_launches\":%llu,\"rand_enemies\":%llu,\"rand_souls\":%llu,\"rand_items\":%llu}",
            s.practiceEnabled ? "true" : "false",
            s.debugMenusEnabled ? "true" : "false",
            s.randomizerEnabled ? "true" : "false",
            s.randomizerSeed,
            static_cast<unsigned long long>(s.warpsExecuted),
            static_cast<unsigned long long>(s.debugMenusLaunched),
            static_cast<unsigned long long>(s.enemiesRandomized),
            static_cast<unsigned long long>(s.soulsRandomized),
            static_cast<unsigned long long>(s.itemsRandomized));
        out = buf;
        return true;
    }

    if (contains("\"warp_preset\"")) {
        auto& pCfg = aria::config::ConfigSystem::Get().GetConfig().practice;
        pCfg.enablePracticeTools = true;
        aria::gameplay::PracticeRandomizer::Get().SetPracticeConfig(pCfg);
        size_t idx = 0;
        const auto pos = req.find("\"index\"");
        if (pos != std::string_view::npos) {
            const auto colon = req.find(':', pos);
            if (colon != std::string_view::npos) {
                idx = static_cast<size_t>(std::strtoul(req.data() + colon + 1, nullptr, 10));
            }
        }
        const bool ok = aria::gameplay::PracticeRandomizer::Get().RequestPresetWarp(idx, true);
        out = ok ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":false,\"queued\":false}";
        return true;
    }

    if (contains("\"debug_menu\"")) {
        auto& pCfg = aria::config::ConfigSystem::Get().GetConfig().practice;
        pCfg.enableDebugMenus = true;
        aria::gameplay::PracticeRandomizer::Get().SetPracticeConfig(pCfg);
        int kind = 0;
        const auto pos = req.find("\"kind\"");
        if (pos != std::string_view::npos) {
            const auto colon = req.find(':', pos);
            if (colon != std::string_view::npos) {
                kind = std::clamp(static_cast<int>(std::strtol(req.data() + colon + 1, nullptr, 10)), 0, 5);
            }
        }
        const bool ok = aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            static_cast<aria::gameplay::DebugMenuKind>(kind));
        out = ok ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":false,\"queued\":false}";
        return true;
    }

    if (contains("\"interp_status\"")) {
        if (contains("\"enable\":true") || contains("\"enable\": true")) {
            auto& dCfg = aria::config::ConfigSystem::Get().GetConfig().display;
            dCfg.frameInterpolation = true;
            if (dCfg.targetRefreshRate <= 60) dCfg.targetRefreshRate = 120;
            aria::graphics::FrameInterpolation::Get().SetEnabled(true, dCfg.targetRefreshRate);
        }
        const auto s = aria::graphics::FrameInterpolation::Get().GetStatus();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"enabled\":%s,\"hz\":%d,\"alpha\":%.3f,\"tracked\":%zu,\"moving\":%zu,\"ticks\":%llu}",
            s.enabled ? "true" : "false", s.targetRefreshRate, s.currentAlpha,
            s.trackedActiveEntities, s.movingEntities,
            static_cast<unsigned long long>(s.ticksCaptured));
        out = buf;
        return true;
    }

    if (contains("\"soul_trade_status\"")) {
        const auto s = aria::net::SoulTradeNet::Get().GetStatus();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"enabled\":%s,\"is_host\":%s,\"state\":%d,\"port\":%u,\"sent\":%llu,\"recv\":%llu}",
            s.enabled ? "true" : "false", s.isHost ? "true" : "false",
            static_cast<int>(s.state), static_cast<unsigned>(s.port),
            static_cast<unsigned long long>(s.packetsSent),
            static_cast<unsigned long long>(s.packetsReceived));
        out = buf;
        return true;
    }

    if (contains("\"p9_status\"")) {
        const auto perf = aria::platform::Diagnostics::Get().GetPerfSnapshot();
        const auto ach = aria::gameplay::AchievementSystem::Get().GetSummary();
        const auto acc = aria::platform::AccessibilityAndDeck::Get().GetTelemetry();
        const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
        const auto deck = aria::platform::AccessibilityAndDeck::DetectSteamDeck(
            cfg.display.windowWidth, cfg.display.windowHeight);
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"steam_deck\":%s,\"crash_handlers\":%s,\"perf_samples\":%zu,\"avg_fps\":%.1f,"
            "\"ach_unlocked\":%zu,\"ach_total\":%zu,\"ach_points\":%d,\"shakes_suppressed\":%llu,\"flashes_damped\":%llu}",
            deck.isSteamDeck ? "true" : "false",
            aria::platform::Diagnostics::Get().AreCrashHandlersInstalled() ? "true" : "false",
            perf.sampleCount, perf.avgFps,
            ach.unlockedCount, ach.totalCount, ach.unlockedPoints,
            static_cast<unsigned long long>(acc.shakesSuppressed),
            static_cast<unsigned long long>(acc.flashesDamped));
        out = buf;
        return true;
    }

    if (contains("\"export_diagnostics\"")) {
        const bool ok = aria::platform::Diagnostics::Get().WriteDiagnosticReport(
            "aria_diagnostics.log", "TCP Command");
        out = ok ? "{\"ok\":true,\"path\":\"aria_diagnostics.log\"}" : "{\"ok\":false}";
        return true;
    }

    if (contains("\"hd_pack_reload\"")) {
        auto& gCfg = aria::config::ConfigSystem::Get().GetConfig().graphics;
        if (contains("\"enable\":true") || contains("\"enable\": true")) {
            gCfg.enableHdPack = true;
        } else if (contains("\"enable\":false") || contains("\"enable\": false")) {
            gCfg.enableHdPack = false;
        }
        aria::graphics::HdAssetPackManager::Get().SetConfig(gCfg);
        const size_t found = aria::graphics::HdAssetPackManager::Get().ScanAndLoad();
        const auto s = aria::graphics::HdAssetPackManager::Get().GetSummary();
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"enabled\":%s,\"discovered\":%zu,\"pack_id\":\"%s\","
            "\"sprite_rules\":%zu,\"bg_rules\":%zu,\"ui_rules\":%zu,\"textures\":%zu}",
            s.enabled ? "true" : "false", found, s.activePackId.c_str(),
            s.spriteRuleCount, s.backgroundRuleCount, s.uiRuleCount, s.loadedTextureCount);
        out = buf;
        return true;
    }

    if (contains("\"hd_pack_status\"")) {
        const auto s = aria::graphics::HdAssetPackManager::Get().GetSummary();
        const auto& gCfg = aria::config::ConfigSystem::Get().GetConfig().graphics;
        aria::graphics::HdFontMetricsSummary fs;
#if defined(GBARECOMP_RUNTIME_UI)
        fs = aria::graphics::HdFontRenderer::Get().GetStatus();
#endif
        char buf[640];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"enabled\":%s,\"mask_native_oam\":%s,\"pack_id\":\"%s\",\"available\":%zu,"
            "\"sprite_rules\":%zu,\"bg_rules\":%zu,\"ui_rules\":%zu,\"textures\":%zu,"
            "\"bg_quads\":%zu,\"sprite_quads\":%zu,\"ui_quads\":%zu,\"masked_oam\":%zu,"
            "\"total_quads\":%llu,\"total_masked_oam\":%llu,\"dumped\":%zu,"
            "\"custom_ttf_enabled\":%s,\"ttf_loaded\":%s,\"ttf_family\":\"%s\","
            "\"ttf_glyphs\":%zu,\"ttf_atlas_w\":%d,\"ttf_atlas_h\":%d}",
            s.enabled ? "true" : "false",
            s.maskNativeOam ? "true" : "false",
            s.activePackId.c_str(), s.availablePacks.size(),
            s.spriteRuleCount, s.backgroundRuleCount, s.uiRuleCount, s.loadedTextureCount,
            s.lastFrameBgQuads, s.lastFrameSpriteQuads, s.lastFrameUiQuads, s.lastFrameMaskedOam,
            static_cast<unsigned long long>(s.totalQuadsRendered),
            static_cast<unsigned long long>(s.totalOamMasked),
            s.dumpedAssetCount,
            gCfg.enableCustomTtfFont ? "true" : "false",
            fs.loaded ? "true" : "false",
            fs.familyName.c_str(),
            fs.glyphCount, fs.atlasWidth, fs.atlasHeight);
        out = buf;
        return true;
    }

    if (contains("\"qol_retry_status\"")) {
        auto& qol = aria::gameplay::QolSystem::Get();
        const auto t = qol.GetTelemetry();
        char buf[384];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"has_room_cp\":%s,\"room_cp_area\":%u,\"room_cp_room\":%u,"
            "\"has_boss_cp\":%s,\"death_retries\":%llu,\"boss_retries\":%llu,"
            "\"manual_saves\":%llu,\"auto_saves\":%llu,\"seen_cutscenes\":%zu,\"skipped_cutscenes\":%llu}",
            t.hasRoomCheckpoint ? "true" : "false",
            static_cast<unsigned>(t.lastRoomArea), static_cast<unsigned>(t.lastRoomId),
            t.hasBossCheckpoint ? "true" : "false",
            static_cast<unsigned long long>(t.deathRetries),
            static_cast<unsigned long long>(t.bossRetries),
            static_cast<unsigned long long>(t.manualSaves),
            static_cast<unsigned long long>(t.autoSaves),
            t.seenCutscenesCount,
            static_cast<unsigned long long>(t.cutscenesSkipped));
        out = buf;
        return true;
    }

    if (contains("\"save_anywhere_now\"")) {
        auto& gCfg = aria::config::ConfigSystem::Get().GetConfig().gameplay;
        gCfg.allowSaveAnywhere = true;
        aria::gameplay::QolSystem::Get().SetConfig(gCfg);
        aria::gameplay::QolSystem::Get().RequestSaveAnywhere();
        out = "{\"ok\":true,\"queued\":true}";
        return true;
    }

    if (contains("\"save_browser_status\"")) {
        const auto slots = aria::state::SaveStateBrowser::Get().GetAllSlots();
        size_t occupied = 0, withMeta = 0, withThumbs = 0;
        for (const auto& s : slots) {
            if (s.exists) ++occupied;
            if (s.hasMetadata) ++withMeta;
            if (s.hasThumbnail) ++withThumbs;
        }
        char buf[192];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"total_slots\":%zu,\"occupied\":%zu,\"with_meta\":%zu,\"with_thumbs\":%zu}",
            slots.size(), occupied, withMeta, withThumbs);
        out = buf;
        return true;
    }

    if (contains("\"castle_tracker_status\"")) {
        auto& tracker = aria::gameplay::CastleTracker::Get();
        aria::gameplay::CastleProgressSnapshot snap;
        const bool evaluated = tracker.EvaluateLiveState(g_activeEwram, g_activeEwramSize, snap);
        char buf[512];
        std::snprintf(buf, sizeof(buf),
            "{\"ok\":true,\"indexed\":%s,\"evaluated\":%s,"
            "\"valid_cells\":%d,\"save_cells\":%d,\"warp_cells\":%d,"
            "\"rooms\":%zu,\"pickups_indexed\":%zu,\"souls_indexed\":%zu,"
            "\"visited_cells\":%d,\"map_pct_tenths\":%d,"
            "\"souls_owned\":%d,\"ability_souls\":%d,\"bestiary_defeated\":%d,"
            "\"pickups_collected\":%d,\"pickups_applicable\":%d,"
            "\"bosses_defeated\":%d,\"bosses_total\":%d,"
            "\"current_area\":%u,\"current_room\":%u,\"player_cell_x\":%d,\"player_cell_y\":%d}",
            tracker.IsIndexed() ? "true" : "false",
            evaluated ? "true" : "false",
            tracker.GetValidCellCount(),
            tracker.GetSaveCellCount(),
            tracker.GetWarpCellCount(),
            tracker.GetRooms().size(),
            tracker.GetPickups().size(),
            tracker.GetSouls().size(),
            snap.visitedCells,
            snap.mapCompletionTenths,
            snap.collectibleSoulsOwned,
            snap.abilitySoulsOwned,
            snap.bestiaryDefeated,
            snap.pickupsCollected,
            snap.pickupsApplicable,
            snap.bossesDefeated,
            snap.bossesTotal,
            static_cast<unsigned>(snap.currentArea),
            static_cast<unsigned>(snap.currentRoom),
            snap.playerCellX,
            snap.playerCellY);
        out = buf;
        return true;
    }

    return false;
}
} // namespace

#if defined(__ANDROID__)
extern "C" [[gnu::visibility("default")]] int SDL_main(int argc, char* argv[]) {
#else
int main(int argc, char* argv[]) {
#endif
#if defined(_WIN32)
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut == NULL || hOut == INVALID_HANDLE_VALUE || GetFileType(hOut) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* fp = nullptr;
            freopen_s(&fp, "CONOUT$", "w", stdout);
            freopen_s(&fp, "CONOUT$", "w", stderr);
            freopen_s(&fp, "CONIN$", "r", stdin);
        }
    }
    if (!std::getenv("GBARECOMP_HEAL_CXX")) {
        _putenv("GBARECOMP_HEAL_CXX=g++");
    }
#endif

#ifndef ARIA_RECOMP_VERSION
#define ARIA_RECOMP_VERSION "0.9.3"
#endif

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--version" || arg == "-v") {
            std::cout << "AriaRecomp v" << ARIA_RECOMP_VERSION << "\n";
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            std::cout << "AriaRecomp v" << ARIA_RECOMP_VERSION
                      << " — Native static recompilation of Castlevania: Aria of Sorrow (USA)\n\n"
                      << "Usage: aria_recomp [options] [path/to/rom.gba]\n\n"
                      << "Options:\n"
                      << "  --rom <path>       Path to Castlevania: Aria of Sorrow (USA) GBA ROM\n"
                      << "  --launcher         Open the AriaRecomp launcher before starting the game\n"
                      << "  --pick-rom         Open the interactive ROM picker before launching\n"
                      << "  --bios <path>      Optional custom GBA BIOS image (cleanroom BIOS is auto-generated)\n"
                      << "  --no-window        Run headlessly without opening a window\n"
                      << "  --frames <N>       Run for N frames and exit (headless/testing)\n"
                      << "  --version, -v      Print version and exit\n"
                      << "  --help, -h         Show this help message and exit\n\n"
                      << "In-game Hotkeys:\n"
                      << "  Esc                Settings Menu\n"
                      << "  F10                Interactive Feature Overlay\n"
                      << "  F11                Performance Profiler HUD\n"
                      << "  F12                Visual Save-State Browser (10 slots)\n"
                      << "  N / Shift+M        Interactive Castle Completionist Map\n"
                      << "  M / E / B / H      Mini-Map / Loadout / HD Background / Hitboxes\n"
                      << "  Ctrl+S             Native SRAM Save Anywhere\n";
            return 0;
        }
    }

    std::cout << "====================================================\n";
    std::cout << "  AriaRecomp v" << ARIA_RECOMP_VERSION << " - Modernized PC Port of Aria of Sorrow\n";
    std::cout << "====================================================\n";

    // 1. Load Centralized Configuration
    auto& configSystem = aria::config::ConfigSystem::Get();
    const std::filesystem::path exeDir = ExecutableDir(argv[0]);
    g_exeDir = exeDir;
    const std::string configPath = (exeDir / "aria_config.ini").string();
    if (std::filesystem::exists(configPath)) {
        configSystem.LoadFromFile(configPath);
        std::cout << "[INFO] Loaded configuration from " << configPath << "\n";
    } else {
        std::cout << "[INFO] Configuration file not found, creating default config.\n";
        configSystem.SaveToFile(configPath);
    }
#if defined(GBARECOMP_RUNTIME_UI)
    // Register configPath early so Quick Settings and ROM changes inside the Launcher
    // persist to the exact user config file instead of the working directory.
    aria::ui::SetConfigSavePath(configPath);
#endif

    // 2. Ensure Cleanroom Non-Copyrighted BIOS Exists Automatically
    const std::string cleanroomBiosPath =
        (exeDir / "bios" / "cleanroom_bios.bin").string();
    EnsureCleanroomBiosExists(cleanroomBiosPath);

    // Write sidecar bios.cfg so GBARecomp never prompts the user for BIOS
    {
        std::ofstream bcfg((exeDir / "bios.cfg").string());
        if (bcfg.is_open()) {
            bcfg << cleanroomBiosPath << "\n";
        }
    }

    std::string romPath = configSystem.GetConfig().paths.romPath;
    // A config written by an older build may hold a bare filename, which only
    // resolves when the cwd happens to be the install directory. Re-anchor it
    // so an existing install keeps working from any launcher instead of
    // prompting once more; the save below then upgrades it to absolute.
    if (!romPath.empty() && std::filesystem::path(romPath).is_relative() &&
        !std::filesystem::exists(romPath)) {
        const std::filesystem::path anchored = exeDir / romPath;
        if (std::filesystem::exists(anchored)) romPath = anchored.string();
    }
    std::string biosPath = cleanroomBiosPath;

    bool romSpecifiedViaCli = false;
    bool forceRomPicker = configSystem.GetConfig().paths.promptRomPickerOnLaunch;
    bool forceLauncher = false;
    bool headlessNoWindow = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--rom" && i + 1 < argc) {
            romPath = argv[++i];
            romSpecifiedViaCli = true;
        } else if (arg == "--pick-rom") {
            forceRomPicker = true;
        } else if (arg == "--launcher") {
            forceLauncher = true;
        } else if (arg == "--no-window") {
            headlessNoWindow = true;
        } else if (arg == "--bios" && i + 1 < argc) {
            biosPath = argv[++i];
        } else if (!arg.empty() && arg[0] != '-') {
            if (aria::platform::RomPicker::IsRomFileName(arg)) {
                romPath = arg;
                romSpecifiedViaCli = true;
            }
        }
    }

    // Auto-discover a verified ROM from standard locations if not specified via CLI or config
    if (!forceRomPicker && (romPath.empty() || !std::filesystem::exists(romPath))) {
        const auto candidates = aria::platform::RomPicker::AutoDiscoverRomCandidates(exeDir);
        for (const auto& cand : candidates) {
            if (aria::core::RomValidator::ValidateFile(cand.string()).isValid) {
                romPath = cand.string();
                break;
            }
        }
    }

#if defined(__ANDROID__)
    if (!forceRomPicker && (romPath.empty() || !std::filesystem::exists(romPath))) {
        for (const char* assetName : {aria::platform::RomPicker::kDefaultRomFileName,
                                      aria::platform::RomPicker::kShortRomFileName}) {
            SDL_RWops* rw = SDL_RWFromFile(assetName, "rb");
            if (rw) {
                Sint64 size = SDL_RWsize(rw);
                if (size > 0) {
                    std::vector<uint8_t> buffer(static_cast<size_t>(size));
                    SDL_RWread(rw, buffer.data(), 1, static_cast<size_t>(size));
                    SDL_RWclose(rw);
                    std::filesystem::path dest = exeDir / assetName;
                    std::ofstream out(dest, std::ios::binary);
                    if (out.is_open()) {
                        out.write(reinterpret_cast<const char*>(buffer.data()),
                                  static_cast<std::streamsize>(buffer.size()));
                        out.close();
                        romPath = dest.string();
                        break;
                    }
                } else {
                    SDL_RWclose(rw);
                }
            }
        }
    }
#endif

    aria::core::RomValidationResult validation;
    std::string pickerNotice;
    bool hasValidRom = false;

    if (!forceRomPicker) {
        if (romPath.empty() || !std::filesystem::exists(romPath)) {
            if (!romPath.empty() && !romSpecifiedViaCli) {
                pickerNotice = "Previously saved ROM could not be found: " + romPath;
            }
        } else {
            std::cout << "[INFO] Validating ROM: " << romPath << "\n";
            validation = aria::core::RomValidator::ValidateFile(romPath);
            if (validation.isValid) {
                hasValidRom = true;
            } else {
                if (romSpecifiedViaCli || headlessNoWindow) {
                    std::cerr << "[ERROR] " << validation.errorMessage << "\n";
                    std::cerr << "[FATAL] AriaRecomp requires a verified USA ROM to proceed.\n";
                    if (!headlessNoWindow) {
                        ShowErrorMessageBox("AriaRecomp - Invalid ROM", validation.errorMessage);
                    }
                    return 1;
                }
                pickerNotice = "Previously configured ROM failed checksum validation. Please select a verified USA v1.0 ROM.";
            }
        }
    } else {
        pickerNotice = "Choose a verified Castlevania: Aria of Sorrow (USA v1.0) .gba ROM.";
    }

    const bool showStartupLauncher =
        !headlessNoWindow &&
        (forceLauncher || (!romSpecifiedViaCli && configSystem.GetConfig().paths.showLauncherOnLaunch));
    const bool needInteractiveUi = forceRomPicker || !hasValidRom || showStartupLauncher;

    if (needInteractiveUi) {
        if (headlessNoWindow) {
            std::cerr << "[ERROR] No valid Castlevania: Aria of Sorrow (USA) ROM found (headless mode: --no-window).\n";
            std::cerr << "[FATAL] Supply a verified USA ROM with --rom <path> or configure romPath in aria_config.ini.\n";
            return 1;
        }

        std::cout << (showStartupLauncher
                          ? "[INFO] Opening AriaRecomp Launcher...\n"
                          : "[INFO] ROM not found. Prompting user to select Castlevania: Aria of Sorrow ROM...\n");

        bool pickedOk = false;
#if defined(GBARECOMP_RUNTIME_UI)
        {
            aria::ui::RomPickerUiOptions pickerOpts;
            pickerOpts.exeDir = exeDir;
            pickerOpts.initialDir = (!romPath.empty() && std::filesystem::exists(std::filesystem::path(romPath).parent_path()))
                ? std::filesystem::path(romPath).parent_path()
                : exeDir;
            pickerOpts.initialPath = romPath;
            pickerOpts.initialNotice = pickerNotice;
            pickerOpts.versionString = ARIA_RECOMP_VERSION;
#if defined(__ANDROID__)
            pickerOpts.launcherMode = true;
#else
            pickerOpts.launcherMode = showStartupLauncher || !forceRomPicker;
#endif
            pickerOpts.prevalidatedRom = hasValidRom && !forceRomPicker;
            pickerOpts.initialValidation = validation;

            const auto uiRes = aria::ui::RunInteractiveRomPickerWindow(pickerOpts);
            if (uiRes.selected) {
                romPath = uiRes.romPath;
                validation = uiRes.validation;
                pickedOk = true;
            } else if (uiRes.cancelled) {
                std::cout << "[INFO] Launcher / ROM selection cancelled by user.\n";
                return 0;
            }
            // If uiRes.uiUnavailable == true, fall through to native blocking picker below.
        }
#endif
        if (!pickedOk && !hasValidRom) {
            if (!PromptForVerifiedRomBlockingFallback(exeDir, romPath, validation)) {
                return 1;
            }
        }
    }

    // Save verified ROM path to config for future launches.
    // Always store the absolute path so launches from any working directory keep working.
    if (!romSpecifiedViaCli || forceRomPicker) {
        configSystem.GetConfig().paths.romPath = ToAbsolute(romPath);
        configSystem.GetConfig().paths.promptRomPickerOnLaunch = false;
        configSystem.SaveToFile(configPath);
    }

    std::cout << "[SUCCESS] ROM verified successfully!\n";
    std::cout << "          Title:     " << validation.title << "\n";
    std::cout << "          Game Code: " << validation.gameCode << "\n";
    std::cout << "          SHA-1:     " << validation.sha1 << "\n";
    std::cout << "          MD5:       " << validation.md5 << "\n";
    std::cout << "          Size:      " << validation.sizeBytes << " bytes\n";

    std::cout << "\n[INFO] Starting Recompiled Faithful Runtime...\n";
    std::cout << "       Display Resolution: " << configSystem.GetConfig().display.windowWidth << "x"
              << configSystem.GetConfig().display.windowHeight << "\n";
    std::cout << "       Target Refresh:     " << configSystem.GetConfig().display.targetRefreshRate << " Hz\n";
    std::cout << "       Rewind Buffer:      " << configSystem.GetConfig().rewind.bufferDurationSeconds << " seconds\n";

    // 3. Configure GBARecomp Runtime
    gbarecomp::RunOptions opts;
    opts.builtin_game_name = "Castlevania: Aria of Sorrow (USA)";
    opts.builtin_rom_sha1 = aria::core::RomValidator::USA_SHA1;
    opts.mod_game_id = "cvaos_us";
    // 16:9 at the GBA's authentic 160 lines is 160*16/9 = 284.44 px wide.
    // 284 keeps the two margin columns symmetric (22 px each side), which
    // matters because they render as black bars: an odd width would make one
    // bar visibly wider than the other. This is also the ceiling, so a wider
    // request from any other source clamps here instead of going ultrawide --
    // it used to be 384, which is 2.4:1, not 16:9 at all.
    opts.max_view_width = kView16x9Width;
    opts.widescreen_view_width = kView16x9Width;
    opts.launcher_expose_widescreen = true;
    opts.freely_resizable_window = true;
    opts.show_fps_by_default = configSystem.GetConfig().developer.showFps;
    opts.expose_assist_tools = true;
    opts.save_state_slot_count = 10;
    opts.rewind_history_seconds = configSystem.GetConfig().rewind.enableRewind
        ? static_cast<uint8_t>(configSystem.GetConfig().rewind.bufferDurationSeconds)
        : 0;
    opts.rewind_capture_interval_frames = 1;
    aria::gameplay::QolSystem::Get().Initialize(configSystem.GetConfig().gameplay);
    aria::gameplay::CheatSystem::Get().Initialize(configSystem.GetConfig().cheats);

    // The map-reveal grant needs the ROM's room-occupancy table
    // (`sUnk_08116650`, ROM 0x08116650 == file offset 0x116650). Read it
    // straight from the ROM file here and cache it, rather than adding an
    // engine hook for ROM access: it is immutable data, the file is already
    // known-good (validated above), and the grant only ever needs it once.
    // The cells are little-endian u16 both on the GBA and on every host this
    // builds for, so the raw read needs no byte swapping.
    {
        std::vector<uint16_t> roomTable(aria::gameplay::grant_offsets::kRoomTableCells);
        std::ifstream rom(romPath, std::ios::binary);
        rom.seekg(aria::gameplay::grant_offsets::kRoomTableFileOffset);
        if (rom && rom.read(reinterpret_cast<char*>(roomTable.data()),
                            static_cast<std::streamsize>(roomTable.size() * sizeof(uint16_t)))) {
            aria::gameplay::GrantSystem::Get().SetRoomTable(roomTable.data(),
                                                            roomTable.size());
        } else {
            // Leaving the table unset disables only the map-reveal grant.
            std::cerr << "[WARN] could not read the room table from the ROM; "
                         "the reveal-map cheat will do nothing.\n";
        }
    }

    // The level-up cheats need the ROM's four growth tables (STR/CON/INT/MP
    // -- see grant_offsets in grant_system.hpp for their addresses and the
    // decomp citations behind them). Same reasoning as the room table just
    // above: immutable ROM data, the file is already validated, read once.
    {
        using aria::gameplay::grant_offsets::kGrowthTableSize;
        std::vector<uint8_t> strTable(kGrowthTableSize);
        std::vector<uint8_t> conTable(kGrowthTableSize);
        std::vector<uint8_t> intTable(kGrowthTableSize);
        std::vector<uint8_t> mpTable(kGrowthTableSize);

        auto readTable = [&romPath](uint32_t fileOffset, std::vector<uint8_t>& out) {
            std::ifstream rom(romPath, std::ios::binary);
            rom.seekg(fileOffset);
            return static_cast<bool>(
                rom && rom.read(reinterpret_cast<char*>(out.data()),
                                 static_cast<std::streamsize>(out.size())));
        };

        const bool ok =
            readTable(aria::gameplay::grant_offsets::kGrowthTableStrFileOffset, strTable) &&
            readTable(aria::gameplay::grant_offsets::kGrowthTableConFileOffset, conTable) &&
            readTable(aria::gameplay::grant_offsets::kGrowthTableIntFileOffset, intTable) &&
            readTable(aria::gameplay::grant_offsets::kGrowthTableMpFileOffset, mpTable);

        if (ok) {
            aria::gameplay::GrantSystem::Get().SetGrowthTables(
                strTable.data(), conTable.data(), intTable.data(), mpTable.data(),
                kGrowthTableSize);
        } else {
            // Leaving the tables unset disables only the level-up grants,
            // rather than proceeding with invented growth numbers.
            std::cerr << "[WARN] could not read the level-up growth tables "
                         "from the ROM; the level-up cheats will do nothing.\n";
        }
    }

    // Where the runtime keeps this ROM's battery save: the ROM path with its
    // extension replaced by .sav (third_party/gbarecomp/src/runtime/
    // runtime.cpp:1620-1623). The grant system copies it once before the
    // first grant lands, since a grant permanently edits a real save.
    {
        std::filesystem::path savePath(romPath);
        savePath.replace_extension(".sav");
        aria::gameplay::GrantSystem::Get().SetSavePath(savePath.string());
    }

    // The enemy template table (sEnemyData: 113 entries * 36 bytes at 0x0E9644)
    // for QoL soul indicators/pity counter and CheatSystem One-Hit Kill validation:
    {
        constexpr size_t kEnemyCount = aria::symbols::cvaos_us::RomTables::ENEMY_COUNT;
        std::vector<uint8_t> enemyTable(kEnemyCount * aria::gameplay::qol_offsets::kEnemyEntrySize);
        std::ifstream rom(romPath, std::ios::binary);
        rom.seekg(aria::gameplay::qol_offsets::kEnemyTableFileOffset);
        if (rom && rom.read(reinterpret_cast<char*>(enemyTable.data()),
                            static_cast<std::streamsize>(enemyTable.size()))) {
            aria::gameplay::QolSystem::Get().SetEnemyTable(enemyTable.data(), enemyTable.size());
            aria::gameplay::CheatSystem::Get().SetEnemyTable(enemyTable.data(), enemyTable.size());
        }
    }

    // Load full ROM buffer for Adaptive Widescreen tile decoding and QoL ROM tables
    // (localized enemy names, equipment stat bonuses, save/warp room map flags)
    {
        std::ifstream romFile(romPath, std::ios::binary);
        if (romFile) {
            romFile.seekg(0, std::ios::end);
            size_t sz = static_cast<size_t>(romFile.tellg());
            romFile.seekg(0, std::ios::beg);
            g_romBuffer.resize(sz);
            romFile.read(reinterpret_cast<char*>(g_romBuffer.data()), sz);
            aria::graphics::AdaptiveWidescreen::Get().SetRomData(g_romBuffer.data(), g_romBuffer.size());
            aria::gameplay::QolSystem::Get().SetRomData(g_romBuffer.data(), g_romBuffer.size());
            aria::audio::AudioSystem::Get().SetRomData(g_romBuffer.data(), g_romBuffer.size());
            if (aria::gameplay::CastleTracker::Get().BuildFromRom(g_romBuffer.data(), g_romBuffer.size())) {
                std::cout << "[INFO] CastleTracker indexed "
                          << aria::gameplay::CastleTracker::Get().GetRooms().size() << " rooms, "
                          << aria::gameplay::CastleTracker::Get().GetValidCellCount() << " map cells, "
                          << aria::gameplay::CastleTracker::Get().GetPickups().size() << " pickups, "
                          << aria::gameplay::CastleTracker::Get().GetSouls().size() << " souls.\n";
            }
        }
    }

    // Initialize P6 Modding Engine (scan mods/ before P8 audio so mod audio overlays apply)
    {
        auto& modMgr = aria::mods::ModManager::Get();
        const auto& modCfg = configSystem.GetConfig().mods;
        modMgr.SetConfig(modCfg);
        std::filesystem::path modsDir(modCfg.modsDirectory);
        if (modsDir.is_relative()) {
            const std::filesystem::path anchored = exeDir / modsDir;
            if (std::filesystem::exists(anchored)) {
                modsDir = anchored;
            }
        }
        modMgr.ScanAndLoad(modsDir);
    }

    // Initialize P7 Modular HD Asset Replacement Pipeline (after P6 mods so mod asset overlays apply)
    {
        auto& hdMgr = aria::graphics::HdAssetPackManager::Get();
        hdMgr.SetSearchDirs({exeDir, std::filesystem::current_path()});
        hdMgr.SetDumpDirectory(exeDir / "hd_dumps");
        hdMgr.SetConfig(configSystem.GetConfig().graphics);
        hdMgr.ScanAndLoad();
#if defined(GBARECOMP_RUNTIME_UI)
        aria::graphics::HdFontRenderer::Get().SetSearchDirs({exeDir, std::filesystem::current_path()});
#endif
    }

    // Initialize P8 Audio & Replacement Soundtrack Engine (WAV / OGG / FLAC + P6 mod overlays)
    {
        auto& audioSys = aria::audio::AudioSystem::Get();
        audioSys.SetSearchDirs({exeDir.string(), std::filesystem::current_path().string()});
        audioSys.SetConfig(configSystem.GetConfig().audio);
    }

    // Initialize Practice Warper, Debug Menus, Seeded Randomizer, 120/144+ Hz Interpolation, and Soul Trade Net
    aria::gameplay::PracticeRandomizer::Get().SetPracticeConfig(configSystem.GetConfig().practice);
    aria::gameplay::PracticeRandomizer::Get().SetRandomizerConfig(configSystem.GetConfig().randomizer);
    aria::graphics::FrameInterpolation::Get().SetEnabled(
        configSystem.GetConfig().display.frameInterpolation,
        configSystem.GetConfig().display.targetRefreshRate);
    aria::net::SoulTradeNet::Get().SetConfig(configSystem.GetConfig().network);

    // Initialize P9 Accessibility, Steam Deck auto-optimization, Achievements, and Crash Diagnostics
    {
        auto& fullCfg = configSystem.GetConfig();
        const auto deckInfo = aria::platform::AccessibilityAndDeck::DetectSteamDeck(
            fullCfg.display.windowWidth, fullCfg.display.windowHeight);
        if (deckInfo.isSteamDeck && fullCfg.accessibility.steamDeckAutoOptimize) {
            std::cout << "[INFO] Steam Deck detected (" << deckInfo.detectionReason
                      << "); applying optimal handheld profile.\n";
            aria::platform::AccessibilityAndDeck::ApplySteamDeckPreset(fullCfg);
        }
        aria::platform::AccessibilityAndDeck::Get().SetConfig(fullCfg.accessibility);

        auto& achSys = aria::gameplay::AchievementSystem::Get();
        achSys.SetConfig(fullCfg.achievements);
        achSys.SetSavePath(exeDir / "aria_achievements.json");
        achSys.LoadFromDisk();

        auto& diag = aria::platform::Diagnostics::Get();
        diag.SetBuildAndRomInfo(validation.sha1, exeDir.string());
        if (fullCfg.developer.enableCrashDumps) {
            diag.InstallCrashHandlers(exeDir / "aria_crash.log");
        }

        // Initialize Visual Save-State Browser & Seen Cutscenes persistence
        auto& browser = aria::state::SaveStateBrowser::Get();
        browser.SetGenerateThumbnails(fullCfg.saveStates.generateThumbnails);
        browser.SetRomPath(romPath);
        auto& qolSys = aria::gameplay::QolSystem::Get();
        qolSys.SetSeenCutscenesPath(exeDir / "aria_seen_cutscenes.txt");
        qolSys.LoadSeenCutscenes();
        qolSys.SetLoadoutsPath(exeDir / "aria_loadouts.ini");
        qolSys.LoadLoadouts();
    }

    g_ws_tilemap_provider = &AriaTilemapProviderCallback;
    g_runtime_fn_entry_hook = AriaFunctionEntryHook;

    opts.extended_view_frame = AriaExtendedViewFrame;
    opts.ewram_frame_write = AriaEwramFrameWrite;
    opts.custom_tcp_cmd = AriaCustomTcpCommand;
    opts.framebuffer_post_process = AriaFramebufferPostProcess;
    gbarecomp::HostWindow::set_active_touch_controls_mode(
        static_cast<int>(configSystem.GetConfig().controls.touchControlsMode));
    gbarecomp::HostWindow::set_active_analog_to_dpad(
        configSystem.GetConfig().controls.analogToDpad);
    gbarecomp::HostWindow::set_active_analog_deadzone(
        configSystem.GetConfig().controls.analogDeadzone);
    gbarecomp::HostWindow::set_active_screen_fit_mode(
        static_cast<int>(configSystem.GetConfig().display.screenScaleMode));
    gbarecomp::HostWindow::set_active_integer_scaling(
        configSystem.GetConfig().display.integerScaling);
#if defined(__ANDROID__)
    opts.ui_touch_friendly = true;
#endif
#if defined(GBARECOMP_RUNTIME_UI)
    opts.imgui_overlay_render = AriaImGuiOverlayRender;
    aria::ui::SetConfigSavePath(configPath);
    opts.ui_extra_items = aria::ui::AriaSettingsItems();
    opts.ui_extra_item_count = aria::ui::AriaSettingsItemCount();
    opts.ui_get = aria::ui::AriaUiGet;
    opts.ui_set = aria::ui::AriaUiSet;
    opts.ui_action = aria::ui::AriaUiAction;
    opts.ui_enabled = aria::ui::AriaUiEnabled;
    opts.ui_get_text = aria::ui::AriaUiGetText;
    opts.ui_set_text = aria::ui::AriaUiSetText;
#endif

    // Build argument list for GBARecomp
    std::vector<std::string> args;
    args.push_back(argv[0]);
    args.push_back("--rom");
    args.push_back(romPath);

    const std::filesystem::path gameToml = exeDir / "game.toml";
    if (std::filesystem::exists(gameToml)) {
        args.push_back("--config");
        args.push_back(gameToml.string());
    }

    // Always provide the cleanroom BIOS and enable cleanroom HLE SWIs
    args.push_back("--bios");
    args.push_back(biosPath);
    args.push_back("--bios-hle");
    args.push_back("--bios-skip-intro");

    if (configSystem.GetConfig().display.fullscreen) {
        args.push_back("--fullscreen");
    }
    if (configSystem.GetConfig().display.aspectRatio == aria::config::AspectRatioMode::Widescreen_16_9) {
        args.push_back("--view-width");
        args.push_back(std::to_string(kView16x9Width));
    }

    // Pass through any other command line flags (e.g. --frames, --no-window, --scale, --bios-hle)
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--rom" || arg == "--bios") {
            ++i; // skip argument value
            continue;
        }
        if (arg == "--pick-rom" || arg == "--launcher") continue;
        if (arg == romPath || arg == biosPath) continue;
        args.push_back(arg);
    }

    std::vector<char*> cArgs;
    for (auto& s : args) {
        cArgs.push_back(s.data());
    }

    const int exitCode = gbarecomp::run_game(static_cast<int>(cArgs.size()), cArgs.data(), opts);
#if defined(GBARECOMP_RUNTIME_UI)
    aria::ui::ShutdownSaveStateBrowserUi();
    aria::graphics::HdFontRenderer::Get().Shutdown();
    aria::graphics::HdAssetRenderer::Get().ClearCache();
#endif
    aria::platform::Diagnostics::Get().UninstallCrashHandlers();
    aria::net::SoulTradeNet::Get().Disconnect();
    aria::audio::SdlAudioOutput::Get().Shutdown();
    return exitCode;
}
