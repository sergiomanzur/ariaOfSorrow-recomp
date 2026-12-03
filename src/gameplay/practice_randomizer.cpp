#include "gameplay/practice_randomizer.hpp"

#include <algorithm>
#include <cstring>

#include "symbols/cvaos_symbols.hpp"

namespace aria::gameplay {
namespace {

using namespace aria::symbols::cvaos_us;

// Verified from ROM sAreaRoomTables (0x0850EF08), sDebugExitOptions (0x084F0B70),
// and RoomEntityRecord scans of every boss arena in USA v1.0.
constexpr WarpPreset kWarpPresets[] = {
    // Castle Areas (sDebugExitOptions verified room indices)
    {"Castle Corridor (Entrance)", "Area",  0,  3, 0,   0,  80, 120, 0x0000},
    {"Chapel",                     "Area",  1, 14, 0,   0,  80, 112, 0x0000},
    {"Study (Library)",            "Area",  2, 12, 0,   0,  80, 112, 0x0000},
    {"Dance Hall",                 "Area",  3, 18, 0,   0,  80, 112, 0x0000},
    {"Inner Quarters",             "Area",  4, 20, 0,   0,  80, 112, 0x0000},
    {"Floating Garden",            "Area",  5,  7, 0,   0,  80, 112, 0x0000},
    {"Clock Tower",                "Area",  6, 31, 0,   0,  80, 112, 0x0000},
    {"Underground Reservoir",      "Area",  7, 12, 0,   0,  80, 112, 0x0000},
    {"The Arena",                  "Area",  8,  5, 0,   0,  80, 112, 0x0000},
    {"Top Floor",                  "Area",  9, 22, 0,   0,  80, 112, 0x0000},
    {"Chaotic Realm (Start)",      "Area", 11, 30, 0,   0,  80, 112, 0x0000},

    // Boss Arenas (verified RoomEntityRecord enemy spawns & BOSS_DEFEATED_* flags)
    {"Boss: Creaking Skull",       "Boss",  0, 10, 0,   0,  48, 128, 0x0800},
    {"Boss: Manticore",            "Boss",  1,  6, 0, 800,  48, 128, 0x0400},
    {"Boss: Great Armor",          "Boss",  2, 15, 0,   0,  48, 128, 0x0000},
    {"Boss: Big Golem",            "Boss",  3, 19, 0,   0,  48, 128, 0x1000},
    {"Boss: Headhunter",           "Boss",  4, 11, 0,   0,  48, 128, 0x0010},
    {"Boss: Julius Belmont",       "Boss",  5,  6, 0,   0,  48, 128, 0x0004},
    {"Boss: Death",                "Boss",  6,  7, 0,   0,  48, 112, 0x0002},
    {"Boss: Legion",               "Boss",  7, 37, 0, 128,  48, 128, 0x0020},
    {"Boss: Balore",               "Boss",  8,  1, 0,   0,  48, 112, 0x0040},
    {"Boss: Graham",               "Boss",  9,  4, 0,   0,  48, 128, 0x0001},
    {"Boss: Chaos",                "Boss", 11, 20, 0,   0,  48, 112, 0x0080},
};
constexpr size_t kWarpPresetCount = sizeof(kWarpPresets) / sizeof(kWarpPresets[0]);

// Curated pool of safe regular castle enemies from sEnemyData[0..112]:
// excludes all bosses, water-only creatures, progression ability enemies (Kicker Skeleton=83),
// and room-geometry/trap actors that require special room setup.
constexpr uint8_t kSafeRegularEnemies[] = {
    0,  // Bat
    1,  // Zombie
    2,  // Skeleton
    4,  // Axe Armor
    5,  // Skull Archer
    6,  // Peeping Eye
    9,  // Blue Crow
    10, // Buer
    12, // Zombie Soldier
    13, // Skeleton Knight
    14, // Ghost
    15, // Siren
    16, // Tiny Devil
    17, // Durga
    18, // Rock Armor
    19, // Giant Ghost
    20, // Winged Skeleton
    21, // Minotaur
    22, // Student Witch
    23, // Arachne
    24, // Fleaman
    25, // Evil Butcher
    26, // Quezlcoatl
    27, // Ectoplasm
    28, // Catoblepas
    29, // Ghost Dancer
    30, // Waiter Skeleton
    31, // Killer Doll
    32, // Zombie Officer
    34, // Wooden Golem
    36, // Persephone
    37, // Lilith
    38, // Nemesis
    39, // Kyoma Demon
    41, // Valkyrie
    42, // Witch
    43, // Curly
    44, // Altair
    45, // Red Crow
    46, // Cockatrice
    47, // Dead Warrior
    48, // Devil
    49, // Imp
    50, // Werewolf
    51, // Gorgon
    52, // Disc Armor
    53, // Golem
    55, // Gremlin
    56, // Harpy
    57, // Medusa Head
    58, // Bomber Armor
    59, // Lightning Doll
    70, // Dryad
    72, // Arc Demon
    73, // Cagnazzo
    74, // Ripper
    75, // Werejaguar
    76, // Ukoback
    78, // Biphron
    79, // Mandragora
    82, // Dead Crusader
    84, // Weretiger
    85, // Killer Mantle
    86, // Mudman
    87, // Gargoyle
    88, // Red Minotaur
    89, // Beam Skeleton
    90, // Alastor
    91, // Skull Millione
    93, // Gladiator
    94, // Bael
    95, // Succubus
    98, // Erinys
    99, // Lubicant
    100,// Basilisk
    102,// Demon Lord
    103,// Final Guard
    104,// Flame Demon
};
constexpr size_t kSafeRegularEnemyCount = sizeof(kSafeRegularEnemies) / sizeof(kSafeRegularEnemies[0]);

// Verified soul counts per type (soul_trade.c / ewram.h):
// Red (Bullet): 56 (0..55), Blue (Guardian): 24 (0..23), Yellow (Enchant): 36 (0..35)
constexpr uint8_t kSoulCounts[3] = {56, 24, 36};
constexpr uint16_t kGlobalItemCount = 136; // 1..32 consumables, 33..91 weapons, 92..136 armors/accessories

uint32_t ReadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void WriteLE16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void WriteLE32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

TopGameMode DebugKindToGameMode(DebugMenuKind kind) {
    switch (kind) {
        case DebugMenuKind::MasterDebugMenu: return TopGameMode::Debug;
        case DebugMenuKind::StageSelectExit: return TopGameMode::DebugExit;
        case DebugMenuKind::TestMenu1967:    return TopGameMode::DebugTestMenu;
        case DebugMenuKind::DebugRoom2229:   return TopGameMode::DebugRoom;
        case DebugMenuKind::NestedMenu2739:  return TopGameMode::DebugNestedMenu;
        case DebugMenuKind::EventMenu4531:   return TopGameMode::DebugEventMenu;
    }
    return TopGameMode::Debug;
}

const char* DebugKindName(DebugMenuKind kind) {
    switch (kind) {
        case DebugMenuKind::MasterDebugMenu: return "Master Debug Menu";
        case DebugMenuKind::StageSelectExit: return "Debug Stage Select";
        case DebugMenuKind::TestMenu1967:    return "Debug 1967 (Enemy/Sound/Obj)";
        case DebugMenuKind::DebugRoom2229:   return "Debug 2229 (Debug Room)";
        case DebugMenuKind::NestedMenu2739:  return "Debug 2739 (BG/OBJ/SIO)";
        case DebugMenuKind::EventMenu4531:   return "Debug 4531 (Event Scenes)";
    }
    return "Debug Menu";
}

} // namespace

PracticeRandomizer::PracticeRandomizer() {
    RebuildPermutations();
}

PracticeRandomizer& PracticeRandomizer::Get() {
    static PracticeRandomizer instance;
    return instance;
}

uint64_t PracticeRandomizer::SplitMix64(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

void PracticeRandomizer::SetPracticeConfig(const config::PracticeConfig& cfg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_practiceCfg = cfg;
}

void PracticeRandomizer::SetRandomizerConfig(const config::RandomizerConfig& cfg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const bool needRebuild = (cfg.seed != m_randoCfg.seed) || (cfg.safeLogic != m_randoCfg.safeLogic);
    m_randoCfg = cfg;
    if (needRebuild) {
        RebuildPermutations();
    }
}

void PracticeRandomizer::RebuildPermutations() {
    m_soulPool.clear();
    for (uint8_t t = 0; t < 3; ++t) {
        for (uint8_t s = 0; s < kSoulCounts[t]; ++s) {
            if (m_randoCfg.safeLogic && IsProtectedKeySoul(t, s)) continue;
            m_soulPool.emplace_back(t, s);
        }
    }
    m_soulPermuted = m_soulPool;
    uint64_t st = static_cast<uint64_t>(m_randoCfg.seed) ^ 0x534F554C52414E44ULL;
    for (size_t i = m_soulPermuted.size(); i > 1; --i) {
        st = SplitMix64(st);
        const size_t j = static_cast<size_t>(st % i);
        std::swap(m_soulPermuted[i - 1], m_soulPermuted[j]);
    }

    m_itemPermuted.resize(kGlobalItemCount);
    for (uint16_t i = 0; i < kGlobalItemCount; ++i) {
        m_itemPermuted[i] = static_cast<uint16_t>(i + 1);
    }
    uint64_t ist = static_cast<uint64_t>(m_randoCfg.seed) ^ 0x4954454D52414E44ULL;
    for (size_t i = m_itemPermuted.size(); i > 1; --i) {
        ist = SplitMix64(ist);
        const size_t j = static_cast<size_t>(ist % i);
        std::swap(m_itemPermuted[i - 1], m_itemPermuted[j]);
    }
}

const WarpPreset* PracticeRandomizer::GetWarpPresets(size_t& outCount) {
    outCount = kWarpPresetCount;
    return kWarpPresets;
}

const WarpPreset* PracticeRandomizer::GetWarpPreset(size_t index) {
    if (index >= kWarpPresetCount) return nullptr;
    return &kWarpPresets[index];
}

uint32_t PracticeRandomizer::ResolveRoomDefPointer(const uint8_t* rom, size_t romSize,
                                                   uint8_t areaId, uint8_t roomId) {
    if (!rom || romSize < RomTables::AREA_ROOM_TABLES + RomTables::AREA_TABLE_COUNT * 4) {
        return 0;
    }
    if (areaId >= RomTables::AREA_TABLE_COUNT) return 0;

    const uint32_t areaTableAddr = ReadLE32(rom + RomTables::AREA_ROOM_TABLES + static_cast<size_t>(areaId) * 4);
    if (areaTableAddr < symbols::ROM_BASE) return 0;
    const size_t areaTableOff = static_cast<size_t>(areaTableAddr - symbols::ROM_BASE);

    // Bound roomId safely against the next area table (or ROM end).
    size_t maxRooms = 80;
    if (areaId + 1 < RomTables::AREA_TABLE_COUNT) {
        const uint32_t nextTableAddr = ReadLE32(rom + RomTables::AREA_ROOM_TABLES + static_cast<size_t>(areaId + 1) * 4);
        if (nextTableAddr > areaTableAddr) {
            maxRooms = std::min<size_t>(maxRooms, (nextTableAddr - areaTableAddr) / 4);
        }
    }
    if (roomId >= maxRooms) return 0;

    const size_t ptrOff = areaTableOff + static_cast<size_t>(roomId) * 4;
    if (ptrOff + 4 > romSize) return 0;

    const uint32_t roomDefAddr = ReadLE32(rom + ptrOff);
    if (roomDefAddr < symbols::ROM_BASE ||
        static_cast<size_t>(roomDefAddr - symbols::ROM_BASE) + 0x20 > romSize) {
        return 0;
    }
    return roomDefAddr;
}

bool PracticeRandomizer::RequestPresetWarp(size_t presetIndex, bool resetBossFlag) {
    const WarpPreset* p = GetWarpPreset(presetIndex);
    if (!p) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_practiceCfg.enablePracticeTools) return false;
    m_pendingWarp.active = true;
    m_pendingWarp.areaId = p->areaId;
    m_pendingWarp.roomId = p->roomId;
    m_pendingWarp.camX = p->cameraX;
    m_pendingWarp.camY = p->cameraY;
    m_pendingWarp.playerX = p->playerX;
    m_pendingWarp.playerY = p->playerY;
    m_pendingWarp.clearBossFlag = resetBossFlag ? p->resetBossFlagBit : 0;
    m_pendingWarp.label = p->name;
    return true;
}

bool PracticeRandomizer::RequestCustomWarp(uint8_t areaId, uint8_t roomId,
                                           uint16_t camX, uint16_t camY,
                                           int16_t playerX, int16_t playerY,
                                           uint16_t clearBossFlag) {
    if (areaId >= RomTables::AREA_TABLE_COUNT) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_practiceCfg.enablePracticeTools) return false;
    m_pendingWarp.active = true;
    m_pendingWarp.areaId = areaId;
    m_pendingWarp.roomId = roomId;
    m_pendingWarp.camX = camX;
    m_pendingWarp.camY = camY;
    m_pendingWarp.playerX = playerX;
    m_pendingWarp.playerY = playerY;
    m_pendingWarp.clearBossFlag = clearBossFlag;
    m_pendingWarp.label = "Area " + std::to_string(areaId) + " Room " + std::to_string(roomId);
    return true;
}

