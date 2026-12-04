#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#include "config/config_system.hpp"

namespace aria::gameplay {

struct AchievementDef {
    const char* id = "";
    const char* title = "";
    const char* description = "";
    const char* category = ""; // "Story", "Boss", "Collection", "Challenge"
    int points = 10;
};

struct AchievementEntry {
    AchievementDef def;
    bool unlocked = false;
    uint64_t unlockedEpochSec = 0;
};

struct ActiveToast {
    std::string id;
    std::string title;
    std::string description;
    int points = 10;
    float remainingSec = 0.0f;
    float totalSec = 4.5f;
};

struct AchievementSummary {
    bool enabled = true;
    bool blockedByCheats = false;
    size_t unlockedCount = 0;
    size_t totalCount = 0;
    int unlockedPoints = 0;
    int totalPoints = 0;
    int lastSoulCompletionTenths = 0; // 0..1000
    int lastMapCompletionTenths = 0;  // 0..1000
};

// Pure decomp-backed read-only Achievement & Progression Tracker.
// Polls verified EWRAM fields (bossEventFlags, mapCells, soul inventories,
// stateFlags, level, gold, Boss Rush / Hard / Julius clear flags) at frame
// boundaries. Strictly pauses unlocking while cheats are enabled.
class AchievementSystem {
public:
    static AchievementSystem& Get();

    void SetConfig(const config::AchievementsConfig& cfg);
    const config::AchievementsConfig& GetConfig() const { return m_config; }

    void SetSavePath(const std::filesystem::path& jsonPath);
    bool LoadFromDisk();
    bool SaveToDisk() const;

    // Poll EWRAM on guest frame boundary (read-only). Returns number of newly unlocked achievements.
    size_t UpdateFromGuest(const uint8_t* ewram, size_t ewramSize,
                           bool cheatsActive, float dtSec = 1.0f / 60.0f);

    // Exact decomp-matching completion calculators (public for unit tests & UI).
    static int ComputeSoulCompletionTenths(const uint8_t* ewram, size_t ewramSize);
    static int ComputeMapCompletionTenths(const uint8_t* ewram, size_t ewramSize);
    static int CountUniqueSouls(const uint8_t* ewram, size_t ewramSize);

    std::vector<AchievementEntry> GetAllAchievements() const;
    AchievementSummary GetSummary() const;
    bool GetActiveToast(ActiveToast& outToast) const;

    void ResetProgress(bool deleteFile = false);
    void Reset();

private:
    AchievementSystem();

    bool UnlockUnlockedLocked(size_t index);

    config::AchievementsConfig m_config;
    std::filesystem::path m_savePath = "aria_achievements.json";

    mutable std::mutex m_mutex;
    std::vector<AchievementEntry> m_entries;
    std::vector<ActiveToast> m_toastQueue;
    bool m_blockedByCheats = false;
    int m_lastSoulTenths = 0;
    int m_lastMapTenths = 0;
    uint32_t m_pollTick = 0;
};

} // namespace aria::gameplay
