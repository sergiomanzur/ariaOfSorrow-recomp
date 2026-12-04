#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace aria::state {

struct SaveSlotMetadata {
    int slot = 0;                       // 1..10
    bool exists = false;                // True when .stateN file exists on disk
    bool hasMetadata = false;           // True when .stateN.meta.json was loaded
    bool hasThumbnail = false;          // True when .stateN.png exists and decoded
    uint64_t stateFileBytes = 0;
    int64_t modifiedEpochSec = 0;
    std::string timestampUtc;
    uint8_t areaId = 0;
    uint8_t roomId = 0;
    std::string areaName;
    std::string character = "Soma";
    std::string difficulty = "Normal";
    uint8_t level = 0;
    int16_t hp = 0;
    uint16_t maxHp = 0;
    int16_t mp = 0;
    uint16_t maxMp = 0;
    uint32_t gold = 0;
    int soulTenths = 0;                 // 0..1000 (0.0%..100.0%)
    int mapTenths = 0;                  // 0..1000 (0.0%..100.0%)
    uint32_t playtimeFrames = 0;
    bool inBossFight = false;
    std::string note;
};

struct SaveSlotThumbnailRgba {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

class SaveStateBrowser {
public:
    static constexpr int kSlotCount = 10; // Slots 1..9 (F1..F9) + Slot 10 (menu)

    static SaveStateBrowser& Get();

    // Configure the active ROM path (gbarecomp places slot N at <rom>.stateN).
    void SetRomPath(const std::filesystem::path& romPath);
    void SetGenerateThumbnails(bool enabled);
    bool IsGenerateThumbnailsEnabled() const;

    // Exact paths matching gbarecomp runtime.cpp slot_path(slot)
    std::filesystem::path GetStatePath(int slot) const;
    std::filesystem::path GetMetaPath(int slot) const;
    std::filesystem::path GetThumbnailPath(int slot) const;

    // Capture the latest live RGB888 game framebuffer for instant thumbnail snapshots.
    void CaptureLiveFramebuffer(const uint8_t* rgb888, int width, int height);

    // Detect newly written .state1..10 files (e.g. via Shift+F1..F9 or Esc menu)
    // and automatically save their live PNG thumbnail + Aria metadata sidecar.
    size_t PollForNewSaves(const uint8_t* ewram, size_t ewramSize);

    // Explicitly write sidecar metadata + PNG thumbnail for a slot (also called by unit tests).
    bool SaveSlotSidecar(int slot, const uint8_t* ewram, size_t ewramSize,
                         const std::string& noteOverride = "");

    // Update a slot's user note and persist it to .stateN.meta.json.
    bool SetSlotNote(int slot, const std::string& note);

    // Delete .stateN, .stateN.meta.json, and .stateN.png for a slot.
    bool DeleteSlot(int slot);

    // Rescan all 10 slots from disk (metadata + PNG thumbnails).
    void RefreshSlots();

    std::vector<SaveSlotMetadata> GetAllSlots() const;
    SaveSlotMetadata GetSlot(int slot) const;
    bool GetSlotThumbnail(int slot, SaveSlotThumbnailRgba& outThumb) const;
    uint64_t GetThumbnailGeneration() const;

    // Human-readable helpers
    static const char* AreaName(uint8_t areaId);
    static std::string FormatPlaytime(uint32_t frames);

    void Reset();

private:
    SaveStateBrowser() = default;

    static std::string EscapeJson(const std::string& s);
    static std::string CurrentUtcTimestamp();
    static bool ParseMetadataJson(const std::string& text, SaveSlotMetadata& ioMeta);
    static bool WriteMetadataJson(const std::filesystem::path& path, const SaveSlotMetadata& meta);
    void LoadSlotLocked(int slot);

    mutable std::mutex m_mutex;
    std::filesystem::path m_romPath;
    bool m_generateThumbnails = true;

    // Live RGB888 framebuffer snapshot
    int m_liveFbW = 0;
    int m_liveFbH = 0;
    std::vector<uint8_t> m_liveFbRgb;

    std::array<SaveSlotMetadata, kSlotCount> m_slots{};
    std::array<SaveSlotThumbnailRgba, kSlotCount> m_thumbs{};
    std::array<int64_t, kSlotCount> m_observedMtimes{};
    uint64_t m_thumbGeneration = 1;
    uint32_t m_pollCounter = 0;
};

} // namespace aria::state
