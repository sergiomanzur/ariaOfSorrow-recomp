#pragma once

#include <filesystem>
#include <string>

#include "core/rom_validator.hpp"

namespace aria::ui {

struct RomPickerUiOptions {
    std::filesystem::path exeDir;
    std::filesystem::path initialDir;
    std::string initialPath;
    std::string initialNotice;
    std::string versionString;
    bool launcherMode = false;       // Full launcher screen (Start Game + Select ROM + Quick Settings + Music)
    bool prevalidatedRom = false;    // True if initialPath is already verified USA v1.0
    aria::core::RomValidationResult initialValidation;
};

struct RomPickerUiResult {
    bool selected = false;      // Valid USA v1.0 ROM was chosen and finalized
    bool cancelled = false;     // User closed window or clicked Exit
    bool uiUnavailable = false; // SDL2 window/renderer could not be created (caller may fall back)
    std::string romPath;        // Finalized absolute path to verified ROM
    aria::core::RomValidationResult validation;
};

// Runs a standalone, cross-platform SDL2 + Dear ImGui ROM picker window before
// the game boots. Supports:
//   - Native OS file pickers (Windows GetOpenFileNameW, macOS osascript,
//     Linux kdialog/zenity/qarma/yad, Android SAF ACTION_OPEN_DOCUMENT async)
//   - Built-in touch / gamepad / keyboard / mouse file browser (always available
//     as a first-class option and automatic fallback on Steam Deck Gaming Mode,
//     Linux without zenity/kdialog, or stripped Android devices)
//   - Drag-and-drop (.gba files onto the window on desktop)
//   - Automatic folder scanning and live SHA-1/MD5/header validation feedback
RomPickerUiResult RunInteractiveRomPickerWindow(const RomPickerUiOptions& options);

// In-game ROM re-selection helpers (shared between Esc Settings & F10 Overlay).
// Triggered while the game is already running: on Desktop runs native picker
// synchronously; on Android starts async SAF picker so SDL2 EGL stays intact.
bool TriggerInGameRomPicker(const std::filesystem::path& storageDir);
void PollInGameRomPicker(const std::filesystem::path& storageDir);
bool IsInGameRomPickerBusy();
std::string GetInGameRomPickerStatusMessage();
bool InGameRomPickerStatusIsError();

// Builds a clear, user-friendly explanation when a picked file fails validation
// (detecting zip archives, EUR/JPN revisions, wrong size, or hash mismatch).
std::string FormatRomValidationFeedback(const std::string& displayName,
                                        const aria::core::RomValidationResult& validation);

} // namespace aria::ui