bool PracticeRandomizer::RequestDebugMenu(DebugMenuKind kind) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_practiceCfg.enableDebugMenus) return false;
    m_pendingDebug.active = true;
    m_pendingDebug.kind = kind;
    return true;
}

bool PracticeRandomizer::ApplyPending(uint8_t* ewram, size_t ewramSize,
                                      const uint8_t* rom, size_t romSize,
                                      const DebugGfxInitCallback& debugGfxInit) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return false;

    PendingWarp warp;
    PendingDebugMenu dbg;
    bool practiceEnabled = false;
    bool debugEnabled = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        practiceEnabled = m_practiceCfg.enablePracticeTools;
        debugEnabled = m_practiceCfg.enableDebugMenus;
        if (m_pendingDebug.active) {
            dbg = m_pendingDebug;
            m_pendingDebug.active = false;
        } else if (m_pendingWarp.active) {
            warp = m_pendingWarp;
            m_pendingWarp.active = false;
        }
    }

    if (dbg.active && debugEnabled) {
        const TopGameMode targetMode = DebugKindToGameMode(dbg.kind);
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(targetMode);
        ewram[Ewram::GAME_MODE_STAGE] = 0;
        ewram[Ewram::GAME_MODE_SUBSTAGE] = 0;
        ewram[Ewram::DEBUG_EVENT_STATE] = 0;
        ewram[Ewram::DEBUG_EVENT_SUBSTAGE] = 0;
        ewram[Ewram::PAUSED_FLAGS] &= static_cast<uint8_t>(~0x01u);

        if (debugGfxInit) {
            debugGfxInit(dbg.kind);
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_debugMenusLaunched;
        m_lastAction = std::string("Launched ") + DebugKindName(dbg.kind);
        return true;
    }

    if (warp.active && practiceEnabled) {
        // Only warp cleanly while inside GAME_MODE_IN_GAME (mode == 4).
        if (ewram[Ewram::GAME_MODE] != static_cast<uint8_t>(TopGameMode::InGame)) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_lastAction = "Warp skipped (must be in-game)";
            return false;
        }
        const uint32_t roomDefPtr = ResolveRoomDefPointer(rom, romSize, warp.areaId, warp.roomId);
        if (roomDefPtr == 0) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_lastAction = "Warp failed (invalid area/room)";
            return false;
        }

        if (warp.clearBossFlag != 0) {
            uint16_t bossFlags = 0;
            std::memcpy(&bossFlags, ewram + Ewram::BOSS_EVENT_FLAGS, 2);
            bossFlags &= static_cast<uint16_t>(~warp.clearBossFlag);
            std::memcpy(ewram + Ewram::BOSS_EVENT_FLAGS, &bossFlags, 2);
        }

        // Mirrors RoomJump_SetDestination() + RoomJump_Begin() (map_flags.c:123, map_screen.c:921).
        WriteLE32(ewram + Ewram::ROOM_JUMP_DEST, roomDefPtr);
        WriteLE16(ewram + Ewram::ROOM_JUMP_CAM_X, warp.camX);
        WriteLE16(ewram + Ewram::ROOM_JUMP_CAM_Y, warp.camY);
        WriteLE16(ewram + Ewram::ROOM_JUMP_PLAYER_X, static_cast<uint16_t>(warp.playerX));
        WriteLE16(ewram + Ewram::ROOM_JUMP_PLAYER_Y, static_cast<uint16_t>(warp.playerY));
        ewram[Ewram::PAUSED_FLAGS] = static_cast<uint8_t>((ewram[Ewram::PAUSED_FLAGS] & ~0x02u) | 0x01u);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::RoomJump);
        ewram[Ewram::SUB_MODE_STEP] = 0;

        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_warpsExecuted;
        m_lastAction = "Warped to " + warp.label;
        return true;
    }

    return false;
}

