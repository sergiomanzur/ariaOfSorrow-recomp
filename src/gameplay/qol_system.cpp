#include "gameplay/qol_system.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "gameplay/achievement_system.hpp"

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
    m_pendingCycleDir.store(0, std::memory_order_relaxed);
    m_pendingSaveSlot.store(-1, std::memory_order_relaxed);
    m_pendingEquipSlot.store(-1, std::memory_order_relaxed);
    for (auto& slot : m_loadouts) {
        slot = LoadoutPreset{};
    }
}

void QolSystem::SetRomData(const uint8_t* romData, size_t romSize) {
    m_romData = romData;
    m_romSize = romSize;
}

void QolSystem::Update(uint8_t* ewram, size_t ewramSize,
                       uint16_t* displayBldY,
                       const GuestSramAccess* sram) {
    if (!ewram || ewramSize < 0x20000) return;

    if (m_notificationFramesRemaining > 0) {
        --m_notificationFramesRemaining;
    }
    if (m_recentEnemyFramesRemaining > 0) {
        --m_recentEnemyFramesRemaining;
    }

    ApplyPendingLoadoutActions(ewram, ewramSize);

    if (m_config.fastDoorTransitions) {
        ProcessDoorTransitions(ewram, ewramSize, displayBldY);
    }

    if (m_config.fastText) {
        ProcessFastText(ewram, ewramSize);
    }

    if (m_config.skipIntro) {
        ProcessIntroSkip(ewram, ewramSize, displayBldY);
    }

    ProcessSeenCutsceneSkip(ewram, ewramSize);
    ProcessCheckpointsAndRetry(ewram, ewramSize, sram);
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

namespace {
bool IsSoulOwned(const uint8_t* ewram, size_t ewramSize, uint32_t invOff, size_t maxPairs, uint8_t soulId) {
    if (soulId == 0) return true; // 0 = empty/none
    const size_t idx = static_cast<size_t>(soulId - 1);
    const size_t byteOff = invOff + (idx >> 1);
    if (byteOff >= ewramSize || (idx >> 1) >= maxPairs) return false;
    const uint8_t packed = ewram[byteOff];
    const uint8_t count = (idx & 1u) ? ((packed >> 4) & 0x0Fu) : (packed & 0x0Fu);
    return count > 0;
}

void StopActiveSoulsForSwap(uint8_t* ewram, size_t ewramSize, bool stopBlue, bool stopYellow) {
    if (stopBlue) {
        // Mirror BlueSoul_StopAll (third_party/cvaos/src/soul/blue_souls.c:207-232)
        uint32_t soulFlags = ReadLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS);
        soulFlags &= ~SoulStateFlags::BLUE_CLEAR_MASK;
        WriteLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS, soulFlags);
        for (size_t i = 0; i < 8; ++i) {
            const uint32_t bp = ReadLe<uint32_t>(ewram + Ewram::ACTIVE_BLUE_SOULS + i * 4);
            if (bp >= symbols::EWRAM_BASE && bp < symbols::EWRAM_BASE + ewramSize) {
                const uint32_t bOff = bp - symbols::EWRAM_BASE;
                if (bOff + Ewram::ENTITY_SIZE <= ewramSize) {
                    ewram[bOff + EntityOffsets::RENDER_FLAGS_1] |= 0x08; // deleteRequested = 1
                }
            }
            WriteLe<uint32_t>(ewram + Ewram::ACTIVE_BLUE_SOULS + i * 4, 0u);
        }
    }
    if (stopYellow) {
        // Mirror YellowSoul_Stop (third_party/cvaos/src/soul/blue_souls.c:2845-2879)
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
}

void CaptureLoadoutFromEwram(const uint8_t* ewram, LoadoutPreset& out) {
    out.weapon     = ewram[qol_offsets::kEquippedWeapon];
    out.redSoul    = ewram[qol_offsets::kEquippedRedSoul];
    out.blueSoul   = ewram[qol_offsets::kEquippedBlueSoul];
    out.yellowSoul = ewram[qol_offsets::kEquippedYellowSoul];
    out.armor      = ewram[qol_offsets::kEquippedArmor];
    out.accessory  = ewram[qol_offsets::kEquippedAccessory];
    out.initialized = true;
}

bool LoadoutsEqual(const LoadoutPreset& a, const LoadoutPreset& b) {
    return a.weapon == b.weapon && a.redSoul == b.redSoul &&
           a.blueSoul == b.blueSoul && a.yellowSoul == b.yellowSoul &&
           a.armor == b.armor && a.accessory == b.accessory;
}
} // namespace

bool QolSystem::SaveLoadoutSlot(uint8_t* ewram, size_t ewramSize, int slotIndex) {
    if (!ewram || ewramSize < 0x20000 || slotIndex < 0 || slotIndex >= 3) return false;
    CaptureLoadoutFromEwram(ewram, m_loadouts[slotIndex]);
    m_activeLoadoutIndex = slotIndex;
    SaveLoadouts();
    const char label = static_cast<char>('A' + slotIndex);
    PushNotification(std::string("Saved Current Gear to Preset ") + label, 120);
    return true;
}

