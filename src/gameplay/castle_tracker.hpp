#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace aria::gameplay {

constexpr int kCastleMapWidth      = 64;
constexpr int kCastleMapHeight     = 35;
constexpr int kCastleTotalCells    = 0x350; // 848 (Map_GetCompletionTenths divisor)
constexpr int kCastleAreaCount     = 12;    // Areas 0..10 (main castle) + 11 (Chaotic Realm)
constexpr int kBestiaryEnemyCount  = 113;   // sEnemyData[0..112]
constexpr int kRedSoulCount        = 55;    // 0x37
constexpr int kBlueSoulCount       = 24;    // 0x18
constexpr int kYellowSoulCount     = 35;    // 0x23
constexpr int kAbilitySoulCount    = 6;     // Grave Keeper..Galamoth
constexpr int kCollectibleSoulTotal= kRedSoulCount + kBlueSoulCount + kYellowSoulCount; // 114

// Edge types from ROM sMapCellEdges (map_screen.c:51-77)
enum class MapEdgeKind : uint8_t {
    Open       = 0,
    SecretFlag = 1, // Flag-gated breakable/secret door (resolved via sGameFlagMapCoordinates)
    Door       = 2,
    Wall       = 3
};

enum class PickupCategory : uint8_t {
    Gold = 0,
    Consumable,
    Weapon,
    ArmorOrAccessory,
    RedSoul,
    BlueSoul,
    YellowSoul,
    AbilitySoul
};

enum class PickupCondition : uint8_t {
    Normal = 0,      // RoomEntityRecord kind == 4
    HardModeOnly,    // RoomEntityRecord kind == 5
    AllSouls100      // RoomEntityRecord kind == 6 (Chaos Ring)
};

struct CastleMapCell {
    int x = 0;
    int y = 0;
    bool valid = false;
    uint8_t areaId = 0xFF;
    uint8_t roomId = 0xFF;
    int roomIndex = -1;
    bool isSaveRoom = false;      // sMapCellRoomInfo bit 15 (0x8000)
    bool isWarpRoom = false;      // sMapCellRoomInfo bit 14 (0x4000)
    bool excludedFromMapItem = false; // sMapScreenExcludedCells (map_screen.c:295)
    MapEdgeKind topEdge    = MapEdgeKind::Open;
    MapEdgeKind leftEdge   = MapEdgeKind::Open;
    MapEdgeKind bottomEdge = MapEdgeKind::Open;
    MapEdgeKind rightEdge  = MapEdgeKind::Open;
    int16_t topSecretFlag  = -1;  // gameFlags bit index if topEdge == SecretFlag
    int16_t leftSecretFlag = -1;  // gameFlags bit index if leftEdge == SecretFlag
    int16_t bottomSecretFlag = -1;
    int16_t rightSecretFlag  = -1;
};

struct RoomPickupInfo {
    size_t index = 0;
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    int roomIndex = -1;
    PickupCategory category = PickupCategory::Consumable;
    PickupCondition condition = PickupCondition::Normal;
    uint8_t rawEntityId = 0;
    uint16_t flagBit = 0;    // bit into gameState.collectedPickupFlags
    uint16_t itemId = 0;     // local item/gold/soul index (0-based for souls)
    int16_t roomX = 0;
    int16_t roomY = 0;
    uint16_t goldAmount = 0;
    std::string name;
};

struct CastleRoomInfo {
    int index = 0;
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    uint32_t roomDefAddr = 0;
    int minX = 63;
    int minY = 63;
    int maxX = 0;
    int maxY = 0;
    uint8_t widthCells = 1;
    uint8_t heightCells = 1;
    bool onMainCastleMap = false;
    bool isSaveRoom = false;
    bool isWarpRoom = false;
    bool isBossRoom = false;
    uint16_t bossDefeatedMask = 0;
    std::string bossName;
    std::vector<std::pair<int, int>> cells;
    std::vector<uint8_t> enemyIds;
    std::vector<size_t> pickupIndices;
};