bool PracticeRandomizer::IsSafeRegularEnemy(uint8_t enemyId, bool /*safeLogic*/) {
    for (uint8_t id : kSafeRegularEnemies) {
        if (id == enemyId) return true;
    }
    return false;
}

bool PracticeRandomizer::IsProtectedKeySoul(uint8_t soulType, uint8_t soulId) {
    // Verified sKeySouls (0x084F140C, soul_trade.c:61):
    // Blue 0 (Flying Armor), Blue 1 (Black Panther), Blue 2 (Giant Bat)
    // Plus Graham true-ending triad: Red 42 (Flame Demon), Blue 2 (Giant Bat), Yellow 6 (Succubus)
    if (soulType == 1 && (soulId == 0 || soulId == 1 || soulId == 2)) return true;
    if (soulType == 0 && soulId == 42) return true;
    if (soulType == 2 && soulId == 6) return true;
    return false;
}

uint8_t PracticeRandomizer::PickRandomizedEnemy(uint8_t areaId, uint8_t roomId,
                                                uint8_t spawnIndex, uint8_t originalEnemyId) const {
    if (!IsSafeRegularEnemy(originalEnemyId, m_randoCfg.safeLogic)) {
        return originalEnemyId;
    }
    const uint64_t key = (static_cast<uint64_t>(m_randoCfg.seed) << 32) ^
                         (static_cast<uint64_t>(areaId) << 24) ^
                         (static_cast<uint64_t>(roomId) << 16) ^
                         (static_cast<uint64_t>(spawnIndex) << 8) ^
                         static_cast<uint64_t>(originalEnemyId);
    const uint64_t h = SplitMix64(key);
    return kSafeRegularEnemies[h % kSafeRegularEnemyCount];
}

