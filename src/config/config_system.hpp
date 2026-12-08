#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <unordered_map>

namespace aria::config {

enum class ScreenScaleMode {
    FitScreen = 0,      // Fullscreen aspect-correct fit (fills screen height edge-to-edge)
    FillStretch = 1,    // Stretch to fill 100% of display edges
    CompactTouch = 2    // Compact centered view leaving side rails for touch controls
};

enum class TouchControlsMode {
    Auto = 0,       // Android: show only when no physical gamepad is connected
    AlwaysOn = 1,   // Always show on-screen virtual touch buttons
    AlwaysOff = 2   // Always hide virtual touch buttons
};

enum class AspectRatioMode {
    Authentic_3_2,      // Standard 240x160 pillarboxed
    Widescreen_16_9,    // Adaptive Widescreen 16:9
    Widescreen_16_10,   // Adaptive Widescreen 16:10
    Ultrawide_21_9,     // Adaptive Ultrawide 21:9
    Stretched_Fill      // Stretched (non-adaptive, not recommended)
};

enum class ColorCorrectionMode {
    None,               // Raw RGB555 to sRGB
    GBA_Original,       // Accurate GBA LCD color curve and gamma
    Vibrant_Modern      // High-contrast vibrant modern display
};

enum class DisplayFilter {
    None,               // No physical filter
    GbaLcdGrid,         // Microscopic RGB LCD subpixel grid
    Ags001Frontlit,     // GBA SP AGS-001 frontlit panel simulation
    Ags101Backlit,      // GBA SP AGS-101 backlit panel simulation
    CrtApertureGrille   // CRT scanline and phosphor aperture grille
};

enum class AudioMode {
    Authentic,          // Original GBA sound emulation
    Enhanced,           // Host-side high-res resampling and cubic interpolation
    Replacement         // High quality FLAC/OGG replacement soundtrack
};

enum class GlyphStyle {
    Auto,
    Xbox,
    PlayStation,
    NintendoSwitch,
    SteamDeck,
    Keyboard
};

struct DisplayConfig {
    int windowWidth = 960;
    int windowHeight = 640;
    bool fullscreen = false;
    bool borderless = false;
    bool vsync = true;
    int targetRefreshRate = 60; // 60, 90, 120, 144, 240
    bool frameInterpolation = false;
    bool integerScaling = false;
    ScreenScaleMode screenScaleMode = ScreenScaleMode::FitScreen;
    AspectRatioMode aspectRatio = AspectRatioMode::Widescreen_16_9;
    ColorCorrectionMode colorMode = ColorCorrectionMode::GBA_Original;
    DisplayFilter displayFilter = DisplayFilter::None;
    float brightness = 1.0f;
    float contrast = 1.0f;
};

struct GraphicsConfig {
    bool enableHdPack = false;
    std::string activeHdPackName = "default_hd";
    std::string hdPacksDirectory = "hd_packs";
    bool hdPackSprites = true;
    bool hdPackBackgrounds = true;
    bool hdPackUi = true;
    bool hdPackFonts = true;
    bool hdPackLinearFilter = true;
    bool hdPackMaskNativeOam = true;
    bool hdPackDumpLiveAssets = false;
    bool hdBackgrounds = false;
    bool hdUI = true;
    bool hdPortraits = true;
    bool hdFonts = true;
    bool hdDialogueBox = true;
    bool enableCustomTtfFont = true;
    std::string customTtfFontPath;
    float customTtfSizePx = 24.0f;
    bool adaptiveWidescreen = true;
    bool bilinearFiltering = false;
};

struct AudioConfig {
    AudioMode mode = AudioMode::Authentic;
    float masterVolume = 1.0f;
    float musicVolume = 1.0f;
    float sfxVolume = 1.0f;
    bool muteOnUnfocused = true;
    bool enableCompressedAudio = true; // Decode OGG Vorbis & FLAC alongside WAV
    bool launcherMusic = true;         // Play original Gothic Baroque launcher soundtrack
    float launcherMusicVolume = 0.70f;
    std::string replacementMusicPack = "default_ost";
};

struct ControlsConfig {
    GlyphStyle glyphStyle = GlyphStyle::Auto;
    float analogDeadzone = 0.25f;
    bool analogToDpad = true;
    bool vibration = true;
    float vibrationStrength = 0.7f;
#if defined(__ANDROID__)
    TouchControlsMode touchControlsMode = TouchControlsMode::Auto;
    bool showTouchControls = true;  // Legacy alias synced with touchControlsMode
#else
    TouchControlsMode touchControlsMode = TouchControlsMode::AlwaysOff;
    bool showTouchControls = false; // Legacy alias synced with touchControlsMode
#endif
    // Action key bindings mapped as string descriptors
    std::unordered_map<std::string, int> keyboardBindings;
    std::unordered_map<std::string, int> gamepadBindings;
};

struct GameplayConfig {
    // Quick Soul / Weapon Loadout Presets ("Dawn of Sorrow" Fix)
    bool enableQuickLoadouts = true;
    int quickLoadoutSlots = 3;

    // Luck Stat Bug Fix & Soul Drop Pity
    bool fixLuckStat = true;
    bool farmPitySystem = true;
    int soulPityThreshold = 20;
    float soulDropMultiplier = 1.0f;
    float itemDropMultiplier = 1.0f;

    // HUD & Indicators
    bool transparentMiniMap = false;
    float miniMapOpacity = 0.8f;
    bool enemySoulIndicators = true;
    bool showEnemyHpBars = false;
    bool showEnemyWeaknesses = false;

