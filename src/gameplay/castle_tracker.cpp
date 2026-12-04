#include "gameplay/castle_tracker.hpp"

#include <algorithm>
#include <cstring>

#include "symbols/cvaos_symbols.hpp"

namespace aria::gameplay {
namespace {

using namespace aria::symbols::cvaos_us;

template <typename T>
T ReadLe(const uint8_t* p) {
    T v{};
    std::memcpy(&v, p, sizeof(T));
    return v;
}

bool IsValidRomPtr(uint32_t ptr, size_t romSize, size_t minBytes = 1) {
    if (ptr < aria::symbols::ROM_BASE) return false;
    const size_t off = static_cast<size_t>(ptr - aria::symbols::ROM_BASE);
    return off + minBytes <= romSize;
}

// Verified area names matching sAreaSongs / AreaName_GetPendingArea (cvaos_symbols.hpp)
constexpr const char* kAreaNames[kCastleAreaCount] = {
    "Castle Corridor",       // 0
    "Chapel",                // 1
    "Study",                 // 2
    "Dance Hall",            // 3
    "Inner Quarters",        // 4
    "Floating Garden",       // 5
    "Clock Tower",           // 6
    "Underground Reservoir", // 7 (includes Underground Cemetery wing)
    "The Arena",             // 8
    "Top Floor",             // 9
    "Forbidden Area",        // 10
    "Chaotic Realm"          // 11
};

// Exact 5 excluded cells from sMapScreenExcludedCells (third_party/cvaos/src/menu/map_screen.c:295-314)
constexpr std::pair<int, int> kExcludedMapCells[] = {
    {4, 13}, {12, 13}, {13, 13}, {15, 22}, {47, 20}
};

// Verified bosses & mini-bosses (constants/game_state_flags.h + RoomEntityRecord scans)
struct StaticBossSpec {
    const char* name;
    uint16_t flagMask;
    uint8_t enemyId;
    uint8_t areaId;
    uint8_t roomId;
};

constexpr StaticBossSpec kBossCatalog[] = {
    {"Creaking Skull", BossDefeatedFlags::CREAKING_SKULL,  33,  0, 10},
    {"Manticore",      BossDefeatedFlags::MANTICORE,       54,  1,  6},
    {"Great Armor",    0x0000u,                            60,  2, 15}, // Mini-boss (tracked via Bestiary defeated)
    {"Big Golem",      BossDefeatedFlags::BIG_GOLEM,       69,  3, 19},
    {"Headhunter",     BossDefeatedFlags::HEADHUNTER,     106,  4, 11},
    {"Death",          BossDefeatedFlags::DEATH,          107,  6,  7},
    {"Legion",         BossDefeatedFlags::LEGION,         108,  7, 37},
    {"Balore",         BossDefeatedFlags::BALORE,         109,  8,  1},
    {"Julius Belmont", BossDefeatedFlags::JULIUS,         110,  5,  6},
    {"Graham Jones",   BossDefeatedFlags::GRAHAM,         111,  9,  4},
    {"Chaos",          BossDefeatedFlags::CHAOS,          112, 11, 20},
};

constexpr uint8_t kSoulCategoryCounts[4] = {
    kRedSoulCount, kBlueSoulCount, kYellowSoulCount, kAbilitySoulCount
};

constexpr uint16_t kSoulTextBases[4] = {
    RomTables::SOUL_TEXT_BASE_RED,
    RomTables::SOUL_TEXT_BASE_BLUE,
    RomTables::SOUL_TEXT_BASE_YEL,
    RomTables::SOUL_TEXT_BASE_ABIL
};

uint8_t ReadCellEdgeNibble(const uint8_t* rom, size_t romSize, int x, int y) {
    if (x < 0 || x >= kCastleMapWidth || y < 0 || y >= 47) return 0;
    const size_t off = RomTables::MAP_CELL_EDGES + static_cast<size_t>((y << 5) + (x >> 1));
    if (off >= romSize) return 0;
    const uint8_t byteVal = rom[off];
    return (x & 1) ? (byteVal & 0x0Fu) : ((byteVal >> 4) & 0x0Fu);
}

void AddUniqueInt(std::vector<int>& vec, int v) {
    if (std::find(vec.begin(), vec.end(), v) == vec.end()) {
        vec.push_back(v);
    }
}

void AddUniqueU8(std::vector<uint8_t>& vec, uint8_t v) {
    if (std::find(vec.begin(), vec.end(), v) == vec.end()) {
        vec.push_back(v);
    }
}

bool TestBitU32(const uint8_t* ewram, size_t ewramSize, uint32_t baseOff, uint32_t bitIndex) {
    const uint32_t wordOff = baseOff + (bitIndex >> 5) * 4u;
    if (wordOff + 4u > ewramSize) return false;
    const uint32_t word = ReadLe<uint32_t>(ewram + wordOff);
    return (word & (1u << (bitIndex & 31u))) != 0u;
}

} // namespace

CastleTracker& CastleTracker::Get() {
    static CastleTracker instance;
    return instance;
}

void CastleTracker::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_indexed = false;
    m_validCellCount = 0;
    m_saveCellCount = 0;
    m_warpCellCount = 0;
    m_cells.fill(CastleMapCell{});
    m_secretFlagCoords.clear();
    m_rooms.clear();
    for (auto& areaArr : m_roomLookup) {
        areaArr.fill(-1);
    }
    m_pickups.clear();
    for (auto& e : m_bestiary) {
        e = BestiaryEnemyInfo{};
    }
    m_souls.clear();
    m_bosses.clear();
}

bool CastleTracker::IsIndexed() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_indexed;
}

const CastleMapCell& CastleTracker::GetCell(int x, int y) const {
    static const CastleMapCell kEmpty{};
    if (x < 0 || x >= kCastleMapWidth || y < 0 || y >= kCastleMapHeight) {
        return kEmpty;
    }
    return m_cells[static_cast<size_t>(y * kCastleMapWidth + x)];
}

int CastleTracker::FindRoomIndex(uint8_t areaId, uint8_t roomId) const {
    if (areaId >= kCastleAreaCount || roomId >= 64) return -1;
    return m_roomLookup[areaId][roomId];
}

