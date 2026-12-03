#include "graphics/combat_overlay.hpp"

#include <algorithm>
#include <cstring>

#include "gameplay/qol_system.hpp"
#include "graphics/hd_dialogue_parser.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace aria::graphics {
namespace {

using namespace aria::symbols::cvaos_us;

uint16_t ReadU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

int16_t ReadS16(const uint8_t* p) {
    int16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

constexpr uint32_t PackAbgr(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

// Verified from enemy_common.c:811-864 + sWeaponInfo + BestiaryMenu_DrawEntry
constexpr AttributeTag kAttributeTable[9] = {
    {EnemyAttrBits::SLASH,     "SLH", PackAbgr(225, 230, 240)},
    {EnemyAttrBits::FIRE,      "FIR", PackAbgr(255, 110,  65)},
    {EnemyAttrBits::ICE,       "ICE", PackAbgr(110, 210, 255)},
    {EnemyAttrBits::LIGHTNING, "LIT", PackAbgr(255, 230,  75)},
    {EnemyAttrBits::DARK,      "DRK", PackAbgr(185, 115, 255)},
    {EnemyAttrBits::HOLY,      "HLY", PackAbgr(255, 245, 185)},
    {EnemyAttrBits::POISON,    "PSN", PackAbgr(120, 230, 110)},
    {EnemyAttrBits::CURSE,     "CRS", PackAbgr(220,  95, 175)},
    {EnemyAttrBits::STONE,     "STN", PackAbgr(180, 170, 150)},
};

bool IsValidRect(int16_t left, int16_t top, int16_t right, int16_t bottom) {
    if (right <= left || bottom <= top) return false;
    // Reject off-screen / garbage rects outside generous viewport bounds
    if (right < -32 || left > 272 || bottom < -32 || top > 192) return false;
    return true;
}

} // namespace

CombatOverlay& CombatOverlay::Get() {
    static CombatOverlay instance;
    return instance;
}

bool CombatOverlay::ComputeEntityBoxRect(int16_t posX, int16_t posY,
                                         bool flipX, bool flipY,
                                         int8_t boxX, int8_t boxY,
                                         uint8_t boxW, uint8_t boxH,
                                         int16_t& outLeft, int16_t& outTop,
                                         int16_t& outRight, int16_t& outBottom) {
    // hitbox.c:171-174 & 230-233: width <= 1 or height <= 1 means inactive box.
    if (boxW <= 1 || boxH <= 1) return false;

    int32_t left = 0, right = 0, top = 0, bottom = 0;
    if (!flipX) {
        left = static_cast<int32_t>(posX) + static_cast<int32_t>(boxX);
        right = left - 1 + static_cast<int32_t>(boxW);
    } else {
        right = static_cast<int32_t>(posX) - static_cast<int32_t>(boxX);
        left = right + 1 - static_cast<int32_t>(boxW);
    }

    if (!flipY) {
        top = static_cast<int32_t>(posY) + static_cast<int32_t>(boxY);
        bottom = top - 1 + static_cast<int32_t>(boxH);
    } else {
        bottom = static_cast<int32_t>(posY) - static_cast<int32_t>(boxY);
        top = bottom + 1 - static_cast<int32_t>(boxH);
    }

    outLeft = static_cast<int16_t>(left);
    outTop = static_cast<int16_t>(top);
    outRight = static_cast<int16_t>(right);
    outBottom = static_cast<int16_t>(bottom);
    return true;
}

std::vector<AttributeTag> CombatOverlay::FormatAttributeTags(uint16_t attrMask) {
    std::vector<AttributeTag> tags;
    const uint16_t masked = attrMask & EnemyAttrBits::DISPLAY_MASK;
    if (masked == 0) return tags;
    for (const auto& entry : kAttributeTable) {
        if (masked & entry.bit) {
            tags.push_back(entry);
        }
    }
    return tags;
}

bool CombatOverlay::ExtractSnapshot(const uint8_t* ewram, size_t ewramSize,
                                    const uint8_t* iwram, size_t iwramSize,
                                    const uint8_t* rom, size_t romSize,
                                    bool wantEnemies, bool wantHitboxes,
                                    CombatOverlaySnapshot& outSnapshot) {
    outSnapshot = CombatOverlaySnapshot{};
    if (!ewram || ewramSize < Ewram::ENTITY_ARRAY + Ewram::ENTITY_COUNT * Ewram::ENTITY_SIZE) {
        return false;
    }

    // Only show combat overlays during active gameplay (not title/menus/cutscenes/transitions)
    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    const uint32_t stateFlags = ReadU32(ewram + Ewram::STATE_FLAGS);
    if (gameMode != static_cast<uint8_t>(TopGameMode::InGame) ||
        subMode != static_cast<uint8_t>(InGameSubMode::Playing)) {
        return false;
    }
    constexpr uint32_t kSuppressMask =
        StateFlags::EVENT_RUNNING | StateFlags::HUD_HIDDEN |
        StateFlags::ROOM_TRANSITION | StateFlags::ENDING_SEQUENCE;
    if (stateFlags & kSuppressMask) {
        return false;
    }

    const bool hasIwramBoxes = iwram &&
        (iwramSize >= Iwram::ENTITY_BOXES + Iwram::ENTITY_BOX_COUNT * Iwram::ENTITY_BOX_SIZE);
    const bool hasRomEnemyTable = rom &&
        (romSize >= RomTables::ENEMY_DATA + RomTables::ENEMY_COUNT * RomTables::ENEMY_ENTRY_SIZE);
    const uint32_t language = ReadU32(ewram + Ewram::LANGUAGE);

    outSnapshot.valid = true;

    // 1. Live Enemies (slots 0x1B..0x48, verified against RoomEntity_Spawn & sEnemyData)
    if (wantEnemies) {
        auto& qol = aria::gameplay::QolSystem::Get();
        for (size_t slot = EntitySlots::OBJECT_FIRST; slot <= EntitySlots::OBJECT_LAST; ++slot) {
            const uint8_t* ent = ewram + Ewram::ENTITY_ARRAY + slot * Ewram::ENTITY_SIZE;
            const uint32_t updateFunc = ReadU32(ent + EntityOffsets::UPDATE_FUNC);
            if (updateFunc == 0) continue;

            const uint8_t render0 = ent[EntityOffsets::RENDER_FLAGS_0];
            const uint8_t render1 = ent[EntityOffsets::RENDER_FLAGS_1];
            const bool hidden = (render0 & (1u << 5)) != 0;
            const bool deleteReq = (render1 & (1u << 3)) != 0;
            if (hidden || deleteReq) continue;

            const uint8_t enemyId = ent[EntityOffsets::ENEMY_ID];
            if (enemyId >= RomTables::ENEMY_COUNT) continue;

            const uint16_t hp = ReadU16(ent + EntityOffsets::HP);
            if (hp == 0) continue;

            const uint8_t hitFlags = ent[EntityOffsets::HIT_FLAGS];
            const uint32_t onHurt = ReadU32(ent + EntityOffsets::HIT_ON_HURT);
            const bool canBeHurt = (hitFlags & HitFlags::ACTIVE) &&
                                   !(hitFlags & HitFlags::NO_DAMAGE) &&
                                   (onHurt != 0);

            uint16_t maxHp = hp;
            uint16_t weakMask = 0;
            uint16_t resistMask = 0;
            bool hasSoul = false;
            bool templateMatched = false;

            if (hasRomEnemyTable) {
                const uint8_t* tpl = rom + RomTables::ENEMY_DATA +
                    static_cast<size_t>(enemyId) * RomTables::ENEMY_ENTRY_SIZE;
                const uint32_t tplUpdate = ReadU32(tpl + EnemyTemplateOffsets::UPDATE_FUNC);
                const uint16_t tplHp = ReadU16(tpl + EnemyTemplateOffsets::HP);
                templateMatched = (tplUpdate != 0 && tplUpdate == updateFunc);
                // Require either exact sEnemyData updateFunc match OR active hurtbox
                // with plausible template HP (filters doors/torches/platforms cleanly).
                if (!templateMatched && (!canBeHurt || tplHp == 0 || hp > tplHp * 2)) {
                    continue;
                }
                if (tplHp > 0) maxHp = std::max(tplHp, hp);
                weakMask = ReadU16(tpl + EnemyTemplateOffsets::WEAKNESS) & EnemyAttrBits::DISPLAY_MASK;
                resistMask = ReadU16(tpl + EnemyTemplateOffsets::RESIST) & EnemyAttrBits::DISPLAY_MASK;
                hasSoul = (tpl[EnemyTemplateOffsets::SOUL_RATE] != 0) &&
                          (tpl[EnemyTemplateOffsets::SOUL_INDEX] != 0);
            } else if (!canBeHurt) {
                continue;
            }

            const int16_t posX = ReadS16(ent + EntityOffsets::POS_X_INT);
            const int16_t posY = ReadS16(ent + EntityOffsets::POS_Y_INT);
            if (posX < -16 || posX > 256 || posY < -16 || posY > 176) continue;

            int16_t anchorTop = static_cast<int16_t>(posY - 16);
            if (hasIwramBoxes && (hitFlags & HitFlags::ACTIVE)) {
                const uint8_t boxSlot = ent[EntityOffsets::HIT_BOX_SLOT];
                if (boxSlot < Iwram::ENTITY_BOX_COUNT) {
                    const uint8_t* boxBytes = iwram + Iwram::ENTITY_BOXES +
                        static_cast<size_t>(boxSlot) * Iwram::ENTITY_BOX_SIZE + 4; // body box
                    const bool flipX = (render0 & (1u << 6)) != 0;
                    const bool flipY = (render0 & (1u << 7)) != 0;
                    int16_t l = 0, t = 0, r = 0, b = 0;
                    if (ComputeEntityBoxRect(posX, posY, flipX, flipY,
                                             static_cast<int8_t>(boxBytes[0]),
                                             static_cast<int8_t>(boxBytes[1]),
                                             boxBytes[2], boxBytes[3],
                                             l, t, r, b)) {
                        anchorTop = t;
                    }
                }
            }

            EnemyOverlayEntry entry;
            entry.entitySlot = static_cast<uint8_t>(slot);
            entry.enemyId = enemyId;
            entry.hp = hp;
            entry.maxHp = maxHp;
            entry.screenX = posX;
            entry.screenY = posY;
            entry.anchorTopY = anchorTop;
            entry.weaknessMask = weakMask;
            entry.resistMask = resistMask;
            entry.hasSoulDrop = hasSoul;
            if (hasSoul && ewramSize >= 0x13398) {
                entry.soulOwnedCount = qol.GetEnemySoulCount(ewram, ewramSize, enemyId);
            }
            if (rom && romSize >= RomTables::ENEMY_NAME_TEXT_IDS + RomTables::ENEMY_COUNT * 2) {
                const uint16_t textId = ReadU16(rom + RomTables::ENEMY_NAME_TEXT_IDS +
                                                static_cast<size_t>(enemyId) * 2);
                entry.name = HdDialogueParser::DecodeLocalizedLabel(rom, romSize, textId, language);
            }
            outSnapshot.enemies.push_back(std::move(entry));
        }
    }

    // 2. Real-Time Hitboxes & Hurtboxes (IWRAM gPlayerAttackRect, gPlayerHurtRect, gEntityBoxes)
    if (wantHitboxes && hasIwramBoxes) {
        // Player Hurtbox (gPlayerHurtRect at 0x03001A50)
        {
            const uint8_t* pHurt = iwram + Iwram::PLAYER_HURT_RECT;
            const int16_t l = ReadS16(pHurt + 0);
            const int16_t t = ReadS16(pHurt + 2);
            const int16_t r = ReadS16(pHurt + 4);
            const int16_t b = ReadS16(pHurt + 6);
            if (IsValidRect(l, t, r, b)) {
                outSnapshot.hitboxes.push_back({HitboxKind::PlayerHurt, l, t, r, b, 0});
            }
        }
        // Player Attackbox (gPlayerAttackRect at 0x03001A48)
        {
            const uint8_t* pAtk = iwram + Iwram::PLAYER_ATTACK_RECT;
            const int16_t l = ReadS16(pAtk + 0);
            const int16_t t = ReadS16(pAtk + 2);
            const int16_t r = ReadS16(pAtk + 4);
            const int16_t b = ReadS16(pAtk + 6);
            if (IsValidRect(l, t, r, b)) {
                outSnapshot.hitboxes.push_back({HitboxKind::PlayerAttack, l, t, r, b, 0});
            }
        }

        // All active entity hitboxes (slots 0x02..0xCF: weapons, souls, enemies, projectiles)
        for (size_t slot = EntitySlots::WEAPON_FIRST; slot < Iwram::ENTITY_BOX_COUNT; ++slot) {
            const uint8_t* ent = ewram + Ewram::ENTITY_ARRAY + slot * Ewram::ENTITY_SIZE;
            if (ReadU32(ent + EntityOffsets::UPDATE_FUNC) == 0) continue;

            const uint8_t render0 = ent[EntityOffsets::RENDER_FLAGS_0];
            const uint8_t render1 = ent[EntityOffsets::RENDER_FLAGS_1];
            if (render1 & (1u << 3)) continue; // deleteRequested

            const uint8_t hitFlags = ent[EntityOffsets::HIT_FLAGS];
            if (!(hitFlags & HitFlags::ACTIVE)) continue;

            const uint8_t boxSlot = ent[EntityOffsets::HIT_BOX_SLOT];
            if (boxSlot >= Iwram::ENTITY_BOX_COUNT) continue;

            const int16_t posX = ReadS16(ent + EntityOffsets::POS_X_INT);
            const int16_t posY = ReadS16(ent + EntityOffsets::POS_Y_INT);
            const bool flipX = (render0 & (1u << 6)) != 0;
            const bool flipY = (render0 & (1u << 7)) != 0;
            const uint8_t noContact = ent[EntityOffsets::HIT_NO_CONTACT];

            const uint8_t* boxes = iwram + Iwram::ENTITY_BOXES +
                static_cast<size_t>(boxSlot) * Iwram::ENTITY_BOX_SIZE;

            const bool isPlayerWeaponSlot =
                (slot >= EntitySlots::WEAPON_FIRST && slot <= EntitySlots::WEAPON_LAST);

            // Attack box (+0..+3)
            if (!(hitFlags & HitFlags::NO_ATTACK)) {
                int16_t l = 0, t = 0, r = 0, b = 0;
                if (ComputeEntityBoxRect(posX, posY, flipX, flipY,
                                         static_cast<int8_t>(boxes[0]),
                                         static_cast<int8_t>(boxes[1]),
                                         boxes[2], boxes[3],
                                         l, t, r, b) &&
                    IsValidRect(l, t, r, b)) {
                    outSnapshot.hitboxes.push_back({
                        isPlayerWeaponSlot ? HitboxKind::PlayerAttack : HitboxKind::EnemyAttack,
                        l, t, r, b, static_cast<uint8_t>(slot)
                    });
                }
            }

            // Body box (+4..+7)
            {
                int16_t l = 0, t = 0, r = 0, b = 0;
                if (ComputeEntityBoxRect(posX, posY, flipX, flipY,
                                         static_cast<int8_t>(boxes[4]),
                                         static_cast<int8_t>(boxes[5]),
                                         boxes[6], boxes[7],
                                         l, t, r, b) &&
                    IsValidRect(l, t, r, b)) {
                    if (isPlayerWeaponSlot) {
                        if (!(hitFlags & HitFlags::NO_ATTACK)) {
                            outSnapshot.hitboxes.push_back({
                                HitboxKind::PlayerAttack, l, t, r, b, static_cast<uint8_t>(slot)
                            });
                        }
                    } else {
                        if (!(hitFlags & HitFlags::NO_DAMAGE)) {
                            outSnapshot.hitboxes.push_back({
                                HitboxKind::EnemyHurt, l, t, r, b, static_cast<uint8_t>(slot)
                            });
                        }
                        // Contact-damage body box (Hit_EnableWithContact sets noContactDamage = 0)
                        if (noContact == 0 && !(hitFlags & HitFlags::NO_ATTACK)) {
                            outSnapshot.hitboxes.push_back({
                                HitboxKind::EnemyAttack, l, t, r, b, static_cast<uint8_t>(slot)
                            });
                        }
                    }
                }
            }
        }
    }

    return true;
}

void CombatOverlay::UpdateFromGuest(const uint8_t* ewram, size_t ewramSize,
                                    const uint8_t* iwram, size_t iwramSize,
                                    const uint8_t* rom, size_t romSize,
                                    bool wantEnemies, bool wantHitboxes) {
    CombatOverlaySnapshot snap;
    if (wantEnemies || wantHitboxes) {
        ExtractSnapshot(ewram, ewramSize, iwram, iwramSize, rom, romSize,
                        wantEnemies, wantHitboxes, snap);
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_snapshot = std::move(snap);
}

CombatOverlaySnapshot CombatOverlay::GetSnapshot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_snapshot;
}

void CombatOverlay::Clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_snapshot = CombatOverlaySnapshot{};
}

} // namespace aria::graphics