    // Interactive Castle Completionist Map & Bestiary/Soul Tracker (read-only)
    bool showInteractiveCastleMap = false;
    bool castleMapShowUnvisited = true;
    bool castleMapShowPickups = true;
    bool castleMapShowMissingSouls = true;
    bool castleMapShowBosses = true;
    bool castleMapShowSecretWalls = true;

    // Speed & Transitions
    bool fastDoorTransitions = false;
    bool fastText = false;
    bool cutsceneFastForward = true;
    bool skipIntro = false;
    bool skipSeenCutscenes = false;
    bool deathQuickRetry = false;
    bool bossQuickRetry = false;
    bool autoSaveOnRoomChange = false;
    bool allowSaveAnywhere = false;
};

struct CheatsConfig {
    bool enableCheats = false;
    bool infiniteHP = false;
    bool infiniteMP = false;
    bool infiniteHearts = false;
    bool invincibility = false;
    bool oneHitKill = false;
    float expMultiplier = 1.0f;
    bool guaranteedSouls = false;
    bool unlockAllSouls = false;
    bool unlockAllItems = false;
    bool unlockFullMap = false;
    bool unlockAllWarps = false;
    bool noclip = false;
    bool freezeEnemies = false;
    float gameSpeed = 1.0f;
    // Target for the "set level to target" one-shot grant. Hard-capped at 99
    // (the game's own max level, code_08033CAC.c:66) both here as a default
    // and, defensively, wherever GrantSystem actually applies it -- a
    // hand-edited config value above 99 must clamp, not run away.
    int targetLevel = 99;

    // True only when the master cheat gate is on AND at least one gameplay cheat is enabled.
    bool AnyActiveCheat() const {
        return enableCheats && (
            infiniteHP || infiniteMP || infiniteHearts || invincibility ||
            oneHitKill || guaranteedSouls || unlockAllSouls || unlockAllItems ||
            unlockFullMap || unlockAllWarps || noclip || freezeEnemies ||
            expMultiplier > 1.01f);
    }
};

struct RewindConfig {
    bool enableRewind = true;
    int bufferDurationSeconds = 10;
    bool showRewindOsd = true;
};

struct SaveStateConfig {
    int currentSlot = 0;
    int totalSlots = 10;
    bool generateThumbnails = true;
    bool autoSaveOnExit = true;
    bool showSaveStateBrowser = false;
};

struct AccessibilityConfig {
    float uiScale = 1.0f;
    float textScale = 1.0f;
    bool reduceFlashing = false;
    bool reduceScreenShake = false;
    bool highContrastMode = false;
    bool holdToTurbo = false;
    bool steamDeckAutoOptimize = true;
};

struct AchievementsConfig {
    bool enableAchievements = true; // Read-only progression tracker (locked when cheats enabled)
    bool showUnlockToasts = true;
};

struct DeveloperConfig {
    bool enableDebugOverlay = false;
    bool showQuickOverlay = false; // Interactive In-Game Feature Overlay [F10]
    bool showPerfProfiler = false; // Frame-time & FPS Performance Profiler HUD [F11]
    bool enableCrashDumps = true;  // Write aria_crash.log diagnostic report on fatal crash
    bool showFps = false;
    bool showPlayerCoords = false;
    bool showRoomId = false;
    bool showHitboxes = false;
    bool showCameraBounds = false;
    bool showVramViewer = false;
    bool logStateDeltas = false;
};

struct ModsConfig {
    bool enableMods = false;
    std::string modsDirectory = "mods";
    std::unordered_map<std::string, bool> modEnabledOverrides;
};

struct PracticeConfig {
    bool enablePracticeTools = false; // Live Room / Boss Warper
    bool enableDebugMenus = false;    // Konami Dev Debug Menus (1967/2229/2739/4531)
    int selectedWarpPreset = 0;
};

struct RandomizerConfig {
    bool enableRandomizer = false;
    uint32_t seed = 20350516u;
    bool randomizeEnemies = true;
    bool randomizeSoulDrops = true;
    bool randomizeItemPickups = true;
    bool safeLogic = true; // Never replace bosses or progression key souls/items
};

struct NetworkConfig {
    bool enableSoulTradeNet = false; // Online Soul Trade over TCP/LAN
    bool isHost = true;              // true = Host (Player 0), false = Join (Player 1)
    std::string hostAddress = "127.0.0.1";
    int port = 19890;
};

struct PathsConfig {
    std::string romPath;
    std::string biosPath;
    std::string saveDirectory;
    bool promptRomPickerOnLaunch = false;
#if defined(__ANDROID__)
    bool showLauncherOnLaunch = true;  // Show Android Gothic Launcher on startup
#else
    bool showLauncherOnLaunch = false; // Desktop launches directly once ROM is configured
#endif
};

struct AriaConfig {
    PathsConfig paths;
    DisplayConfig display;
    GraphicsConfig graphics;
    AudioConfig audio;
    ControlsConfig controls;
    GameplayConfig gameplay;
    CheatsConfig cheats;
    RewindConfig rewind;
    SaveStateConfig saveStates;
    AccessibilityConfig accessibility;
    AchievementsConfig achievements;
    DeveloperConfig developer;
    ModsConfig mods;
    PracticeConfig practice;
    RandomizerConfig randomizer;
    NetworkConfig network;
};

class ConfigSystem {
public:
    static ConfigSystem& Get();

    bool LoadFromFile(const std::string& configPath);
    bool SaveToFile(const std::string& configPath) const;
    void ResetToDefaults();

    AriaConfig& GetConfig() { return m_config; }
    const AriaConfig& GetConfig() const { return m_config; }

private:
    ConfigSystem();
    AriaConfig m_config;
};

} // namespace aria::config