struct BestiaryEnemyInfo {
    uint8_t enemyId = 0;
    std::string name;
    uint16_t hp = 0;
    uint16_t mp = 0;
    uint16_t exp = 0;
    uint8_t attack = 0;
    uint8_t defense = 0;
    uint8_t soulRate = 0;
    uint8_t soulType = 0;   // 0=Red, 1=Blue, 2=Yellow, 3=Ability
    uint8_t soulIndex = 0;  // 1-based; 0 = no soul
    bool hasSoul = false;
    uint16_t dropItem0 = 0; // 1-based global item ID; 0 = none
    uint16_t dropItem1 = 0; // 1-based global item ID; 0 = none
    std::string dropName0;
    std::string dropName1;
    std::string soulName;
    uint16_t weaknessMask = 0;
    uint16_t resistMask = 0;
    bool isBoss = false;
    std::vector<int> spawnRoomIndices;
};

struct SoulTrackerEntry {
    uint8_t soulType = 0;   // 0=Red, 1=Blue, 2=Yellow, 3=Ability
    uint8_t soulIndex = 0;  // 0-based within category
    std::string name;
    int sourceEnemyId = -1;        // 0..112 if enemy drop, -1 if static container
    int containerPickupIndex = -1; // index into pickups if static container
    std::vector<int> roomIndices;  // all rooms where obtainable
};

struct BossTrackerDef {
    const char* name = "";
    uint16_t flagMask = 0; // BossDefeatedFlags::* (0 for Great Armor mini-boss)
    uint8_t enemyId = 0;
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    int roomIndex = -1;
};

struct AreaProgress {
    uint8_t areaId = 0;
    const char* name = "";
    int totalCells = 0;
    int visitedCells = 0;
    int totalRooms = 0;
    int visitedRooms = 0;
    int totalPickups = 0;
    int collectedPickups = 0;
};

struct RoomLiveState {
    int visitedCells = 0;
    int totalCells = 0;
    int uncollectedPickups = 0;
    int totalApplicablePickups = 0;
    int missingSoulEnemies = 0;
    int undefeatedEnemies = 0;
    bool bossDefeated = false;
    bool hasSecretWallUnbroken = false;
};

struct CastleProgressSnapshot {
    bool valid = false;
    bool inGame = false;
    uint8_t gameMode = 0;
    uint8_t currentArea = 0;
    uint8_t currentRoom = 0;
    int currentRoomIndex = -1;
    int playerCellX = 0;
    int playerCellY = 0;
    bool isHardMode = false;
    bool isJuliusMode = false;
    uint32_t language = 1;

    // Aggregate completion counters
    int visitedCells = 0;
    int mapCompletionTenths = 0; // 0..1000 (exact Map_GetCompletionTenths)
    int redSoulsOwned = 0;
    int blueSoulsOwned = 0;
    int yellowSoulsOwned = 0;
    int abilitySoulsOwned = 0;
    int collectibleSoulsOwned = 0; // out of 114
    int soulCompletionTenths = 0;  // 0..1000 (exact SoulInventory_GetCompletionTenths)
    int bestiaryDefeated = 0;      // out of 113
    int pickupsCollected = 0;
    int pickupsApplicable = 0;
    int bossesDefeated = 0;
    int bossesTotal = 0;
    uint16_t bossEventFlags = 0;
    uint32_t activatedWarpFlags = 0;

    // Per-cell live state (64 * 35)
    std::array<uint8_t, kCastleMapWidth * kCastleMapHeight> cellVisited{};
    std::array<uint8_t, kCastleMapWidth * kCastleMapHeight> cellVisitedThisRun{};
    std::array<uint8_t, kCastleMapWidth * kCastleMapHeight> cellRevealedByMapItem{};

    // Secret wall flags (256 bits from gameFlags[0..7])
    std::array<uint32_t, 8> gameFlags{};