bool QolSystem::EquipLoadoutSlot(uint8_t* ewram, size_t ewramSize, int slotIndex) {
    if (!m_config.enableQuickLoadouts || !ewram || ewramSize < 0x20000 ||
        slotIndex < 0 || slotIndex >= 3) {
        return false;
    }

    LoadoutPreset prev{};
    CaptureLoadoutFromEwram(ewram, prev);

    LoadoutPreset& target = m_loadouts[slotIndex];
    const char label = static_cast<char>('A' + slotIndex);
    if (!target.initialized) {
        target = prev;
        m_activeLoadoutIndex = slotIndex;
        SaveLoadouts();
        PushNotification(
            std::string("Preset ") + label + " (Saved current gear — edit in Pause Menu to customize)",
            150);
        return true;
    }

    // In live gameplay (GAME_MODE == InGame), validate inventory ownership so
    // switching saves never equips an item/soul the current save doesn't own.
    const bool validateOwnership =
        (ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::InGame));

    auto chooseOwned = [&](uint8_t desired, uint8_t fallback, uint32_t invOff, size_t invSize, uint8_t noneVal) -> uint8_t {
        if (!validateOwnership || desired == noneVal) return desired;
        if (desired < invSize && (invOff + desired) < ewramSize && ewram[invOff + desired] > 0) {
            return desired;
        }
        return fallback;
    };

    const uint8_t applyWeapon = chooseOwned(target.weapon, prev.weapon, Ewram::WEAPON_INVENTORY, 0x3B, 0xFF);
    const uint8_t applyArmor = chooseOwned(target.armor, prev.armor, Ewram::ARMOR_INVENTORY, 0x19, 0xFF);
    uint8_t applyAccessory = target.accessory;
    if (validateOwnership && target.accessory != 0xFF) {
        // Accessories are stored in sArmorInfo starting at index 0x19 (25), while
        // accessoryInventory[0..19] is 0-indexed relative to 0x19.
        const int accIdx = static_cast<int>(target.accessory) - 0x19;
        if (accIdx < 0 || accIdx >= 0x14 || ewram[Ewram::ACCESSORY_INVENTORY + accIdx] == 0) {
            applyAccessory = prev.accessory;
        }
    }
    const uint8_t applyRed = (!validateOwnership || IsSoulOwned(ewram, ewramSize, Ewram::RED_SOUL_INV, 0x1C * 2, target.redSoul))
        ? target.redSoul : prev.redSoul;
    const uint8_t applyBlue = (!validateOwnership || IsSoulOwned(ewram, ewramSize, Ewram::BLUE_SOUL_INV, 0x0D * 2, target.blueSoul))
        ? target.blueSoul : prev.blueSoul;
    const uint8_t applyYellow = (!validateOwnership || IsSoulOwned(ewram, ewramSize, Ewram::YELLOW_SOUL_INV, 0x12 * 2, target.yellowSoul))
        ? target.yellowSoul : prev.yellowSoul;

    ewram[qol_offsets::kEquippedWeapon]     = applyWeapon;
    ewram[qol_offsets::kEquippedRedSoul]    = applyRed;
    ewram[qol_offsets::kEquippedBlueSoul]   = applyBlue;
    ewram[qol_offsets::kEquippedYellowSoul] = applyYellow;
    ewram[qol_offsets::kEquippedArmor]      = applyArmor;
    ewram[qol_offsets::kEquippedAccessory]  = applyAccessory;

    // Recalculate ATK/DEF/STR/CON/INT/LCK and resistances immediately
    RefreshEquipmentStats(ewram, ewramSize);

    // Cleanly stop old Blue and/or Yellow soul entities & state flags when changed
    StopActiveSoulsForSwap(ewram, ewramSize,
                           applyBlue != prev.blueSoul,
                           applyYellow != prev.yellowSoul);

    m_activeLoadoutIndex = slotIndex;

    LoadoutPreset applied{};
    CaptureLoadoutFromEwram(ewram, applied);
    if (LoadoutsEqual(prev, applied)) {
        PushNotification(
            std::string("Preset ") + label + " (Matches current gear — change gear in Pause Menu)",
            120);
    } else {
        const int16_t curAtk = ReadLe<int16_t>(ewram + Ewram::CURRENT_ATK);
        const int16_t curDef = ReadLe<int16_t>(ewram + Ewram::CURRENT_DEF);
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Equipped Preset %c (ATK %d / DEF %d)",
                      label, static_cast<int>(curAtk), static_cast<int>(curDef));
        PushNotification(msg, 120);
    }
    return true;
}

void QolSystem::CycleLoadout(uint8_t* ewram, size_t ewramSize, int direction) {
    if (!m_config.enableQuickLoadouts || !ewram || ewramSize < 0x20000) return;

    // Save current equipment into active slot before switching away
    CaptureLoadoutFromEwram(ewram, m_loadouts[m_activeLoadoutIndex]);

    const int slots = std::clamp(m_config.quickLoadoutSlots, 2, 3);
    const int nextIndex = (m_activeLoadoutIndex + direction + slots) % slots;
    EquipLoadoutSlot(ewram, ewramSize, nextIndex);
    SaveLoadouts();
}

void QolSystem::RequestCycleLoadout(int direction) {
    m_pendingCycleDir.store(direction >= 0 ? 1 : -1, std::memory_order_release);
}

void QolSystem::RequestSaveLoadout(int slotIndex) {
    if (slotIndex >= 0 && slotIndex < 3) {
        m_pendingSaveSlot.store(slotIndex, std::memory_order_release);
    }
}

void QolSystem::RequestEquipLoadout(int slotIndex) {
    if (slotIndex >= 0 && slotIndex < 3) {
        m_pendingEquipSlot.store(slotIndex, std::memory_order_release);
    }
}