std::pair<uint8_t, uint8_t> PracticeRandomizer::PermuteSoulDrop(uint8_t soulType, uint8_t soulId) const {
    if (soulType >= 3 || soulId >= kSoulCounts[soulType]) {
        return {soulType, soulId};
    }
    if (m_randoCfg.safeLogic && IsProtectedKeySoul(soulType, soulId)) {
        return {soulType, soulId};
    }
    for (size_t i = 0; i < m_soulPool.size(); ++i) {
        if (m_soulPool[i].first == soulType && m_soulPool[i].second == soulId) {
            return m_soulPermuted[i];
        }
    }
    return {soulType, soulId};
}

uint16_t PracticeRandomizer::PermuteGlobalItemDrop(uint16_t globalItemId) const {
    if (globalItemId < 1 || globalItemId > kGlobalItemCount) return globalItemId;
    return m_itemPermuted[globalItemId - 1];
}

std::pair<uint8_t, uint16_t> PracticeRandomizer::PickRandomizedRoomPickup(
    uint8_t areaId, uint8_t roomId, uint8_t spawnIndex,
    uint8_t originalType, uint16_t originalId) const {
    // Only randomize item pickups: type 2 (consumable), 3 (weapon), 4 (armor/accessory).
    // Preserve type 0 (MP), type 1 (Gold), and >= 5 (soul containers / ability pedestals).
    if (originalType < 2 || originalType > 4) {
        return {originalType, originalId};
    }
    const uint64_t key = (static_cast<uint64_t>(m_randoCfg.seed) << 32) ^
                         0x5049434B00000000ULL ^
                         (static_cast<uint64_t>(areaId) << 24) ^
                         (static_cast<uint64_t>(roomId) << 16) ^
                         (static_cast<uint64_t>(spawnIndex) << 8) ^
                         (static_cast<uint64_t>(originalType) << 4) ^
                         static_cast<uint64_t>(originalId);
    const uint16_t globalId = static_cast<uint16_t>((SplitMix64(key) % kGlobalItemCount) + 1);
    const uint16_t mapped = PermuteGlobalItemDrop(globalId);
    // Convert 1-based global ID back to (type, localId) matching pickup.c:353-379.
    const uint16_t z = mapped - 1;
    if (z <= 31) return {2, z};
    if (z <= 90) return {3, static_cast<uint16_t>(z - 32)};
    return {4, static_cast<uint16_t>(z - 91)};
}