const char* CastleTracker::GetAreaName(uint8_t areaId) {
    if (areaId < kCastleAreaCount) return kAreaNames[areaId];
    return "Unknown Area";
}

const char* CastleTracker::GetSoulTypeName(uint8_t soulType) {
    switch (soulType) {
        case 0: return "Bullet (Red)";
        case 1: return "Guardian (Blue)";
        case 2: return "Enchant (Yellow)";
        case 3: return "Ability (Gray)";
        default: return "Unknown";
    }
}

const char* CastleTracker::GetPickupCategoryName(PickupCategory cat) {
    switch (cat) {
        case PickupCategory::Gold:             return "Gold";
        case PickupCategory::Consumable:       return "Item";
        case PickupCategory::Weapon:           return "Weapon";
        case PickupCategory::ArmorOrAccessory: return "Armor/Acc";
        case PickupCategory::RedSoul:          return "Red Soul";
        case PickupCategory::BlueSoul:         return "Blue Soul";
        case PickupCategory::YellowSoul:       return "Yellow Soul";
        case PickupCategory::AbilitySoul:      return "Ability Soul";
    }
    return "Pickup";
}

std::string CastleTracker::FormatElementMask(uint16_t mask) {
    mask &= EnemyAttrBits::DISPLAY_MASK;
    if (mask == 0) return "None";
    struct Tag { uint16_t bit; const char* label; };
    static constexpr Tag kTags[] = {
        {EnemyAttrBits::SLASH,     "SLH"},
        {EnemyAttrBits::FIRE,      "FIR"},
        {EnemyAttrBits::ICE,       "ICE"},
        {EnemyAttrBits::LIGHTNING, "LIT"},
        {EnemyAttrBits::DARK,      "DRK"},
        {EnemyAttrBits::HOLY,      "HLY"},
        {EnemyAttrBits::POISON,    "PSN"},
        {EnemyAttrBits::CURSE,     "CRS"},
        {EnemyAttrBits::STONE,     "STN"},
    };
    std::string out;
    for (const auto& t : kTags) {
        if (mask & t.bit) {
            if (!out.empty()) out += "/";
            out += t.label;
        }
    }
    return out;
}

std::string CastleTracker::DecodeRomText(const uint8_t* rom, size_t romSize,
                                         uint16_t textId, uint32_t language) const {
    if (!rom || romSize < RomTables::TEXT_ENTRIES + 4) return "";
    uint32_t langOffset = 0;
    if (language == 2) langOffset = RomTables::TEXT_LANG_STRIDE;
    else if (language == 3) langOffset = RomTables::TEXT_LANG_STRIDE * 2u;

    const size_t entryOff = RomTables::TEXT_ENTRIES + static_cast<size_t>(textId + langOffset) * 4u;
    if (entryOff + 4u > romSize) return "";

    const uint32_t guestPtr = ReadLe<uint32_t>(rom + entryOff);
    if (!IsValidRomPtr(guestPtr, romSize, 3)) return "";
    const size_t strOff = static_cast<size_t>(guestPtr - aria::symbols::ROM_BASE);

    std::string result;
    result.reserve(32);
    for (size_t i = strOff + 2u; i < romSize && result.size() < 64u; ++i) {
        const uint8_t ch = rom[i];
        if (ch == 0x00 || ch == 0x0A || ch == 0xFF) break;
        if (ch == 0x06) {
            if (!result.empty() && result.back() != ' ') result.push_back(' ');
            continue;
        }
        if (ch == 0x08) {
            ++i; // color parameter byte
            continue;
        }
        if (ch >= 0x20 && ch <= 0x7E) {
            result.push_back(static_cast<char>(ch));
        }
    }
    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }
    return result;
}

std::string CastleTracker::DecodeGlobalItemName(const uint8_t* rom, size_t romSize,
                                                uint16_t globalItemId, uint32_t language) const {
    if (!rom || globalItemId == 0) return "";
    // bestiary.c:467: sItemNameTextIds[globalId - 1]
    const size_t idOff = RomTables::ITEM_NAME_TEXT_IDS + static_cast<size_t>(globalItemId - 1u) * 2u;
    if (idOff + 2u > romSize) return "Item #" + std::to_string(globalItemId);
    const uint16_t textId = ReadLe<uint16_t>(rom + idOff);
    std::string name = DecodeRomText(rom, romSize, textId, language);
    return name.empty() ? ("Item #" + std::to_string(globalItemId)) : name;
}

std::string CastleTracker::DecodeLocalPickupName(const uint8_t* rom, size_t romSize,
                                                 uint8_t entityId, uint16_t itemParam,
                                                 uint32_t language, uint16_t& outGoldAmount) const {
    outGoldAmount = 0;
    if (!rom) return "Pickup";

    if (entityId == 1) {
        // Gold pickup via sGoldDrops[itemParam] (pickup.c:444)
        if (itemParam < RomTables::GOLD_DROP_COUNT &&
            RomTables::GOLD_DROPS + (static_cast<size_t>(itemParam) + 1u) * RomTables::GOLD_DROP_ENTRY_SZ <= romSize) {
            const size_t off = RomTables::GOLD_DROPS + static_cast<size_t>(itemParam) * RomTables::GOLD_DROP_ENTRY_SZ;
            outGoldAmount = ReadLe<uint16_t>(rom + off);
            return std::to_string(outGoldAmount) + "G";
        }
        return "Gold Bag";
    }

    if (entityId >= 2 && entityId <= 4) {
        size_t recOff = 0;
        if (entityId == 2 && itemParam < RomTables::CONSUMABLE_COUNT) {
            recOff = RomTables::CONSUMABLE_INFO + static_cast<size_t>(itemParam) * RomTables::CONSUMABLE_ENTRY_SZ;
        } else if (entityId == 3 && itemParam < RomTables::WEAPON_COUNT) {
            recOff = RomTables::WEAPON_INFO + static_cast<size_t>(itemParam) * RomTables::WEAPON_ENTRY_SIZE;
        } else if (entityId == 4 && itemParam < RomTables::ARMOR_COUNT) {
            recOff = RomTables::ARMOR_INFO + static_cast<size_t>(itemParam) * RomTables::ARMOR_ENTRY_SIZE;
        }
        if (recOff != 0 && recOff + 2u <= romSize) {
            const uint16_t nameIdx = ReadLe<uint16_t>(rom + recOff);
            const size_t tidOff = RomTables::ITEM_NAME_TEXT_IDS + static_cast<size_t>(nameIdx) * 2u;
            if (tidOff + 2u <= romSize) {
                const uint16_t tid = ReadLe<uint16_t>(rom + tidOff);
                std::string decoded = DecodeRomText(rom, romSize, tid, language);
                if (!decoded.empty()) return decoded;
            }
        }
        return std::string(entityId == 2 ? "Item #" : (entityId == 3 ? "Weapon #" : "Armor #")) +
               std::to_string(itemParam);
    }

    if (entityId >= 5 && entityId <= 8) {
        const uint8_t soulType = static_cast<uint8_t>(entityId - 5u);
        const uint16_t soulIdx0 = (itemParam > 0) ? static_cast<uint16_t>(itemParam - 1u) : 0u;
        if (soulType < 4 && soulIdx0 < kSoulCategoryCounts[soulType]) {
            const uint16_t tid = static_cast<uint16_t>(kSoulTextBases[soulType] + soulIdx0);
            std::string decoded = DecodeRomText(rom, romSize, tid, language);
            if (!decoded.empty()) return decoded + " (Soul)";
        }
        return "Soul Container #" + std::to_string(soulIdx0);
    }

    return "Pickup #" + std::to_string(itemParam);
}

