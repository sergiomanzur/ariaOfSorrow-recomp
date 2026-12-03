#include "gameplay/qol_system.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>

namespace aria::gameplay {

using namespace aria::symbols::cvaos_us;

namespace {
template <typename T>
T ReadLe(const uint8_t* p) {
    T v{};
    std::memcpy(&v, p, sizeof(v));
    return v;
}

template <typename T>
void WriteLe(uint8_t* p, T v) {
    std::memcpy(p, &v, sizeof(v));
}

constexpr uint16_t kBldYMaxValue = 16;
} // namespace

QolSystem& QolSystem::Get() {
    static QolSystem instance;
    return instance;
}

QolSystem::QolSystem() = default;

void QolSystem::Initialize(const aria::config::GameplayConfig& config) {
    m_config = config;
    m_activeLoadoutIndex = 0;
    m_notificationFramesRemaining = 0;
    m_lastNotification.clear();
    for (auto& slot : m_loadouts) {
        slot = LoadoutPreset{};
    }
}

void QolSystem::SetRomData(const uint8_t* romData, size_t romSize) {
    m_romData = romData;
    m_romSize = romSize;
}

void QolSystem::Update(uint8_t* ewram, size_t ewramSize, uint16_t* displayBldY) {
    if (!ewram || ewramSize < 0x20000) return;

    if (m_notificationFramesRemaining > 0) {
        --m_notificationFramesRemaining;
    }
    if (m_recentEnemyFramesRemaining > 0) {
        --m_recentEnemyFramesRemaining;
    }

    if (m_config.fastDoorTransitions) {
        ProcessDoorTransitions(ewram, ewramSize, displayBldY);
    }

    if (m_config.fastText) {
        ProcessFastText(ewram, ewramSize);
    }
}

// =========================================================================
// 1. Quick Soul / Weapon Loadout Presets ("Dawn of Sorrow" Fix)
// =========================================================================

// Replays Player_RefreshEquipmentStats() (third_party/cvaos/src/menu/equipment_menu.c:723-791)
// using the ROM's verified sWeaponInfo (0x505D3C) and sArmorInfo (0x5063B0) tables,
// so swapping loadouts immediately updates ATK, DEF, STR, CON, INT, LCK, and resistances.
void QolSystem::RefreshEquipmentStats(uint8_t* ewram, size_t ewramSize) const {
    if (!ewram || ewramSize < Ewram::BASE_STATS + 8 || !m_romData) return;

    int32_t attackBonus = 0;
    int32_t defenseBonus = 0;
    int32_t statBonuses[4] = {0, 0, 0, 0};
    uint16_t resistFlags = 0;

    auto accumulate = [&](const uint8_t* rec, bool includeFlags) {
        // struct ArmorInfo (include/structs/equipment_stats.h:16-26):
        //   +0x0A: u8 attack, +0x0B: u8 defense, +0x0C..+0x0F: s8 stats[4], +0x10: u16 flags
        // struct WeaponInfo shares this exact bonus prefix at +0x0A..+0x11.
        attackBonus  += rec[0x0A];
        defenseBonus += rec[0x0B];
        for (int s = 0; s < 4; ++s) {
            statBonuses[s] += static_cast<int8_t>(rec[0x0C + s]);
        }
        if (includeFlags) {
            resistFlags |= ReadLe<uint16_t>(rec + 0x10);
        }
    };

    const uint8_t weaponId = ewram[Ewram::EQUIPPED_WEAPON];
    if (weaponId != 0xFF && weaponId < RomTables::WEAPON_COUNT) {
        const size_t off = RomTables::WEAPON_INFO + static_cast<size_t>(weaponId) * RomTables::WEAPON_ENTRY_SIZE;
        if (off + RomTables::WEAPON_ENTRY_SIZE <= m_romSize) {
            accumulate(m_romData + off, /*includeFlags=*/false);
        }
    }

    const uint8_t armorSlots[2] = { ewram[Ewram::EQUIPPED_ARMOR], ewram[Ewram::EQUIPPED_ACCESSORY] };
    for (uint8_t id : armorSlots) {
        if (id != 0xFF && id < RomTables::ARMOR_COUNT) {
            const size_t off = RomTables::ARMOR_INFO + static_cast<size_t>(id) * RomTables::ARMOR_ENTRY_SIZE;
            if (off + RomTables::ARMOR_ENTRY_SIZE <= m_romSize) {
                accumulate(m_romData + off, /*includeFlags=*/true);
            }
        }
    }

    uint16_t prepared[4] = {0, 0, 0, 0};
    for (int s = 0; s < 4; ++s) {
        const uint16_t base = ReadLe<uint16_t>(ewram + Ewram::BASE_STATS + s * 2);
        prepared[s] = static_cast<uint16_t>(base + statBonuses[s]);
        WriteLe<uint16_t>(ewram + Ewram::PREPARED_STATS + s * 2, prepared[s]);
        WriteLe<int16_t>(ewram + Ewram::CURRENT_STATS + s * 2, static_cast<int16_t>(prepared[s]));
    }

    WriteLe<uint16_t>(ewram + Ewram::PREPARED_RESISTANCES, resistFlags);
    WriteLe<uint16_t>(ewram + Ewram::RESISTANCES, resistFlags);
    WriteLe<int16_t>(ewram + Ewram::EQUIP_ATK_BONUS, static_cast<int16_t>(attackBonus));
    WriteLe<int16_t>(ewram + Ewram::EQUIP_DEF_BONUS, static_cast<int16_t>(defenseBonus));

    // Player_CalculateAttack / Player_CalculateDefense (player_core.c:830-842)
    int16_t curAtk = static_cast<int16_t>(attackBonus + static_cast<int16_t>(prepared[0]));
    int16_t curDef = static_cast<int16_t>((static_cast<int16_t>(prepared[1]) >> 1) + defenseBonus);
    if (curAtk < 0) curAtk = 0;
    if (curDef < 0) curDef = 0;
    WriteLe<int16_t>(ewram + Ewram::CURRENT_ATK, curAtk);
    WriteLe<int16_t>(ewram + Ewram::CURRENT_DEF, curDef);
}

void QolSystem::CycleLoadout(uint8_t* ewram, size_t ewramSize, int direction) {
    if (!m_config.enableQuickLoadouts || !ewram || ewramSize < 0x20000) return;

    // Save current equipment into active slot
    LoadoutPreset& current = m_loadouts[m_activeLoadoutIndex];
    current.weapon     = ewram[qol_offsets::kEquippedWeapon];
    current.redSoul    = ewram[qol_offsets::kEquippedRedSoul];
    current.blueSoul   = ewram[qol_offsets::kEquippedBlueSoul];
    current.yellowSoul = ewram[qol_offsets::kEquippedYellowSoul];
    current.armor      = ewram[qol_offsets::kEquippedArmor];
    current.accessory  = ewram[qol_offsets::kEquippedAccessory];
    current.initialized = true;

    const uint8_t prevYellow = current.yellowSoul;

    // Advance index
    int slots = std::clamp(m_config.quickLoadoutSlots, 2, 3);
    m_activeLoadoutIndex = (m_activeLoadoutIndex + direction + slots) % slots;

    LoadoutPreset& next = m_loadouts[m_activeLoadoutIndex];
    if (next.initialized) {
        ewram[qol_offsets::kEquippedWeapon]     = next.weapon;
        ewram[qol_offsets::kEquippedRedSoul]    = next.redSoul;
        ewram[qol_offsets::kEquippedBlueSoul]   = next.blueSoul;
        ewram[qol_offsets::kEquippedYellowSoul] = next.yellowSoul;
        ewram[qol_offsets::kEquippedArmor]      = next.armor;
        ewram[qol_offsets::kEquippedAccessory]  = next.accessory;

        // Recalculate ATK/DEF/STR/CON/INT/LCK and resistances immediately
        RefreshEquipmentStats(ewram, ewramSize);

        // If the equipped yellow soul changed, clear old yellow-soul state flags
        // and request deletion of the old activeYellowSoulEntity so Player_Soma
        // cleanly spawns the newly equipped yellow soul on the next frame
        // (blue_souls.c:2845-2879, player_soma.c:3053).
        if (next.yellowSoul != prevYellow) {
            uint32_t soulFlags = ReadLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS);
            soulFlags &= SoulStateFlags::YELLOW_KEEP_MASK;
            WriteLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS, soulFlags);

            const uint32_t yellowPtr = ReadLe<uint32_t>(ewram + Ewram::ACTIVE_YELLOW_SOUL);
            if (yellowPtr >= symbols::EWRAM_BASE && yellowPtr < symbols::EWRAM_BASE + ewramSize) {
                const uint32_t yellowOff = yellowPtr - symbols::EWRAM_BASE;
                if (yellowOff + Ewram::ENTITY_SIZE <= ewramSize) {
                    ewram[yellowOff + EntityOffsets::RENDER_FLAGS_1] |= 0x08; // deleteRequested = 1
                }
            }
            WriteLe<uint32_t>(ewram + Ewram::ACTIVE_YELLOW_SOUL, 0u);
        }
    } else {
        // Initialize newly entered slot with current equipment
        next = current;
    }

    m_notificationFramesRemaining = 120; // 2 seconds at 60 Hz
    m_lastNotification = "Preset " + std::string(1, static_cast<char>('A' + m_activeLoadoutIndex));
}