void PracticeRandomizer::OnRoomEntitySpawn(uint32_t* regs, uint8_t* ewram, size_t ewramSize,
                                           const uint8_t* rom, size_t romSize) {
    if (!m_randoCfg.enableRandomizer || !regs || !ewram || ewramSize < Ewram::RANDOMIZER_RECORD_SCRATCH + 16) {
        return;
    }

    const uint32_t recAddr = regs[0];
    uint8_t rec[12]{};
    if (recAddr >= symbols::ROM_BASE && rom &&
        static_cast<size_t>(recAddr - symbols::ROM_BASE) + 12 <= romSize) {
        std::memcpy(rec, rom + (recAddr - symbols::ROM_BASE), 12);
    } else if (recAddr >= symbols::EWRAM_BASE &&
               static_cast<size_t>(recAddr - symbols::EWRAM_BASE) + 12 <= ewramSize) {
        std::memcpy(rec, ewram + (recAddr - symbols::EWRAM_BASE), 12);
    } else {
        return;
    }

    const uint8_t spawnIndex = rec[4];
    const uint8_t kind = rec[5];
    const uint8_t entityId = rec[6];
    const uint8_t areaId = ewram[Ewram::CURRENT_AREA];
    const uint8_t roomId = ewram[Ewram::CURRENT_ROOM];
    bool modified = false;

    if (kind == 1 && m_randoCfg.randomizeEnemies) {
        const uint8_t mappedEnemy = PickRandomizedEnemy(areaId, roomId, spawnIndex, entityId);
        if (mappedEnemy != entityId) {
            rec[6] = mappedEnemy;
            modified = true;
            ++m_enemiesRandomized;
        }
    } else if ((kind == 4 || kind == 5) && m_randoCfg.randomizeItemPickups &&
               entityId >= 2 && entityId <= 4) {
        const uint16_t spawnParam1 = static_cast<uint16_t>(rec[10] | (static_cast<uint16_t>(rec[11]) << 8));
        const auto [newType, newId] = PickRandomizedRoomPickup(areaId, roomId, spawnIndex, entityId, spawnParam1);
        if (newType != entityId || newId != spawnParam1) {
            rec[6] = newType;
            WriteLE16(rec + 10, newId);
            modified = true;
            ++m_itemsRandomized;
        }
    }

    if (modified) {
        std::memcpy(ewram + Ewram::RANDOMIZER_RECORD_SCRATCH, rec, 12);
        regs[0] = symbols::EWRAM_BASE + Ewram::RANDOMIZER_RECORD_SCRATCH;
    }
}

