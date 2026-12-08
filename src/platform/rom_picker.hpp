#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace aria::platform {

enum class NativePickerStatus {
    Idle,
    InProgress,   // Async native picker open (Android SAF)
    Importing,    // Async native picker copying selected URI to staging file (Android SAF)
    Selected,     // User picked a file (path is populated)
    Cancelled,    // User cancelled or closed the dialog
    Unavailable,  // No native file picker is available on this platform/session
    Error         // Native file picker encountered an error (errorMessage is populated)
};

struct NativePickerResult {
    NativePickerStatus status = NativePickerStatus::Idle;
    std::string path;               // Local readable path to the selected file
    std::string displayName;        // Original display filename if supplied by OS (e.g. Android SAF)
    std::string errorMessage;       // Human-readable error detail when status == Error
    bool isTemporaryImport = false; // True when file was copied into a staging path (Android SAF)
};

struct RomSearchRoot {
    std::string label;
    std::filesystem::path path;
};

struct RomBrowserEntry {
    std::string name;
    std::filesystem::path path;
    bool isDirectory = false;
    uint64_t sizeBytes = 0;
};

class RomPicker {
public:
    static constexpr const char* kDefaultRomFileName = "Castlevania - Aria of Sorrow (USA).gba";
    static constexpr const char* kShortRomFileName   = "cvaos_us.gba";
    static constexpr const char* kAndroidStagingName = "rom_import.tmp";

    // Resolves the canonical directory where launcher state (aria_config.ini,
    // cleanroom BIOS, Android imported ROM) lives.
    static std::filesystem::path GetExecutableDir(const char* argv0);

    // Converts a user-supplied path to an absolute canonical form when possible.
    static std::string ToAbsolutePath(const std::string& path);

    // Case-insensitive check for .gba extension.
    static bool IsRomFileName(const std::filesystem::path& path);

    // Human-readable byte size string (e.g. "8.00 MB", "512 KB").
    static std::string FormatByteSize(uint64_t bytes);

    // True when a native OS file picker can be invoked on the current host.
    static bool IsNativeFilePickerAvailable();

    // True when the built-in in-app file browser should be shown open by default
    // (e.g. Steam Deck Gaming Mode, Linux without zenity/kdialog/yad/qarma, or
    // ARIA_BUILTIN_ROM_PICKER=1).
    static bool PreferInAppFileBrowser();

    // True when the platform's native picker should be driven asynchronously
    // while keeping the SDL event loop alive (Android SAF).
    static bool UsesAsyncNativePicker();

    // Starts the non-blocking native picker (Android SAF). Returns false and
    // fills outError if the platform doesn't support async picking or failed to start.
    static bool StartAsyncNativePicker(const std::filesystem::path& stagingPath,
                                       std::string* outError = nullptr);

    // Polls the non-blocking native picker state. On terminal states (Selected,
    // Cancelled, Error, Unavailable), resets the underlying platform picker state.
    static NativePickerResult PollAsyncNativePicker();

    // Resets any pending async picker state.
    static void ResetAsyncNativePicker();

    // Opens the native OS file picker synchronously and returns its outcome.
    //   Windows: GetOpenFileNameW (Unicode-safe, long-path capable)
    //   macOS:   posix_spawn of osascript (multithread-safe)
    //   Linux:   posix_spawn of kdialog / zenity / qarma / yad (multithread-safe)
    //   Android: JNI bridge to AriaActivity SAF picker (blocking fallback when no SDL window exists)
    static NativePickerResult PickRomNativeBlocking(
        const std::string& title = "Select Castlevania: Aria of Sorrow (USA) GBA ROM",
        const std::filesystem::path& initialDir = {},
        const std::filesystem::path& androidStagingPath = {});

    // Finalizes a validated ROM path. For Android temporary SAF imports, moves
    // the validated staging file atomically into storageDir / kDefaultRomFileName.
    // For desktop / direct filesystem paths, normalizes to an absolute path.
    static bool FinalizePickedRom(const std::filesystem::path& pickedPath,
                                  bool isTemporaryImport,
                                  const std::filesystem::path& storageDir,
                                  std::string& outFinalPath,
                                  std::string& outError);

    // Removes a temporary staging import file if validation failed or was cancelled.
    static void CleanupTemporaryImport(const std::filesystem::path& path,
                                       bool isTemporaryImport);

    // Quick-access roots for the built-in in-app file browser (Downloads, ROMs,
    // App Folder, SD Card / Volumes / Drives).
    static std::vector<RomSearchRoot> GetQuickAccessRoots(const std::filesystem::path& exeDir);

    // Top-level filesystem roots (e.g. C:\, D:\ on Windows; / and /Volumes or /run/media on POSIX).
    static std::vector<std::filesystem::path> GetFilesystemRoots();

    // Lists subdirectories and (optionally filtered) .gba files in `dir`, sorted
    // directories-first alphabetically (case-insensitive). Never throws.
    static std::vector<RomBrowserEntry> ListDirectoryEntries(
        const std::filesystem::path& dir,
        bool showAllFiles = false,
        std::string* outError = nullptr);

    // Discovers candidate ROM paths in standard app/storage directories without
    // prompting the user. Candidates still require cryptographic RomValidator verification.
    static std::vector<std::filesystem::path> AutoDiscoverRomCandidates(
        const std::filesystem::path& exeDir);

    // Cross-platform modal error box (Windows MessageBoxW, SDL2 message box on
    // macOS/Linux/Android, stderr fallback).
    static void ShowErrorDialog(const std::string& title, const std::string& message);
};

} // namespace aria::platform
