#include "gameplay/cheat_system.hpp"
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
} // namespace

CheatSystem& CheatSystem::Get() {
    static CheatSystem instance;
    return instance;
}

CheatSystem::CheatSystem() = default;

void CheatSystem::Initialize(const aria::config::CheatsConfig& config) {
    m_config = config;
}

void CheatSystem::SetEnemyTable(const uint8_t* table, size_t size) {
    if (!table || size == 0) {
        m_enemyTable.clear();
        return;
    }
    m_enemyTable.assign(table, table + size);
}

void CheatSystem::ApplyFrameCheats(uint8_t* ewram, size_t ewramSize, uint8_t* /*iwram*/, size_t /*iwramSize*/) {
    if (!ewram || ewramSize < 0x40000) {
        return;
    }

    // If Freeze Enemies was previously active and is now disabled, cleanly
    // release the game's Chronomage timeStopTimer immediately.
    if (!m_config.enableCheats || !m_config.freezeEnemies) {
        if (m_didFreezeEnemies) {
            WriteLe<int16_t>(ewram + Ewram::TIME_STOP_TIMER, 0);
            m_didFreezeEnemies = false;
        }
    }

    if (!m_config.enableCheats) {
        return;
    }

    // Offset relative to EWRAM_BASE (0x02000000)
    uint32_t playerBase = ADDR_PLAYER_ENTITY - symbols::EWRAM_BASE;
    if (playerBase + 0x38 > ewramSize) return;

    uint8_t* playerPtr = ewram + playerBase;

    // Plausibility gate: writes here land in PlayerStatus which the game flushes
    // straight to SRAM on save. Require sane maxHP/currentHP before modifying.
    auto plausible = [](uint16_t current, uint16_t max) {
        return max > 0 && max <= 9999 && current <= max;
    };

    const uint16_t maxHp = ReadLe<uint16_t>(playerPtr + PlayerOffsets::MAX_HP);
    const uint16_t curHp = ReadLe<uint16_t>(playerPtr + PlayerOffsets::HP);
    const bool playerBlockValid = plausible(curHp, maxHp);

    // Infinite HP
    if (m_config.infiniteHP && playerBlockValid) {
        WriteLe<uint16_t>(playerPtr + PlayerOffsets::HP, maxHp);
    }

    // Infinite MP
    if (m_config.infiniteMP) {
        const uint16_t maxMp = ReadLe<uint16_t>(playerPtr + PlayerOffsets::MAX_MP);
        const uint16_t curMp = ReadLe<uint16_t>(playerPtr + PlayerOffsets::MP);
        if (plausible(curMp, maxMp)) {
            WriteLe<uint16_t>(playerPtr + PlayerOffsets::MP, maxMp);
        }
    }

    // Invincibility: soulStateFlags bit 0x2000 makes Player_ApplyContactDamage
    // negate all contact damage (third_party/cvaos/src/player/player_core.c:388).
    if (m_config.invincibility && playerBlockValid) {
        uint32_t flags = ReadLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS);
        flags |= SoulStateFlags::INVINCIBLE_GUARD;
        WriteLe<uint32_t>(ewram + Ewram::SOUL_STATE_FLAGS, flags);
    }

    // One-Hit Kill: clamps active enemy HP to 1 so the next hit defeats them.
    // Verified against third_party/cvaos/include/structs/ewram.h:854-922 and
    // include/constants/entity_slots.h:18-19:
    //   - Room enemies/objects occupy entityData[0x1B..0x48] (never player/weapons/particles).
    //   - Entity HP is u16 at +0x34 (0x518 - 0x4E4), NOT +0x2E (which is enemy MP!).
    //   - Enemy IDs are 0..112 (0 = Bat .. 112 = Chaos).
    //   - Non-enemy room objects (doors, candles, platforms) reuse +0x34 for
    //     other fields (e.g. rotation angles), so when sEnemyData is loaded we
    //     verify the entity matches an enemy template or has an active hurtbox
    //     with HP bounded by sEnemyData[enemyId].hp.
    if (m_config.oneHitKill) {
        for (size_t i = EntitySlots::OBJECT_FIRST; i <= EntitySlots::OBJECT_LAST; ++i) {
            const uint32_t offset = Ewram::ENTITY_ARRAY + static_cast<uint32_t>(i * Ewram::ENTITY_SIZE);
            if (offset + Ewram::ENTITY_SIZE > ewramSize) break;
            uint8_t* entity = ewram + offset;

            const uint32_t updateFunc = ReadLe<uint32_t>(entity + EntityOffsets::UPDATE_FUNC);
            if (updateFunc == 0) continue;

            const uint8_t enemyId = entity[EntityOffsets::ENEMY_ID];
            if (enemyId >= RomTables::ENEMY_COUNT) continue;

            const uint8_t enemyFlags = entity[EntityOffsets::ENEMY_FLAGS];
            if (enemyFlags & 0x02) continue; // Already dying / drops already processed

            const uint16_t enemyHp = ReadLe<uint16_t>(entity + EntityOffsets::HP);
            if (enemyHp <= 1) continue;

            if (m_enemyTable.size() >= (static_cast<size_t>(enemyId) + 1) * RomTables::ENEMY_ENTRY_SIZE) {
                const uint8_t* tmpl = m_enemyTable.data() + static_cast<size_t>(enemyId) * RomTables::ENEMY_ENTRY_SIZE;
                const uint32_t tmplUpdate = ReadLe<uint32_t>(tmpl + 0x04);
                const uint16_t tmplHp = ReadLe<uint16_t>(tmpl + 0x0C);
                const uint8_t hitFlags = entity[EntityOffsets::HIT_FLAGS];
                const uint32_t onHurt = ReadLe<uint32_t>(entity + EntityOffsets::HIT_ON_HURT);
                const bool matchesTemplate = (tmplUpdate != 0 && updateFunc == tmplUpdate);
                const bool hurtboxActive = ((hitFlags & 0x01) != 0) && ((hitFlags & 0x04) == 0) && (onHurt != 0);
                if (!matchesTemplate && !(hurtboxActive && tmplHp > 0 && enemyHp <= tmplHp)) {
                    continue;
                }
            }

            WriteLe<uint16_t>(entity + EntityOffsets::HP, static_cast<uint16_t>(1));
        }
    }

    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    const bool inActivePlay = (gameMode == static_cast<uint8_t>(TopGameMode::InGame) &&
                               subMode == static_cast<uint8_t>(InGameSubMode::Playing));

    // Freeze Enemies: uses Aria of Sorrow's native Chronomage timeStopTimer
    // (ewram.h:1199, enemy_common.c:275/295) to freeze all enemies & projectiles
    // cleanly without corrupting entity update pointers.
    if (m_config.freezeEnemies && inActivePlay) {
        WriteLe<int16_t>(ewram + Ewram::TIME_STOP_TIMER, static_cast<int16_t>(60));
        m_didFreezeEnemies = true;
    }

    // Noclip (Free-Fly): glides player entity (slot 0) along held D-pad input
    // while zeroing velocity/gravity and clamping safely within room bounds.
    if (m_config.noclip && inActivePlay) {
        uint8_t* playerEnt = ewram + Ewram::ENTITY_ARRAY;
        const uint16_t held = ReadLe<uint16_t>(ewram + Ewram::INPUT_HELD);
        int32_t px = ReadLe<int32_t>(playerEnt + EntityOffsets::POS_X);
        int32_t py = ReadLe<int32_t>(playerEnt + EntityOffsets::POS_Y);
        constexpr int32_t kFlyStep = 3 << 16; // 3.0 pixels per frame
        if (held & 0x0010u) px += kFlyStep; // Right
        if (held & 0x0020u) px -= kFlyStep; // Left
        if (held & 0x0040u) py -= kFlyStep; // Up
        if (held & 0x0080u) py += kFlyStep; // Down

        uint16_t maxW = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x16);
        uint16_t maxH = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x18);
        if (maxW < 240) maxW = 240;
        if (maxH < 160) maxH = 160;
        const int32_t minX = 8 << 16;
        const int32_t minY = 16 << 16;
        const int32_t limX = static_cast<int32_t>(maxW - 8) << 16;
        const int32_t limY = static_cast<int32_t>(maxH - 8) << 16;
        px = std::clamp(px, minX, limX);
        py = std::clamp(py, minY, limY);

        WriteLe<int32_t>(playerEnt + EntityOffsets::POS_X, px);
        WriteLe<int32_t>(playerEnt + EntityOffsets::POS_Y, py);
        WriteLe<int32_t>(playerEnt + EntityOffsets::VEL_X, 0);
        WriteLe<int32_t>(playerEnt + EntityOffsets::VEL_Y, 0);
    }
}

} // namespace aria::gameplay
