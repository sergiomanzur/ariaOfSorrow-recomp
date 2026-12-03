#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "config/config_system.hpp"

namespace aria::mods {

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;

    static bool Parse(const std::string& text, SemVer& out);
    bool operator>=(const SemVer& other) const;
    bool operator==(const SemVer& other) const;
};

struct ModDependency {
    std::string id;
    bool hasMinVersion = false;
    SemVer minVersion;
};

struct DeclarativeEwramPatch {
    uint32_t offset = 0;  // Offset inside 256 KB EWRAM [0..0x3FFFF]
    uint8_t size = 1;     // 1, 2, or 4 bytes
    uint32_t value = 0;
    bool once = false;    // Apply once per session vs every frame
    bool applied = false;
};

enum class ModLoadStatus {
    Ready,
    Disabled,
    ManifestError,
    DependencyError,
};

struct ModManifest {
    std::string id;
    std::string name;
    std::string version = "1.0.0";
    SemVer parsedVersion{1, 0, 0};
    std::string author;
    std::string description;
    int priority = 0;
    bool defaultEnabled = true;
    std::string assetsDir = "assets";
    std::string audioPackDir;
    std::vector<ModDependency> dependencies;
    std::vector<DeclarativeEwramPatch> ewramPatches;
};

struct ModEntry {
    ModManifest manifest;
    std::filesystem::path rootPath;
    bool enabled = false;
    ModLoadStatus status = ModLoadStatus::Disabled;
    std::string statusDetail;
    int loadOrder = -1;
};

struct ModHookContext {
    uint32_t entryPc = 0;
    uint32_t* regs = nullptr; // Pointer to R0..R15 when available
    uint8_t* ewram = nullptr;
    size_t ewramSize = 0;
};

using FunctionHookCallback = std::function<void(ModHookContext&)>;
using FrameHookCallback = std::function<void(uint8_t* ewram, size_t ewramSize, uint64_t frameCount)>;
using StateSerializeCallback = std::function<bool(std::vector<uint8_t>& outBytes)>;
using StateDeserializeCallback = std::function<bool(const uint8_t* data, size_t size)>;

struct ModManagerStatus {
    bool enabled = false;
    std::string modsDirectory;
    size_t discoveredCount = 0;
    size_t activeCount = 0;
    size_t errorCount = 0;
    size_t registeredFunctionHooks = 0;
    size_t registeredFrameHooks = 0;
    size_t registeredStateSerializers = 0;
    uint64_t totalHookDispatches = 0;
};

class ModManager {
public:
    static ModManager& Get();

    void SetConfig(const config::ModsConfig& cfg);
    const config::ModsConfig& GetConfig() const { return m_config; }

    bool IsEnabled() const { return m_config.enableMods; }
    void SetEnabled(bool enabled);

    // Scan mods directory, parse mod.json manifests, resolve dependencies, and
    // compute deterministic load order (dependencies first, then priority asc).
    size_t ScanAndLoad(const std::filesystem::path& modsDir);
    size_t Reload();

    // Parse a mod.json text payload into a validated ModManifest.
    static bool ParseManifestJson(const std::string& jsonText,
                                  ModManifest& outManifest,
                                  std::string* errorOut = nullptr);

    // Enable/disable a specific mod by ID and recompute load order.
    bool SetModEnabled(const std::string& modId, bool enabled);
    bool IsModActive(const std::string& modId) const;

    const std::vector<ModEntry>& GetMods() const { return m_mods; }
    std::vector<const ModEntry*> GetActiveModsInPriorityOrder() const; // Highest priority first

    // Virtual Filesystem (VFS): resolves a relative asset path across enabled
    // mods (highest priority wins), rejecting path traversal ("..").
    std::optional<std::filesystem::path> ResolveAssetPath(
        const std::string& relativePath,
        const std::filesystem::path& fallbackBaseDir = {}) const;

    // Directories provided by active mods for P8 audio track overrides (highest priority first).
    std::vector<std::filesystem::path> GetAudioOverlayDirectories() const;

    // Safe hook registration and dispatch (strictly inert when enableMods == false).
    void RegisterFunctionHook(const std::string& modId, uint32_t entryPc, FunctionHookCallback cb);
    void RegisterFrameHook(const std::string& modId, FrameHookCallback cb);
    void ClearHooksForMod(const std::string& modId);
    void ClearAllHooks();

    void DispatchFunctionEntry(uint32_t entryPc, uint32_t* regs, uint8_t* ewram, size_t ewramSize);
    void DispatchFrame(uint8_t* ewram, size_t ewramSize, uint64_t frameCount);

    // Atomic mod state serialization for save states & deterministic rewind.
    void RegisterStateSerializer(const std::string& modId,
                                 StateSerializeCallback serializeCb,
                                 StateDeserializeCallback deserializeCb);
    void UnregisterStateSerializer(const std::string& modId);

    bool SerializeAllModStates(std::vector<uint8_t>& outBlob) const;
    bool DeserializeAllModStates(const uint8_t* data, size_t size, std::string* errorOut = nullptr);

    // Reset all state (used in unit tests).
    void Reset();

    ModManagerStatus GetStatus() const;

private:
    ModManager() = default;

    struct RegisteredFunctionHook {
        std::string modId;
        uint32_t entryPc = 0;
        FunctionHookCallback callback;
    };

    struct RegisteredFrameHook {
        std::string modId;
        FrameHookCallback callback;
    };

    struct RegisteredSerializer {
        std::string modId;
        StateSerializeCallback serialize;
        StateDeserializeCallback deserialize;
    };

    void ResolveLoadOrder();
    static bool IsSafeRelativePath(const std::filesystem::path& p);
    static uint32_t ComputeCrc32(const uint8_t* data, size_t size);

    config::ModsConfig m_config;
    std::filesystem::path m_scannedDir;
    std::vector<ModEntry> m_mods;
    std::vector<size_t> m_activeLoadOrder; // Indices into m_mods, dependency order (last = highest priority)
    std::unordered_map<std::string, size_t> m_idToIndex;

    std::vector<RegisteredFunctionHook> m_functionHooks;
    std::vector<RegisteredFrameHook> m_frameHooks;
    std::vector<RegisteredSerializer> m_serializers;
    uint64_t m_totalHookDispatches = 0;
};

} // namespace aria::mods