void QolSystem::ApplyPendingLoadoutActions(uint8_t* ewram, size_t ewramSize) {
    const int saveSlot = m_pendingSaveSlot.exchange(-1, std::memory_order_acq_rel);
    if (saveSlot >= 0) {
        SaveLoadoutSlot(ewram, ewramSize, saveSlot);
    }
    const int equipSlot = m_pendingEquipSlot.exchange(-1, std::memory_order_acq_rel);
    if (equipSlot >= 0) {
        EquipLoadoutSlot(ewram, ewramSize, equipSlot);
    }
    const int cycleDir = m_pendingCycleDir.exchange(0, std::memory_order_acq_rel);
    if (cycleDir != 0) {
        CycleLoadout(ewram, ewramSize, cycleDir);
    }
}

void QolSystem::SetLoadoutsPath(const std::filesystem::path& path) {
    m_loadoutsPath = path;
}

bool QolSystem::LoadLoadouts() {
    if (m_loadoutsPath.empty()) return false;
    std::ifstream ifs(m_loadoutsPath);
    if (!ifs.is_open()) return false;
    std::string line;
    while (std::getline(ifs, line)) {
        int slot = -1;
        unsigned init = 0, w = 0xFF, r = 0, b = 0, y = 0, a = 0xFF, acc = 0xFF;
        if (std::sscanf(line.c_str(), "slot%d=%u,%u,%u,%u,%u,%u,%u",
                        &slot, &init, &w, &r, &b, &y, &a, &acc) == 8 &&
            slot >= 0 && slot < 3) {
            m_loadouts[slot].initialized = (init != 0);
            m_loadouts[slot].weapon     = static_cast<uint8_t>(w);
            m_loadouts[slot].redSoul    = static_cast<uint8_t>(r);
            m_loadouts[slot].blueSoul   = static_cast<uint8_t>(b);
            m_loadouts[slot].yellowSoul = static_cast<uint8_t>(y);
            m_loadouts[slot].armor      = static_cast<uint8_t>(a);
            m_loadouts[slot].accessory  = static_cast<uint8_t>(acc);
        }
    }
    return true;
}

