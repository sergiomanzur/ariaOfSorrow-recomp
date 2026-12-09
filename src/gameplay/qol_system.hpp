#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "config/config_system.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace aria::gameplay {

// Memory layout constants verified directly against LoadsOfBytes/cvaos-decomp
// (third_party/cvaos/include/structs/ewram.h & asm/data/data_*.s)
namespace qol_offsets {
    using namespace aria::symbols::cvaos_us;

    constexpr uint32_t kEquippedWeapon      = Ewram::EQUIPPED_WEAPON;       // 0x13268
    constexpr uint32_t kEquippedRedSoul     = Ewram::EQUIPPED_RED_SOUL;     // 0x13269
    constexpr uint32_t kEquippedBlueSoul    = Ewram::EQUIPPED_BLUE_SOUL;    // 0x1326A
    constexpr uint32_t kEquippedYellowSoul  = Ewram::EQUIPPED_YELLOW_SOUL;  // 0x1326B
    constexpr uint32_t kEquippedArmor       = Ewram::EQUIPPED_ARMOR;        // 0x1326C
    constexpr uint32_t kEquippedAccessory   = Ewram::EQUIPPED_ACCESSORY;    // 0x1326D

    constexpr uint32_t kRedSoulInventory    = 0x1331C;
    constexpr uint32_t kBlueSoulInventory   = 0x13354;
    constexpr uint32_t kYellowSoulInventory = 0x1336E;
    constexpr uint32_t kAbilitySoulInventory= 0x13392;

    constexpr uint32_t kPlayerStatsBase     = Ewram::CURRENT_ATK;           // 0x131EE
    constexpr uint32_t kPlayerLuckStat      = Ewram::CURRENT_LUCK;          // 0x131F8 (currentStats[3])

    // struct GameState (ewram.h:1099-1203)
    constexpr uint32_t kGameState           = Ewram::GAME_STATE;            // 0x00060
    constexpr uint32_t kSubMode             = Ewram::SUB_MODE;              // 0x00064
    constexpr uint32_t kSubModeStep         = Ewram::SUB_MODE_STEP;         // 0x00065
    constexpr uint32_t kSubModeCounter      = Ewram::SUB_MODE_COUNTER;      // 0x00066
    constexpr uint32_t kRoomMapPos          = Ewram::ROOM_MAP_POS;          // 0x0008C
    constexpr uint32_t kMapGrid             = Ewram::MAP_CELLS;             // 0x000B4
    constexpr uint32_t kTextCharTimer       = Ewram::TEXT_CHAR_TIMER;       // 0x00415
    constexpr uint32_t kTextCharDelay       = Ewram::TEXT_CHAR_DELAY;       // 0x00416
    constexpr uint32_t kStateFlags          = Ewram::STATE_FLAGS;           // 0x0042C
    constexpr uint32_t kLanguage            = Ewram::LANGUAGE;              // 0x004D0

    // BG1 camera scroll (ewram.h:978-988, 1652): bgInfo[1] at 0x0A094
    constexpr uint32_t kBg1CameraXPos       = Ewram::BG1_INFO + 0x04;       // 0x0A098 (16.16)
    constexpr uint32_t kBg1CameraYPos       = Ewram::BG1_INFO + 0x08;       // 0x0A09C (16.16)

    // ROM Enemy Table: 0x080E9644 -> file offset 0x0E9644 (113 entries, 36 bytes each)
    constexpr uint32_t kEnemyTableFileOffset = RomTables::ENEMY_DATA;
    constexpr size_t   kEnemyEntrySize       = RomTables::ENEMY_ENTRY_SIZE;
    constexpr size_t   kEnemyCount           = RomTables::ENEMY_COUNT;
} // namespace qol_offsets

struct LoadoutPreset {
    uint8_t weapon = 0xFF;
    uint8_t redSoul = 0;
    uint8_t blueSoul = 0;
    uint8_t yellowSoul = 0;
    uint8_t armor = 0xFF;
    uint8_t accessory = 0xFF;
    bool initialized = false;
};

struct MiniMapCell {
    int x = 0;
    int y = 0;
    bool visited = false;
    bool revealed = false;
    bool isSaveRoom = false;
    bool isWarpRoom = false;
};

struct GuestSramAccess {
    std::function<uint8_t(uint32_t sramOff)> read8;
    std::function<void(uint32_t sramOff, uint8_t value)> write8;
};

struct RetryCheckpoint {
    bool valid = false;
    uint8_t area = 0;
    uint8_t room = 0;
    uint32_t roomDefAddr = 0;
    uint16_t camX = 0;
    uint16_t camY = 0;
    int16_t playerX = 0;
    int16_t playerY = 0;
};

