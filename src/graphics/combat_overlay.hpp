#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace aria::graphics {

struct AttributeTag {
    uint16_t bit = 0;
    const char* shortCode = ""; // e.g. "FIR", "HLY", "ICE"
    uint32_t rgba = 0xFFFFFFFFu; // ABGR / ImU32-friendly RGBA packed (R low byte)
};

struct EnemyOverlayEntry {
    uint8_t entitySlot = 0;
    uint8_t enemyId = 0;
    uint16_t hp = 0;
    uint16_t maxHp = 0;
    int16_t screenX = 0;      // GBA 240x160 pixel coordinates
    int16_t screenY = 0;
    int16_t anchorTopY = 0;   // Top of body hitbox (or screenY - 16 fallback)
    uint16_t weaknessMask = 0; // sEnemyData[id]+0x1A & 0x01FF (2x / 1.25x Slash)
    uint16_t resistMask = 0;   // sEnemyData[id]+0x1C & 0x01FF (0.5x)
    bool hasSoulDrop = false;
    int soulOwnedCount = 0;   // 0..9
    std::string name;
};

enum class HitboxKind : uint8_t {
    PlayerHurt = 0,
    PlayerAttack = 1,
    EnemyHurt = 2,
    EnemyAttack = 3,
};

struct HitboxRect {
    HitboxKind kind = HitboxKind::EnemyHurt;
    int16_t left = 0;
    int16_t top = 0;
    int16_t right = 0;
    int16_t bottom = 0;
    uint8_t entitySlot = 0;
};

struct CombatOverlaySnapshot {
    bool valid = false;
    std::vector<EnemyOverlayEntry> enemies;
    std::vector<HitboxRect> hitboxes;
};

// Pure decomp-backed extractor for live Enemy HP bars, Elemental Weaknesses &
// Resistances (sEnemyData), and exact Hitboxes/Hurtboxes (gEntityBoxes,
// gPlayerAttackRect, gPlayerHurtRect). Kept free of ImGui so it lives in
// aria_core and is exhaustively unit-testable.
class CombatOverlay {
public:
    static CombatOverlay& Get();

    // Compute exact screen-space rectangle for a SpriteBox attached to an entity,
    // mirroring HitBox_SetHitRect2 (third_party/cvaos/src/engine/hitbox.c:121).
    // Returns false for degenerate boxes (width <= 1 || height <= 1).
    static bool ComputeEntityBoxRect(int16_t posX, int16_t posY,
                                     bool flipX, bool flipY,
                                     int8_t boxX, int8_t boxY,
                                     uint8_t boxW, uint8_t boxH,
                                     int16_t& outLeft, int16_t& outTop,
                                     int16_t& outRight, int16_t& outBottom);

    // Decode bitmask (bits 0..8) into compact elemental/status badge descriptors.
    static std::vector<AttributeTag> FormatAttributeTags(uint16_t attrMask);

    // Extract live enemies and/or hitboxes from guest EWRAM + IWRAM + ROM.
    static bool ExtractSnapshot(const uint8_t* ewram, size_t ewramSize,
                                const uint8_t* iwram, size_t iwramSize,
                                const uint8_t* rom, size_t romSize,
                                bool wantEnemies, bool wantHitboxes,
                                CombatOverlaySnapshot& outSnapshot);

    // Guest-thread publisher & render-thread consumer
    void UpdateFromGuest(const uint8_t* ewram, size_t ewramSize,
                         const uint8_t* iwram, size_t iwramSize,
                         const uint8_t* rom, size_t romSize,
                         bool wantEnemies, bool wantHitboxes);

    CombatOverlaySnapshot GetSnapshot() const;
    void Clear();

private:
    CombatOverlay() = default;

    mutable std::mutex m_mutex;
    CombatOverlaySnapshot m_snapshot;
};

} // namespace aria::graphics