std::string QolSystem::GetActiveLoadoutNotification() const {
    if (m_notificationFramesRemaining <= 0) return "";
    return m_lastNotification;
}

// =========================================================================
// 2. Luck Stat Bug Fix & Soul Drop Pity Counter
// =========================================================================

void QolSystem::RecordEnemyKill(uint16_t enemyId, bool soulDropped) {
    if (!m_config.farmPitySystem) return;

    if (soulDropped) {
        m_enemyKillCounts[enemyId] = 0;
    } else {
        m_enemyKillCounts[enemyId]++;
    }
}

uint32_t QolSystem::GetEnemyDryKills(uint16_t enemyId) const {
    auto it = m_enemyKillCounts.find(enemyId);
    return (it != m_enemyKillCounts.end()) ? it->second : 0;
}

void QolSystem::ResetPityCounter(uint16_t enemyId) {
    m_enemyKillCounts[enemyId] = 0;
}

bool QolSystem::CheckSoulDrop(uint16_t enemyId, uint8_t baseRate, uint16_t playerLuck, uint32_t randomValue) {
    if (baseRate == 0) return false;

    // Check Pity System: if next dry kill reaches threshold, guarantee soul drop
    if (m_config.farmPitySystem) {
        auto it = m_enemyKillCounts.find(enemyId);
        if (it != m_enemyKillCounts.end() && (it->second + 1) >= static_cast<uint32_t>(m_config.soulPityThreshold)) {
            m_enemyKillCounts[enemyId] = 0;
            return true;
        }
    }

    int32_t modulus = 16;
    if (m_config.fixLuckStat) {
        // Fixed formula: Luck directly provides positive linear scaling.
        // Base modulus is (baseRate << 3). Each 2 points of Luck reduces the divisor by 1.
        int32_t baseMod = static_cast<int32_t>(baseRate) << 3;
        int32_t luckReduction = static_cast<int32_t>(playerLuck) / 2;
        modulus = std::max(1, baseMod - luckReduction);
    } else {
        // Exact vanilla GBA formula from Enemy_DropRewards (src/engine/obj_palette.c:172-178):
        //   rate = info->soulRate * 8;
        //   luck = (player->currentStats[3] >> 4) - 0x20;
        //   range = rate - luck;
        //   if (range <= 0xF) range = 0x10;
        int32_t luckShift = static_cast<int32_t>(static_cast<int16_t>(playerLuck)) >> 4;
        modulus = (static_cast<int32_t>(baseRate) << 3) - (luckShift - 32);
        if (modulus <= 0xF) modulus = 0x10;
    }

    uint32_t threshold = 7;
    if (m_config.soulDropMultiplier > 1.0f) {
        threshold = static_cast<uint32_t>(threshold * m_config.soulDropMultiplier);
    }

    bool dropped = ((randomValue >> 2) % static_cast<uint32_t>(modulus)) < threshold;
    RecordEnemyKill(enemyId, dropped);
    return dropped;
}