struct QolTelemetry {
    bool hasRoomCheckpoint = false;
    bool hasBossCheckpoint = false;
    uint8_t lastRoomArea = 0;
    uint8_t lastRoomId = 0;
    uint8_t lastBossArea = 0;
    uint8_t lastBossRoom = 0;
    uint64_t deathRetries = 0;
    uint64_t bossRetries = 0;
    uint64_t manualSaves = 0;
    uint64_t autoSaves = 0;
    uint64_t introFramesSkipped = 0;
    uint64_t cutscenesSkipped = 0;
    size_t seenCutscenesCount = 0;
    std::string lastSaveStatus;
};

class QolSystem {
public:
    static QolSystem& Get();

    void Initialize(const aria::config::GameplayConfig& config);
    void SetConfig(const aria::config::GameplayConfig& config) { m_config = config; }
    const aria::config::GameplayConfig& GetConfig() const { return m_config; }

    // Provide a read-only view of the validated USA ROM for decoding localized
    // enemy names (sEnemyNameTextIds + sTextEntries), room flags (sMapCellRoomInfo),
    // and equipment stat bonuses (sWeaponInfo + sArmorInfo).
    void SetRomData(const uint8_t* romData, size_t romSize);

    // Applied every game frame at VBlank. Optional bldY points to guest
    // gDisplayRegisters.bldY (IWRAM 0x03002CAC) for fast room fade transitions;
    // optional sram enables native SRAM Save Anywhere & Auto-Save on Room Change.
    void Update(uint8_t* ewram, size_t ewramSize,
                uint16_t* displayBldY = nullptr,
                const GuestSramAccess* sram = nullptr);

    // =========================================================================
    // 1. Quick Soul / Weapon Loadout Presets ("Dawn of Sorrow" Fix)
    // =========================================================================
    void CycleLoadout(uint8_t* ewram, size_t ewramSize, int direction = 1);
    bool SaveLoadoutSlot(uint8_t* ewram, size_t ewramSize, int slotIndex);
    bool EquipLoadoutSlot(uint8_t* ewram, size_t ewramSize, int slotIndex);
    void RequestCycleLoadout(int direction = 1);
    void RequestSaveLoadout(int slotIndex);
    void RequestEquipLoadout(int slotIndex);
    void ApplyPendingLoadoutActions(uint8_t* ewram, size_t ewramSize);
    void SetLoadoutsPath(const std::filesystem::path& path);
    bool LoadLoadouts();
    bool SaveLoadouts() const;
    void RefreshEquipmentStats(uint8_t* ewram, size_t ewramSize) const;
    int GetActiveLoadoutIndex() const { return m_activeLoadoutIndex; }
    const LoadoutPreset& GetLoadout(int index) const { return m_loadouts[(index % 3 + 3) % 3]; }
    std::string GetActiveLoadoutNotification() const;
    bool HasRecentLoadoutChange() const { return m_notificationFramesRemaining > 0; }

    // =========================================================================
    // 2. Luck Stat Bug Fix & Soul Drop Pity Counter
    // =========================================================================
    void RecordEnemyKill(uint16_t enemyId, bool soulDropped);
    uint32_t GetEnemyDryKills(uint16_t enemyId) const;
    void ResetPityCounter(uint16_t enemyId);
    bool CheckSoulDrop(uint16_t enemyId, uint8_t baseRate, uint16_t playerLuck, uint32_t randomValue);
    bool CheckItemDrop(uint16_t enemyId, uint8_t baseRate, uint16_t playerLuck, uint32_t randomValue, bool isRare);
    float GetAdjustedDropRate(uint16_t enemyId, float baseRate) const;

    // =========================================================================
    // 3. Soul Indicators & Mini-Map
    // =========================================================================
    void SetEnemyTable(const uint8_t* table, size_t size);
    int GetEnemySoulCount(const uint8_t* ewram, size_t ewramSize, uint16_t enemyId, const uint8_t* rom = nullptr, size_t romSize = 0) const;
    bool HasEnemySoul(const uint8_t* ewram, size_t ewramSize, uint16_t enemyId, const uint8_t* rom = nullptr, size_t romSize = 0) const;
    void QueryLocalMiniMap(const uint8_t* ewram, size_t ewramSize, int& playerRoomX, int& playerRoomY, std::vector<MiniMapCell>& outCells) const;
    std::string GetEnemyName(uint16_t enemyId, uint32_t language = 1) const;
    void SetRecentTargetEnemy(uint16_t enemyId);
    uint16_t GetRecentTargetEnemy() const { return m_recentEnemyId; }
    bool HasRecentEnemy() const { return m_recentEnemyFramesRemaining > 0; }
    float GetNotificationRemainingRatio() const { return static_cast<float>(m_notificationFramesRemaining) / 120.0f; }

    // =========================================================================
    // 4. Fast Room Door Transitions
    // =========================================================================
    void ProcessDoorTransitions(uint8_t* ewram, size_t ewramSize, uint16_t* displayBldY = nullptr);
    bool PrepareFastRoomLoad(uint8_t* ewram, size_t ewramSize,
                             uint32_t roomDefAddr,
                             uint16_t& ioCameraX, uint16_t& ioCameraY) const;

