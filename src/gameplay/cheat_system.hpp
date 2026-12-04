#pragma once

#include <cstdint>
#include <vector>
#include <string>
#include "config/config_system.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace aria::gameplay {

class CheatSystem {
public:
    static CheatSystem& Get();

    void Initialize(const aria::config::CheatsConfig& config);
    void SetConfig(const aria::config::CheatsConfig& config) { m_config = config; }
    const aria::config::CheatsConfig& GetConfig() const { return m_config; }

    // Applied every game frame boundary on EWRAM/IWRAM pointers
    void ApplyFrameCheats(uint8_t* ewram, size_t ewramSize, uint8_t* iwram, size_t iwramSize);

    // Optional ROM sEnemyData table (113 entries * 36 bytes at 0x0E9644) used to
    // distinguish active enemies from non-enemy room objects (doors, candles,
    // platforms) sharing entityData[0x1B..0x48].
    void SetEnemyTable(const uint8_t* table, size_t size);

    // Individual Cheat Toggles
    void ToggleInfiniteHP(bool enable)     { m_config.infiniteHP = enable; }
    void ToggleInfiniteMP(bool enable)     { m_config.infiniteMP = enable; }
    void ToggleInfiniteHearts(bool enable) { m_config.infiniteHearts = enable; }
    void ToggleInvincibility(bool enable)  { m_config.invincibility = enable; }
    void ToggleOneHitKill(bool enable)     { m_config.oneHitKill = enable; }
    void SetExpMultiplier(float mult)      { m_config.expMultiplier = mult; }
    void ToggleGuaranteedSouls(bool enable){ m_config.guaranteedSouls = enable; }
    void ToggleFreezeEnemies(bool enable)  { m_config.freezeEnemies = enable; }
    void ToggleNoclip(bool enable)         { m_config.noclip = enable; }

    // One-shot progression grants (all souls / all equipment / full map) are
    // not here: they live in gameplay/grant_system.hpp. A cheat in this class
    // re-pins a value every frame; a grant is a single event, and the two
    // can't share a "still on?" flag without becoming ambiguous.

private:
    CheatSystem();
    ~CheatSystem() = default;

    aria::config::CheatsConfig m_config;
    std::vector<uint8_t> m_enemyTable;
    bool m_didFreezeEnemies = false;
};

} // namespace aria::gameplay