    // Per-room, per-area, per-enemy, per-soul, per-pickup live state
    std::vector<RoomLiveState> rooms;
    std::array<AreaProgress, kCastleAreaCount> areas{};
    std::array<uint8_t, kBestiaryEnemyCount> enemyDefeated{};
    std::array<uint8_t, kBestiaryEnemyCount> enemyDrop0Obtained{};
    std::array<uint8_t, kBestiaryEnemyCount> enemyDrop1Obtained{};
    std::array<uint8_t, kBestiaryEnemyCount> enemySoulCount{};
    std::vector<uint8_t> soulCounts;      // indexed parallel to CastleTracker::GetSouls()
    std::vector<uint8_t> pickupCollected; // indexed parallel to CastleTracker::GetPickups()
};

// Pure read-only ROM castle atlas & live EWRAM completionist evaluator.
// Strictly never mutates GBA memory; 100% faithful-core and achievement safe.
class CastleTracker {
public:
    static CastleTracker& Get();

    // Parse all 64x35 map cells, edges, 343 rooms, 113 enemies, 120 souls, and
    // 121 static pickups directly from the verified USA ROM.
    bool BuildFromRom(const uint8_t* rom, size_t romSize, uint32_t language = 1);
    void Clear();

    bool IsIndexed() const;
    uint32_t GetIndexedLanguage() const { return m_language; }

    // Evaluate live completionist state from guest EWRAM (thread-safe, read-only).
    bool EvaluateLiveState(const uint8_t* ewram, size_t ewramSize,
                           CastleProgressSnapshot& out) const;

    // Static castle atlas accessors (valid after BuildFromRom returns true)
    const CastleMapCell& GetCell(int x, int y) const;
    int FindRoomIndex(uint8_t areaId, uint8_t roomId) const;
    const std::vector<CastleRoomInfo>& GetRooms() const { return m_rooms; }
    const std::vector<RoomPickupInfo>& GetPickups() const { return m_pickups; }
    const std::array<BestiaryEnemyInfo, kBestiaryEnemyCount>& GetBestiary() const { return m_bestiary; }
    const std::vector<SoulTrackerEntry>& GetSouls() const { return m_souls; }
    const std::vector<BossTrackerDef>& GetBosses() const { return m_bosses; }

    int GetValidCellCount() const { return m_validCellCount; }
    int GetSaveCellCount() const { return m_saveCellCount; }
    int GetWarpCellCount() const { return m_warpCellCount; }

    // Helpers
    static const char* GetAreaName(uint8_t areaId);
    static const char* GetSoulTypeName(uint8_t soulType);
    static const char* GetPickupCategoryName(PickupCategory cat);
    static std::string FormatElementMask(uint16_t mask);

private:
    CastleTracker() = default;

    std::string DecodeRomText(const uint8_t* rom, size_t romSize,
                              uint16_t textId, uint32_t language) const;
    std::string DecodeGlobalItemName(const uint8_t* rom, size_t romSize,
                                     uint16_t globalItemId, uint32_t language) const;
    std::string DecodeLocalPickupName(const uint8_t* rom, size_t romSize,
                                      uint8_t entityId, uint16_t itemParam,
                                      uint32_t language, uint16_t& outGoldAmount) const;
    int FindSecretFlagIndex(int x, int y) const;

    static int ReadSoulTotalFromEwram(const uint8_t* ewram, size_t ewramSize,
                                      uint8_t soulType, uint8_t soulIndex0);

    mutable std::mutex m_mutex;
    bool m_indexed = false;
    uint32_t m_language = 1;
    int m_validCellCount = 0;
    int m_saveCellCount = 0;
    int m_warpCellCount = 0;

    std::array<CastleMapCell, kCastleMapWidth * kCastleMapHeight> m_cells{};
    std::vector<std::pair<int8_t, int8_t>> m_secretFlagCoords;
    std::vector<CastleRoomInfo> m_rooms;
    std::array<std::array<int, 64>, kCastleAreaCount> m_roomLookup{};
    std::vector<RoomPickupInfo> m_pickups;
    std::array<BestiaryEnemyInfo, kBestiaryEnemyCount> m_bestiary{};
    std::vector<SoulTrackerEntry> m_souls;
    std::vector<BossTrackerDef> m_bosses;
};

} // namespace aria::gameplay