    // =========================================================================
    // 5. Fast Text, Intro Skip & Seen Cutscene Skip
    // =========================================================================
    void ProcessFastText(uint8_t* ewram, size_t ewramSize);
    void ProcessIntroSkip(uint8_t* ewram, size_t ewramSize, uint16_t* displayBldY = nullptr);
    void ProcessSeenCutsceneSkip(uint8_t* ewram, size_t ewramSize);
    void SetSeenCutscenesPath(const std::filesystem::path& path);
    bool LoadSeenCutscenes();
    bool SaveSeenCutscenes() const;

    // =========================================================================
    // 6. Death / Boss Quick Retry & Native SRAM Save Anywhere / Auto-Save
    // =========================================================================
    void ProcessCheckpointsAndRetry(uint8_t* ewram, size_t ewramSize,
                                    const GuestSramAccess* sram = nullptr);
    bool TriggerQuickRetry(uint8_t* ewram, size_t ewramSize, bool preferBoss);
    void RequestQuickRetry(bool preferBoss = true);
    bool PerformSaveAnywhere(uint8_t* ewram, size_t ewramSize,
                             const GuestSramAccess& sram,
                             std::string* statusOut = nullptr);
    void RequestSaveAnywhere();
    void PushNotification(const std::string& msg, int durationFrames = 120);
    QolTelemetry GetTelemetry() const;
    void ResetSessionTracking();

    // Getters for feature queries
    bool IsFastTextEnabled() const { return m_config.fastText; }
    bool IsFastDoorTransitionsEnabled() const { return m_config.fastDoorTransitions; }
    bool IsCutsceneFastForwardEnabled() const { return m_config.cutsceneFastForward; }
    bool IsLuckFixEnabled() const { return m_config.fixLuckStat; }
    bool IsPitySystemEnabled() const { return m_config.farmPitySystem; }
    bool IsTransparentMiniMapEnabled() const { return m_config.transparentMiniMap; }
    bool IsEnemySoulIndicatorsEnabled() const { return m_config.enemySoulIndicators; }

private:
    QolSystem();
    ~QolSystem() = default;

    std::string DecodeRomTextEntry(uint16_t textId, uint32_t language) const;
    static bool CaptureCheckpoint(const uint8_t* ewram, size_t ewramSize, RetryCheckpoint& out);
    static bool ApplyRoomJumpCheckpoint(uint8_t* ewram, size_t ewramSize, const RetryCheckpoint& cp);

    aria::config::GameplayConfig m_config;

    // Loadout Presets (3 slots)
    std::array<LoadoutPreset, 3> m_loadouts;
    int m_activeLoadoutIndex = 0;
    int m_notificationFramesRemaining = 0;
    std::string m_lastNotification;
    std::filesystem::path m_loadoutsPath;
    std::atomic<int> m_pendingCycleDir{0};
    std::atomic<int> m_pendingSaveSlot{-1};
    std::atomic<int> m_pendingEquipSlot{-1};

    // ROM data view (not owned) and enemy table cache
    const uint8_t* m_romData = nullptr;
    size_t m_romSize = 0;
    std::vector<uint8_t> m_enemyTable;
    uint16_t m_recentEnemyId = 0xFFFF;
    int m_recentEnemyFramesRemaining = 0;

    // Soul Pity System (enemyId -> dry kills)
    std::unordered_map<uint16_t, uint32_t> m_enemyKillCounts;

    // Death / Boss Quick Retry & Native SRAM Auto-Save tracking
    RetryCheckpoint m_lastRoomCheckpoint;
    RetryCheckpoint m_lastBossCheckpoint;
    uint8_t m_trackedArea = 0xFF;
    uint8_t m_trackedRoom = 0xFF;
    bool m_wasInBossFight = false;
    bool m_retryCooldownActive = false;
    std::atomic<bool> m_pendingManualSave{false};
    std::atomic<bool> m_pendingManualRetry{false};
    std::atomic<bool> m_pendingManualRetryPreferBoss{true};

    // Seen cutscenes tracking (ROM conversationText pointers)
    std::filesystem::path m_seenCutscenesPath;
    std::unordered_set<uint32_t> m_seenCutscenePtrs;
    uint32_t m_activeUnseenCutscenePtr = 0;
    uint32_t m_lastSkippedCutscenePtr = 0;

    // Telemetry
    uint64_t m_deathRetries = 0;
    uint64_t m_bossRetries = 0;
    uint64_t m_manualSaves = 0;
    uint64_t m_autoSaves = 0;
    uint64_t m_introFramesSkipped = 0;
    uint64_t m_cutscenesSkipped = 0;
    std::string m_lastSaveStatus;
};

} // namespace aria::gameplay
