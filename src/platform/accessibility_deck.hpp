#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include "config/config_system.hpp"

namespace aria::platform {

struct SteamDeckInfo {
    bool isSteamDeck = false;
    bool isGamingMode = false;
    std::string detectionReason;
};

struct AccessibilityTelemetry {
    uint64_t shakesSuppressed = 0;
    uint64_t flashesDamped = 0;
    uint64_t turboPulsesInjected = 0;
};

class AccessibilityAndDeck {
public:
    static AccessibilityAndDeck& Get();

    void SetConfig(const config::AccessibilityConfig& cfg);
    const config::AccessibilityConfig& GetConfig() const { return m_config; }

    // Apply per-frame accessibility mitigations safely at a frame boundary.
    // Strictly zero-touch when all toggles are disabled.
    void ApplyFrameAccessibility(uint8_t* ewram, size_t ewramSize,
                                 uint16_t* bldCntIo, uint16_t* bldYIo,
                                 uint64_t frameCount);

    // Optional high-contrast S-curve enhancement on the composed RGB24 framebuffer.
    // Strictly no-op when highContrastMode == false.
    void ApplyFramebufferHighContrast(uint8_t* rgb, int width, int height) const;

    // Effective UI & text scaling factors (clamped to [0.75, 2.0]).
    float GetUiScale() const;
    float GetTextScale() const;

    // Detect Valve Steam Deck / SteamOS Gaming Mode environment.
    static SteamDeckInfo DetectSteamDeck(int displayW = 0, int displayH = 0);

    // Apply handheld-friendly 1280x800 Steam Deck preset to AriaConfig.
    static void ApplySteamDeckPreset(config::AriaConfig& cfg);

    // Export a ready-to-import Steam Input controller layout (.vdf) with
    // back-grip bindings (L4 Rewind, R4 Loadout Cycle, L5 Mini-Map, R5 F10 Overlay).
    static bool ExportSteamInputProfile(const std::filesystem::path& outputPath);

    AccessibilityTelemetry GetTelemetry() const { return m_telemetry; }
    void Reset();

private:
    AccessibilityAndDeck() = default;

    bool DampBrightPaletteFade(uint8_t* ewram, size_t ewramSize, uint32_t paletteBufOff);

    config::AccessibilityConfig m_config;
    AccessibilityTelemetry m_telemetry;
};

} // namespace aria::platform
