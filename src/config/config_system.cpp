#include "config_system.hpp"
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>

namespace aria::config {

ConfigSystem::ConfigSystem() {
    ResetToDefaults();
}

ConfigSystem& ConfigSystem::Get() {
    static ConfigSystem instance;
    return instance;
}

void ConfigSystem::ResetToDefaults() {
    m_config = AriaConfig{};

    // Default keyboard bindings
    m_config.controls.keyboardBindings["dpad_up"] = 82;     // Up
    m_config.controls.keyboardBindings["dpad_down"] = 81;   // Down
    m_config.controls.keyboardBindings["dpad_left"] = 80;   // Left
    m_config.controls.keyboardBindings["dpad_right"] = 79;  // Right
    m_config.controls.keyboardBindings["jump"] = 29;        // Z (A button)
    m_config.controls.keyboardBindings["attack"] = 27;      // X (B button)
    m_config.controls.keyboardBindings["soul"] = 4;         // A (R shoulder)
    m_config.controls.keyboardBindings["backdash"] = 22;    // S (L shoulder)
    m_config.controls.keyboardBindings["start"] = 40;       // Enter
    m_config.controls.keyboardBindings["select"] = 42;      // Backspace
    m_config.controls.keyboardBindings["rewind"] = 21;      // R
    m_config.controls.keyboardBindings["menu"] = 41;        // Escape
}

namespace {
std::string Trim(const std::string& s) {
    auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}
} // namespace

bool ConfigSystem::LoadFromFile(const std::string& configPath) {
    std::ifstream file(configPath);
    if (!file.is_open()) {
        return false;
    }

    std::string line;
    std::string currentSection;

    while (std::getline(file, line)) {
        std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') continue;

        if (trimmed.front() == '[' && trimmed.back() == ']') {
            currentSection = trimmed.substr(1, trimmed.size() - 2);
            continue;
        }

        auto eqPos = trimmed.find('=');
        if (eqPos != std::string::npos) {
            std::string key = Trim(trimmed.substr(0, eqPos));
            std::string val = Trim(trimmed.substr(eqPos + 1));

            if (currentSection == "Paths") {
                if (key == "romPath") m_config.paths.romPath = val;
                else if (key == "biosPath") m_config.paths.biosPath = val;
                else if (key == "saveDirectory") m_config.paths.saveDirectory = val;
                else if (key == "promptRomPickerOnLaunch") m_config.paths.promptRomPickerOnLaunch = (val == "true" || val == "1");
                else if (key == "showLauncherOnLaunch") m_config.paths.showLauncherOnLaunch = (val == "true" || val == "1");
            } else if (currentSection == "Display") {
                if (key == "windowWidth") m_config.display.windowWidth = std::stoi(val);
                else if (key == "windowHeight") m_config.display.windowHeight = std::stoi(val);
                else if (key == "fullscreen") m_config.display.fullscreen = (val == "true" || val == "1");
                else if (key == "borderless") m_config.display.borderless = (val == "true" || val == "1");
                else if (key == "vsync") m_config.display.vsync = (val == "true" || val == "1");
                else if (key == "targetRefreshRate") m_config.display.targetRefreshRate = std::stoi(val);
                else if (key == "frameInterpolation") m_config.display.frameInterpolation = (val == "true" || val == "1");
                else if (key == "integerScaling") m_config.display.integerScaling = (val == "true" || val == "1");
                else if (key == "screenScaleMode") m_config.display.screenScaleMode = static_cast<ScreenScaleMode>(std::clamp(std::stoi(val), 0, 2));
                else if (key == "aspectRatio") m_config.display.aspectRatio = static_cast<AspectRatioMode>(std::stoi(val));
                else if (key == "colorMode") m_config.display.colorMode = static_cast<ColorCorrectionMode>(std::stoi(val));
                else if (key == "displayFilter") m_config.display.displayFilter = static_cast<DisplayFilter>(std::stoi(val));
            } else if (currentSection == "Graphics") {
                if (key == "adaptiveWidescreen") m_config.graphics.adaptiveWidescreen = (val == "true" || val == "1");
                else if (key == "hdBackgrounds") m_config.graphics.hdBackgrounds = (val == "true" || val == "1");
                else if (key == "hdFonts") m_config.graphics.hdFonts = (val == "true" || val == "1");
                else if (key == "hdDialogueBox") m_config.graphics.hdDialogueBox = (val == "true" || val == "1");
                else if (key == "hdUI") m_config.graphics.hdUI = (val == "true" || val == "1");
                else if (key == "enableHdPack") m_config.graphics.enableHdPack = (val == "true" || val == "1");
                else if (key == "activeHdPackName") m_config.graphics.activeHdPackName = val;
                else if (key == "hdPacksDirectory") m_config.graphics.hdPacksDirectory = val;
                else if (key == "hdPackSprites") m_config.graphics.hdPackSprites = (val == "true" || val == "1");
                else if (key == "hdPackBackgrounds") m_config.graphics.hdPackBackgrounds = (val == "true" || val == "1");
                else if (key == "hdPackUi") m_config.graphics.hdPackUi = (val == "true" || val == "1");
                else if (key == "hdPackFonts") m_config.graphics.hdPackFonts = (val == "true" || val == "1");
                else if (key == "hdPackLinearFilter") m_config.graphics.hdPackLinearFilter = (val == "true" || val == "1");
                else if (key == "hdPackMaskNativeOam") m_config.graphics.hdPackMaskNativeOam = (val == "true" || val == "1");
                else if (key == "hdPackDumpLiveAssets") m_config.graphics.hdPackDumpLiveAssets = (val == "true" || val == "1");
                else if (key == "enableCustomTtfFont") m_config.graphics.enableCustomTtfFont = (val == "true" || val == "1");
                else if (key == "customTtfFontPath") m_config.graphics.customTtfFontPath = val;
                else if (key == "customTtfSizePx") m_config.graphics.customTtfSizePx = std::clamp(std::stof(val), 12.0f, 64.0f);
            } else if (currentSection == "Audio") {
                if (key == "mode") m_config.audio.mode = static_cast<AudioMode>(std::stoi(val));
                else if (key == "masterVolume") m_config.audio.masterVolume = std::stof(val);
                else if (key == "musicVolume") m_config.audio.musicVolume = std::stof(val);
                else if (key == "sfxVolume") m_config.audio.sfxVolume = std::stof(val);
                else if (key == "muteOnUnfocused") m_config.audio.muteOnUnfocused = (val == "true" || val == "1");
                else if (key == "enableCompressedAudio") m_config.audio.enableCompressedAudio = (val == "true" || val == "1");
                else if (key == "launcherMusic") m_config.audio.launcherMusic = (val == "true" || val == "1");
                else if (key == "launcherMusicVolume") m_config.audio.launcherMusicVolume = std::clamp(std::stof(val), 0.0f, 1.0f);
                else if (key == "replacementMusicPack") m_config.audio.replacementMusicPack = val;
            } else if (currentSection == "Controls") {
                if (key == "touchControlsMode") {
                    m_config.controls.touchControlsMode =
                        static_cast<TouchControlsMode>(std::clamp(std::stoi(val), 0, 2));
                    m_config.controls.showTouchControls =
                        (m_config.controls.touchControlsMode != TouchControlsMode::AlwaysOff);
                } else if (key == "showTouchControls") {
                    m_config.controls.showTouchControls = (val == "true" || val == "1");
                    // Only migrate legacy boolean if touchControlsMode wasn't explicitly written.
                    if (!m_config.controls.showTouchControls) {
                        m_config.controls.touchControlsMode = TouchControlsMode::AlwaysOff;
                    }
                } else if (key == "analogToDpad") m_config.controls.analogToDpad = (val == "true" || val == "1");
                else if (key == "analogDeadzone") m_config.controls.analogDeadzone = std::clamp(std::stof(val), 0.08f, 0.85f);
                else if (key == "vibration") m_config.controls.vibration = (val == "true" || val == "1");
                else if (key == "glyphStyle") m_config.controls.glyphStyle = static_cast<GlyphStyle>(std::clamp(std::stoi(val), 0, 5));
            } else if (currentSection == "Gameplay") {
                if (key == "enableQuickLoadouts") m_config.gameplay.enableQuickLoadouts = (val == "true" || val == "1");
                else if (key == "quickLoadoutSlots") m_config.gameplay.quickLoadoutSlots = std::stoi(val);
                else if (key == "fixLuckStat") m_config.gameplay.fixLuckStat = (val == "true" || val == "1");
                else if (key == "farmPitySystem") m_config.gameplay.farmPitySystem = (val == "true" || val == "1");
                else if (key == "soulPityThreshold") m_config.gameplay.soulPityThreshold = std::stoi(val);
                else if (key == "soulDropMultiplier") m_config.gameplay.soulDropMultiplier = std::stof(val);
                else if (key == "itemDropMultiplier") m_config.gameplay.itemDropMultiplier = std::stof(val);
                else if (key == "transparentMiniMap") m_config.gameplay.transparentMiniMap = (val == "true" || val == "1");
                else if (key == "miniMapOpacity") m_config.gameplay.miniMapOpacity = std::stof(val);
                else if (key == "enemySoulIndicators") m_config.gameplay.enemySoulIndicators = (val == "true" || val == "1");
                else if (key == "showEnemyHpBars") m_config.gameplay.showEnemyHpBars = (val == "true" || val == "1");
                else if (key == "showEnemyWeaknesses") m_config.gameplay.showEnemyWeaknesses = (val == "true" || val == "1");
                else if (key == "showInteractiveCastleMap") m_config.gameplay.showInteractiveCastleMap = (val == "true" || val == "1");
                else if (key == "castleMapShowUnvisited") m_config.gameplay.castleMapShowUnvisited = (val == "true" || val == "1");
                else if (key == "castleMapShowPickups") m_config.gameplay.castleMapShowPickups = (val == "true" || val == "1");
                else if (key == "castleMapShowMissingSouls") m_config.gameplay.castleMapShowMissingSouls = (val == "true" || val == "1");
                else if (key == "castleMapShowBosses") m_config.gameplay.castleMapShowBosses = (val == "true" || val == "1");
                else if (key == "castleMapShowSecretWalls") m_config.gameplay.castleMapShowSecretWalls = (val == "true" || val == "1");
                else if (key == "fastDoorTransitions") m_config.gameplay.fastDoorTransitions = (val == "true" || val == "1");
                else if (key == "fastText") m_config.gameplay.fastText = (val == "true" || val == "1");
                else if (key == "cutsceneFastForward") m_config.gameplay.cutsceneFastForward = (val == "true" || val == "1");
                else if (key == "skipIntro") m_config.gameplay.skipIntro = (val == "true" || val == "1");
                else if (key == "skipSeenCutscenes") m_config.gameplay.skipSeenCutscenes = (val == "true" || val == "1");
                else if (key == "deathQuickRetry") m_config.gameplay.deathQuickRetry = (val == "true" || val == "1");
                else if (key == "bossQuickRetry") m_config.gameplay.bossQuickRetry = (val == "true" || val == "1");
                else if (key == "autoSaveOnRoomChange") m_config.gameplay.autoSaveOnRoomChange = (val == "true" || val == "1");
                else if (key == "allowSaveAnywhere") m_config.gameplay.allowSaveAnywhere = (val == "true" || val == "1");
            } else if (currentSection == "Cheats") {
                if (key == "enableCheats") m_config.cheats.enableCheats = (val == "true" || val == "1");
                else if (key == "infiniteHP") m_config.cheats.infiniteHP = (val == "true" || val == "1");
                else if (key == "infiniteMP") m_config.cheats.infiniteMP = (val == "true" || val == "1");
                else if (key == "invincibility") m_config.cheats.invincibility = (val == "true" || val == "1");
                else if (key == "oneHitKill") m_config.cheats.oneHitKill = (val == "true" || val == "1");
                else if (key == "guaranteedSouls") m_config.cheats.guaranteedSouls = (val == "true" || val == "1");
                else if (key == "freezeEnemies") m_config.cheats.freezeEnemies = (val == "true" || val == "1");
                else if (key == "noclip") m_config.cheats.noclip = (val == "true" || val == "1");
                else if (key == "expMultiplier") m_config.cheats.expMultiplier = std::stof(val);
                else if (key == "targetLevel") m_config.cheats.targetLevel = std::stoi(val);
            } else if (currentSection == "SaveStates") {
                if (key == "currentSlot") m_config.saveStates.currentSlot = std::clamp(std::stoi(val), 0, 9);
                else if (key == "generateThumbnails") m_config.saveStates.generateThumbnails = (val == "true" || val == "1");
                else if (key == "autoSaveOnExit") m_config.saveStates.autoSaveOnExit = (val == "true" || val == "1");
                else if (key == "showSaveStateBrowser") m_config.saveStates.showSaveStateBrowser = (val == "true" || val == "1");
            } else if (currentSection == "Rewind") {
                if (key == "enableRewind") m_config.rewind.enableRewind = (val == "true" || val == "1");
                else if (key == "bufferDurationSeconds") m_config.rewind.bufferDurationSeconds = std::stoi(val);
            } else if (currentSection == "Accessibility") {
                if (key == "uiScale") m_config.accessibility.uiScale = std::clamp(std::stof(val), 0.75f, 2.0f);
                else if (key == "textScale") m_config.accessibility.textScale = std::clamp(std::stof(val), 0.75f, 2.0f);
                else if (key == "reduceFlashing") m_config.accessibility.reduceFlashing = (val == "true" || val == "1");
                else if (key == "reduceScreenShake") m_config.accessibility.reduceScreenShake = (val == "true" || val == "1");
                else if (key == "highContrastMode") m_config.accessibility.highContrastMode = (val == "true" || val == "1");
                else if (key == "holdToTurbo") m_config.accessibility.holdToTurbo = (val == "true" || val == "1");
                else if (key == "steamDeckAutoOptimize") m_config.accessibility.steamDeckAutoOptimize = (val == "true" || val == "1");
            } else if (currentSection == "Achievements") {
                if (key == "enableAchievements") m_config.achievements.enableAchievements = (val == "true" || val == "1");
                else if (key == "showUnlockToasts") m_config.achievements.showUnlockToasts = (val == "true" || val == "1");
            } else if (currentSection == "Developer") {
                if (key == "showFps") m_config.developer.showFps = (val == "true" || val == "1");
                else if (key == "showHitboxes") m_config.developer.showHitboxes = (val == "true" || val == "1");
                else if (key == "showQuickOverlay") m_config.developer.showQuickOverlay = (val == "true" || val == "1");
                else if (key == "showPerfProfiler") m_config.developer.showPerfProfiler = (val == "true" || val == "1");
                else if (key == "enableCrashDumps") m_config.developer.enableCrashDumps = (val == "true" || val == "1");
            } else if (currentSection == "Mods") {
                if (key == "enableMods") m_config.mods.enableMods = (val == "true" || val == "1");
                else if (key == "modsDirectory") m_config.mods.modsDirectory = val;
                else if (key.rfind("mod.", 0) == 0 && key.size() > 4) {
                    m_config.mods.modEnabledOverrides[key.substr(4)] = (val == "true" || val == "1");
                }
            } else if (currentSection == "Practice") {
                if (key == "enablePracticeTools") m_config.practice.enablePracticeTools = (val == "true" || val == "1");
                else if (key == "enableDebugMenus") m_config.practice.enableDebugMenus = (val == "true" || val == "1");
                else if (key == "selectedWarpPreset") m_config.practice.selectedWarpPreset = std::stoi(val);
            } else if (currentSection == "Randomizer") {
                if (key == "enableRandomizer") m_config.randomizer.enableRandomizer = (val == "true" || val == "1");
                else if (key == "seed") m_config.randomizer.seed = static_cast<uint32_t>(std::stoul(val));
                else if (key == "randomizeEnemies") m_config.randomizer.randomizeEnemies = (val == "true" || val == "1");
                else if (key == "randomizeSoulDrops") m_config.randomizer.randomizeSoulDrops = (val == "true" || val == "1");
                else if (key == "randomizeItemPickups") m_config.randomizer.randomizeItemPickups = (val == "true" || val == "1");
                else if (key == "safeLogic") m_config.randomizer.safeLogic = (val == "true" || val == "1");
            } else if (currentSection == "Network") {
                if (key == "enableSoulTradeNet") m_config.network.enableSoulTradeNet = (val == "true" || val == "1");
                else if (key == "isHost") m_config.network.isHost = (val == "true" || val == "1");
                else if (key == "hostAddress") m_config.network.hostAddress = val;
                else if (key == "port") m_config.network.port = std::stoi(val);
            }
        }
    }

    return true;
}

bool ConfigSystem::SaveToFile(const std::string& configPath) const {
    std::ofstream file(configPath);
    if (!file.is_open()) return false;

    file << "# AriaRecomp Configuration File\n\n";

    file << "[Paths]\n";
    file << "romPath = " << m_config.paths.romPath << "\n";
    file << "biosPath = " << m_config.paths.biosPath << "\n";
    file << "saveDirectory = " << m_config.paths.saveDirectory << "\n";
    if (m_config.paths.promptRomPickerOnLaunch) {
        file << "promptRomPickerOnLaunch = true\n";
    }
    file << "showLauncherOnLaunch = " << (m_config.paths.showLauncherOnLaunch ? "true" : "false") << "\n";
    file << "\n";

    file << "[Display]\n";
    file << "windowWidth = " << m_config.display.windowWidth << "\n";
    file << "windowHeight = " << m_config.display.windowHeight << "\n";
    file << "fullscreen = " << (m_config.display.fullscreen ? "true" : "false") << "\n";
    file << "borderless = " << (m_config.display.borderless ? "true" : "false") << "\n";
    file << "vsync = " << (m_config.display.vsync ? "true" : "false") << "\n";
    file << "targetRefreshRate = " << m_config.display.targetRefreshRate << "\n";
    file << "frameInterpolation = " << (m_config.display.frameInterpolation ? "true" : "false") << "\n";
    file << "integerScaling = " << (m_config.display.integerScaling ? "true" : "false") << "\n";
    file << "screenScaleMode = " << static_cast<int>(m_config.display.screenScaleMode) << "\n";
    file << "aspectRatio = " << static_cast<int>(m_config.display.aspectRatio) << "\n";
    file << "colorMode = " << static_cast<int>(m_config.display.colorMode) << "\n";
    file << "displayFilter = " << static_cast<int>(m_config.display.displayFilter) << "\n\n";

    file << "[Graphics]\n";
    file << "adaptiveWidescreen = " << (m_config.graphics.adaptiveWidescreen ? "true" : "false") << "\n";
    file << "hdBackgrounds = " << (m_config.graphics.hdBackgrounds ? "true" : "false") << "\n";
    file << "hdFonts = " << (m_config.graphics.hdFonts ? "true" : "false") << "\n";
    file << "hdDialogueBox = " << (m_config.graphics.hdDialogueBox ? "true" : "false") << "\n";
    file << "hdUI = " << (m_config.graphics.hdUI ? "true" : "false") << "\n";
    file << "enableHdPack = " << (m_config.graphics.enableHdPack ? "true" : "false") << "\n";
    file << "activeHdPackName = " << m_config.graphics.activeHdPackName << "\n";
    file << "hdPacksDirectory = " << m_config.graphics.hdPacksDirectory << "\n";
    file << "hdPackSprites = " << (m_config.graphics.hdPackSprites ? "true" : "false") << "\n";
    file << "hdPackBackgrounds = " << (m_config.graphics.hdPackBackgrounds ? "true" : "false") << "\n";
    file << "hdPackUi = " << (m_config.graphics.hdPackUi ? "true" : "false") << "\n";
    file << "hdPackFonts = " << (m_config.graphics.hdPackFonts ? "true" : "false") << "\n";
    file << "hdPackLinearFilter = " << (m_config.graphics.hdPackLinearFilter ? "true" : "false") << "\n";
    file << "hdPackMaskNativeOam = " << (m_config.graphics.hdPackMaskNativeOam ? "true" : "false") << "\n";
    file << "hdPackDumpLiveAssets = " << (m_config.graphics.hdPackDumpLiveAssets ? "true" : "false") << "\n";
    file << "enableCustomTtfFont = " << (m_config.graphics.enableCustomTtfFont ? "true" : "false") << "\n";
    file << "customTtfFontPath = " << m_config.graphics.customTtfFontPath << "\n";
    file << "customTtfSizePx = " << m_config.graphics.customTtfSizePx << "\n\n";

    file << "[Audio]\n";
    file << "mode = " << static_cast<int>(m_config.audio.mode) << "\n";
    file << "masterVolume = " << m_config.audio.masterVolume << "\n";
    file << "musicVolume = " << m_config.audio.musicVolume << "\n";
    file << "sfxVolume = " << m_config.audio.sfxVolume << "\n";
    file << "muteOnUnfocused = " << (m_config.audio.muteOnUnfocused ? "true" : "false") << "\n";
    file << "enableCompressedAudio = " << (m_config.audio.enableCompressedAudio ? "true" : "false") << "\n";
    file << "launcherMusic = " << (m_config.audio.launcherMusic ? "true" : "false") << "\n";
    file << "launcherMusicVolume = " << m_config.audio.launcherMusicVolume << "\n";
    file << "replacementMusicPack = " << m_config.audio.replacementMusicPack << "\n\n";

    file << "[Controls]\n";
    file << "touchControlsMode = " << static_cast<int>(m_config.controls.touchControlsMode) << "\n";
    file << "showTouchControls = " << (m_config.controls.touchControlsMode != TouchControlsMode::AlwaysOff ? "true" : "false") << "\n";
    file << "analogToDpad = " << (m_config.controls.analogToDpad ? "true" : "false") << "\n";
    file << "analogDeadzone = " << m_config.controls.analogDeadzone << "\n";
    file << "vibration = " << (m_config.controls.vibration ? "true" : "false") << "\n";
    file << "glyphStyle = " << static_cast<int>(m_config.controls.glyphStyle) << "\n\n";

    file << "[Gameplay]\n";
    file << "enableQuickLoadouts = " << (m_config.gameplay.enableQuickLoadouts ? "true" : "false") << "\n";
    file << "quickLoadoutSlots = " << m_config.gameplay.quickLoadoutSlots << "\n";
    file << "fixLuckStat = " << (m_config.gameplay.fixLuckStat ? "true" : "false") << "\n";
    file << "farmPitySystem = " << (m_config.gameplay.farmPitySystem ? "true" : "false") << "\n";
    file << "soulPityThreshold = " << m_config.gameplay.soulPityThreshold << "\n";
    file << "soulDropMultiplier = " << m_config.gameplay.soulDropMultiplier << "\n";
    file << "itemDropMultiplier = " << m_config.gameplay.itemDropMultiplier << "\n";
    file << "transparentMiniMap = " << (m_config.gameplay.transparentMiniMap ? "true" : "false") << "\n";
    file << "miniMapOpacity = " << m_config.gameplay.miniMapOpacity << "\n";
    file << "enemySoulIndicators = " << (m_config.gameplay.enemySoulIndicators ? "true" : "false") << "\n";
    file << "showEnemyHpBars = " << (m_config.gameplay.showEnemyHpBars ? "true" : "false") << "\n";
    file << "showEnemyWeaknesses = " << (m_config.gameplay.showEnemyWeaknesses ? "true" : "false") << "\n";
    file << "showInteractiveCastleMap = " << (m_config.gameplay.showInteractiveCastleMap ? "true" : "false") << "\n";
    file << "castleMapShowUnvisited = " << (m_config.gameplay.castleMapShowUnvisited ? "true" : "false") << "\n";
    file << "castleMapShowPickups = " << (m_config.gameplay.castleMapShowPickups ? "true" : "false") << "\n";
    file << "castleMapShowMissingSouls = " << (m_config.gameplay.castleMapShowMissingSouls ? "true" : "false") << "\n";
    file << "castleMapShowBosses = " << (m_config.gameplay.castleMapShowBosses ? "true" : "false") << "\n";
    file << "castleMapShowSecretWalls = " << (m_config.gameplay.castleMapShowSecretWalls ? "true" : "false") << "\n";
    file << "fastDoorTransitions = " << (m_config.gameplay.fastDoorTransitions ? "true" : "false") << "\n";
    file << "fastText = " << (m_config.gameplay.fastText ? "true" : "false") << "\n";
    file << "cutsceneFastForward = " << (m_config.gameplay.cutsceneFastForward ? "true" : "false") << "\n";
    file << "skipIntro = " << (m_config.gameplay.skipIntro ? "true" : "false") << "\n";
    file << "skipSeenCutscenes = " << (m_config.gameplay.skipSeenCutscenes ? "true" : "false") << "\n";
    file << "deathQuickRetry = " << (m_config.gameplay.deathQuickRetry ? "true" : "false") << "\n";
    file << "bossQuickRetry = " << (m_config.gameplay.bossQuickRetry ? "true" : "false") << "\n";
    file << "autoSaveOnRoomChange = " << (m_config.gameplay.autoSaveOnRoomChange ? "true" : "false") << "\n";
    file << "allowSaveAnywhere = " << (m_config.gameplay.allowSaveAnywhere ? "true" : "false") << "\n\n";

    file << "[Cheats]\n";
    file << "enableCheats = " << (m_config.cheats.enableCheats ? "true" : "false") << "\n";
    file << "infiniteHP = " << (m_config.cheats.infiniteHP ? "true" : "false") << "\n";
    file << "infiniteMP = " << (m_config.cheats.infiniteMP ? "true" : "false") << "\n";
    file << "invincibility = " << (m_config.cheats.invincibility ? "true" : "false") << "\n";
    file << "oneHitKill = " << (m_config.cheats.oneHitKill ? "true" : "false") << "\n";
    file << "guaranteedSouls = " << (m_config.cheats.guaranteedSouls ? "true" : "false") << "\n";
    file << "freezeEnemies = " << (m_config.cheats.freezeEnemies ? "true" : "false") << "\n";
    file << "noclip = " << (m_config.cheats.noclip ? "true" : "false") << "\n";
    file << "expMultiplier = " << m_config.cheats.expMultiplier << "\n";
    file << "targetLevel = " << m_config.cheats.targetLevel << "\n\n";

    file << "[SaveStates]\n";
    file << "currentSlot = " << m_config.saveStates.currentSlot << "\n";
    file << "generateThumbnails = " << (m_config.saveStates.generateThumbnails ? "true" : "false") << "\n";
    file << "autoSaveOnExit = " << (m_config.saveStates.autoSaveOnExit ? "true" : "false") << "\n";
    file << "showSaveStateBrowser = " << (m_config.saveStates.showSaveStateBrowser ? "true" : "false") << "\n\n";

    file << "[Rewind]\n";
    file << "enableRewind = " << (m_config.rewind.enableRewind ? "true" : "false") << "\n";
    file << "bufferDurationSeconds = " << m_config.rewind.bufferDurationSeconds << "\n\n";

    file << "[Accessibility]\n";
    file << "uiScale = " << m_config.accessibility.uiScale << "\n";
    file << "textScale = " << m_config.accessibility.textScale << "\n";
    file << "reduceFlashing = " << (m_config.accessibility.reduceFlashing ? "true" : "false") << "\n";
    file << "reduceScreenShake = " << (m_config.accessibility.reduceScreenShake ? "true" : "false") << "\n";
    file << "highContrastMode = " << (m_config.accessibility.highContrastMode ? "true" : "false") << "\n";
    file << "holdToTurbo = " << (m_config.accessibility.holdToTurbo ? "true" : "false") << "\n";
    file << "steamDeckAutoOptimize = " << (m_config.accessibility.steamDeckAutoOptimize ? "true" : "false") << "\n\n";

    file << "[Achievements]\n";
    file << "enableAchievements = " << (m_config.achievements.enableAchievements ? "true" : "false") << "\n";
    file << "showUnlockToasts = " << (m_config.achievements.showUnlockToasts ? "true" : "false") << "\n\n";

    file << "[Developer]\n";
    file << "showFps = " << (m_config.developer.showFps ? "true" : "false") << "\n";
    file << "showHitboxes = " << (m_config.developer.showHitboxes ? "true" : "false") << "\n";
    file << "showQuickOverlay = " << (m_config.developer.showQuickOverlay ? "true" : "false") << "\n";
    file << "showPerfProfiler = " << (m_config.developer.showPerfProfiler ? "true" : "false") << "\n";
    file << "enableCrashDumps = " << (m_config.developer.enableCrashDumps ? "true" : "false") << "\n\n";

    file << "[Mods]\n";
    file << "enableMods = " << (m_config.mods.enableMods ? "true" : "false") << "\n";
    file << "modsDirectory = " << m_config.mods.modsDirectory << "\n";
    {
        std::vector<std::string> keys;
        keys.reserve(m_config.mods.modEnabledOverrides.size());
        for (const auto& [modId, _] : m_config.mods.modEnabledOverrides) {
            keys.push_back(modId);
        }
        std::sort(keys.begin(), keys.end());
        for (const auto& modId : keys) {
            file << "mod." << modId << " = "
                 << (m_config.mods.modEnabledOverrides.at(modId) ? "true" : "false") << "\n";
        }
    }
    file << "\n";

    file << "[Practice]\n";
    file << "enablePracticeTools = " << (m_config.practice.enablePracticeTools ? "true" : "false") << "\n";
    file << "enableDebugMenus = " << (m_config.practice.enableDebugMenus ? "true" : "false") << "\n";
    file << "selectedWarpPreset = " << m_config.practice.selectedWarpPreset << "\n\n";

    file << "[Randomizer]\n";
    file << "enableRandomizer = " << (m_config.randomizer.enableRandomizer ? "true" : "false") << "\n";
    file << "seed = " << m_config.randomizer.seed << "\n";
    file << "randomizeEnemies = " << (m_config.randomizer.randomizeEnemies ? "true" : "false") << "\n";
    file << "randomizeSoulDrops = " << (m_config.randomizer.randomizeSoulDrops ? "true" : "false") << "\n";
    file << "randomizeItemPickups = " << (m_config.randomizer.randomizeItemPickups ? "true" : "false") << "\n";
    file << "safeLogic = " << (m_config.randomizer.safeLogic ? "true" : "false") << "\n\n";

    file << "[Network]\n";
    file << "enableSoulTradeNet = " << (m_config.network.enableSoulTradeNet ? "true" : "false") << "\n";
    file << "isHost = " << (m_config.network.isHost ? "true" : "false") << "\n";
    file << "hostAddress = " << m_config.network.hostAddress << "\n";
    file << "port = " << m_config.network.port << "\n";

    return true;
}

} // namespace aria::config