bool QolSystem::CheckItemDrop(uint16_t /*enemyId*/, uint8_t baseRate, uint16_t playerLuck, uint32_t randomValue, bool isRare) {
    if (baseRate == 0) return false;

    int32_t modulus = 16;
    if (m_config.fixLuckStat) {
        int32_t baseMod = static_cast<int32_t>(baseRate) << 2;
        int32_t luckReduction = static_cast<int32_t>(playerLuck) / 4;
        modulus = std::max(1, baseMod - luckReduction);
    } else {
        // Exact vanilla GBA formula from Enemy_DropRewards (src/engine/obj_palette.c:208-213):
        int32_t luckShift = static_cast<int32_t>(static_cast<int16_t>(playerLuck)) >> 4;
        modulus = (static_cast<int32_t>(baseRate) << 2) - (luckShift - 16);
        if (modulus <= 0xF) modulus = 0x10;
    }

    uint32_t threshold = isRare ? 8 : 4;
    if (m_config.itemDropMultiplier > 1.0f) {
        threshold = static_cast<uint32_t>(threshold * m_config.itemDropMultiplier);
    }

    return ((randomValue >> 3) % static_cast<uint32_t>(modulus)) < threshold;
}

float QolSystem::GetAdjustedDropRate(uint16_t enemyId, float baseRate) const {
    float bonus = 0.0f;
    if (m_config.farmPitySystem) {
        auto it = m_enemyKillCounts.find(enemyId);
        if (it != m_enemyKillCounts.end()) {
            bonus = (static_cast<float>(it->second) / 10.0f) * 0.05f;
        }
    }
    return baseRate + bonus;
}

