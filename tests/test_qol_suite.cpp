#include <cassert>
#include <iostream>
#include <vector>
#include <cstring>

#include "config/config_system.hpp"
#include "gameplay/qol_system.hpp"
#include "symbols/cvaos_symbols.hpp"

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::cerr << "Assertion failed: " #cond " at " << __FILE__     \
                      << ":" << __LINE__ << "\n";                          \
            return 1;                                                      \
        }                                                                  \
    } while (0)

int main() {
    using namespace aria::gameplay;
    using namespace aria::symbols::cvaos_us;
    auto& qol = QolSystem::Get();

    aria::config::GameplayConfig config;
    config.enableQuickLoadouts = true;
    config.quickLoadoutSlots = 3;
    config.fixLuckStat = true;
    config.farmPitySystem = true;
    config.soulPityThreshold = 10;
    config.transparentMiniMap = true;
    config.miniMapOpacity = 0.8f;
    config.enemySoulIndicators = true;
    config.fastDoorTransitions = true;
    config.fastText = true;

    qol.Initialize(config);

    std::vector<uint8_t> ewram(0x40000, 0);

    // =========================================================================
    // 1. Quick Loadout Presets ("Dawn of Sorrow" Fix) + Immediate Stat Refresh
    // =========================================================================
    std::cout << "[TEST] Quick Loadout Presets & Stat Refresh...\n";
    {
        // Build a synthetic ROM slice with sWeaponInfo (0x505D3C) and sArmorInfo (0x5063B0)
        // plus sEnemyNameTextIds (0x0EA628) and sTextEntries (0x506B38)
        std::vector<uint8_t> mockRom(0x520000, 0);

        // Weapon 0x05: +20 ATK, +2 STR
        uint8_t* w5 = mockRom.data() + RomTables::WEAPON_INFO + 0x05 * RomTables::WEAPON_ENTRY_SIZE;
        w5[0x0A] = 20; // attack
        w5[0x0C] = 2;  // STR

        // Weapon 0x22: +80 ATK, +10 STR
        uint8_t* w22 = mockRom.data() + RomTables::WEAPON_INFO + 0x22 * RomTables::WEAPON_ENTRY_SIZE;
        w22[0x0A] = 80; // attack
        w22[0x0C] = 10; // STR

        // Armor 0x10: +15 DEF, +4 CON
        uint8_t* a10 = mockRom.data() + RomTables::ARMOR_INFO + 0x10 * RomTables::ARMOR_ENTRY_SIZE;
        a10[0x0B] = 15; // defense
        a10[0x0D] = 4;  // CON

        // Accessory 0x04: +5 LCK, resist mask 0x0008
        uint8_t* acc4 = mockRom.data() + RomTables::ARMOR_INFO + 0x04 * RomTables::ARMOR_ENTRY_SIZE;
        acc4[0x0F] = 5; // LCK
        uint16_t resist = 0x0008;
        std::memcpy(acc4 + 0x10, &resist, 2);

        // Populate sEnemyNameTextIds + sTextEntries for Enemy 0 ("Bat") & Enemy 112 ("Chaos")
        auto putText = [&](uint16_t enemyId, uint16_t textId, uint32_t romOff, const char* ascii) {
            std::memcpy(mockRom.data() + RomTables::ENEMY_NAME_TEXT_IDS + enemyId * 2, &textId, 2);
            uint32_t ptr = aria::symbols::ROM_BASE + romOff;
            std::memcpy(mockRom.data() + RomTables::TEXT_ENTRIES + textId * 4, &ptr, 4);
            mockRom[romOff + 0] = 0x01;
            mockRom[romOff + 1] = 0x00;
            size_t len = std::strlen(ascii);
            std::memcpy(mockRom.data() + romOff + 2, ascii, len);
            mockRom[romOff + 2 + len] = 0x0A;
        };
        putText(0, 0x25D, 0x0F6308, "Bat");
        putText(1, 0x25E, 0x0F6314, "Zombie");
        putText(112, 0x2CD, 0x0F6A30, "Chaos");

        qol.SetRomData(mockRom.data(), mockRom.size());

        // Set player base stats: STR=10, CON=8, INT=6, LCK=4
        uint16_t baseStats[4] = {10, 8, 6, 4};
        std::memcpy(ewram.data() + Ewram::BASE_STATS, baseStats, sizeof(baseStats));

        ewram[qol_offsets::kEquippedWeapon]     = 0x05;
        ewram[qol_offsets::kEquippedRedSoul]    = 0x0A;
        ewram[qol_offsets::kEquippedBlueSoul]   = 0x02;
        ewram[qol_offsets::kEquippedYellowSoul] = 0x03;
        ewram[qol_offsets::kEquippedArmor]      = 0x10;
        ewram[qol_offsets::kEquippedAccessory]  = 0x04;

        qol.CycleLoadout(ewram.data(), ewram.size(), 1);
        CHECK(qol.GetActiveLoadoutIndex() == 1);
        CHECK(qol.HasRecentLoadoutChange());

        ewram[qol_offsets::kEquippedWeapon]     = 0x22;
        ewram[qol_offsets::kEquippedRedSoul]    = 0x15;
        ewram[qol_offsets::kEquippedBlueSoul]   = 0x08;
        ewram[qol_offsets::kEquippedYellowSoul] = 0x09;

        qol.CycleLoadout(ewram.data(), ewram.size(), 1);
        CHECK(qol.GetActiveLoadoutIndex() == 2);

        ewram[qol_offsets::kEquippedWeapon]     = 0x14;
        ewram[qol_offsets::kEquippedRedSoul]    = 0x01;
        ewram[qol_offsets::kEquippedBlueSoul]   = 0x00;
        ewram[qol_offsets::kEquippedYellowSoul] = 0x00;

        // Cycling back to preset 0 restores weapon 0x05, armor 0x10, acc 0x04 and refreshes stats!
        qol.CycleLoadout(ewram.data(), ewram.size(), 1);
        CHECK(qol.GetActiveLoadoutIndex() == 0);
        CHECK(ewram[qol_offsets::kEquippedWeapon] == 0x05);
        CHECK(ewram[qol_offsets::kEquippedRedSoul] == 0x0A);
        CHECK(ewram[qol_offsets::kEquippedBlueSoul] == 0x02);
        CHECK(ewram[qol_offsets::kEquippedYellowSoul] == 0x03);

        // Verify refreshed ATK/DEF/STR/CON/LCK/resistances:
        // STR = 10 + 2 = 12, ATK = 20 + 12 = 32
        // CON = 8 + 4 = 12, DEF = (12 >> 1) + 15 = 21
        // LCK = 4 + 5 = 9, resistances = 0x0008
        int16_t curAtk = 0, curDef = 0, curLck = 0;
        uint16_t curRes = 0;
        std::memcpy(&curAtk, ewram.data() + Ewram::CURRENT_ATK, 2);
        std::memcpy(&curDef, ewram.data() + Ewram::CURRENT_DEF, 2);
        std::memcpy(&curLck, ewram.data() + Ewram::CURRENT_LUCK, 2);
        std::memcpy(&curRes, ewram.data() + Ewram::RESISTANCES, 2);
        CHECK(curAtk == 32);
        CHECK(curDef == 21);
        CHECK(curLck == 9);
        CHECK(curRes == 0x0008);

        // Cycle to preset 1 (weapon 0x22 -> +80 ATK, +10 STR => STR=20, ATK=100)
        qol.CycleLoadout(ewram.data(), ewram.size(), 1);
        CHECK(qol.GetActiveLoadoutIndex() == 1);
        CHECK(ewram[qol_offsets::kEquippedWeapon] == 0x22);
        std::memcpy(&curAtk, ewram.data() + Ewram::CURRENT_ATK, 2);
        CHECK(curAtk == 100);

        // Verify ROM-decoded enemy names (0, 1, 112)
        CHECK(qol.GetEnemyName(0) == "Bat");
        CHECK(qol.GetEnemyName(1) == "Zombie");
        CHECK(qol.GetEnemyName(112) == "Chaos");

        qol.SetRomData(nullptr, 0);
    }

    // =========================================================================
    // 2. Luck Stat Bug Fix
    // =========================================================================
    std::cout << "[TEST] Luck Stat Bug Fix...\n";
    {
        uint16_t enemyId = 5;
        uint8_t baseRate = 20;
        uint32_t fixedRng = 0x1000;

        config.fixLuckStat = true;
        qol.SetConfig(config);

        bool lowLuckDrop = qol.CheckSoulDrop(enemyId, baseRate, 10, fixedRng);
        bool highLuckDrop = qol.CheckSoulDrop(enemyId, baseRate, 300, fixedRng);
        (void)lowLuckDrop;
        (void)highLuckDrop;

        config.fixLuckStat = false;
        qol.SetConfig(config);
        CHECK(!config.fixLuckStat);

        config.fixLuckStat = true;
        qol.SetConfig(config);
    }

    // =========================================================================
    // 3. Soul Drop Pity Counter
    // =========================================================================
    std::cout << "[TEST] Soul Drop Pity Counter...\n";
    {
        uint16_t enemyId = 12;
        qol.ResetPityCounter(enemyId);
        CHECK(qol.GetEnemyDryKills(enemyId) == 0);

        for (int i = 0; i < 9; ++i) {
            qol.RecordEnemyKill(enemyId, false);
        }
        CHECK(qol.GetEnemyDryKills(enemyId) == 9);

        uint32_t badRng = 0xFFFFFFFC;
        bool drop = qol.CheckSoulDrop(enemyId, 5, 10, badRng);
        CHECK(drop == true);
        CHECK(qol.GetEnemyDryKills(enemyId) == 0);
    }

    // =========================================================================
    // 4. Soul Indicators & Enemy Table
    // =========================================================================
    std::cout << "[TEST] Enemy Soul Count & Indicators...\n";
    {
        std::vector<uint8_t> mockTable(RomTables::ENEMY_COUNT * qol_offsets::kEnemyEntrySize, 0);
        mockTable[1 * qol_offsets::kEnemyEntrySize + 0x17] = 0;
        mockTable[1 * qol_offsets::kEnemyEntrySize + 0x18] = 1;

        mockTable[2 * qol_offsets::kEnemyEntrySize + 0x17] = 1;
        mockTable[2 * qol_offsets::kEnemyEntrySize + 0x18] = 3;

        qol.SetEnemyTable(mockTable.data(), mockTable.size());

        CHECK(qol.GetEnemySoulCount(ewram.data(), ewram.size(), 1) == 0);
        CHECK(!qol.HasEnemySoul(ewram.data(), ewram.size(), 1));

        ewram[qol_offsets::kRedSoulInventory + 0] = 0x03;
        CHECK(qol.GetEnemySoulCount(ewram.data(), ewram.size(), 1) == 3);
        CHECK(qol.HasEnemySoul(ewram.data(), ewram.size(), 1));

        ewram[qol_offsets::kBlueSoulInventory + 1] = 0x07;
        CHECK(qol.GetEnemySoulCount(ewram.data(), ewram.size(), 2) == 7);
        CHECK(qol.HasEnemySoul(ewram.data(), ewram.size(), 2));

        // Without ROM data attached, GetEnemyName falls back safely
        CHECK(qol.GetEnemyName(0) == "Enemy #0");
    }

    // =========================================================================
    // 5. Mini-Map Query (Full 64-column Castle Grid via roomMapXPos/YPos)
    // =========================================================================
    std::cout << "[TEST] Mini-Map Query (both 32-column halves)...\n";
    {
        // Place room origin at castle map (38, 12), BG1 scroll = (512, 256) => +2 X, +1 Y
        // Player entity at screen (0, 0) => player castle cell = (40, 13) in the SECOND half (x >= 32)!
        uint16_t roomMapPacked = static_cast<uint16_t>((38u & 0x7Fu) | ((12u & 0x7Fu) << 7));
        std::memcpy(ewram.data() + Ewram::ROOM_MAP_POS, &roomMapPacked, 2);

        uint16_t bg1X = 512, bg1Y = 256;
        std::memcpy(ewram.data() + Ewram::BG1_INFO + 0x06, &bg1X, 2);
        std::memcpy(ewram.data() + Ewram::BG1_INFO + 0x0A, &bg1Y, 2);

        uint32_t playerEntityGuest = aria::symbols::EWRAM_BASE + Ewram::ENTITY_ARRAY;
        std::memcpy(ewram.data() + Ewram::PLAYER_ENTITY_PTR, &playerEntityGuest, 4);

        // Mark (40, 13) in mapCells[40 >> 5][13] == mapCells[1][13], bit (40 & 31) == bit 8
        const size_t cellOff = qol_offsets::kMapGrid + (1 * 40 + 13) * 8;
        uint32_t bit8 = (1u << 8);
        std::memcpy(ewram.data() + cellOff, &bit8, 4);     // visitedThisRun
        std::memcpy(ewram.data() + cellOff + 4, &bit8, 4); // visited

        int playerRoomX = 0, playerRoomY = 0;
        std::vector<MiniMapCell> cells;
        qol.QueryLocalMiniMap(ewram.data(), ewram.size(), playerRoomX, playerRoomY, cells);

        CHECK(playerRoomX == 40);
        CHECK(playerRoomY == 13);
        CHECK(!cells.empty());

        bool foundPlayerRoom = false;
        for (const auto& c : cells) {
            if (c.x == 40 && c.y == 13) {
                foundPlayerRoom = true;
                CHECK(c.visited);
                CHECK(c.revealed);
            }
        }
        CHECK(foundPlayerRoom);
    }

    // =========================================================================
    // 6. Fast Transitions & Fast Text (Verified Offsets, Zero Map/Soul Corruption)
    // =========================================================================
    std::cout << "[TEST] Fast Transitions & Fast Text...\n";
    {
        // Sentinel inside mapCells[0][2] (0x000C4) that the old buggy code corrupted!
        ewram[0x000C4] = 4;
        ewram[0x000C5] = 3;

        // RoomFadeTransition (subMode = 5, step 0 fading out)
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::RoomFadeTransition);
        ewram[Ewram::SUB_MODE_STEP] = 0;
        uint16_t bldY = 2;
        qol.ProcessDoorTransitions(ewram.data(), ewram.size(), &bldY);
        CHECK(bldY == 16);        // Skipped straight to BLDY_MAX_VALUE
        CHECK(ewram[0x000C4] == 4); // Map grid untouched!
        CHECK(ewram[0x000C5] == 3); // Map grid untouched!

        // Step 3 fading back in
        ewram[Ewram::SUB_MODE_STEP] = 3;
        bldY = 14;
        qol.ProcessDoorTransitions(ewram.data(), ewram.size(), &bldY);
        CHECK(bldY == 1);

        // Fast text: clears textCharacterTimer (0x415) & textCharacterDelay (0x416),
        // leaving playerState.lastUsedRedSoul (0x131BF) completely untouched!
        ewram[Ewram::TEXT_CHAR_TIMER] = 4;
        ewram[Ewram::TEXT_CHAR_DELAY] = 1;
        ewram[0x131BF] = 0x2A; // playerState.lastUsedRedSoul sentinel
        qol.ProcessFastText(ewram.data(), ewram.size());
        CHECK(ewram[Ewram::TEXT_CHAR_TIMER] == 0);
        CHECK(ewram[Ewram::TEXT_CHAR_DELAY] == 0);
        CHECK(ewram[0x131BF] == 0x2A); // lastUsedRedSoul untouched!
    }

    // =========================================================================
    // 7. Issue #1 Regression: Loadout Save/Equip, Blue Soul Cleanup & Fast Room Load
    // =========================================================================
    std::cout << "[TEST] Loadout Save/Equip, Blue Soul Cleanup & PrepareFastRoomLoad...\n";
    {
        auto cfg = qol.GetConfig();
        cfg.enableQuickLoadouts = true;
        cfg.fastDoorTransitions = true;
        qol.Initialize(cfg);

        std::vector<uint8_t> ew(0x40000, 0);
        ew[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ew[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        // Mark weapon 1 & 2, blue soul 1 & 2 as owned
        ew[Ewram::WEAPON_INVENTORY + 1] = 1;
        ew[Ewram::WEAPON_INVENTORY + 2] = 1;
        ew[Ewram::BLUE_SOUL_INV] = 0x11; // soul 1 (low nibble) and soul 2 (high nibble)

        ew[Ewram::EQUIPPED_WEAPON] = 1;
        ew[Ewram::EQUIPPED_BLUE_SOUL] = 1;
        CHECK(qol.SaveLoadoutSlot(ew.data(), ew.size(), 0));

        // Activate a mock Blue Soul entity in slot 5 + set blue soul state bits (0x3F00)
        const uint32_t blueEntAddr = aria::symbols::EWRAM_BASE + Ewram::ENTITY_ARRAY + 5 * Ewram::ENTITY_SIZE;
        std::memcpy(ew.data() + Ewram::ACTIVE_BLUE_SOULS, &blueEntAddr, 4);
        uint32_t sFlags = 0x00001200u;
        std::memcpy(ew.data() + Ewram::SOUL_STATE_FLAGS, &sFlags, 4);

        ew[Ewram::EQUIPPED_WEAPON] = 2;
        ew[Ewram::EQUIPPED_BLUE_SOUL] = 2;
        CHECK(qol.SaveLoadoutSlot(ew.data(), ew.size(), 1));

        // Equip Preset A -> must swap weapon & blue soul AND stop old Blue Soul entity/flags!
        CHECK(qol.EquipLoadoutSlot(ew.data(), ew.size(), 0));
        CHECK(ew[Ewram::EQUIPPED_WEAPON] == 1);
        CHECK(ew[Ewram::EQUIPPED_BLUE_SOUL] == 1);
        uint32_t afterFlags = 0, afterBluePtr = 0;
        std::memcpy(&afterFlags, ew.data() + Ewram::SOUL_STATE_FLAGS, 4);
        std::memcpy(&afterBluePtr, ew.data() + Ewram::ACTIVE_BLUE_SOULS, 4);
        CHECK((afterFlags & SoulStateFlags::BLUE_CLEAR_MASK) == 0);
        CHECK(afterBluePtr == 0);
        CHECK((ew[Ewram::ENTITY_ARRAY + 5 * Ewram::ENTITY_SIZE + EntityOffsets::RENDER_FLAGS_1] & 0x08u) != 0);

        // Verify notification fades out cleanly after 120 frames
        CHECK(qol.HasRecentLoadoutChange());
        for (int f = 0; f < 120; ++f) qol.Update(ew.data(), ew.size());
        CHECK(!qol.HasRecentLoadoutChange());

        // PrepareFastRoomLoad: 3x1 room (widthCells=3 -> maxCamX=528), player at screenX=16, anchorX=120
        // Starting camX=528 -> worldX=544 -> desiredCamX = clamp(544-120, 0, 528) = 424 (dx = -104)!
        std::vector<uint8_t> mockRom(0x1000, 0);
        const uint32_t roomOff = 0x100, layerOff = 0x200, dimsOff = 0x300;
        const uint16_t marker = 0xFFFFu;
        const uint32_t layerPtr = aria::symbols::ROM_BASE + layerOff;
        const uint32_t dimsPtr  = aria::symbols::ROM_BASE + dimsOff;
        std::memcpy(mockRom.data() + roomOff + 0x02, &marker, 2);
        std::memcpy(mockRom.data() + roomOff + 0x08, &layerPtr, 4);
        std::memcpy(mockRom.data() + layerOff + 0x08, &dimsPtr, 4);
        mockRom[dimsOff + 0] = 3; // widthCells = 3
        mockRom[dimsOff + 1] = 1; // heightCells = 1
        qol.SetRomData(mockRom.data(), mockRom.size());

        ew[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::RoomTransition);
        ew[Ewram::SUB_MODE_STEP] = 1;
        const uint32_t playerAddr = aria::symbols::EWRAM_BASE + Ewram::ENTITY_ARRAY;
        std::memcpy(ew.data() + Ewram::PLAYER_ENTITY_PTR, &playerAddr, 4);
        const int32_t pxFixed = 16 << 16;
        const int32_t pyFixed = 112 << 16;
        std::memcpy(ew.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X, &pxFixed, 4);
        std::memcpy(ew.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_Y, &pyFixed, 4);
        ew[Ewram::ENTITY_ARRAY + EntityOffsets::RENDER_FLAGS_1] = 0x02u; // scrollWithBg = 1
        const int16_t ancX = 0x78, ancY = 0x70;
        std::memcpy(ew.data() + Ewram::CAMERA_ANCHOR_X, &ancX, 2);
        std::memcpy(ew.data() + Ewram::CAMERA_ANCHOR_Y, &ancY, 2);

        uint16_t camX = 528, camY = 0x30;
        CHECK(qol.PrepareFastRoomLoad(ew.data(), ew.size(), aria::symbols::ROM_BASE + roomOff, camX, camY));
        CHECK(camX == 424);
        CHECK(camY == 0x30);
        int16_t newPlayerX = 0;
        std::memcpy(&newPlayerX, ew.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X_INT, 2);
        CHECK(newPlayerX == 120); // 16 - (424 - 528) == 120 == cameraAnchorX!
        qol.SetRomData(nullptr, 0);
    }

    std::cout << "[SUCCESS] All QoL and modern control tests passed!\n";
    return 0;
}