bool QolSystem::SaveLoadouts() const {
    if (m_loadoutsPath.empty()) return false;
    std::ofstream ofs(m_loadoutsPath, std::ios::trunc);
    if (!ofs.is_open()) return false;
    for (int i = 0; i < 3; ++i) {
        const auto& s = m_loadouts[i];
        ofs << "slot" << i << "="
            << (s.initialized ? 1 : 0) << ","
            << static_cast<unsigned>(s.weapon) << ","
            << static_cast<unsigned>(s.redSoul) << ","
            << static_cast<unsigned>(s.blueSoul) << ","
            << static_cast<unsigned>(s.yellowSoul) << ","
            << static_cast<unsigned>(s.armor) << ","
            << static_cast<unsigned>(s.accessory) << "\n";
    }
    return true;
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

bool QolSystem::PrepareFastRoomLoad(uint8_t* ewram, size_t ewramSize,
                                    uint32_t roomDefAddr,
                                    uint16_t& ioCameraX, uint16_t& ioCameraY) const {
    if (!m_config.fastDoorTransitions || !ewram || ewramSize < Ewram::CAMERA_ANCHOR_Y + 2 ||
        !m_romData || m_romSize < 0x100) {
        return false;
    }
    if (ewram[Ewram::GAME_MODE] != static_cast<uint8_t>(TopGameMode::InGame)) {
        return false;
    }

    const uint8_t subMode = ewram[qol_offsets::kSubMode];
    const uint8_t subModeStep = ewram[qol_offsets::kSubModeStep];
    const bool isDoorTrans = (subMode == static_cast<uint8_t>(InGameSubMode::RoomTransition));
    const bool isFadeTrans = (subMode == static_cast<uint8_t>(InGameSubMode::RoomFadeTransition));
    if ((!isDoorTrans && !isFadeTrans) || subModeStep != 1) {
        return false;
    }

    auto readRomU8 = [&](uint32_t addr, uint8_t& out) -> bool {
        if (addr < symbols::ROM_BASE) return false;
        const size_t off = static_cast<size_t>(addr - symbols::ROM_BASE);
        if (off + 1 > m_romSize) return false;
        out = m_romData[off];
        return true;
    };
    auto readRomU16 = [&](uint32_t addr, uint16_t& out) -> bool {
        if (addr < symbols::ROM_BASE) return false;
        const size_t off = static_cast<size_t>(addr - symbols::ROM_BASE);
        if (off + 2 > m_romSize) return false;
        out = ReadLe<uint16_t>(m_romData + off);
        return true;
    };
    auto readRomU32 = [&](uint32_t addr, uint32_t& out) -> bool {
        if (addr < symbols::ROM_BASE) return false;
        const size_t off = static_cast<size_t>(addr - symbols::ROM_BASE);
        if (off + 4 > m_romSize) return false;
        out = ReadLe<uint32_t>(m_romData + off);
        return true;
    };

    // Follow RoomDefinition::nextDefinition chain (room_entities.c:604-609)
    uint32_t defAddr = roomDefAddr;
    for (int hop = 0; hop < 16; ++hop) {
        uint16_t marker = 0;
        if (!readRomU16(defAddr + 0x02u, marker)) return false;
        if (marker == 0xFFFFu) break;
        if (!readRomU32(defAddr + 0x04u, defAddr)) return false;
    }

    uint32_t bgLayersAddr = 0;
    uint32_t bg1DimsAddr = 0;
    uint8_t widthCells = 0, heightCells = 0;
    if (!readRomU32(defAddr + 0x08u, bgLayersAddr) ||
        !readRomU32(bgLayersAddr + 0x08u, bg1DimsAddr) ||
        !readRomU8(bg1DimsAddr + 0x00u, widthCells) ||
        !readRomU8(bg1DimsAddr + 0x01u, heightCells) ||
        widthCells == 0 || heightCells == 0 || widthCells > 32 || heightCells > 32) {
        return false;
    }

    const uint32_t playerPtr = ReadLe<uint32_t>(ewram + Ewram::PLAYER_ENTITY_PTR);
    if (playerPtr < symbols::EWRAM_BASE || playerPtr + Ewram::ENTITY_SIZE > symbols::EWRAM_BASE + ewramSize) {
        return false;
    }
    const size_t playerOff = static_cast<size_t>(playerPtr - symbols::EWRAM_BASE);
    const int32_t playerX = static_cast<int32_t>(ReadLe<int16_t>(ewram + playerOff + EntityOffsets::POS_X_INT));
    const int32_t playerY = static_cast<int32_t>(ReadLe<int16_t>(ewram + playerOff + EntityOffsets::POS_Y_INT));

    // Verified target anchors from room_entities.c:1289 (subMode 3) & :1386 (subMode 5)
    const int32_t anchorX = isDoorTrans
        ? static_cast<int32_t>(ReadLe<int16_t>(ewram + Ewram::CAMERA_ANCHOR_X))
        : 0x78;
    const int32_t anchorY = isDoorTrans
        ? static_cast<int32_t>(ReadLe<int16_t>(ewram + Ewram::CAMERA_ANCHOR_Y))
        : 0x70;

    const int32_t origCamX = static_cast<int32_t>(ioCameraX);
    const int32_t origCamY = static_cast<int32_t>(ioCameraY);
    const int32_t worldX = origCamX + playerX;
    const int32_t worldY = origCamY + playerY;

    // Verified scroll clamps from BgMap_ScrollWithMargin (math_anim.c:992-1128, 1442-1482)
    int32_t desiredCamX = 0;
    if (widthCells > 1) {
        const int32_t maxCamX = static_cast<int32_t>(widthCells) * 256 - 240;
        desiredCamX = std::clamp(worldX - anchorX, 0, maxCamX);
    }
    int32_t desiredCamY = 0x30;
    if (heightCells > 1) {
        const int32_t maxCamY = static_cast<int32_t>(heightCells) * 256 - 0xD0;
        desiredCamY = std::clamp(worldY - anchorY, 0x30, maxCamY);
    }

    const int32_t dx = desiredCamX - origCamX;
    const int32_t dy = desiredCamY - origCamY;
    if (dx == 0 && dy == 0) {
        return false;
    }

    ioCameraX = static_cast<uint16_t>(desiredCamX);
    ioCameraY = static_cast<uint16_t>(desiredCamY);

    // Shift all active scrollWithBg entities by (-dx, -dy) identically to Entity_ScrollWithBg(1)
    // (third_party/cvaos/src/engine/core.c:495-515, ewram.h:897 bit 1 of RENDER_FLAGS_1).
    for (size_t slot = 0; slot < 0xD0; ++slot) {
        const size_t entOff = Ewram::ENTITY_ARRAY + slot * Ewram::ENTITY_SIZE;
        if (entOff + Ewram::ENTITY_SIZE > ewramSize) break;
        if ((ewram[entOff + EntityOffsets::RENDER_FLAGS_1] & 0x02u) != 0u) {
            int32_t px = ReadLe<int32_t>(ewram + entOff + EntityOffsets::POS_X);
            int32_t py = ReadLe<int32_t>(ewram + entOff + EntityOffsets::POS_Y);
            px -= (dx << 16);
            py -= (dy << 16);
            WriteLe<int32_t>(ewram + entOff + EntityOffsets::POS_X, px);
            WriteLe<int32_t>(ewram + entOff + EntityOffsets::POS_Y, py);
        }
    }
    return true;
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

void QolSystem::ProcessIntroSkip(uint8_t* ewram, size_t ewramSize, uint16_t* displayBldY) {
    if (!m_config.skipIntro || !ewram || ewramSize < 0x20000) return;

    // Verified against GameModeKonamiLogoUpdate (game_modes.c:459-541),
    // GameModeLicensedByNintendoUpdate (game_modes.c:548-615), and
    // GameModeIntroCutsceneUpdate (intro_cutscene.c:168-365):
    // Pressing START/A (KEY_START = 0x0008) advances each splash/intro stage cleanly
    // through the game's own fade-out -> next-mode state transitions.
    const uint8_t mode = ewram[Ewram::GAME_MODE];
    if (mode == static_cast<uint8_t>(TopGameMode::KonamiLogo) ||
        mode == static_cast<uint8_t>(TopGameMode::LicensedByNintendo) ||
        mode == static_cast<uint8_t>(TopGameMode::IntroCutscene)) {
        const uint8_t stage = ewram[Ewram::GAME_MODE_STAGE];
        if (stage >= 2) {
            uint16_t newIn = ReadLe<uint16_t>(ewram + Ewram::INPUT_NEW);
            newIn |= 0x0008u; // KEY_START
            WriteLe<uint16_t>(ewram + Ewram::INPUT_NEW, newIn);

            const uint16_t timer = ReadLe<uint16_t>(ewram + Ewram::GAME_MODE_TIMER);
            if (timer > 1) {
                WriteLe<uint16_t>(ewram + Ewram::GAME_MODE_TIMER, static_cast<uint16_t>(1));
            }
            if (displayBldY && stage >= 4 && *displayBldY < kBldYMaxValue) {
                *displayBldY = kBldYMaxValue;
            }
            ++m_introFramesSkipped;
        }
    }
}

void QolSystem::SetSeenCutscenesPath(const std::filesystem::path& path) {
    m_seenCutscenesPath = path;
}

bool QolSystem::LoadSeenCutscenes() {
    if (m_seenCutscenesPath.empty()) return false;
    std::ifstream ifs(m_seenCutscenesPath);
    if (!ifs.is_open()) return false;
    m_seenCutscenePtrs.clear();
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        try {
            const uint32_t addr = static_cast<uint32_t>(std::stoul(line, nullptr, 16));
            if (addr >= aria::symbols::ROM_BASE) {
                m_seenCutscenePtrs.insert(addr);
            }
        } catch (...) {}
    }
    return true;
}

bool QolSystem::SaveSeenCutscenes() const {
    if (m_seenCutscenesPath.empty()) return false;
    std::error_code ec;
    if (m_seenCutscenesPath.has_parent_path()) {
        std::filesystem::create_directories(m_seenCutscenesPath.parent_path(), ec);
    }
    std::ofstream ofs(m_seenCutscenesPath);
    if (!ofs.is_open()) return false;
    std::vector<uint32_t> sorted(m_seenCutscenePtrs.begin(), m_seenCutscenePtrs.end());
    std::sort(sorted.begin(), sorted.end());
    for (uint32_t addr : sorted) {
        ofs << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << addr << "\n";
    }
    return static_cast<bool>(ofs);
}

void QolSystem::ProcessSeenCutsceneSkip(uint8_t* ewram, size_t ewramSize) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return;
    if (ewram[Ewram::GAME_MODE] != static_cast<uint8_t>(TopGameMode::InGame)) return;

    const uint32_t convPtr = ReadLe<uint32_t>(ewram + Ewram::CONVERSATION_TEXT);
    const uint8_t pauseByte = ewram[Ewram::TEXT_WINDOW_PAUSE];
    const uint8_t openAmt = ewram[Ewram::TEXT_WINDOW_OPENING];
    const bool dialogActive = (convPtr >= aria::symbols::ROM_BASE && pauseByte != 255u && openAmt > 0u);

    if (dialogActive) {
        const bool alreadySeen = (m_seenCutscenePtrs.count(convPtr) != 0);
        if (alreadySeen && m_config.skipSeenCutscenes && convPtr != m_activeUnseenCutscenePtr) {
            // Verified against ewram.h:1168: textWindowState (low nibble of 0x00414) = 5
            // is the exact skip state written by EventSceneControllerUpdate on START press.
            const uint8_t curStateByte = ewram[Ewram::TEXT_WINDOW_STATE];
            if ((curStateByte & 0x0Fu) != 5u) {
                ewram[Ewram::TEXT_WINDOW_STATE] = static_cast<uint8_t>((curStateByte & 0xF0u) | 5u);
            }
            ewram[Ewram::TEXT_CHAR_TIMER] = 0;
            ewram[Ewram::TEXT_CHAR_DELAY] = 0;
            if (m_lastSkippedCutscenePtr != convPtr) {
                m_lastSkippedCutscenePtr = convPtr;
                ++m_cutscenesSkipped;
                PushNotification("Skipped Seen Cutscene", 90);
            }
        } else if (!alreadySeen) {
            m_activeUnseenCutscenePtr = convPtr;
        }
    } else {
        if (m_activeUnseenCutscenePtr != 0) {
            const bool inserted = m_seenCutscenePtrs.insert(m_activeUnseenCutscenePtr).second;
            m_activeUnseenCutscenePtr = 0;
            if (inserted) {
                SaveSeenCutscenes();
            }
        }
        m_lastSkippedCutscenePtr = 0;
    }
}

