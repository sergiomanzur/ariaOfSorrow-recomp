#include <cassert>
#include <iostream>
#include <vector>
#include <cstring>

#include "config/config_system.hpp"
#include "graphics/adaptive_widescreen.hpp"
#include "symbols/cvaos_symbols.hpp"

// Symbols defined in gbarecomp
extern "C" int g_ws_pillarbox;
extern "C" int g_ws_pillarbox_left;
extern "C" int g_ws_pillarbox_right;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::cerr << "Assertion failed: " #cond " at " << __FILE__     \
                      << ":" << __LINE__ << "\n";                          \
            return 1;                                                      \
        }                                                                  \
    } while (0)

int main() {
    using namespace aria::graphics;
    using namespace aria::config;
    using namespace aria::symbols::cvaos_us;

    std::cout << "=== Running Graphics & Presentation Test Suite ===\n\n";

    // =========================================================================
    // 1. Config System: Display Filter and Graphics Settings Serialization
    // =========================================================================
    std::cout << "[TEST] Display Filters & Graphics Config...\n";
    {
        auto& configSys = ConfigSystem::Get();
        configSys.ResetToDefaults();
        auto& config = configSys.GetConfig();

        CHECK(config.display.displayFilter == DisplayFilter::None);
        CHECK(config.graphics.adaptiveWidescreen == true);
        CHECK(config.graphics.hdFonts == true);
        CHECK(config.graphics.hdDialogueBox == true);

        config.display.displayFilter = DisplayFilter::GbaLcdGrid;
        config.display.integerScaling = true;
        config.graphics.adaptiveWidescreen = true;

        const std::string testIniPath = "test_graphics_config.ini";
        CHECK(configSys.SaveToFile(testIniPath));

        configSys.ResetToDefaults();
        CHECK(configSys.LoadFromFile(testIniPath));
        const auto& loaded = configSys.GetConfig();

        CHECK(loaded.display.displayFilter == DisplayFilter::GbaLcdGrid);
        CHECK(loaded.display.integerScaling == true);
        CHECK(loaded.graphics.adaptiveWidescreen == true);
        CHECK(loaded.graphics.hdFonts == true);
        CHECK(loaded.graphics.hdDialogueBox == true);

        configSys.GetConfig().display.displayFilter = DisplayFilter::CrtApertureGrille;
        CHECK(configSys.SaveToFile(testIniPath));
        configSys.ResetToDefaults();
        CHECK(configSys.LoadFromFile(testIniPath));
        CHECK(configSys.GetConfig().display.displayFilter == DisplayFilter::CrtApertureGrille);

        std::remove(testIniPath.c_str());
        std::cout << "  -> Display Filters & Graphics Config: PASSED\n\n";
    }

    // =========================================================================
    // 2. True Adaptive Widescreen: Single-Screen Room Fallback
    // =========================================================================
    std::cout << "[TEST] Adaptive Widescreen: Single-Screen Room Fallback...\n";
    {
        auto& ws = AdaptiveWidescreen::Get();
        std::vector<uint8_t> ewram(0x40000, 0);

        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);

        uint8_t* meta = ewram.data() + 0x10000;
        meta[0] = 1; // 1 screen wide
        meta[1] = 1; // 1 screen high

        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::BG1_INFO) = 0x02010000;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 0;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x0A) = 0;

        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());

        CHECK(g_ws_pillarbox == 1);
        CHECK(g_ws_pillarbox_left == 0);
        CHECK(g_ws_pillarbox_right == 0);
        CHECK(ws.IsInMultiScreenRoom() == false);

        std::cout << "  -> Single-Screen Room Fallback: PASSED\n\n";
    }

    // =========================================================================
    // 3. True Adaptive Widescreen: Transition, Boss, Cutscene & Menu Fallback
    // =========================================================================
    std::cout << "[TEST] Adaptive Widescreen: Transition/Boss/Cutscene Fallback...\n";
    {
        auto& ws = AdaptiveWidescreen::Get();
        std::vector<uint8_t> ewram(0x40000, 0);

        uint8_t* meta = ewram.data() + 0x10000;
        meta[0] = 4; // 4 screens wide = 1024px
        meta[1] = 1;

        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::BG1_INFO) = 0x02010000;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 200;

        // Case 3a: RoomTransition subMode (3) -> pillarbox
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::RoomTransition);
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());
        CHECK(g_ws_pillarbox == 1);
        CHECK(ws.IsAdaptiveActive() == false);

        // Case 3b: Boss fight stateFlags bit -> pillarbox
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        uint32_t bossFlag = StateFlags::BOSS_FIGHT;
        std::memcpy(ewram.data() + Ewram::STATE_FLAGS, &bossFlag, 4);
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());
        CHECK(g_ws_pillarbox == 1);
        CHECK(ws.IsAdaptiveActive() == false);

        // Case 3c: Playing with clear stateFlags, even if map byte 0xC4 == 4 (old bug!) -> wide active!
        uint32_t clearFlags = 0;
        std::memcpy(ewram.data() + Ewram::STATE_FLAGS, &clearFlags, 4);
        ewram[0x000C4] = 4; // mapCells[0][2] byte — must NOT trigger pillarbox
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());
        CHECK(g_ws_pillarbox == 0);
        CHECK(ws.IsAdaptiveActive() == true);

        std::cout << "  -> Transition/Boss/Cutscene Fallback: PASSED\n\n";
    }

    // =========================================================================
    // 4. True Adaptive Widescreen: Dynamic Camera Margin Extension
    // =========================================================================
    std::cout << "[TEST] Adaptive Widescreen: Dynamic Edge & Center Extension...\n";
    {
        auto& ws = AdaptiveWidescreen::Get();
        std::vector<uint8_t> ewram(0x40000, 0);

        uint8_t* meta = ewram.data() + 0x10000;
        meta[0] = 3; // 3 screens wide = 768px
        meta[1] = 1;

        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::BG1_INFO) = 0x02010000;

        // Case A: Camera in center of room (x = 200)
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 200;
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());

        CHECK(ws.IsInMultiScreenRoom() == true);
        CHECK(g_ws_pillarbox == 0);
        CHECK(g_ws_pillarbox_left == 0);
        CHECK(g_ws_pillarbox_right == 0);

        // Case B: Camera against left room wall (x = 5 < 22)
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 5;
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());

        CHECK(g_ws_pillarbox == 0);
        CHECK(g_ws_pillarbox_left == 1);
        CHECK(g_ws_pillarbox_right == 0);

        // Case C: Camera against right room wall (maxCameraX = 768 - 240 = 528, x = 520)
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 520;
        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());

        CHECK(g_ws_pillarbox == 0);
        CHECK(g_ws_pillarbox_left == 0);
        CHECK(g_ws_pillarbox_right == 1);

        std::cout << "  -> Dynamic Edge & Center Extension: PASSED\n\n";
    }

    // =========================================================================
    // 5. True Adaptive Widescreen: BG1 (bg1TileCache) & BG2 (sharedBgTileCache)
    // =========================================================================
    std::cout << "[TEST] Adaptive Widescreen: BG1 & BG2 Tilemap Provider Decoding...\n";
    {
        auto& ws = AdaptiveWidescreen::Get();
        std::vector<uint8_t> ewram(0x40000, 0);

        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);

        // BG1 metadata at EWRAM + 0x10000 (compressed/cached: formatFlags bit 1 set)
        uint8_t* meta1 = ewram.data() + 0x10000;
        meta1[0] = 2; // 2 screens wide = 512px
        meta1[1] = 1;
        *reinterpret_cast<uint16_t*>(meta1 + 0x02) = 0x0002; // formatFlags: cached in bg1TileCache
        *reinterpret_cast<uint32_t*>(meta1 + 0x0C) = 0x02012000;
        uint16_t* blockMap1 = reinterpret_cast<uint16_t*>(ewram.data() + 0x12000);
        blockMap1[1] = 0x0005; // 1-based -> metatile ID 4

        uint16_t* bg1Tiles = reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_TILE_CACHE);
        bg1Tiles[64] = 0x0123;

        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::BG1_INFO) = 0x02010000;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x06) = 0;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG1_INFO + 0x0A) = 0;

        // BG2 metadata at EWRAM + 0x10100 (cached in sharedBgTileCache at 0x0C0EC!)
        uint8_t* meta2 = ewram.data() + 0x10100;
        meta2[0] = 2;
        meta2[1] = 1;
        *reinterpret_cast<uint16_t*>(meta2 + 0x02) = 0x0002; // formatFlags: cached in sharedBgTileCache
        *reinterpret_cast<uint32_t*>(meta2 + 0x0C) = 0x02012200;
        uint16_t* blockMap2 = reinterpret_cast<uint16_t*>(ewram.data() + 0x12200);
        blockMap2[1] = 0x0002; // 1-based -> metatile ID 1

        uint16_t* sharedTiles = reinterpret_cast<uint16_t*>(ewram.data() + Ewram::SHARED_BG_TILE_CACHE);
        sharedTiles[16] = 0x0456;

        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::BG2_INFO) = 0x02010100;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG2_INFO + 0x06) = 0;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::BG2_INFO + 0x0A) = 0;

        ws.UpdateFrame(nullptr, ewram.data(), ewram.size());

        uint16_t outEntry = 0;
        CHECK(ws.ProvideTilemapEntry(1, 32, 0, &outEntry) == 1);
        CHECK(outEntry == 0x0123);

        // BG2 must resolve from bgInfo[2] + sharedBgTileCache, NOT BG1!
        CHECK(ws.ProvideTilemapEntry(2, 32, 0, &outEntry) == 1);
        CHECK(outEntry == 0x0456);

        // Out-of-bounds horizontally and vertically
        CHECK(ws.ProvideTilemapEntry(1, 600, 0, &outEntry) == 0);
        CHECK(ws.ProvideTilemapEntry(1, 32, 300, &outEntry) == 0);

        std::cout << "  -> BG1 & BG2 Tilemap Provider Decoding: PASSED\n\n";
    }

    std::cout << "ALL GRAPHICS & PRESENTATION TESTS PASSED (100% SUCCESS)\n";
    return 0;
}
