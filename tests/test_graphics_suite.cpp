#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>
#include <cstring>

#include "config/config_system.hpp"
#include "graphics/adaptive_widescreen.hpp"
#include "graphics/combat_overlay.hpp"
#include "graphics/frame_interpolation.hpp"
#include "graphics/hd_dialogue_parser.hpp"
#include "symbols/cvaos_symbols.hpp"

#include "gba_audio.h"
#include "gba_ppu.h"
#include "gba_rom_header.h"
#define RECOMP_AUDIO_DRC_IMPL
#include "recomp_audio_drc.h"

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

    // =========================================================================
    // 6. True HD Dialogue Parser (TextWindow command stream + Latin-1 + Labels)
    // =========================================================================
    std::cout << "[TEST] HD Dialogue Parser: Commands, Speaker Labels, Color Spans, UTF-8...\n";
    {
        std::vector<uint8_t> ewram(0x40000, 0);
        std::vector<uint8_t> rom(0x520000, 0);

        // Place speaker label ID 1 ("Soma") at ROM 0x510000 (2-byte header + text + 0x0A)
        const uint32_t labelOff = 0x510000;
        *reinterpret_cast<uint32_t*>(rom.data() + RomTables::TEXT_ENTRIES + 1 * 4) =
            aria::symbols::ROM_BASE + labelOff;
        rom[labelOff + 2] = 'S'; rom[labelOff + 3] = 'o';
        rom[labelOff + 4] = 'm'; rom[labelOff + 5] = 'a'; rom[labelOff + 6] = 0x0A;

        // Place nested text ID 2 ("Caf\xE9") at ROM 0x510040 (tests Latin-1 0xE9 -> UTF-8 é)
        const uint32_t nestedOff = 0x510040;
        *reinterpret_cast<uint32_t*>(rom.data() + RomTables::TEXT_ENTRIES + 2 * 4) =
            aria::symbols::ROM_BASE + nestedOff;
        rom[nestedOff + 2] = 'C'; rom[nestedOff + 3] = 'a';
        rom[nestedOff + 4] = 'f'; rom[nestedOff + 5] = 0xE9; rom[nestedOff + 6] = 0x0A;

        // Main dialogue stream at ROM 0x510100:
        // <CMD3:0><CMD7:1>Old page<CMD9>Hello <CMD8:2>world<CMD6><CMD1:2>!<CMD5>
        const uint32_t convOff = 0x510100;
        const uint8_t stream[] = {
            0x00, 0x00, // 2-byte header
            3, 0,       // open portrait 0
            7, 1,       // speaker label ID 1 ("Soma")
            'O','l','d',
            9,          // clear page!
            'H','e','l','l','o',' ',
            8, 2,       // color index 2 (gold)
            'w','o','r','l','d',
            6,          // newline
            1, 2,       // nested text ID 2 ("Café")
            '!',
            5,          // wait for A
            10          // end
        };
        std::memcpy(rom.data() + convOff, stream, sizeof(stream));

        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::STATE_FLAGS) = StateFlags::EVENT_RUNNING;
        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::CONVERSATION_TEXT) =
            aria::symbols::ROM_BASE + convOff;
        *reinterpret_cast<uint16_t*>(ewram.data() + Ewram::CONVERSATION_OFFSET) =
            static_cast<uint16_t>(sizeof(stream) - 3); // up to CMD 5
        ewram[Ewram::TEXT_WINDOW_STATE] = 0x11; // state=1 (waiting), labelId=1
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 0;
        ewram[Ewram::TEXT_WINDOW_OPENING] = 36;
        ewram[Ewram::TEXT_WINDOW_PORTRAIT] = 0;
        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::LANGUAGE) = 1;

        DialogueSnapshot snap;
        CHECK(HdDialogueParser::ExtractFromGuest(ewram.data(), ewram.size(), rom.data(), rom.size(), snap));
        CHECK(snap.active == true);
        CHECK(snap.waitingForInput == true);
        CHECK(snap.openingAmount == 36);
        CHECK(snap.speakerName == "Soma");
        CHECK(snap.lines.size() == 2);
        CHECK(snap.lines[0].spans.size() == 2);
        CHECK(snap.lines[0].spans[0].text == "Hello ");
        CHECK(snap.lines[0].spans[0].colorIndex == 1);
        CHECK(snap.lines[0].spans[1].text == "world");
        CHECK(snap.lines[0].spans[1].colorIndex == 2);
        // Second line has "Café!" in UTF-8 ("Caf\xC3\xA9!")
        CHECK(snap.plainText == "Hello world\nCaf\xC3\xA9!");

        // Closed window (textWindowPause == 255) must return inactive
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 255;
        CHECK(!HdDialogueParser::ExtractFromGuest(ewram.data(), ewram.size(), rom.data(), rom.size(), snap));

        std::cout << "  -> HD Dialogue Parser: PASSED\n\n";
    }

    // =========================================================================
    // 7. Combat Overlay: Enemy HP Bars, Elemental Weak/Resist & Hitboxes
    // =========================================================================
    std::cout << "[TEST] Combat Overlay: Enemy HP, Weak/Resist Bits & Hitbox Viewer...\n";
    {
        // 7a. Exact hitbox.c flip math & degenerate box rejection
        int16_t l = 0, t = 0, r = 0, b = 0;
        CHECK(CombatOverlay::ComputeEntityBoxRect(100, 80, false, false, -8, -16, 16, 24, l, t, r, b));
        CHECK(l == 92 && r == 107 && t == 64 && b == 87);
        CHECK(CombatOverlay::ComputeEntityBoxRect(100, 80, true, false, -8, -16, 16, 24, l, t, r, b));
        CHECK(r == 108 && l == 93 && t == 64 && b == 87);
        CHECK(!CombatOverlay::ComputeEntityBoxRect(100, 80, false, false, 0, 0, 1, 16, l, t, r, b));
        CHECK(!CombatOverlay::ComputeEntityBoxRect(100, 80, false, false, 0, 0, 16, 1, l, t, r, b));

        // 7b. Elemental attribute tags (+0x1A weak vs +0x1C resist)
        const auto weakTags = CombatOverlay::FormatAttributeTags(EnemyAttrBits::SLASH | EnemyAttrBits::HOLY);
        CHECK(weakTags.size() == 2);
        CHECK(std::string(weakTags[0].shortCode) == "SLH");
        CHECK(std::string(weakTags[1].shortCode) == "HLY");
        const auto resTags = CombatOverlay::FormatAttributeTags(EnemyAttrBits::DARK);
        CHECK(resTags.size() == 1 && std::string(resTags[0].shortCode) == "DRK");

        // 7c. Full snapshot extraction with Bat (ID 0), non-enemy door object, and player hitboxes
        std::vector<uint8_t> ewram(0x40000, 0);
        std::vector<uint8_t> iwram(0x4000, 0);
        std::vector<uint8_t> rom(0x520000, 0);

        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        *reinterpret_cast<uint32_t*>(ewram.data() + Ewram::LANGUAGE) = 1;

        // Populate sEnemyData[0] (Bat): updateFunc=0x08070001, hp=10, weak=Slash, resist=Dark, soulRate=10, soulIndex=1
        uint8_t* batTpl = rom.data() + RomTables::ENEMY_DATA + 0 * RomTables::ENEMY_ENTRY_SIZE;
        *reinterpret_cast<uint32_t*>(batTpl + EnemyTemplateOffsets::UPDATE_FUNC) = 0x08070001u;
        *reinterpret_cast<uint16_t*>(batTpl + EnemyTemplateOffsets::HP) = 10;
        batTpl[EnemyTemplateOffsets::SOUL_RATE] = 10;
        batTpl[EnemyTemplateOffsets::SOUL_INDEX] = 1;
        *reinterpret_cast<uint16_t*>(batTpl + EnemyTemplateOffsets::WEAKNESS) = EnemyAttrBits::SLASH;
        *reinterpret_cast<uint16_t*>(batTpl + EnemyTemplateOffsets::RESIST) = EnemyAttrBits::DARK;

        // Place Bat entity at slot 0x1B with 7/10 HP at (120, 90), body box {-8,-12,16,16}
        uint8_t* batEnt = ewram.data() + Ewram::ENTITY_ARRAY + EntitySlots::OBJECT_FIRST * Ewram::ENTITY_SIZE;
        *reinterpret_cast<uint32_t*>(batEnt + EntityOffsets::UPDATE_FUNC) = 0x08070001u;
        *reinterpret_cast<uint16_t*>(batEnt + EntityOffsets::HP) = 7;
        batEnt[EntityOffsets::ENEMY_ID] = 0;
        *reinterpret_cast<int16_t*>(batEnt + EntityOffsets::POS_X_INT) = 120;
        *reinterpret_cast<int16_t*>(batEnt + EntityOffsets::POS_Y_INT) = 90;
        batEnt[EntityOffsets::HIT_NO_CONTACT] = 0; // deals contact damage!
        batEnt[EntityOffsets::HIT_FLAGS] = HitFlags::ACTIVE;
        batEnt[EntityOffsets::HIT_BOX_SLOT] = static_cast<uint8_t>(EntitySlots::OBJECT_FIRST);
        *reinterpret_cast<uint32_t*>(batEnt + EntityOffsets::HIT_ON_HURT) = 0x08071111u;

        // Place a non-enemy door object at slot 0x1C (different updateFunc, no hurtbox) -> must be ignored!
        uint8_t* doorEnt = ewram.data() + Ewram::ENTITY_ARRAY + (EntitySlots::OBJECT_FIRST + 1) * Ewram::ENTITY_SIZE;
        *reinterpret_cast<uint32_t*>(doorEnt + EntityOffsets::UPDATE_FUNC) = 0x08099999u;
        *reinterpret_cast<uint16_t*>(doorEnt + EntityOffsets::HP) = 50;
        doorEnt[EntityOffsets::ENEMY_ID] = 0;

        // Populate IWRAM gPlayerHurtRect + gEntityBoxes[0x1B].body
        int16_t* pHurt = reinterpret_cast<int16_t*>(iwram.data() + Iwram::PLAYER_HURT_RECT);
        pHurt[0] = 40; pHurt[1] = 60; pHurt[2] = 56; pHurt[3] = 92;

        uint8_t* batBox = iwram.data() + Iwram::ENTITY_BOXES +
                          EntitySlots::OBJECT_FIRST * Iwram::ENTITY_BOX_SIZE;
        batBox[4] = static_cast<uint8_t>(static_cast<int8_t>(-8));
        batBox[5] = static_cast<uint8_t>(static_cast<int8_t>(-12));
        batBox[6] = 16;
        batBox[7] = 16;

        CombatOverlaySnapshot snap;
        CHECK(CombatOverlay::ExtractSnapshot(ewram.data(), ewram.size(),
                                             iwram.data(), iwram.size(),
                                             rom.data(), rom.size(),
                                             true, true, snap));
        CHECK(snap.valid == true);
        CHECK(snap.enemies.size() == 1); // Door ignored, Bat captured!
        CHECK(snap.enemies[0].enemyId == 0);
        CHECK(snap.enemies[0].hp == 7 && snap.enemies[0].maxHp == 10);
        CHECK(snap.enemies[0].anchorTopY == 78); // 90 + (-12)
        CHECK(snap.enemies[0].weaknessMask == EnemyAttrBits::SLASH);
        CHECK(snap.enemies[0].resistMask == EnemyAttrBits::DARK);
        CHECK(snap.enemies[0].hasSoulDrop == true);

        // Expect PlayerHurt + EnemyHurt + EnemyAttack(contact) = 3 boxes
        CHECK(snap.hitboxes.size() == 3);
        CHECK(snap.hitboxes[0].kind == HitboxKind::PlayerHurt);
        CHECK(snap.hitboxes[1].kind == HitboxKind::EnemyHurt);
        CHECK(snap.hitboxes[2].kind == HitboxKind::EnemyAttack);

        // Pause menu must suppress combat overlays cleanly
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::PauseMenu);
        CHECK(!CombatOverlay::ExtractSnapshot(ewram.data(), ewram.size(),
                                              iwram.data(), iwram.size(),
                                              rom.data(), rom.size(),
                                              true, true, snap));

        std::cout << "  -> Combat Overlay (HP Bars, Weak/Resist, Hitboxes): PASSED\n\n";
    }

    // =========================================================================
    // 8. 120/144+ Hz Sub-Frame Interpolation (16.16 Entity & BG Camera)
    // =========================================================================
    std::cout << "[TEST] 120/144+ Hz Sub-Frame Interpolation...\n";
    {
        auto& interp = FrameInterpolation::Get();
        interp.Reset();
        interp.SetEnabled(true, 144);
        CHECK(interp.IsEnabled());

        std::vector<uint8_t> ewram(0x40000, 0);
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        ewram[Ewram::CURRENT_AREA] = 0;
        ewram[Ewram::CURRENT_ROOM] = 3;

        auto setEntity = [&](size_t slot, uint32_t fn, uint8_t id, int32_t x16, int32_t y16) {
            uint8_t* e = ewram.data() + Ewram::ENTITY_ARRAY + slot * Ewram::ENTITY_SIZE;
            std::memcpy(e + EntityOffsets::UPDATE_FUNC, &fn, 4);
            e[EntityOffsets::ENEMY_ID] = id;
            std::memcpy(e + EntityOffsets::POS_X, &x16, 4);
            std::memcpy(e + EntityOffsets::POS_Y, &y16, 4);
        };
        auto setBg1 = [&](int32_t x16, int32_t y16) {
            uint8_t* bg = ewram.data() + Ewram::BG1_INFO;
            std::memcpy(bg + 0x04, &x16, 4);
            std::memcpy(bg + 0x08, &y16, 4);
        };

        // Tick 1 at t = 100ms
        setEntity(0, 0x08020001u, 0, 100 << 16, 80 << 16);
        setBg1(16 << 16, 0);
        interp.CaptureLogicTick(ewram.data(), ewram.size(), 100000000ULL);
        CHECK(interp.IsDiscontinuityFrame()); // first frame snaps

        // Tick 2 at t = 100ms + 1 GBA frame: player moved +4 px X, +2 px Y; camera scrolled +2 px X
        setEntity(0, 0x08020001u, 0, 104 << 16, 82 << 16);
        setBg1(18 << 16, 0);
        const uint64_t t2 = 116742706ULL;
        interp.CaptureLogicTick(ewram.data(), ewram.size(), t2);
        CHECK(!interp.IsDiscontinuityFrame());

        // Midpoint alpha (halfway through 60 Hz frame -> 120 Hz sub-frame!)
        const float midAlpha = interp.ComputeAlpha(t2 + static_cast<uint64_t>(kGbaLogicPeriodNs * 0.5));
        CHECK(std::fabs(midAlpha - 0.5f) < 0.01f);

        Vec2f pMid{};
        CHECK(interp.GetInterpolatedEntityPos(0, 0.5f, pMid));
        CHECK(std::fabs(pMid.x - 102.0f) < 0.01f);
        CHECK(std::fabs(pMid.y - 81.0f) < 0.01f);

        const Vec2f camMid = interp.GetInterpolatedCamera(1, 0.5f);
        CHECK(std::fabs(camMid.x - 17.0f) < 0.01f);

        // Teleport > 32px must snap without smearing
        setEntity(0, 0x08020001u, 0, 200 << 16, 82 << 16);
        interp.CaptureLogicTick(ewram.data(), ewram.size(), t2 + 16742706ULL);
        Vec2f pSnap{};
        CHECK(interp.GetInterpolatedEntityPos(0, 0.5f, pSnap));
        CHECK(std::fabs(pSnap.x - 200.0f) < 0.01f);

        // Room transition must trigger global discontinuity snap
        ewram[Ewram::CURRENT_ROOM] = 4;
        interp.CaptureLogicTick(ewram.data(), ewram.size(), t2 + 33485412ULL);
        CHECK(interp.IsDiscontinuityFrame());

        // Disabled mode always returns alpha = 1.0
        interp.SetEnabled(false, 60);
        CHECK(!interp.IsEnabled());
        CHECK(std::fabs(interp.ComputeAlpha(t2 + 1000000ULL) - 1.0f) < 0.001f);

        interp.Reset();
        std::cout << "  -> 120/144+ Hz Sub-Frame Interpolation: PASSED\n\n";
    }

    // =========================================================================
    // 7. Issue #1 Core Regression Tests: PPU OBJ BLDCNT bit 4, SRAM_F_V,
    //    Direct Sound DAC Hold, and Click-Free RAB Crossfades
    // =========================================================================
    std::cout << "[TEST] GBA PPU Normal OBJ BLDCNT Bit 4 Darken (240px & 284px)...\n";
    {
        auto testPpuObjDarken = [](uint32_t marginX) -> bool {
            gba::GbaPpu ppu;
            ppu.set_view_margins(marginX, marginX, 0, 0);
            const uint32_t w = ppu.render_width();
            const uint32_t h = ppu.render_height();
            std::vector<uint8_t> io(0x400, 0), vram(96 * 1024, 0), oam(1024, 0), pal(1024, 0);
            // Set OBJ palette entry 1 = pure white (0x7FFF) at pal[0x202..0x203]
            pal[0x202] = 0xFF;
            pal[0x203] = 0x7F;
            // Set OBJ tile 0 (at VRAM 0x10000) to color index 1 across all 8x8 pixels
            for (int i = 0; i < 32; ++i) vram[0x10000 + i] = 0x11;
            // OAM[0]: normal OBJ (obj_mode=0), 8x8, at (x=100, y=100), tile=0, pal=0
            oam[0] = 100; oam[1] = 0x00; // Y=100, normal mode
            oam[2] = 100; oam[3] = 0x00; // X=100, 8x8
            oam[4] = 0;   oam[5] = 0x00; // tile=0, prio=0
            // Hide remaining OAM entries (Y=160)
            for (int s = 1; s < 128; ++s) oam[s * 8] = 160;

            const uint16_t dispcnt = 0x1040u; // OBJ enable + 1D mapping
            std::vector<uint8_t> fb(w * h * 3, 0);

            // Case A: Dialogue darken (BLDCNT=0x00FE: effect=3 Darken, target1=OBJ|BG1-3|BD; BLDY=8 -> 50%)
            io[0x50] = 0xFE; io[0x51] = 0x00;
            io[0x54] = 8;    io[0x55] = 0;
            ppu.render(fb.data(), dispcnt, io.data(), vram.data(), oam.data(), pal.data());
            const size_t pxOff = (102u * w + (102u + marginX)) * 3u;
            if (fb[pxOff] > 140 || fb[pxOff] < 100) return false;

            // Case B: Full fade to black (BLDCNT=0x00FF, BLDY=16 -> 0,0,0 — fixes Pause #11 & RoomTransition #10b!)
            io[0x50] = 0xFF; io[0x51] = 0x00;
            io[0x54] = 16;   io[0x55] = 0;
            ppu.render(fb.data(), dispcnt, io.data(), vram.data(), oam.data(), pal.data());
            if (fb[pxOff] != 0 || fb[pxOff + 1] != 0 || fb[pxOff + 2] != 0) return false;
            return true;
        };
        g_ws_pillarbox = 0;
        g_ws_pillarbox_left = 0;
        g_ws_pillarbox_right = 0;
        CHECK(testPpuObjDarken(0));   // 240x160 render_scanline_internal
        CHECK(testPpuObjDarken(22));  // 284x160 render_scanline_wide
        std::cout << "  -> GBA PPU Normal OBJ BLDCNT Bit 4 Darken: PASSED\n\n";
    }

    std::cout << "[TEST] GBA ROM Save Signature SRAM_F_V102 Detection...\n";
    {
        std::vector<uint8_t> mockRom(0x200, 0);
        const char* sig = "SRAM_F_V102";
        std::memcpy(mockRom.data() + 0x100, sig, std::strlen(sig));
        uint32_t off = 0;
        std::string matched;
        const gba::SaveType st = gba::detect_save_type(mockRom.data(), mockRom.size(), &off, &matched);
        CHECK(st == gba::SaveType::SRAM);
        CHECK(off == 0x100);
        CHECK(matched == "SRAM_F_V");
        std::cout << "  -> SRAM_F_V102 Detection: PASSED\n\n";
    }

    std::cout << "[TEST] GbaAudio Direct Sound DAC Hold & Click-Free RAB Crossfade...\n";
    {
        // Verify GbaAudio holds last latched Direct Sound sample on brief FIFO starve
        gba::GbaAudio aud;
        aud.reset();
        aud.write_io8(0x084, 0x80); // master enable
        aud.write_io8(0x082, 0x04); // Direct A full volume
        aud.write_io8(0x083, 0x03); // Direct A L+R, timer 0
        // Push 1 word = 4 bytes of +64 (0x40404040)
        aud.write_io32(0x0A0, 0x40404040u);
        for (int i = 0; i < 4; ++i) aud.timer_overflow(0);
        // 5th overflow with empty FIFO must hold +64, NOT snap to 0!
        // At default SOUNDBIAS=0x0200 (res=0, 512 cyc/sample), samples_per_event() == 2 -> slot 1.
        aud.timer_overflow(0);
        const auto fifoState = aud.debug_fifo_state(0);
        CHECK(fifoState.samples[1] == 64);

        // Verify RAB crossfades smoothly across stall concealment entry/exit and preroll trim
        rab_config cfg{};
        rab_config_defaults(&cfg);
        cfg.channels = 1;
        cfg.source_rate = 65536.0;
        cfg.host_rate = 48000.0;
        cfg.target_ms = 75.0;
        cfg.ring_ms = 400.0;
        cfg.preroll_ms = 120.0;
        cfg.trim_after_ms = 50.0; // trigger one-shot trim quickly
        rab_bridge br{};
        CHECK(rab_init(&br, &cfg) == 0);
        // Feed a steady 440 Hz sine wave (amplitude 16000) to prime past preroll_ms
        std::vector<int16_t> inBuf(10000);
        for (size_t i = 0; i < inBuf.size(); ++i) {
            inBuf[i] = static_cast<int16_t>(16000.0 * std::sin(2.0 * 3.1415926535 * 440.0 * i / 65536.0));
        }
        rab_push(&br, inBuf.data(), static_cast<int>(inBuf.size()));
        std::vector<int16_t> outBuf(4096, 0);
        rab_pull(&br, outBuf.data(), 2048);
        // Trigger trim on next pull (elapsed >= 50ms) and ensure no huge single-sample step jump!
        rab_pull(&br, outBuf.data() + 2048, 2048);
        int maxStep = 0;
        for (size_t i = 2048; i < 4096; ++i) {
            maxStep = std::max(maxStep, std::abs(static_cast<int>(outBuf[i]) - static_cast<int>(outBuf[i - 1])));
        }
        // A 440Hz sine at 48kHz has max slope ~920/sample; an un-crossfaded gain=0 slam jumps ~16000!
        CHECK(maxStep < 2500);
        rab_stats stats{};
        rab_get_stats(&br, &stats);
        CHECK(stats.overflow_drops == 0);
        CHECK(stats.trim_events >= 1);
        rab_free(&br);
        std::cout << "  -> GbaAudio DAC Hold & RAB Crossfade (maxStep=" << maxStep << "): PASSED\n\n";
    }

    std::cout << "ALL GRAPHICS & PRESENTATION TESTS PASSED (100% SUCCESS)\n";
    return 0;
}