// =========================================================================
// 6. Death / Boss Quick Retry & Native SRAM Save Anywhere / Auto-Save
// =========================================================================

bool QolSystem::CaptureCheckpoint(const uint8_t* ewram, size_t ewramSize, RetryCheckpoint& out) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return false;
    const uint32_t roomDef = ReadLe<uint32_t>(ewram + Ewram::CURRENT_ROOM_DEF);
    if (roomDef < aria::symbols::ROM_BASE) return false;

    const int16_t px = static_cast<int16_t>(ReadLe<int32_t>(ewram + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X) >> 16);
    const int16_t py = static_cast<int16_t>(ReadLe<int32_t>(ewram + Ewram::ENTITY_ARRAY + EntityOffsets::POS_Y) >> 16);
    const uint16_t camX = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x06);
    const uint16_t camY = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x0A);

    out.valid = true;
    out.area = ewram[Ewram::CURRENT_AREA];
    out.room = ewram[Ewram::CURRENT_ROOM];
    out.roomDefAddr = roomDef;
    out.camX = camX;
    out.camY = camY;
    out.playerX = (px > 0) ? px : 64;
    out.playerY = (py > 0) ? py : 112;
    return true;
}

bool QolSystem::ApplyRoomJumpCheckpoint(uint8_t* ewram, size_t ewramSize, const RetryCheckpoint& cp) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END || !cp.valid || cp.roomDefAddr < aria::symbols::ROM_BASE) {
        return false;
    }

    // Restore Soma/Julius to full HP & MP before jumping back into the checkpoint room.
    const uint16_t maxHp = ReadLe<uint16_t>(ewram + Ewram::MAX_HP);
    const uint16_t maxMp = ReadLe<uint16_t>(ewram + Ewram::MAX_MP);
    if (maxHp > 0 && maxHp <= 9999) {
        WriteLe<int16_t>(ewram + Ewram::CURRENT_HP, static_cast<int16_t>(maxHp));
    }
    if (maxMp > 0 && maxMp <= 9999) {
        WriteLe<int16_t>(ewram + Ewram::CURRENT_MP, static_cast<int16_t>(maxMp));
    }

    // Clear death/boss/event/HUD-hidden transient flags & unpause.
    uint32_t stateFlags = ReadLe<uint32_t>(ewram + Ewram::STATE_FLAGS);
    stateFlags &= ~(StateFlags::PLAYER_DEAD | StateFlags::BOSS_FIGHT |
                    StateFlags::EVENT_RUNNING | StateFlags::HUD_HIDDEN);
    WriteLe<uint32_t>(ewram + Ewram::STATE_FLAGS, stateFlags);
    ewram[Ewram::PAUSED_FLAGS] &= static_cast<uint8_t>(~0x01u);

    // Ensure GameMode is InGame and trigger RoomJump_Begin (subMode = 8, step = 0)
    // verified against RoomJump_SetDestination (practice_randomizer.cpp & room_entities.c).
    ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
    WriteLe<uint32_t>(ewram + Ewram::ROOM_JUMP_DEST, cp.roomDefAddr);
    WriteLe<uint16_t>(ewram + Ewram::ROOM_JUMP_CAM_X, cp.camX);
    WriteLe<uint16_t>(ewram + Ewram::ROOM_JUMP_CAM_Y, cp.camY);
    WriteLe<int16_t>(ewram + Ewram::ROOM_JUMP_PLAYER_X, cp.playerX);
    WriteLe<int16_t>(ewram + Ewram::ROOM_JUMP_PLAYER_Y, cp.playerY);
    ewram[Ewram::CURRENT_AREA] = cp.area;
    ewram[Ewram::CURRENT_ROOM] = cp.room;
    ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::RoomJump);
    ewram[Ewram::SUB_MODE_STEP] = 0;
    WriteLe<uint16_t>(ewram + Ewram::SUB_MODE_COUNTER, 0);
    return true;
}

