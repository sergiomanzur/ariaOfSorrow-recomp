#undef NDEBUG
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "../src/gameplay/castle_tracker.hpp"
#include "../symbols/cvaos_symbols.hpp"

using namespace aria::gameplay;
using namespace aria::symbols::cvaos_us;

namespace {

template <typename T>
void WriteLe(uint8_t* p, T val) {
    std::memcpy(p, &val, sizeof(T));
}

void WriteTextEntry(std::vector<uint8_t>& rom, uint16_t textId, uint32_t strOff, const char* ascii) {
    WriteLe<uint32_t>(rom.data() + RomTables::TEXT_ENTRIES + static_cast<size_t>(textId) * 4u,
                      aria::symbols::ROM_BASE + strOff);
    rom[strOff + 0] = 0x00;
    rom[strOff + 1] = 0x00;
    const size_t len = std::strlen(ascii);
    std::memcpy(rom.data() + strOff + 2, ascii, len);
    rom[strOff + 2 + len] = 0x0A; // text terminator
}

void SetEwramBit(std::vector<uint8_t>& ewram, uint32_t baseOff, uint32_t bitIdx) {
    const uint32_t wordOff = baseOff + (bitIdx >> 5) * 4u;
    uint32_t word = 0;
    std::memcpy(&word, ewram.data() + wordOff, 4);
    word |= (1u << (bitIdx & 31u));
    std::memcpy(ewram.data() + wordOff, &word, 4);
}

void TestSyntheticRomAndLiveEvaluation() {
    // Allocate a clean 6 MB synthetic ROM covering all verified table offsets
    std::vector<uint8_t> rom(0x600000, 0x00);

    // Fill sMapCellRoomInfo with 0xFFFF (empty)
    for (int i = 0; i < kCastleMapWidth * kCastleMapHeight; ++i) {
        WriteLe<uint16_t>(rom.data() + RomTables::MAP_CELL_ROOM_INFO + static_cast<size_t>(i) * 2u, 0xFFFFu);
    }

    // Place 2 rooms in Area 0:
    //   Room 0 at cells (5, 10) and (6, 10) — Normal room with Bat (enemy 0), BossFlag spawner of Zombie (enemy 1),
    //                                         a Normal Potion pickup (flag 12), and a Hard Mode Weapon pickup (flag 13).
    //   Room 1 at cell (7, 10) — Save Room (bit 15 = 0x8000)
    //   Room 2 at cell (8, 10) — Warp Room (bit 14 = 0x4000) + Ability Soul container (Grave Keeper, idx 0, flag 1)
    const uint32_t area0TblOff = 0x50E000u;
    const uint32_t area1TblOff = 0x50E00Cu; // 3 rooms in Area 0
    WriteLe<uint32_t>(rom.data() + RomTables::AREA_ROOM_TABLES + 0, aria::symbols::ROM_BASE + area0TblOff);
    WriteLe<uint32_t>(rom.data() + RomTables::AREA_ROOM_TABLES + 4, aria::symbols::ROM_BASE + area1TblOff);

    const uint32_t bgMetaOff   = 0x510000u;
    const uint32_t bgLayersOff = 0x510010u;
    rom[bgMetaOff + 0] = 2; // widthCells
    rom[bgMetaOff + 1] = 1; // heightCells
    WriteLe<uint32_t>(rom.data() + bgLayersOff + 4, aria::symbols::ROM_BASE + bgMetaOff);

    const uint32_t rdef0Off = 0x510100u;
    const uint32_t rdef1Off = 0x510140u;
    const uint32_t rdef2Off = 0x510180u;
    WriteLe<uint32_t>(rom.data() + area0TblOff + 0, aria::symbols::ROM_BASE + rdef0Off);
    WriteLe<uint32_t>(rom.data() + area0TblOff + 4, aria::symbols::ROM_BASE + rdef1Off);
    WriteLe<uint32_t>(rom.data() + area0TblOff + 8, aria::symbols::ROM_BASE + rdef2Off);

    const uint32_t ent0Off = 0x510200u;
    const uint32_t ent1Off = 0x510300u;
    const uint32_t ent2Off = 0x510400u;

    for (auto [ro, eo] : std::vector<std::pair<uint32_t, uint32_t>>{{rdef0Off, ent0Off}, {rdef1Off, ent1Off}, {rdef2Off, ent2Off}}) {
        WriteLe<uint32_t>(rom.data() + ro + 0x08, aria::symbols::ROM_BASE + bgLayersOff);
        WriteLe<uint32_t>(rom.data() + ro + 0x14, aria::symbols::ROM_BASE + eo);
    }

    // Room 0 entity list: Bat (eid 0), BossFlagSpawner->Zombie (eid 1), Normal Consumable 0 (flag 12), Hard Weapon 0 (flag 13)
    auto writeRec = [&](uint32_t base, size_t idx, int16_t x, int16_t y, uint8_t kind, uint8_t eid, uint16_t p0, uint16_t p1) {
        uint8_t* p = rom.data() + base + idx * 12u;
        WriteLe<int16_t>(p + 0, x);
        WriteLe<int16_t>(p + 2, y);
        p[4] = static_cast<uint8_t>(idx);
        p[5] = kind;
        p[6] = eid;
        p[7] = 0;
        WriteLe<uint16_t>(p + 8, p0);
        WriteLe<uint16_t>(p + 10, p1);
    };
    writeRec(ent0Off, 0, 120, 80, 1, 0, 0, 0);   // Bat
    writeRec(ent0Off, 1, 180, 80, 2, 10, 1, 0);  // BossFlagEnemySpawner -> Zombie (eid 1)
    writeRec(ent0Off, 2, 200, 90, 4, 2, 12, 0);  // Normal Consumable #0, flag 12
    writeRec(ent0Off, 3, 240, 90, 5, 3, 13, 0);  // Hard Mode Weapon #0, flag 13
    writeRec(ent0Off, 4, 0x7FFF, 0, 0, 0, 0, 0); // Terminator

    writeRec(ent1Off, 0, 120, 80, 2, 28, 0, 0);  // SavePointCreate
    writeRec(ent1Off, 1, 0x7FFF, 0, 0, 0, 0, 0);

    writeRec(ent2Off, 0, 120, 80, 2, 31, 0, 0);  // WarpRoomCreate
    writeRec(ent2Off, 1, 160, 80, 4, 8, 1, 1);   // Ability Soul #0 container, flag 1
    writeRec(ent2Off, 2, 0x7FFF, 0, 0, 0, 0, 0);

    // Populate sMapCellRoomInfo
    auto setCellInfo = [&](int x, int y, uint16_t v) {
        WriteLe<uint16_t>(rom.data() + RomTables::MAP_CELL_ROOM_INFO + static_cast<size_t>(y * kCastleMapWidth + x) * 2u, v);
    };
    setCellInfo(5, 10, 0x0000u);            // Area 0, Room 0
    setCellInfo(6, 10, 0x0000u);            // Area 0, Room 0
    setCellInfo(7, 10, 0x8001u);            // Area 0, Room 1, Save Room (bit 15)
    setCellInfo(8, 10, 0x4002u);            // Area 0, Room 2, Warp Room (bit 14)

    // Secret wall coordinate table: flag 0 = top edge of (5, 10), terminator (-1, 0)
    rom[RomTables::GAME_FLAG_MAP_COORDS + 0] = 5;
    rom[RomTables::GAME_FLAG_MAP_COORDS + 1] = 10;
    rom[RomTables::GAME_FLAG_MAP_COORDS + 2] = static_cast<uint8_t>(-1);
    // Set topEdge = SecretFlag (1 << 2 = 4) and leftEdge = Wall (3) at (5, 10): odd X -> low nibble
    rom[RomTables::MAP_CELL_EDGES + (10u << 5) + (5u >> 1)] = static_cast<uint8_t>((1u << 2) | 3u);

    // Enemy 0 (Bat): HP=12, Red Soul index 2 (1-based), drop0 = global 1 (Potion), weak to Fire
    uint8_t* bat = rom.data() + RomTables::ENEMY_DATA + 0 * RomTables::ENEMY_ENTRY_SIZE;
    WriteLe<uint16_t>(bat + EnemyTemplateOffsets::DROP_ITEM_0, 1);
    WriteLe<uint16_t>(bat + EnemyTemplateOffsets::HP, 12);
    bat[EnemyTemplateOffsets::SOUL_TYPE] = 0;  // Red
    bat[EnemyTemplateOffsets::SOUL_INDEX] = 2; // 1-based -> Red soul idx 1
    WriteLe<uint16_t>(bat + EnemyTemplateOffsets::WEAKNESS, EnemyAttrBits::FIRE | EnemyAttrBits::HOLY);

    // Names in ROM text table
    WriteLe<uint16_t>(rom.data() + RomTables::ENEMY_NAME_TEXT_IDS + 0, 20);
    WriteTextEntry(rom, 20, 0x520000u, "Bat");
    WriteLe<uint16_t>(rom.data() + RomTables::ENEMY_NAME_TEXT_IDS + 2, 21);
    WriteTextEntry(rom, 21, 0x520020u, "Zombie");
    WriteLe<uint16_t>(rom.data() + RomTables::CONSUMABLE_INFO + 0, 0); // nameIdx 0
    WriteLe<uint16_t>(rom.data() + RomTables::WEAPON_INFO + 0, 1);     // nameIdx 1
    WriteLe<uint16_t>(rom.data() + RomTables::ITEM_NAME_TEXT_IDS + 0, 30);
    WriteLe<uint16_t>(rom.data() + RomTables::ITEM_NAME_TEXT_IDS + 2, 31);
    WriteTextEntry(rom, 30, 0x520040u, "Potion");
    WriteTextEntry(rom, 31, 0x520060u, "Knife");
    WriteTextEntry(rom, RomTables::SOUL_TEXT_BASE_RED + 1, 0x520080u, "Bat");
    WriteTextEntry(rom, RomTables::SOUL_TEXT_BASE_ABIL + 0, 0x5200A0u, "Grave Keeper");

    auto& tracker = CastleTracker::Get();
    assert(tracker.BuildFromRom(rom.data(), rom.size(), 1));
    assert(tracker.IsIndexed());
    assert(tracker.GetValidCellCount() == 4);
    assert(tracker.GetSaveCellCount() == 1);
    assert(tracker.GetWarpCellCount() == 1);
    assert(tracker.GetRooms().size() == 3);
    assert(tracker.GetPickups().size() == 3);
    assert(tracker.GetSouls().size() == kCollectibleSoulTotal + kAbilitySoulCount);

    // Check Save vs Warp bit decoding
    assert(tracker.GetCell(7, 10).isSaveRoom && !tracker.GetCell(7, 10).isWarpRoom);
    assert(tracker.GetCell(8, 10).isWarpRoom && !tracker.GetCell(8, 10).isSaveRoom);
    assert(tracker.GetCell(5, 10).topEdge == MapEdgeKind::SecretFlag);
    assert(tracker.GetCell(5, 10).topSecretFlag == 0);
    assert(tracker.GetCell(5, 10).leftEdge == MapEdgeKind::Wall);

    // Check enemy & soul indexing
    const auto& batInfo = tracker.GetBestiary()[0];
    assert(batInfo.name == "Bat");
    assert(batInfo.hp == 12);
    assert(batInfo.dropName0 == "Potion");
    assert(batInfo.soulName == "Bat");
    assert(batInfo.spawnRoomIndices.size() == 1 && batInfo.spawnRoomIndices[0] == 0);
    assert(CastleTracker::FormatElementMask(batInfo.weaknessMask) == "FIR/HLY");
    assert(tracker.GetBestiary()[1].spawnRoomIndices.size() == 1 && tracker.GetBestiary()[1].spawnRoomIndices[0] == 0);

    // Check pickup decoding
    assert(tracker.GetPickups()[0].name == "Potion" && tracker.GetPickups()[0].condition == PickupCondition::Normal);
    assert(tracker.GetPickups()[1].name == "Knife" && tracker.GetPickups()[1].condition == PickupCondition::HardModeOnly);
    assert(tracker.GetPickups()[2].category == PickupCategory::AbilitySoul);

    // Evaluate Live EWRAM state (Normal mode first)
    std::vector<uint8_t> ewram(0x40000, 0x00);
    ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
    ewram[Ewram::CURRENT_AREA] = 0;
    ewram[Ewram::CURRENT_ROOM] = 0;
    WriteLe<uint16_t>(ewram.data() + Ewram::ROOM_MAP_POS, static_cast<uint16_t>(5u | (10u << 7)));
    WriteLe<uint32_t>(ewram.data() + Ewram::LANGUAGE, 1u);

    // Visit cell (5, 10)
    const size_t mapCellOff = Ewram::MAP_CELLS + (0u * 40u + 10u) * 8u;
    WriteLe<uint32_t>(ewram.data() + mapCellOff + 4u, 1u << 5);

    // Defeat Bat (id 0), obtain Drop 0, own 2 Bat souls (Red idx 1 = upper nibble of byte 0)
    SetEwramBit(ewram, Ewram::ENEMY_FLAGS, 0);
    SetEwramBit(ewram, Ewram::ENEMY_FLAGS + 16u, 0);
    ewram[Ewram::RED_SOUL_INV + 0] = 0x20u; // soulIndex 1 = 2 copies
    // Own Grave Keeper ability soul (idx 0)
    ewram[Ewram::ABILITY_SOUL_INV + 0] = 0x01u;
    // Collect Potion pickup (flag 12)
    SetEwramBit(ewram, Ewram::COLLECTED_PICKUPS, 12);
    // Defeat Creaking Skull boss flag
    WriteLe<uint16_t>(ewram.data() + Ewram::BOSS_EVENT_FLAGS, BossDefeatedFlags::CREAKING_SKULL);

    CastleProgressSnapshot snap;
    assert(tracker.EvaluateLiveState(ewram.data(), ewram.size(), snap));
    assert(snap.valid && snap.inGame);
    assert(snap.playerCellX == 5 && snap.playerCellY == 10);
    assert(snap.visitedCells == 1);
    assert(snap.mapCompletionTenths == (1000 / kCastleTotalCells));
    assert(snap.bestiaryDefeated == 1);
    assert(snap.enemyDefeated[0] == 1 && snap.enemyDrop0Obtained[0] == 1 && snap.enemyDrop1Obtained[0] == 0);
    assert(snap.enemySoulCount[0] == 2);
    assert(snap.redSoulsOwned == 1 && snap.collectibleSoulsOwned == 1 && snap.abilitySoulsOwned == 1);
    assert(snap.bossesDefeated == 1);
    // Normal mode: 2 applicable pickups (Potion + Grave Keeper), 1 collected (Potion)
    assert(snap.pickupsApplicable == 2 && snap.pickupsCollected == 1);
    assert(snap.rooms[0].visitedCells == 1 && snap.rooms[0].totalCells == 2);
    assert(snap.rooms[0].uncollectedPickups == 0); // Potion collected, Hard-mode Knife excluded
    assert(snap.rooms[0].hasSecretWallUnbroken == true);

    // Break secret wall flag 0 & switch to Hard Mode -> Hard Mode pickup now applicable & uncollected!
    SetEwramBit(ewram, Ewram::GAME_FLAGS, 0);
    ewram[Ewram::DIFFICULTY_BYTE] = 0x10u; // Hard Mode
    assert(tracker.EvaluateLiveState(ewram.data(), ewram.size(), snap));
    assert(snap.isHardMode);
    assert(snap.rooms[0].hasSecretWallUnbroken == false);
    assert(snap.pickupsApplicable == 3 && snap.pickupsCollected == 1);
    assert(snap.rooms[0].uncollectedPickups == 1);

    tracker.Clear();
    std::cout << "[PASS] TestSyntheticRomAndLiveEvaluation\n";
}

void TestRealUsaRomIntegrityIfPresent() {
    std::filesystem::path romPath;
    for (const auto& candidate : {
             std::filesystem::path("Castlevania - Aria of Sorrow (USA).gba"),
             std::filesystem::path("../Castlevania - Aria of Sorrow (USA).gba"),
             std::filesystem::path("../../Castlevania - Aria of Sorrow (USA).gba")}) {
        if (std::filesystem::exists(candidate)) {
            romPath = candidate;
            break;
        }
    }
    if (romPath.empty()) {
        std::cout << "[SKIP] TestRealUsaRomIntegrityIfPresent (local ROM not present)\n";
        return;
    }

    std::ifstream ifs(romPath, std::ios::binary);
    assert(ifs.is_open());
    std::vector<uint8_t> rom((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    assert(rom.size() == 8u * 1024u * 1024u);

    auto& tracker = CastleTracker::Get();
    assert(tracker.BuildFromRom(rom.data(), rom.size(), 1));
    assert(tracker.GetValidCellCount() == 848);
    assert(tracker.GetSaveCellCount() == 17);
    assert(tracker.GetWarpCellCount() == 8);
    assert(tracker.GetRooms().size() == 343);
    assert(tracker.GetPickups().size() == 121);
    assert(tracker.GetSouls().size() == 120);

    // Every single one of the 113 enemies must have a decoded name and at least 1 spawn room
    const auto& bestiary = tracker.GetBestiary();
    for (int e = 0; e < kBestiaryEnemyCount; ++e) {
        assert(!bestiary[static_cast<size_t>(e)].name.empty());
        assert(!bestiary[static_cast<size_t>(e)].spawnRoomIndices.empty());
    }
    assert(bestiary[0].name == "Bat");
    assert(bestiary[112].name == "Chaos");

    // Every single one of the 120 souls must have a decoded name and >= 1 obtainable room
    for (const auto& s : tracker.GetSouls()) {
        assert(!s.name.empty());
        assert(!s.roomIndices.empty());
    }

    // Verify Hard Mode (5) and 100% Soul Reward Chaos Ring (1) pickups
    int hardCount = 0;
    int hundredPctCount = 0;
    bool foundChaosRing = false;
    for (const auto& pk : tracker.GetPickups()) {
        assert(!pk.name.empty());
        assert(pk.roomIndex >= 0 && pk.roomIndex < static_cast<int>(tracker.GetRooms().size()));
        if (pk.condition == PickupCondition::HardModeOnly) ++hardCount;
        if (pk.condition == PickupCondition::AllSouls100) {
            ++hundredPctCount;
            if (pk.name == "Chaos Ring") foundChaosRing = true;
        }
    }
    assert(hardCount == 5);
    assert(hundredPctCount == 1);
    assert(foundChaosRing);

    tracker.Clear();
    std::cout << "[PASS] TestRealUsaRomIntegrityIfPresent (848 cells, 343 rooms, 113 enemies, 120 souls, 121 pickups)\n";
}

} // namespace

int main() {
    std::cout << "Running CastleTracker Unit Tests...\n";
    TestSyntheticRomAndLiveEvaluation();
    TestRealUsaRomIntegrityIfPresent();
    std::cout << "All CastleTracker Tests PASSED!\n";
    return 0;
}