int CastleTracker::FindSecretFlagIndex(int x, int y) const {
    for (size_t i = 0; i < m_secretFlagCoords.size(); ++i) {
        if (static_cast<int>(m_secretFlagCoords[i].first) == x &&
            static_cast<int>(m_secretFlagCoords[i].second) == y) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool CastleTracker::BuildFromRom(const uint8_t* rom, size_t romSize, uint32_t language) {
    std::lock_guard<std::mutex> lock(m_mutex);

    m_indexed = false;
    m_language = (language >= 1 && language <= 3) ? language : 1u;
    m_validCellCount = 0;
    m_saveCellCount = 0;
    m_warpCellCount = 0;
    m_cells.fill(CastleMapCell{});
    m_secretFlagCoords.clear();
    m_rooms.clear();
    for (auto& areaArr : m_roomLookup) {
        areaArr.fill(-1);
    }
    m_pickups.clear();
    for (auto& e : m_bestiary) {
        e = BestiaryEnemyInfo{};
    }
    m_souls.clear();
    m_bosses.clear();

    if (!rom || romSize < RomTables::AREA_ROOM_TABLES + RomTables::AREA_TABLE_COUNT * 4u) {
        return false;
    }

    // 1. Parse secret-wall coordinate table sGameFlagMapCoordinates (map_flags.c:259)
    if (RomTables::GAME_FLAG_MAP_COORDS + 2u <= romSize) {
        for (size_t i = 0; i < 64; ++i) {
            const size_t off = RomTables::GAME_FLAG_MAP_COORDS + i * 2u;
            if (off + 2u > romSize) break;
            const int8_t sx = static_cast<int8_t>(rom[off]);
            const int8_t sy = static_cast<int8_t>(rom[off + 1u]);
            if (sx < 0) break;
            m_secretFlagCoords.emplace_back(sx, sy);
        }
    }

    // 2. Discover all 12 areas & their exact room pointer ranges from sAreaRoomTables[0..11]
    std::array<uint32_t, kCastleAreaCount> areaTblPtrs{};
    for (int a = 0; a < kCastleAreaCount; ++a) {
        areaTblPtrs[a] = ReadLe<uint32_t>(rom + RomTables::AREA_ROOM_TABLES + static_cast<size_t>(a) * 4u);
    }

    const uint32_t areaTablesRomAddr = aria::symbols::ROM_BASE + RomTables::AREA_ROOM_TABLES;
    for (int a = 0; a < kCastleAreaCount; ++a) {
        if (!IsValidRomPtr(areaTblPtrs[a], romSize, 4)) continue;
        // Exact contiguous end of pointer table: next area table or sAreaRoomTables itself (Area 11)
        uint32_t endPtr = (a + 1 < kCastleAreaCount && areaTblPtrs[a + 1] > areaTblPtrs[a])
                              ? areaTblPtrs[a + 1]
                              : areaTablesRomAddr;
        if (endPtr <= areaTblPtrs[a]) {
            endPtr = areaTblPtrs[a] + 64u * 4u;
        }
        const size_t maxRooms = std::min<size_t>(64u, static_cast<size_t>(endPtr - areaTblPtrs[a]) / 4u);
        const size_t tblOff = static_cast<size_t>(areaTblPtrs[a] - aria::symbols::ROM_BASE);

        for (size_t r = 0; r < maxRooms; ++r) {
            if (tblOff + (r + 1u) * 4u > romSize) break;
            const uint32_t roomDefPtr = ReadLe<uint32_t>(rom + tblOff + r * 4u);
            if (!IsValidRomPtr(roomDefPtr, romSize, 0x24)) break;
            const size_t rdefOff = static_cast<size_t>(roomDefPtr - aria::symbols::ROM_BASE);
            // Sanity check bgLayers pointer at +0x08 (must point into ROM)
            const uint32_t bgLayersPtr = ReadLe<uint32_t>(rom + rdefOff + 0x08);
            if (!IsValidRomPtr(bgLayersPtr, romSize, 8)) break;

            CastleRoomInfo room;
            room.index = static_cast<int>(m_rooms.size());
            room.areaId = static_cast<uint8_t>(a);
            room.roomId = static_cast<uint8_t>(r);
            room.roomDefAddr = roomDefPtr;

            // Decode RoomDefinition::mapX/mapY (+0x22) as fallback origin (used for Area 11 Chaotic Realm)
            const uint16_t packedPos = ReadLe<uint16_t>(rom + rdefOff + 0x22);
            const int originX = static_cast<int>(packedPos & 0x7Fu);
            const int originY = static_cast<int>((packedPos >> 7) & 0x7Fu);
            room.minX = originX;
            room.maxX = originX;
            room.minY = originY;
            room.maxY = originY;

            // Attempt to read BG1 metadata widthCells / heightCells from bgLayers[0]
            // struct RoomBgLayerDefinition: +0x04 = struct BgMapMetadata* metadata
            // struct BgMapMetadata: +0x00 u8 widthCells, +0x01 u8 heightCells
            const size_t bgLayersOff = static_cast<size_t>(bgLayersPtr - aria::symbols::ROM_BASE);
            const uint32_t metaPtr = ReadLe<uint32_t>(rom + bgLayersOff + 0x04);
            if (IsValidRomPtr(metaPtr, romSize, 2)) {
                const size_t metaOff = static_cast<size_t>(metaPtr - aria::symbols::ROM_BASE);
                const uint8_t wc = rom[metaOff];
                const uint8_t hc = rom[metaOff + 1u];
                if (wc >= 1 && wc <= 16 && hc >= 1 && hc <= 16) {
                    room.widthCells = wc;
                    room.heightCells = hc;
                    room.maxX = originX + static_cast<int>(wc) - 1;
                    room.maxY = originY + static_cast<int>(hc) - 1;
                }
            }

            m_roomLookup[a][r] = room.index;
            m_rooms.push_back(std::move(room));
        }
    }

    // 3. Parse 64x35 main castle grid from sMapCellRoomInfo & sMapCellEdges
    if (RomTables::MAP_CELL_ROOM_INFO + static_cast<size_t>(kCastleMapWidth * kCastleMapHeight) * 2u <= romSize) {
        // First reset main-castle room bounding boxes so they come strictly from sMapCellRoomInfo cells
        std::vector<bool> hasGridCells(m_rooms.size(), false);

        for (int y = 0; y < kCastleMapHeight; ++y) {
            for (int x = 0; x < kCastleMapWidth; ++x) {
                const size_t idx = static_cast<size_t>(y * kCastleMapWidth + x);
                CastleMapCell& cell = m_cells[idx];
                cell.x = x;
                cell.y = y;

                const uint16_t raw = ReadLe<uint16_t>(rom + RomTables::MAP_CELL_ROOM_INFO + idx * 2u);
                if (raw == 0xFFFFu) continue;

                cell.valid = true;
                cell.roomId = static_cast<uint8_t>(raw & 0x3Fu);
                cell.areaId = static_cast<uint8_t>((raw >> 6) & 0x0Fu);
                // Verified against SavePointCreate (obj 28) and WarpRoomCreate (obj 31):
                // bit 15 (0x8000) = Save Room (17 cells), bit 14 (0x4000) = Warp Room (8 cells).
                cell.isSaveRoom = (raw & 0x8000u) != 0u;
                cell.isWarpRoom = (raw & 0x4000u) != 0u;

                for (const auto& ex : kExcludedMapCells) {
                    if (ex.first == x && ex.second == y) {
                        cell.excludedFromMapItem = true;
                        break;
                    }
                }

                // Exact edge decoding matching MapScreen_DrawCell (map_screen.c:260-292)
                const uint8_t curNib   = ReadCellEdgeNibble(rom, romSize, x, y);
                const uint8_t belowNib = ReadCellEdgeNibble(rom, romSize, x, y + 1);
                const uint8_t rightNib = ReadCellEdgeNibble(rom, romSize, x + 1, y);
                cell.topEdge    = static_cast<MapEdgeKind>((curNib >> 2) & 0x3u);
                cell.leftEdge   = static_cast<MapEdgeKind>(curNib & 0x3u);
                cell.bottomEdge = static_cast<MapEdgeKind>((belowNib >> 2) & 0x3u);
                cell.rightEdge  = static_cast<MapEdgeKind>(rightNib & 0x3u);

                if (cell.topEdge == MapEdgeKind::SecretFlag) {
                    cell.topSecretFlag = static_cast<int16_t>(FindSecretFlagIndex(x, y));
                }
                if (cell.leftEdge == MapEdgeKind::SecretFlag) {
                    cell.leftSecretFlag = static_cast<int16_t>(FindSecretFlagIndex(x, -y));
                }
                if (cell.bottomEdge == MapEdgeKind::SecretFlag) {
                    cell.bottomSecretFlag = static_cast<int16_t>(FindSecretFlagIndex(x, y + 1));
                }
                if (cell.rightEdge == MapEdgeKind::SecretFlag) {
                    cell.rightSecretFlag = static_cast<int16_t>(FindSecretFlagIndex(x + 1, -y));
                }

                ++m_validCellCount;
                if (cell.isSaveRoom) ++m_saveCellCount;
                if (cell.isWarpRoom) ++m_warpCellCount;

                if (cell.areaId < kCastleAreaCount && cell.roomId < 64) {
                    const int rIdx = m_roomLookup[cell.areaId][cell.roomId];
                    cell.roomIndex = rIdx;
                    if (rIdx >= 0 && rIdx < static_cast<int>(m_rooms.size())) {
                        auto& room = m_rooms[static_cast<size_t>(rIdx)];
                        if (!hasGridCells[static_cast<size_t>(rIdx)]) {
                            hasGridCells[static_cast<size_t>(rIdx)] = true;
                            room.onMainCastleMap = true;
                            room.minX = x;
                            room.maxX = x;
                            room.minY = y;
                            room.maxY = y;
                        } else {
                            room.minX = std::min(room.minX, x);
                            room.maxX = std::max(room.maxX, x);
                            room.minY = std::min(room.minY, y);
                            room.maxY = std::max(room.maxY, y);
                        }
                        if (cell.isSaveRoom) room.isSaveRoom = true;
                        if (cell.isWarpRoom) room.isWarpRoom = true;
                        room.cells.emplace_back(x, y);
                    }
                }
            }
        }
    }

    // 4. Parse all 113 Bestiary enemies from sEnemyData[0..112]
    for (int e = 0; e < kBestiaryEnemyCount; ++e) {
        BestiaryEnemyInfo& info = m_bestiary[static_cast<size_t>(e)];
        info.enemyId = static_cast<uint8_t>(e);
        const size_t off = RomTables::ENEMY_DATA + static_cast<size_t>(e) * RomTables::ENEMY_ENTRY_SIZE;
        if (off + RomTables::ENEMY_ENTRY_SIZE <= romSize) {
            info.dropItem0    = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::DROP_ITEM_0);
            info.dropItem1    = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::DROP_ITEM_1);
            info.hp           = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::HP);
            info.mp           = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::MP);
            info.exp          = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::EXP);
            info.soulRate     = rom[off + EnemyTemplateOffsets::SOUL_RATE];
            info.attack       = rom[off + EnemyTemplateOffsets::ATTACK];
            info.defense      = rom[off + EnemyTemplateOffsets::DEFENSE];
            info.soulType     = rom[off + EnemyTemplateOffsets::SOUL_TYPE];
            info.soulIndex    = rom[off + EnemyTemplateOffsets::SOUL_INDEX];
            info.weaknessMask = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::WEAKNESS) & EnemyAttrBits::DISPLAY_MASK;
            info.resistMask   = ReadLe<uint16_t>(rom + off + EnemyTemplateOffsets::RESIST) & EnemyAttrBits::DISPLAY_MASK;
            info.hasSoul      = (info.soulIndex != 0);

            if (info.dropItem0 != 0) {
                info.dropName0 = DecodeGlobalItemName(rom, romSize, info.dropItem0, m_language);
            }
            if (info.dropItem1 != 0) {
                info.dropName1 = DecodeGlobalItemName(rom, romSize, info.dropItem1, m_language);
            }
            if (info.hasSoul && info.soulType < 4 && (info.soulIndex - 1u) < kSoulCategoryCounts[info.soulType]) {
                const uint16_t tid = static_cast<uint16_t>(kSoulTextBases[info.soulType] + (info.soulIndex - 1u));
                info.soulName = DecodeRomText(rom, romSize, tid, m_language);
            }
        }
        // Enemy display name from sEnemyNameTextIds[e]
        const size_t nameIdOff = RomTables::ENEMY_NAME_TEXT_IDS + static_cast<size_t>(e) * 2u;
        if (nameIdOff + 2u <= romSize) {
            const uint16_t tid = ReadLe<uint16_t>(rom + nameIdOff);
            info.name = DecodeRomText(rom, romSize, tid, m_language);
        }
        if (info.name.empty()) {
            info.name = "Enemy #" + std::to_string(e);
        }
    }

    // 5. Populate boss catalog and tag boss rooms & boss enemies
    for (const auto& b : kBossCatalog) {
        BossTrackerDef def;
        def.name = b.name;
        def.flagMask = b.flagMask;
        def.enemyId = b.enemyId;
        def.areaId = b.areaId;
        def.roomId = b.roomId;
        def.roomIndex = (b.areaId < kCastleAreaCount && b.roomId < 64)
                            ? m_roomLookup[b.areaId][b.roomId]
                            : -1;
        if (b.enemyId < kBestiaryEnemyCount) {
            m_bestiary[b.enemyId].isBoss = true;
        }
        if (def.roomIndex >= 0 && def.roomIndex < static_cast<int>(m_rooms.size())) {
            auto& room = m_rooms[static_cast<size_t>(def.roomIndex)];
            room.isBossRoom = true;
            room.bossDefeatedMask = b.flagMask;
            room.bossName = b.name;
        }
        m_bosses.push_back(def);
    }

    // 6. Scan every RoomDefinition::entityRecords list across all 343 rooms
    for (auto& room : m_rooms) {
        if (!IsValidRomPtr(room.roomDefAddr, romSize, 0x24)) continue;
        const size_t rdefOff = static_cast<size_t>(room.roomDefAddr - aria::symbols::ROM_BASE);
        const uint32_t entPtr = ReadLe<uint32_t>(rom + rdefOff + 0x14);
        if (!IsValidRomPtr(entPtr, romSize, 12)) continue;
        const size_t entOff = static_cast<size_t>(entPtr - aria::symbols::ROM_BASE);

        for (size_t i = 0; i < 256u; ++i) {
            const size_t recOff = entOff + i * 12u;
            if (recOff + 12u > romSize) break;
            const int16_t rx = ReadLe<int16_t>(rom + recOff + 0);
            if (rx == 0x7FFF) break; // RoomEntityRecord list terminator
            const int16_t ry      = ReadLe<int16_t>(rom + recOff + 2);
            const uint8_t kind    = rom[recOff + 5];
            const uint8_t eid     = rom[recOff + 6];
            const uint16_t param0 = ReadLe<uint16_t>(rom + recOff + 8);
            const uint16_t param1 = ReadLe<uint16_t>(rom + recOff + 10);

            if (kind == 1 && eid < kBestiaryEnemyCount) {
                AddUniqueU8(room.enemyIds, eid);
                AddUniqueInt(m_bestiary[eid].spawnRoomIndices, room.index);
            } else if (kind == 2 && (eid == 10 || eid == 11) && param0 < kBestiaryEnemyCount) {
                // BossFlagEnemySpawnerCreate (10) & GameFlagEnemySpawnerCreate (11)
                const uint8_t spawnedEid = static_cast<uint8_t>(param0);
                AddUniqueU8(room.enemyIds, spawnedEid);
                AddUniqueInt(m_bestiary[spawnedEid].spawnRoomIndices, room.index);
            } else if (kind == 2 && eid == 28) {
                room.isSaveRoom = true;
            } else if (kind == 2 && eid == 31) {
                room.isWarpRoom = true;
            } else if (kind == 4 || kind == 5 || kind == 6) {
                if (param0 >= 192u) continue; // Guard against malformed entries
                RoomPickupInfo pk;
                pk.index = m_pickups.size();
                pk.areaId = room.areaId;
                pk.roomId = room.roomId;
                pk.roomIndex = room.index;
                pk.rawEntityId = eid;
                pk.flagBit = param0;
                pk.roomX = rx;
                pk.roomY = ry;
                pk.condition = (kind == 5) ? PickupCondition::HardModeOnly
                                           : ((kind == 6) ? PickupCondition::AllSouls100
                                                          : PickupCondition::Normal);
                switch (eid) {
                    case 1: pk.category = PickupCategory::Gold;             pk.itemId = param1; break;
                    case 2: pk.category = PickupCategory::Consumable;       pk.itemId = param1; break;
                    case 3: pk.category = PickupCategory::Weapon;           pk.itemId = param1; break;
                    case 4: pk.category = PickupCategory::ArmorOrAccessory; pk.itemId = param1; break;
                    case 5: pk.category = PickupCategory::RedSoul;          pk.itemId = (param1 > 0) ? (param1 - 1u) : 0u; break;
                    case 6: pk.category = PickupCategory::BlueSoul;         pk.itemId = (param1 > 0) ? (param1 - 1u) : 0u; break;
                    case 7: pk.category = PickupCategory::YellowSoul;       pk.itemId = (param1 > 0) ? (param1 - 1u) : 0u; break;
                    case 8: pk.category = PickupCategory::AbilitySoul;      pk.itemId = (param1 > 0) ? (param1 - 1u) : 0u; break;
                    default: pk.category = PickupCategory::Consumable;      pk.itemId = param1; break;
                }
                pk.name = DecodeLocalPickupName(rom, romSize, eid, param1, m_language, pk.goldAmount);
                room.pickupIndices.push_back(pk.index);
                m_pickups.push_back(std::move(pk));
            }
        }
        std::sort(room.enemyIds.begin(), room.enemyIds.end());
    }

    for (auto& e : m_bestiary) {
        std::sort(e.spawnRoomIndices.begin(), e.spawnRoomIndices.end());
    }

    // 7. Build complete 120-soul catalog (55 Red + 24 Blue + 35 Yellow + 6 Ability)
    m_souls.reserve(kCollectibleSoulTotal + kAbilitySoulCount);
    for (uint8_t sType = 0; sType < 4u; ++sType) {
        const uint8_t count = kSoulCategoryCounts[sType];
        for (uint8_t sIdx = 0; sIdx < count; ++sIdx) {
            SoulTrackerEntry entry;
            entry.soulType = sType;
            entry.soulIndex = sIdx;
            const uint16_t tid = static_cast<uint16_t>(kSoulTextBases[sType] + sIdx);
            entry.name = DecodeRomText(rom, romSize, tid, m_language);
            if (entry.name.empty()) {
                entry.name = std::string(GetSoulTypeName(sType)) + " #" + std::to_string(sIdx + 1);
            }

            // Link enemy source(s)
            for (int e = 0; e < kBestiaryEnemyCount; ++e) {
                const auto& be = m_bestiary[static_cast<size_t>(e)];
                if (be.hasSoul && be.soulType == sType && be.soulIndex == static_cast<uint8_t>(sIdx + 1u)) {
                    entry.sourceEnemyId = e;
                    for (int rIdx : be.spawnRoomIndices) {
                        AddUniqueInt(entry.roomIndices, rIdx);
                    }
                }
            }

            // Link static soul container pickup(s)
            for (const auto& pk : m_pickups) {
                const bool matchesType =
                    (sType == 0 && pk.category == PickupCategory::RedSoul) ||
                    (sType == 1 && pk.category == PickupCategory::BlueSoul) ||
                    (sType == 2 && pk.category == PickupCategory::YellowSoul) ||
                    (sType == 3 && pk.category == PickupCategory::AbilitySoul);
                if (matchesType && pk.itemId == sIdx) {
                    entry.containerPickupIndex = static_cast<int>(pk.index);
                    AddUniqueInt(entry.roomIndices, pk.roomIndex);
                }
            }

            std::sort(entry.roomIndices.begin(), entry.roomIndices.end());
            m_souls.push_back(std::move(entry));
        }
    }

    m_indexed = !m_rooms.empty();
    return m_indexed;
}