bool QolSystem::TriggerQuickRetry(uint8_t* ewram, size_t ewramSize, bool preferBoss) {
    if (preferBoss && m_lastBossCheckpoint.valid) {
        if (ApplyRoomJumpCheckpoint(ewram, ewramSize, m_lastBossCheckpoint)) {
            ++m_bossRetries;
            PushNotification("Boss Quick Retry!", 120);
            return true;
        }
    }
    if (m_lastRoomCheckpoint.valid) {
        if (ApplyRoomJumpCheckpoint(ewram, ewramSize, m_lastRoomCheckpoint)) {
            ++m_deathRetries;
            PushNotification("Quick Retry: Room Checkpoint!", 120);
            return true;
        }
    }
    return false;
}

void QolSystem::RequestQuickRetry(bool preferBoss) {
    m_pendingManualRetryPreferBoss.store(preferBoss, std::memory_order_relaxed);
    m_pendingManualRetry.store(true, std::memory_order_release);
}

void QolSystem::RequestSaveAnywhere() {
    m_pendingManualSave.store(true, std::memory_order_release);
}

bool QolSystem::PerformSaveAnywhere(uint8_t* ewram, size_t ewramSize,
                                    const GuestSramAccess& sram,
                                    std::string* statusOut) {
    auto fail = [&](const char* reason) {
        m_lastSaveStatus = reason;
        if (statusOut) *statusOut = reason;
        return false;
    };

    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END || !sram.read8 || !sram.write8) {
        return fail("SRAM or EWRAM unavailable");
    }
    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    if (gameMode != static_cast<uint8_t>(TopGameMode::InGame) ||
        subMode != static_cast<uint8_t>(InGameSubMode::Playing)) {
        return fail("Only available during active gameplay");
    }
    const uint32_t stateFlags = ReadLe<uint32_t>(ewram + Ewram::STATE_FLAGS);
    if (stateFlags & (StateFlags::BOSS_FIGHT | StateFlags::ROOM_TRANSITION |
                      StateFlags::PLAYER_DEAD | StateFlags::ENDING_SEQUENCE)) {
        return fail("Cannot save during boss fight, death, or room transition");
    }
    if ((ewram[Ewram::BOSS_RUSH_FLAGS] & 0x03u) != 0u) {
        return fail("Cannot save during Boss Rush mode");
    }
    const int16_t hp = ReadLe<int16_t>(ewram + Ewram::CURRENT_HP);
    if (hp <= 0) {
        return fail("Cannot save while defeated");
    }
    const uint32_t roomDef = ReadLe<uint32_t>(ewram + Ewram::CURRENT_ROOM_DEF);
    if (roomDef < aria::symbols::ROM_BASE) {
        return fail("Invalid room definition");
    }

    // 1. Mirror SaveData_StorePlayerPosition (third_party/cvaos/src/engine/map_flags.c:575-600)
    //    and gameState.roomData = currentRoomDefinition (ewram.h:1150, bg_effects.c:1610).
    WriteLe<uint32_t>(ewram + Ewram::ROOM_DATA, roomDef);
    const int16_t px = static_cast<int16_t>(ReadLe<int32_t>(ewram + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X) >> 16);
    const int16_t py = static_cast<int16_t>(ReadLe<int32_t>(ewram + Ewram::ENTITY_ARRAY + EntityOffsets::POS_Y) >> 16);
    uint16_t camX = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x06);
    uint16_t camY = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x0A);

    // Check BG1 BgMapMetadata->heightCells < 2 adjustment (-0x30) safely if pointer is in EWRAM/ROM
    const uint32_t bg1MetaPtr = ReadLe<uint32_t>(ewram + Ewram::BG1_INFO);
    uint8_t heightCells = 2;
    if (bg1MetaPtr >= aria::symbols::EWRAM_BASE &&
        bg1MetaPtr - aria::symbols::EWRAM_BASE + 2 <= ewramSize) {
        heightCells = ewram[bg1MetaPtr - aria::symbols::EWRAM_BASE + 1];
    } else if (m_romData && bg1MetaPtr >= aria::symbols::ROM_BASE &&
               bg1MetaPtr - aria::symbols::ROM_BASE + 2 <= m_romSize) {
        heightCells = m_romData[bg1MetaPtr - aria::symbols::ROM_BASE + 1];
    }
    if (heightCells < 2) {
        camY = static_cast<uint16_t>(camY - 0x30u);
    }

    WriteLe<uint16_t>(ewram + Ewram::SAVED_CAMERA_X, camX);
    WriteLe<uint16_t>(ewram + Ewram::SAVED_CAMERA_Y, camY);
    WriteLe<int16_t>(ewram + Ewram::SAVED_PLAYER_X, (px != 0 || py != 0) ? px : static_cast<int16_t>(64));
    WriteLe<int16_t>(ewram + Ewram::SAVED_PLAYER_Y, (px != 0 || py != 0) ? py : static_cast<int16_t>(112));

    // 2. Mirror SaveData_UpdateSlotSummary (third_party/cvaos/src/engine/save_data.c:509-517)
    WriteLe<uint32_t>(ewram + Ewram::SAVE_GOLD, ReadLe<uint32_t>(ewram + Ewram::CURRENT_GOLD));
    ewram[Ewram::SAVE_LEVEL] = ewram[Ewram::CURRENT_LEVEL];
    ewram[Ewram::SAVE_CHARACTER] = ewram[Ewram::CURRENT_CHARACTER];
    ewram[Ewram::SAVE_UNUSED] = ewram[Ewram::CURRENT_CHARACTER + 1];
    const uint16_t mapTenths = static_cast<uint16_t>(
        std::clamp(AchievementSystem::ComputeMapCompletionTenths(ewram, ewramSize), 0, 1000));
    WriteLe<uint16_t>(ewram + Ewram::SAVE_MAP_TENTHS, mapTenths);

    // 3. Mirror SramCheckInitialized + SaveData_SaveSlotToSram (sram.c & save_data.c:525-545)
    static constexpr char kSramSig[16] = {'C','A','S','T','L','E','V','A','N','I','A','2','-','0','1','0'};
    bool sigValid = true;
    for (uint32_t i = 0; i < 16; ++i) {
        if (sram.read8(i) != static_cast<uint8_t>(kSramSig[i])) {
            sigValid = false;
            break;
        }
    }
    if (!sigValid) {
        for (uint32_t i = 0; i < 16; ++i) {
            sram.write8(i, static_cast<uint8_t>(kSramSig[i]));
        }
        sram.write8(0x10, 0);
    }

    const uint8_t slot = std::min<uint8_t>(ewram[Ewram::CURRENT_SAVE_SLOT], 5u);
    const uint32_t slotBase = 0x10u + static_cast<uint32_t>(slot) * 0x47Cu;

    // Lock slot bit
    const uint8_t lockedMask = static_cast<uint8_t>(sram.read8(0x10) | (1u << slot));
    sram.write8(0x10, lockedMask);

    // Block 1: playerStatus (0x190 bytes from EWRAM+0x1325C)
    for (uint32_t i = 0; i < 0x190u; ++i) {
        sram.write8(slotBase + i, ewram[Ewram::PLAYER_STATUS + i]);
    }
    // Block 2: SaveHeader (0x20 bytes from EWRAM+0x00094)
    for (uint32_t i = 0; i < 0x20u; ++i) {
        sram.write8(slotBase + 0x190u + i, ewram[Ewram::PLAYER_NAME + i]);
    }
    // Block 3: mapCells .. roomData (0x2CC bytes from EWRAM+0x000B4)
    for (uint32_t i = 0; i < 0x2CCu; ++i) {
        sram.write8(slotBase + 0x1B0u + i, ewram[Ewram::MAP_CELLS + i]);
    }

    // Unlock slot bit
    const uint8_t unlockedMask = static_cast<uint8_t>(sram.read8(0x10) & ~(1u << slot));
    sram.write8(0x10, unlockedMask);

    char msg[128];
    std::snprintf(msg, sizeof(msg), "Saved to SRAM File %u (Area %u, Room %u)",
                  static_cast<unsigned>(slot / 2u + 1u),
                  static_cast<unsigned>(ewram[Ewram::CURRENT_AREA]),
                  static_cast<unsigned>(ewram[Ewram::CURRENT_ROOM]));
    m_lastSaveStatus = msg;
    if (statusOut) *statusOut = msg;
    return true;
}