void PracticeRandomizer::OnSoulPickupCreate(uint32_t* regs) {
    if (!m_randoCfg.enableRandomizer || !m_randoCfg.randomizeSoulDrops || !regs) return;
    const uint8_t soulType = static_cast<uint8_t>(regs[2] & 0xFFu);
    const uint8_t soulId = static_cast<uint8_t>(regs[3] & 0xFFu);
    const auto [newType, newId] = PermuteSoulDrop(soulType, soulId);
    if (newType != soulType || newId != soulId) {
        regs[2] = newType;
        regs[3] = newId;
        ++m_soulsRandomized;
    }
}

void PracticeRandomizer::OnPickupCreateItem(uint32_t* regs) {
    if (!m_randoCfg.enableRandomizer || !m_randoCfg.randomizeItemPickups || !regs) return;
    // Only remap type == 0xFF (enemy item drops using 1-based global ID in R3).
    if ((regs[2] & 0xFFu) == 0xFFu) {
        const uint16_t globalId = static_cast<uint16_t>(regs[3] & 0xFFFFu);
        const uint16_t mapped = PermuteGlobalItemDrop(globalId);
        if (mapped != globalId) {
            regs[3] = mapped;
            ++m_itemsRandomized;
        }
    }
}

PracticeStatus PracticeRandomizer::GetStatus() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    PracticeStatus s;
    s.practiceEnabled = m_practiceCfg.enablePracticeTools;
    s.debugMenusEnabled = m_practiceCfg.enableDebugMenus;
    s.randomizerEnabled = m_randoCfg.enableRandomizer;
    s.randomizerSeed = m_randoCfg.seed;
    s.warpsExecuted = m_warpsExecuted;
    s.debugMenusLaunched = m_debugMenusLaunched;
    s.enemiesRandomized = m_enemiesRandomized;
    s.soulsRandomized = m_soulsRandomized;
    s.itemsRandomized = m_itemsRandomized;
    s.lastAction = m_lastAction;
    return s;
}

void PracticeRandomizer::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_practiceCfg = config::PracticeConfig{};
    m_randoCfg = config::RandomizerConfig{};
    m_pendingWarp = PendingWarp{};
    m_pendingDebug = PendingDebugMenu{};
    m_warpsExecuted = 0;
    m_debugMenusLaunched = 0;
    m_enemiesRandomized = 0;
    m_soulsRandomized = 0;
    m_itemsRandomized = 0;
    m_lastAction.clear();
    RebuildPermutations();
}

} // namespace aria::gameplay