int CastleTracker::ReadSoulTotalFromEwram(const uint8_t* ewram, size_t ewramSize,
                                          uint8_t soulType, uint8_t soulIndex0) {
    if (!ewram || ewramSize < Ewram::ABILITY_SOUL_INV + 4u) return 0;

    if (soulType == 3u) {
        // Ability souls: single group of nibbles at ABILITY_SOUL_INV (0x13392),
        // or bit set in ABILITY_FLAGS (0x13396).
        if ((soulIndex0 >> 1) >= 4u) return 0;
        const uint8_t b = ewram[Ewram::ABILITY_SOUL_INV + (soulIndex0 >> 1)];
        int cnt = (soulIndex0 & 1u) ? ((b >> 4) & 0x0Fu) : (b & 0x0Fu);
        if (cnt == 0 && Ewram::ABILITY_FLAGS + 2u <= ewramSize) {
            const uint16_t abFlags = ReadLe<uint16_t>(ewram + Ewram::ABILITY_FLAGS);
            if (abFlags & (1u << soulIndex0)) cnt = 1;
        }
        return std::min(cnt, 9);
    }

    static constexpr uint32_t kInvBases[3]   = {Ewram::RED_SOUL_INV, Ewram::BLUE_SOUL_INV, Ewram::YELLOW_SOUL_INV};
    static constexpr uint32_t kInvStrides[3] = {0x1Cu, 0x0Du, 0x12u};
    static constexpr uint32_t kEquipOffs[3]  = {Ewram::EQUIPPED_RED_SOUL, Ewram::EQUIPPED_BLUE_SOUL, Ewram::EQUIPPED_YELLOW_SOUL};

    if (soulType >= 3u) return 0;
    const uint32_t byteOff = soulIndex0 >> 1;
    if (byteOff >= kInvStrides[soulType]) return 0;
    const uint32_t g0Off = kInvBases[soulType] + byteOff;
    const uint32_t g1Off = kInvBases[soulType] + kInvStrides[soulType] + byteOff;
    if (g1Off >= ewramSize) return 0;

    const uint8_t b0 = ewram[g0Off];
    const uint8_t b1 = ewram[g1Off];
    const int c0 = (soulIndex0 & 1u) ? ((b0 >> 4) & 0x0Fu) : (b0 & 0x0Fu);
    const int c1 = (soulIndex0 & 1u) ? ((b1 >> 4) & 0x0Fu) : (b1 & 0x0Fu);
    int total = c0 + c1;
    // SoulInventory_GetSoulTotal adds 1 if currently equipped in group 0?
    // Verify: in soul_inventory.c, equipping does NOT decrement the nibble count,
    // wait: SoulInventory_GetFirstGroupSoulTotalDifferent adds +1 when equipped,
    // whereas SoulInventory_GetSoulTotal simply sums group0 + group1.
    // Still check equipped slot as a fallback in case count is 0 while equipped.
    if (total == 0 && ewram[kEquipOffs[soulType]] == static_cast<uint8_t>(soulIndex0 + 1u)) {
        total = 1;
    }
    return std::min(total, 9);
}