void QolSystem::ProcessCheckpointsAndRetry(uint8_t* ewram, size_t ewramSize,
                                           const GuestSramAccess* sram) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return;

    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    const uint32_t stateFlags = ReadLe<uint32_t>(ewram + Ewram::STATE_FLAGS);
    const bool inBossFight = (stateFlags & StateFlags::BOSS_FIGHT) != 0;

    // 1. Track room-entry & boss-entry checkpoints during active gameplay
    if (gameMode == static_cast<uint8_t>(TopGameMode::InGame) &&
        subMode == static_cast<uint8_t>(InGameSubMode::Playing)) {
        m_retryCooldownActive = false;

        const uint8_t area = ewram[Ewram::CURRENT_AREA];
        const uint8_t room = ewram[Ewram::CURRENT_ROOM];
        const bool roomChanged = (area != m_trackedArea || room != m_trackedRoom);

        if (roomChanged) {
            m_trackedArea = area;
            m_trackedRoom = room;
            CaptureCheckpoint(ewram, ewramSize, m_lastRoomCheckpoint);

            // Auto-Save on Room Change (native retail SRAM save!)
            if (m_config.autoSaveOnRoomChange && sram && sram->read8 && sram->write8) {
                std::string st;
                if (PerformSaveAnywhere(ewram, ewramSize, *sram, &st)) {
                    ++m_autoSaves;
                    PushNotification("Auto-Saved (" + std::to_string(area) + ":" + std::to_string(room) + ")", 90);
                }
            }
        }

        if (inBossFight && !m_wasInBossFight) {
            // Capture clean entry checkpoint right as the boss battle begins
            if (m_lastRoomCheckpoint.valid &&
                m_lastRoomCheckpoint.area == area && m_lastRoomCheckpoint.room == room) {
                m_lastBossCheckpoint = m_lastRoomCheckpoint;
            } else {
                CaptureCheckpoint(ewram, ewramSize, m_lastBossCheckpoint);
            }
        }
        m_wasInBossFight = inBossFight;

        // Handle manual "Save Anywhere Now" request (F5 / UI button)
        if (m_pendingManualSave.exchange(false, std::memory_order_acq_rel)) {
            if (m_config.allowSaveAnywhere && sram && sram->read8 && sram->write8) {
                std::string st;
                if (PerformSaveAnywhere(ewram, ewramSize, *sram, &st)) {
                    ++m_manualSaves;
                    PushNotification(st, 150);
                } else {
                    PushNotification("Save Blocked: " + st, 150);
                }
            }
        }

        // Handle manual "Retry Boss / Room Now" request
        if (m_pendingManualRetry.exchange(false, std::memory_order_acq_rel)) {
            TriggerQuickRetry(ewram, ewramSize, m_pendingManualRetryPreferBoss.load(std::memory_order_relaxed));
        }
        return;
    }

    // 2. Intercept Soma/Julius Death or Game Over for instant Boss / Death Quick Retry!
    const bool isDeathState =
        (gameMode == static_cast<uint8_t>(TopGameMode::InGame) &&
         subMode == static_cast<uint8_t>(InGameSubMode::Death)) ||
        (gameMode == static_cast<uint8_t>(TopGameMode::GameOver));

    // Never intercept the scripted Chaos defeat transition (STATE_CHAOS_FIGHT).
    const bool isScriptedChaos = (stateFlags & StateFlags::CHAOS_FIGHT) != 0;

    if (isDeathState && !isScriptedChaos && !m_retryCooldownActive) {
        if (m_config.bossQuickRetry && m_wasInBossFight && m_lastBossCheckpoint.valid) {
            if (TriggerQuickRetry(ewram, ewramSize, true)) {
                m_retryCooldownActive = true;
                m_wasInBossFight = false;
            }
        } else if (m_config.deathQuickRetry && m_lastRoomCheckpoint.valid) {
            if (TriggerQuickRetry(ewram, ewramSize, false)) {
                m_retryCooldownActive = true;
                m_wasInBossFight = false;
            }
        }
    }
}

