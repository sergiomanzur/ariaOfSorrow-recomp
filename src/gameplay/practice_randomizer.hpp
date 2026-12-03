#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "config/config_system.hpp"

namespace aria::gameplay {

struct WarpPreset {
    const char* name = "";
    const char* category = ""; // "Area" or "Boss"
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    uint16_t cameraX = 0;
    uint16_t cameraY = 0;
    int16_t playerX = 80;
    int16_t playerY = 120;
    uint16_t resetBossFlagBit = 0; // Optional BOSS_DEFEATED_* mask to clear for boss practice
};

enum class DebugMenuKind : uint8_t {
    MasterDebugMenu = 0, // GAME_MODE_DEBUG (14)
    StageSelectExit = 1, // GAME_MODE_DEBUG_EXIT (16)
    TestMenu1967    = 2, // GAME_MODE_DEBUG_TEST_MENU (17) "1967"
    DebugRoom2229   = 3, // GAME_MODE_DEBUG_ROOM (18)      "2229"
    NestedMenu2739  = 4, // GAME_MODE_DEBUG_NESTED_MENU (19) "2739"
    EventMenu4531   = 5, // GAME_MODE_DEBUG_EVENT_MENU (20) "4531"
};

struct PracticeStatus {
    bool practiceEnabled = false;
    bool debugMenusEnabled = false;
    bool randomizerEnabled = false;
    uint32_t randomizerSeed = 0;
    uint64_t warpsExecuted = 0;
    uint64_t debugMenusLaunched = 0;
    uint64_t enemiesRandomized = 0;
    uint64_t soulsRandomized = 0;
    uint64_t itemsRandomized = 0;
    std::string lastAction;
};

// Optional callback invoked when launching a text-based Konami debug menu so
// the host can upload sDebugPalette + sDebugFontTiles into PALRAM/VRAM.
using DebugGfxInitCallback = std::function<void(DebugMenuKind)>;

class PracticeRandomizer {
public:
    static PracticeRandomizer& Get();

    void SetPracticeConfig(const config::PracticeConfig& cfg);
    void SetRandomizerConfig(const config::RandomizerConfig& cfg);
    const config::PracticeConfig& GetPracticeConfig() const { return m_practiceCfg; }
    const config::RandomizerConfig& GetRandomizerConfig() const { return m_randoCfg; }

    // Curated verified castle areas & boss arenas (derived from sAreaRoomTables
    // and sDebugExitOptions in LoadsOfBytes/cvaos-decomp).
    static const WarpPreset* GetWarpPresets(size_t& outCount);
    static const WarpPreset* GetWarpPreset(size_t index);

    // Resolve a RoomDefinition* GBA ROM pointer from ROM sAreaRoomTables[area][room].
    static uint32_t ResolveRoomDefPointer(const uint8_t* rom, size_t romSize,
                                          uint8_t areaId, uint8_t roomId);

    // Queue a room warp (applied atomically on next guest frame boundary).
    bool RequestPresetWarp(size_t presetIndex, bool resetBossFlag = true);
    bool RequestCustomWarp(uint8_t areaId, uint8_t roomId,
                           uint16_t camX = 0, uint16_t camY = 0,
                           int16_t playerX = 80, int16_t playerY = 120,
                           uint16_t clearBossFlag = 0);

    // Queue launching one of the hidden Konami developer debug menus.
    bool RequestDebugMenu(DebugMenuKind kind);

    // Apply queued warp or debug menu transition safely on a guest frame boundary.
    // Returns true if a transition was applied this frame.
    bool ApplyPending(uint8_t* ewram, size_t ewramSize,
                      const uint8_t* rom, size_t romSize,
                      const DebugGfxInitCallback& debugGfxInit = nullptr);

    // Seeded in-process Randomizer helpers (pure deterministic, zero ROM patching).
    uint8_t PickRandomizedEnemy(uint8_t areaId, uint8_t roomId,
                                uint8_t spawnIndex, uint8_t originalEnemyId) const;
    std::pair<uint8_t, uint8_t> PermuteSoulDrop(uint8_t soulType, uint8_t soulId) const;
    uint16_t PermuteGlobalItemDrop(uint16_t globalItemId) const;
    std::pair<uint8_t, uint16_t> PickRandomizedRoomPickup(
        uint8_t areaId, uint8_t roomId, uint8_t spawnIndex,
        uint8_t originalType, uint16_t originalId) const;

    static bool IsSafeRegularEnemy(uint8_t enemyId, bool safeLogic = true);
    static bool IsProtectedKeySoul(uint8_t soulType, uint8_t soulId);

    // Guest function entry hooks (called from AriaFunctionEntryHook).
    // Strictly no-ops when randomizer.enableRandomizer == false.
    void OnRoomEntitySpawn(uint32_t* regs, uint8_t* ewram, size_t ewramSize,
                           const uint8_t* rom, size_t romSize);
    void OnSoulPickupCreate(uint32_t* regs);
    void OnPickupCreateItem(uint32_t* regs);

    PracticeStatus GetStatus() const;
    void Reset();

private:
    PracticeRandomizer();

    struct PendingWarp {
        bool active = false;
        uint8_t areaId = 0;
        uint8_t roomId = 0;
        uint16_t camX = 0;
        uint16_t camY = 0;
        int16_t playerX = 80;
        int16_t playerY = 120;
        uint16_t clearBossFlag = 0;
        std::string label;
    };

    struct PendingDebugMenu {
        bool active = false;
        DebugMenuKind kind = DebugMenuKind::MasterDebugMenu;
    };

    void RebuildPermutations();
    static uint64_t SplitMix64(uint64_t x);

    config::PracticeConfig m_practiceCfg;
    config::RandomizerConfig m_randoCfg;

    mutable std::mutex m_mutex;
    PendingWarp m_pendingWarp;
    PendingDebugMenu m_pendingDebug;

    // Precomputed bijective tables rebuilt whenever seed or safeLogic changes.
    // Key = (soulType << 8) | soulId -> mapped (soulType, soulId).
    std::vector<std::pair<uint8_t, uint8_t>> m_soulPool;
    std::vector<std::pair<uint8_t, uint8_t>> m_soulPermuted;
    std::vector<uint16_t> m_itemPermuted; // 1-based global item IDs 1..136

    uint64_t m_warpsExecuted = 0;
    uint64_t m_debugMenusLaunched = 0;
    uint64_t m_enemiesRandomized = 0;
    uint64_t m_soulsRandomized = 0;
    uint64_t m_itemsRandomized = 0;
    std::string m_lastAction;
};

} // namespace aria::gameplay