bool CastleTracker::EvaluateLiveState(const uint8_t* ewram, size_t ewramSize,
                                      CastleProgressSnapshot& out) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    out = CastleProgressSnapshot{};
    if (!m_indexed || !ewram || ewramSize < 0x20000) {
        return false;
    }

    out.valid = true;
    out.gameMode = ewram[Ewram::GAME_MODE];
    out.inGame = (out.gameMode == static_cast<uint8_t>(TopGameMode::InGame));
    out.currentArea = ewram[Ewram::CURRENT_AREA];
    out.currentRoom = ewram[Ewram::CURRENT_ROOM];
    out.currentRoomIndex = (out.currentArea < kCastleAreaCount && out.currentRoom < 64)
                               ? m_roomLookup[out.currentArea][out.currentRoom]
                               : -1;
    out.isHardMode = ((ewram[Ewram::DIFFICULTY_BYTE] >> 4) & 0x0Fu) != 0;
    out.isJuliusMode = (ewram[Ewram::CURRENT_CHARACTER] != 0);
    out.language = ReadLe<uint32_t>(ewram + Ewram::LANGUAGE);
    if (out.language < 1 || out.language > 3) out.language = 1;

    // Exact player cell coordinate matching Map_MarkCurrentCell (map_screen.c:631-655)
    const uint16_t roomMapPacked = ReadLe<uint16_t>(ewram + Ewram::ROOM_MAP_POS);
    const int roomMapXPos = static_cast<int>(roomMapPacked & 0x7Fu);
    const int roomMapYPos = static_cast<int>((roomMapPacked >> 7) & 0x7Fu);
    const int16_t bg1X = ReadLe<int16_t>(ewram + Ewram::BG1_INFO + 0x06);
    const int16_t bg1Y = ReadLe<int16_t>(ewram + Ewram::BG1_INFO + 0x0A);
    int16_t playerScreenX = 0;
    int16_t playerScreenY = 0;
    const uint32_t playerEntityAddr = ReadLe<uint32_t>(ewram + Ewram::PLAYER_ENTITY_PTR);
    if (playerEntityAddr >= aria::symbols::EWRAM_BASE &&
        (playerEntityAddr - aria::symbols::EWRAM_BASE) + Ewram::ENTITY_SIZE <= ewramSize) {
        const uint8_t* pEnt = ewram + (playerEntityAddr - aria::symbols::EWRAM_BASE);
        playerScreenX = ReadLe<int16_t>(pEnt + EntityOffsets::POS_X_INT);
        playerScreenY = ReadLe<int16_t>(pEnt + EntityOffsets::POS_Y_INT);
    }
    const int roomPxX = static_cast<int>(playerScreenX) + static_cast<int>(bg1X);
    const int roomPxY = static_cast<int>(playerScreenY) + static_cast<int>(bg1Y);
    out.playerCellX = std::clamp(roomMapXPos + (roomPxX >> 8), 0, 63);
    out.playerCellY = std::clamp(roomMapYPos + (roomPxY >> 8), 0, 63);

    // Game flags (256 bits) for secret walls
    for (size_t w = 0; w < 8; ++w) {
        out.gameFlags[w] = ReadLe<uint32_t>(ewram + Ewram::GAME_FLAGS + w * 4u);
    }
    out.bossEventFlags = ReadLe<uint16_t>(ewram + Ewram::BOSS_EVENT_FLAGS);
    out.activatedWarpFlags = ReadLe<uint32_t>(ewram + Ewram::ACTIVATED_WARP_FLAGS);

    // Castle map reveal items (map_screen.c:390-415): itemInventory[0x1D..0x1F]
    const bool hasMap1 = (ewram[Ewram::ITEM_INVENTORY + 0x1D] != 0);
    const bool hasMap2 = (ewram[Ewram::ITEM_INVENTORY + 0x1E] != 0);
    const bool hasMap3 = (ewram[Ewram::ITEM_INVENTORY + 0x1F] != 0);

    // Exact visited cell count across full 64x40 bitfield (matching Map_GetCompletionTenths)
    int exactVisitedTotal = 0;
    for (int y = 0; y < 40; ++y) {
        for (int half = 0; half < 2; ++half) {
            const size_t off = Ewram::MAP_CELLS + (static_cast<size_t>(half) * 40u + static_cast<size_t>(y)) * 8u;
            const uint32_t visitedRun = ReadLe<uint32_t>(ewram + off);
            const uint32_t visited    = ReadLe<uint32_t>(ewram + off + 4u);
            for (int bit = 0; bit < 32; ++bit) {
                const int x = half * 32 + bit;
                const bool isVis = (visited & (1u << bit)) != 0u;
                const bool isRun = (visitedRun & (1u << bit)) != 0u;
                if (isVis) ++exactVisitedTotal;
                if (y < kCastleMapHeight) {
                    const size_t idx = static_cast<size_t>(y * kCastleMapWidth + x);
                    out.cellVisited[idx] = isVis ? 1u : 0u;
                    out.cellVisitedThisRun[idx] = isRun ? 1u : 0u;
                    const auto& cell = m_cells[idx];
                    if (cell.valid && !cell.excludedFromMapItem) {
                        const bool rev = (hasMap1 && (cell.areaId == 0 || cell.areaId == 1)) ||
                                         (hasMap2 && cell.areaId == 3) ||
                                         (hasMap3 && cell.areaId == 5);
                        out.cellRevealedByMapItem[idx] = rev ? 1u : 0u;
                    }
                }
            }
        }
    }
    out.visitedCells = exactVisitedTotal;
    out.mapCompletionTenths = (exactVisitedTotal * 1000) / kCastleTotalCells;

    // Bestiary defeated & drops (Ewram::ENEMY_FLAGS[0..11])
    for (int e = 0; e < kBestiaryEnemyCount; ++e) {
        const bool defeated = TestBitU32(ewram, ewramSize, Ewram::ENEMY_FLAGS, static_cast<uint32_t>(e));
        const bool drop0    = TestBitU32(ewram, ewramSize, Ewram::ENEMY_FLAGS + 16u, static_cast<uint32_t>(e));
        const bool drop1    = TestBitU32(ewram, ewramSize, Ewram::ENEMY_FLAGS + 32u, static_cast<uint32_t>(e));
        out.enemyDefeated[static_cast<size_t>(e)]      = defeated ? 1u : 0u;
        out.enemyDrop0Obtained[static_cast<size_t>(e)] = drop0 ? 1u : 0u;
        out.enemyDrop1Obtained[static_cast<size_t>(e)] = drop1 ? 1u : 0u;
        if (defeated) ++out.bestiaryDefeated;

        const auto& be = m_bestiary[static_cast<size_t>(e)];
        if (be.hasSoul) {
            out.enemySoulCount[static_cast<size_t>(e)] = static_cast<uint8_t>(
                ReadSoulTotalFromEwram(ewram, ewramSize, be.soulType, static_cast<uint8_t>(be.soulIndex - 1u)));
        }
    }

    // All 120 Souls
    out.soulCounts.resize(m_souls.size(), 0u);
    for (size_t i = 0; i < m_souls.size(); ++i) {
        const auto& s = m_souls[i];
        const int cnt = ReadSoulTotalFromEwram(ewram, ewramSize, s.soulType, s.soulIndex);
        out.soulCounts[i] = static_cast<uint8_t>(cnt);
        if (cnt > 0) {
            switch (s.soulType) {
                case 0: ++out.redSoulsOwned; break;
                case 1: ++out.blueSoulsOwned; break;
                case 2: ++out.yellowSoulsOwned; break;
                case 3: ++out.abilitySoulsOwned; break;
            }
        }
    }
    out.collectibleSoulsOwned = out.redSoulsOwned + out.blueSoulsOwned + out.yellowSoulsOwned;
    out.soulCompletionTenths = (out.collectibleSoulsOwned * 1000) / kCollectibleSoulTotal;

    // All 121 Static Pickups
    out.pickupCollected.resize(m_pickups.size(), 0u);
    for (size_t i = 0; i < m_pickups.size(); ++i) {
        const auto& pk = m_pickups[i];
        const bool collected = TestBitU32(ewram, ewramSize, Ewram::COLLECTED_PICKUPS, pk.flagBit);
        out.pickupCollected[i] = collected ? 1u : 0u;

        const bool applicable = !out.isJuliusMode &&
                                (pk.condition != PickupCondition::HardModeOnly || out.isHardMode);
        if (applicable) {
            ++out.pickupsApplicable;
            if (collected) ++out.pickupsCollected;
        }
    }

    // Boss checklist
    out.bossesTotal = static_cast<int>(m_bosses.size());
    for (const auto& b : m_bosses) {
        const bool defeated = (b.flagMask != 0u)
                                  ? ((out.bossEventFlags & b.flagMask) != 0u)
                                  : (b.enemyId < kBestiaryEnemyCount && out.enemyDefeated[b.enemyId] != 0u);
        if (defeated) ++out.bossesDefeated;
    }

    // Area & Room rollups
    for (int a = 0; a < kCastleAreaCount; ++a) {
        out.areas[static_cast<size_t>(a)].areaId = static_cast<uint8_t>(a);
        out.areas[static_cast<size_t>(a)].name = GetAreaName(static_cast<uint8_t>(a));
    }

    out.rooms.resize(m_rooms.size());
    for (size_t r = 0; r < m_rooms.size(); ++r) {
        const auto& room = m_rooms[r];
        auto& rs = out.rooms[r];
        rs.totalCells = static_cast<int>(room.cells.size());

        for (const auto& [cx, cy] : room.cells) {
            const size_t cIdx = static_cast<size_t>(cy * kCastleMapWidth + cx);
            if (out.cellVisited[cIdx]) ++rs.visitedCells;
            const auto& cell = m_cells[cIdx];
            auto isSecretUnbroken = [&](MapEdgeKind edge, int16_t flagIdx) {
                if (edge != MapEdgeKind::SecretFlag || flagIdx < 0 || flagIdx >= 256) return false;
                return (out.gameFlags[flagIdx >> 5] & (1u << (flagIdx & 31))) == 0u;
            };
            if (isSecretUnbroken(cell.topEdge, cell.topSecretFlag) ||
                isSecretUnbroken(cell.leftEdge, cell.leftSecretFlag) ||
                isSecretUnbroken(cell.bottomEdge, cell.bottomSecretFlag) ||
                isSecretUnbroken(cell.rightEdge, cell.rightSecretFlag)) {
                rs.hasSecretWallUnbroken = true;
            }
        }

        for (size_t pkIdx : room.pickupIndices) {
            const auto& pk = m_pickups[pkIdx];
            const bool applicable = !out.isJuliusMode &&
                                    (pk.condition != PickupCondition::HardModeOnly || out.isHardMode);
            if (!applicable) continue;
            ++rs.totalApplicablePickups;
            if (!out.pickupCollected[pkIdx]) {
                ++rs.uncollectedPickups;
            }
        }

        for (uint8_t eid : room.enemyIds) {
            if (eid >= kBestiaryEnemyCount) continue;
            if (!out.enemyDefeated[eid]) ++rs.undefeatedEnemies;
            if (m_bestiary[eid].hasSoul && out.enemySoulCount[eid] == 0) {
                ++rs.missingSoulEnemies;
            }
        }

        if (room.isBossRoom) {
            if (room.bossDefeatedMask != 0u) {
                rs.bossDefeated = (out.bossEventFlags & room.bossDefeatedMask) != 0u;
            } else {
                // Mini-boss (Great Armor = 60)
                for (const auto& b : m_bosses) {
                    if (b.roomIndex == room.index && b.enemyId < kBestiaryEnemyCount) {
                        rs.bossDefeated = (out.enemyDefeated[b.enemyId] != 0u);
                        break;
                    }
                }
            }
        }

        if (room.areaId < kCastleAreaCount) {
            auto& ap = out.areas[room.areaId];
            ap.totalCells += rs.totalCells;
            ap.visitedCells += rs.visitedCells;
            ++ap.totalRooms;
            if (rs.visitedCells > 0) ++ap.visitedRooms;
            ap.totalPickups += rs.totalApplicablePickups;
            ap.collectedPickups += (rs.totalApplicablePickups - rs.uncollectedPickups);
        }
    }

    return true;
}

} // namespace aria::gameplay