void QolSystem::PushNotification(const std::string& msg, int durationFrames) {
    m_lastNotification = msg;
    m_notificationFramesRemaining = durationFrames;
}

QolTelemetry QolSystem::GetTelemetry() const {
    QolTelemetry t;
    t.hasRoomCheckpoint = m_lastRoomCheckpoint.valid;
    t.hasBossCheckpoint = m_lastBossCheckpoint.valid;
    t.lastRoomArea = m_lastRoomCheckpoint.area;
    t.lastRoomId = m_lastRoomCheckpoint.room;
    t.lastBossArea = m_lastBossCheckpoint.area;
    t.lastBossRoom = m_lastBossCheckpoint.room;
    t.deathRetries = m_deathRetries;
    t.bossRetries = m_bossRetries;
    t.manualSaves = m_manualSaves;
    t.autoSaves = m_autoSaves;
    t.introFramesSkipped = m_introFramesSkipped;
    t.cutscenesSkipped = m_cutscenesSkipped;
    t.seenCutscenesCount = m_seenCutscenePtrs.size();
    t.lastSaveStatus = m_lastSaveStatus;
    return t;
}

void QolSystem::ResetSessionTracking() {
    m_lastRoomCheckpoint = RetryCheckpoint{};
    m_lastBossCheckpoint = RetryCheckpoint{};
    m_trackedArea = 0xFF;
    m_trackedRoom = 0xFF;
    m_wasInBossFight = false;
    m_retryCooldownActive = false;
    m_pendingManualSave.store(false, std::memory_order_relaxed);
    m_pendingManualRetry.store(false, std::memory_order_relaxed);
    m_seenCutscenePtrs.clear();
    m_activeUnseenCutscenePtr = 0;
    m_lastSkippedCutscenePtr = 0;
    m_deathRetries = 0;
    m_bossRetries = 0;
    m_manualSaves = 0;
    m_autoSaves = 0;
    m_introFramesSkipped = 0;
    m_cutscenesSkipped = 0;
    m_lastSaveStatus.clear();
}

} // namespace aria::gameplay