// =========================================================================
// 3. Soul Indicators & Mini-Map
// =========================================================================

void QolSystem::SetEnemyTable(const uint8_t* table, size_t size) {
    if (!table || size == 0) return;
    m_enemyTable.assign(table, table + size);
}

void QolSystem::SetRecentTargetEnemy(uint16_t enemyId) {
    m_recentEnemyId = enemyId;
    m_recentEnemyFramesRemaining = 180; // 3 seconds
}

int QolSystem::GetEnemySoulCount(const uint8_t* ewram, size_t ewramSize, uint16_t enemyId, const uint8_t* rom, size_t romSize) const {
    if (!ewram || ewramSize < 0x20000) return 0;

    const uint8_t* entry = nullptr;
    if (rom && romSize >= qol_offsets::kEnemyTableFileOffset + (static_cast<size_t>(enemyId) + 1) * qol_offsets::kEnemyEntrySize) {
        entry = rom + qol_offsets::kEnemyTableFileOffset + static_cast<size_t>(enemyId) * qol_offsets::kEnemyEntrySize;
    } else if (!m_enemyTable.empty() && m_enemyTable.size() >= (static_cast<size_t>(enemyId) + 1) * qol_offsets::kEnemyEntrySize) {
        entry = m_enemyTable.data() + static_cast<size_t>(enemyId) * qol_offsets::kEnemyEntrySize;
    } else if (m_romData && m_romSize >= qol_offsets::kEnemyTableFileOffset + (static_cast<size_t>(enemyId) + 1) * qol_offsets::kEnemyEntrySize) {
        entry = m_romData + qol_offsets::kEnemyTableFileOffset + static_cast<size_t>(enemyId) * qol_offsets::kEnemyEntrySize;
    }

    if (!entry) return 0;

    // struct EntityTemplate (include/structs/entity_template.h:24-25)
    uint8_t soulType  = entry[0x17];
    uint8_t rawIndex  = entry[0x18];
    if (rawIndex == 0) return 0; // No soul for this enemy
    uint8_t soulIndex = rawIndex - 1;

    const uint8_t* inv = nullptr;
    size_t invSize = 0;

    switch (soulType) {
        case 0: // Bullet (Red)
            inv = ewram + qol_offsets::kRedSoulInventory;
            invSize = 0x1C;
            break;
        case 1: // Guardian (Blue)
            inv = ewram + qol_offsets::kBlueSoulInventory;
            invSize = 0x0D;
            break;
        case 2: // Enchant (Yellow)
            inv = ewram + qol_offsets::kYellowSoulInventory;
            invSize = 0x12;
            break;
        case 3: // Ability
            inv = ewram + qol_offsets::kAbilitySoulInventory;
            invSize = 0x04; // 8 nibbles across 0x13392..0x13395
            break;
        default:
            return 0;
    }

    if ((soulIndex >> 1) >= invSize) return 0;

    uint8_t byteVal = inv[soulIndex >> 1];
    uint8_t count = (soulIndex & 1) ? ((byteVal >> 4) & 0x0F) : (byteVal & 0x0F);
    return std::min(static_cast<int>(count), 9);
}

std::string QolSystem::DecodeRomTextEntry(uint16_t textId, uint32_t language) const {
    if (!m_romData || m_romSize < RomTables::TEXT_ENTRIES + 4) return "";

    uint32_t langOffset = 0;
    if (language == 2) langOffset = RomTables::TEXT_LANG_STRIDE;
    else if (language == 3) langOffset = RomTables::TEXT_LANG_STRIDE * 2;

    const size_t entryOff = RomTables::TEXT_ENTRIES + static_cast<size_t>(textId + langOffset) * 4;
    if (entryOff + 4 > m_romSize) return "";

    const uint32_t guestPtr = ReadLe<uint32_t>(m_romData + entryOff);
    if (guestPtr < symbols::ROM_BASE) return "";
    const size_t strOff = static_cast<size_t>(guestPtr - symbols::ROM_BASE);
    if (strOff + 2 >= m_romSize) return "";

    // Text entries begin with a 2-byte header (text_window.c:268), followed by
    // printable ASCII bytes and control codes (0x0A = end, 0x06 = newline, 0x08 <color>).
    std::string result;
    result.reserve(32);
    for (size_t i = strOff + 2; i < m_romSize && result.size() < 64; ++i) {
        const uint8_t ch = m_romData[i];
        if (ch == 0x00 || ch == 0x0A || ch == 0xFF) break;
        if (ch == 0x06) {
            if (!result.empty() && result.back() != ' ') result.push_back(' ');
            continue;
        }
        if (ch == 0x08) {
            ++i; // skip color parameter byte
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

std::string QolSystem::GetEnemyName(uint16_t enemyId, uint32_t language) const {
    // Decode directly from the user's validated ROM via sEnemyNameTextIds (0x0EA628)
    // and sTextEntries (0x506B38), supporting all 113 enemies in EN/FR/DE without
    // hardcoding copyrighted text in the repository.
    if (m_romData && enemyId < RomTables::ENEMY_COUNT) {
        const size_t idOff = RomTables::ENEMY_NAME_TEXT_IDS + static_cast<size_t>(enemyId) * 2;
        if (idOff + 2 <= m_romSize) {
            const uint16_t textId = ReadLe<uint16_t>(m_romData + idOff);
            std::string decoded = DecodeRomTextEntry(textId, language);
            if (!decoded.empty()) {
                return decoded;
            }
        }
    }
    return "Enemy #" + std::to_string(enemyId);
}

bool QolSystem::HasEnemySoul(const uint8_t* ewram, size_t ewramSize, uint16_t enemyId, const uint8_t* rom, size_t romSize) const {
    return GetEnemySoulCount(ewram, ewramSize, enemyId, rom, romSize) > 0;
}

void QolSystem::QueryLocalMiniMap(const uint8_t* ewram, size_t ewramSize, int& playerRoomX, int& playerRoomY, std::vector<MiniMapCell>& outCells) const {
    outCells.clear();
    if (!ewram || ewramSize < 0x20000) return;

    // Exact castle map coordinate computation from Map_MarkCurrentCell
    // (third_party/cvaos/src/menu/map_screen.c:631-655):
    //   roomX = (s16)player->posX.part16.integer + (s16)bgInfo[1].xPos.part16.integer
    //   roomY = (s16)player->posY.part16.integer + (s16)bgInfo[1].yPos.part16.integer
    //   cellX = gameState.roomMapXPos + (roomX >> 8)
    //   cellY = gameState.roomMapYPos + (roomY >> 8)
    const uint16_t roomMapPacked = ReadLe<uint16_t>(ewram + qol_offsets::kRoomMapPos);
    const int roomMapXPos = static_cast<int>(roomMapPacked & 0x7Fu);
    const int roomMapYPos = static_cast<int>((roomMapPacked >> 7) & 0x7Fu);

    const int16_t bg1X = ReadLe<int16_t>(ewram + Ewram::BG1_INFO + 0x06);
    const int16_t bg1Y = ReadLe<int16_t>(ewram + Ewram::BG1_INFO + 0x0A);

    int16_t playerScreenX = 0;
    int16_t playerScreenY = 0;
    const uint32_t playerEntityAddr = ReadLe<uint32_t>(ewram + Ewram::PLAYER_ENTITY_PTR);
    if (playerEntityAddr >= symbols::EWRAM_BASE &&
        playerEntityAddr - symbols::EWRAM_BASE + Ewram::ENTITY_SIZE <= ewramSize) {
        const uint8_t* playerEntity = ewram + (playerEntityAddr - symbols::EWRAM_BASE);
        playerScreenX = ReadLe<int16_t>(playerEntity + EntityOffsets::POS_X_INT);
        playerScreenY = ReadLe<int16_t>(playerEntity + EntityOffsets::POS_Y_INT);
    }

    const int roomX = static_cast<int>(playerScreenX) + static_cast<int>(bg1X);
    const int roomY = static_cast<int>(playerScreenY) + static_cast<int>(bg1Y);

    playerRoomX = std::clamp(roomMapXPos + (roomX >> 8), 0, 63);
    playerRoomY = std::clamp(roomMapYPos + (roomY >> 8), 0, 39);

    // struct MapCellBits mapCells[2][40] at EWRAM + 0x000B4 (ewram.h:1069-1072, 1134):
    //   mapCells[x >> 5][y] is at 0x000B4 + ((x >> 5) * 40 + y) * 8
    //   +0: u32 visitedThisRun
    //   +4: u32 visited
    constexpr int kMapRows = 40;
    const int startX = std::max(0, playerRoomX - 4);
    const int endX   = std::min(63, playerRoomX + 4);
    const int startY = std::max(0, playerRoomY - 4);
    const int endY   = std::min(39, playerRoomY + 4);

    for (int y = startY; y <= endY; ++y) {
        for (int x = startX; x <= endX; ++x) {
            const size_t cellOffset =
                qol_offsets::kMapGrid + (static_cast<size_t>(x >> 5) * kMapRows + static_cast<size_t>(y)) * 8;
            if (cellOffset + 8 > ewramSize) continue;

            const uint32_t visitedThisRunBits = ReadLe<uint32_t>(ewram + cellOffset);
            const uint32_t visitedBits        = ReadLe<uint32_t>(ewram + cellOffset + 4);
            const uint32_t bit = (1u << (x & 0x1F));

            MiniMapCell cell;
            cell.x = x;
            cell.y = y;
            cell.visited  = (visitedBits & bit) != 0;
            cell.revealed = (visitedThisRunBits & bit) != 0;

            // Optional save/warp room flags from ROM sMapCellRoomInfo (bg_and_collision.c:549-576)
            if (m_romData && y < 35) {
                const size_t infoOff = RomTables::MAP_CELL_ROOM_INFO + (static_cast<size_t>(x) + (static_cast<size_t>(y) << 6)) * 2;
                if (infoOff + 2 <= m_romSize) {
                    const uint16_t roomInfo = ReadLe<uint16_t>(m_romData + infoOff);
                    if (roomInfo != 0xFFFF) {
                        cell.isSaveRoom = (roomInfo >> 15) != 0;
                        cell.isWarpRoom = ((roomInfo >> 14) & 1u) != 0;
                    }
                }
            }

            if (cell.visited || cell.revealed) {
                outCells.push_back(cell);
            }
        }
    }
}

// =========================================================================
// 4. Fast Room Door Transitions
// =========================================================================

void QolSystem::ProcessDoorTransitions(uint8_t* ewram, size_t ewramSize, uint16_t* displayBldY) {
    if (!ewram || ewramSize < 0x20000) return;

    // Verified against RoomFadeTransition_Update (third_party/cvaos/src/engine/room_entities.c:1341-1411)
    // and GameModeInGameUpdate (src/mode/in_game.c:983-989):
    //   gameState.subMode     (EWRAM 0x00064) == 5 -> RoomFadeTransition_Update
    //   gameState.subModeStep (EWRAM 0x00065):
    //     0 = fade out (ticks gDisplayRegisters.bldY +1 every 4 frames up to 16 -> 64 frames)
    //     1 = room load
    //     2 = camera align
    //     3 = fade in  (ticks gDisplayRegisters.bldY -1 every 2 frames down to 0 -> 32 frames)
    // Previously this code indexed ewram[0x60 + 0x64] == ewram[0xC4], which corrupted
    // mapCells[0][2] and never accelerated transitions!
    const uint8_t subMode = ewram[qol_offsets::kSubMode];
    const uint8_t subModeStep = ewram[qol_offsets::kSubModeStep];

    if (subMode == static_cast<uint8_t>(InGameSubMode::RoomFadeTransition) && displayBldY != nullptr) {
        if (subModeStep == 0 && *displayBldY < kBldYMaxValue) {
            // Skip straight to full fade-out so the game's own step-0 else branch runs
            // Room_UnloadEntities / Room_ResetTransientState cleanly on the next frame.
            *displayBldY = kBldYMaxValue;
        } else if (subModeStep == 3 && *displayBldY > 1) {
            // Fast-forward fade-in so the game's own bldY == 0 completion path fires
            // immediately on the next tick.
            *displayBldY = 1;
            uint16_t counter = ReadLe<uint16_t>(ewram + qol_offsets::kSubModeCounter);
            counter |= 1u; // ++counter becomes even so !(counter & 1) triggers decrement to 0
            WriteLe<uint16_t>(ewram + qol_offsets::kSubModeCounter, counter);
        }
    }
}

// =========================================================================
// 5. Fast Text & Cutscene Fast-Forward
// =========================================================================

void QolSystem::ProcessFastText(uint8_t* ewram, size_t ewramSize) {
    if (!ewram || ewramSize < 0x20000) return;

    // Verified against TextWindow_Update (third_party/cvaos/src/menu/text_window.c:231-288,
    // include/structs/ewram.h:1170-1171):
    //   gameState.textCharacterTimer (EWRAM 0x00415): active countdown in textWindowState 4
    //   gameState.textCharacterDelay (EWRAM 0x00416): reload delay; 0 prints the whole page in 1 frame
    // Previously this code cleared ewram[0x131BF], which is playerState.lastUsedRedSoul!
    ewram[qol_offsets::kTextCharTimer] = 0;
    ewram[qol_offsets::kTextCharDelay] = 0;
}

} // namespace aria::gameplay
