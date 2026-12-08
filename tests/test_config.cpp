#undef NDEBUG
#include <iostream>
#include <cassert>
#include <cmath>
#include <cstdio>
#include "../src/config/config_system.hpp"

void TestDefaultConfig() {
    auto& cfg = aria::config::ConfigSystem::Get();
    cfg.ResetToDefaults();

    assert(cfg.GetConfig().display.windowWidth == 960);
    assert(cfg.GetConfig().display.windowHeight == 640);
    assert(cfg.GetConfig().display.vsync == true);
    assert(cfg.GetConfig().display.integerScaling == false);
    assert(cfg.GetConfig().display.aspectRatio == aria::config::AspectRatioMode::Widescreen_16_9);
    assert(cfg.GetConfig().display.screenScaleMode == aria::config::ScreenScaleMode::FitScreen);
    assert(cfg.GetConfig().controls.analogToDpad == true);
    assert(std::fabs(cfg.GetConfig().controls.analogDeadzone - 0.25f) < 0.001f);
#if defined(__ANDROID__)
    assert(cfg.GetConfig().controls.touchControlsMode == aria::config::TouchControlsMode::Auto);
    assert(cfg.GetConfig().controls.showTouchControls == true);
    assert(cfg.GetConfig().paths.showLauncherOnLaunch == true);
#else
    assert(cfg.GetConfig().controls.touchControlsMode == aria::config::TouchControlsMode::AlwaysOff);
    assert(cfg.GetConfig().controls.showTouchControls == false);
    assert(cfg.GetConfig().paths.showLauncherOnLaunch == false);
#endif
    assert(cfg.GetConfig().audio.mode == aria::config::AudioMode::Authentic);
    assert(cfg.GetConfig().audio.musicVolume == 1.0f);
    assert(cfg.GetConfig().audio.sfxVolume == 1.0f);
    assert(cfg.GetConfig().audio.launcherMusic == true);
    assert(std::fabs(cfg.GetConfig().audio.launcherMusicVolume - 0.70f) < 0.001f);
    assert(cfg.GetConfig().audio.replacementMusicPack == "default_ost");
    assert(cfg.GetConfig().gameplay.showEnemyHpBars == false);
    assert(cfg.GetConfig().gameplay.showEnemyWeaknesses == false);
    assert(cfg.GetConfig().gameplay.showInteractiveCastleMap == false);
    assert(cfg.GetConfig().gameplay.castleMapShowUnvisited == true);
    assert(cfg.GetConfig().gameplay.castleMapShowPickups == true);
    assert(cfg.GetConfig().gameplay.castleMapShowMissingSouls == true);
    assert(cfg.GetConfig().gameplay.castleMapShowBosses == true);
    assert(cfg.GetConfig().gameplay.castleMapShowSecretWalls == true);
    assert(cfg.GetConfig().developer.showHitboxes == false);
    assert(cfg.GetConfig().developer.showQuickOverlay == false);
    assert(cfg.GetConfig().developer.showPerfProfiler == false);
    assert(cfg.GetConfig().developer.enableCrashDumps == true);
    assert(cfg.GetConfig().accessibility.reduceFlashing == false);
    assert(cfg.GetConfig().accessibility.reduceScreenShake == false);
    assert(cfg.GetConfig().accessibility.highContrastMode == false);
    assert(cfg.GetConfig().accessibility.steamDeckAutoOptimize == true);
    assert(cfg.GetConfig().achievements.enableAchievements == true);
    assert(cfg.GetConfig().achievements.showUnlockToasts == true);
    assert(cfg.GetConfig().audio.enableCompressedAudio == true);
    assert(cfg.GetConfig().mods.enableMods == false);
    assert(cfg.GetConfig().practice.enablePracticeTools == false);
    assert(cfg.GetConfig().practice.enableDebugMenus == false);
    assert(cfg.GetConfig().randomizer.enableRandomizer == false);
    assert(cfg.GetConfig().network.enableSoulTradeNet == false);
    assert(cfg.GetConfig().rewind.enableRewind == true);
    assert(cfg.GetConfig().rewind.bufferDurationSeconds == 10);
    assert(cfg.GetConfig().cheats.enableCheats == false);
    assert(cfg.GetConfig().paths.promptRomPickerOnLaunch == false);

    std::cout << "[PASS] TestDefaultConfig\n";
}

void TestConfigSaveLoadRoundtrip() {
    auto& cfg = aria::config::ConfigSystem::Get();
    cfg.ResetToDefaults();

    // Modify values across Display, Audio, Gameplay, and Developer sections
    cfg.GetConfig().paths.promptRomPickerOnLaunch = true;
    cfg.GetConfig().paths.showLauncherOnLaunch = true;
    cfg.GetConfig().display.windowWidth = 1920;
    cfg.GetConfig().display.windowHeight = 1080;
    cfg.GetConfig().display.targetRefreshRate = 144;
    cfg.GetConfig().display.frameInterpolation = true;
    cfg.GetConfig().display.integerScaling = true;
    cfg.GetConfig().display.aspectRatio = aria::config::AspectRatioMode::Authentic_3_2;
    cfg.GetConfig().display.screenScaleMode = aria::config::ScreenScaleMode::FillStretch;
    cfg.GetConfig().controls.analogToDpad = false;
    cfg.GetConfig().controls.analogDeadzone = 0.40f;
    cfg.GetConfig().controls.touchControlsMode = aria::config::TouchControlsMode::AlwaysOn;
    cfg.GetConfig().controls.showTouchControls = true;
    cfg.GetConfig().graphics.enableHdPack = true;
    cfg.GetConfig().graphics.activeHdPackName = "gothic_4x";
    cfg.GetConfig().graphics.hdPacksDirectory = "custom_hd_packs";
    cfg.GetConfig().graphics.hdPackSprites = false;
    cfg.GetConfig().graphics.hdPackBackgrounds = true;
    cfg.GetConfig().graphics.hdPackUi = false;
    cfg.GetConfig().graphics.hdPackFonts = false;
    cfg.GetConfig().graphics.hdPackLinearFilter = false;
    cfg.GetConfig().graphics.hdPackMaskNativeOam = false;
    cfg.GetConfig().graphics.hdPackDumpLiveAssets = true;
    cfg.GetConfig().graphics.enableCustomTtfFont = false;
    cfg.GetConfig().graphics.customTtfFontPath = "fonts/castlevania.ttf";
    cfg.GetConfig().graphics.customTtfSizePx = 32.0f;
    cfg.GetConfig().audio.mode = aria::config::AudioMode::Replacement;
    cfg.GetConfig().audio.musicVolume = 0.65f;
    cfg.GetConfig().audio.sfxVolume = 0.9f;
    cfg.GetConfig().audio.launcherMusic = false;
    cfg.GetConfig().audio.launcherMusicVolume = 0.45f;
    cfg.GetConfig().audio.replacementMusicPack = "orchestral_ost";
    cfg.GetConfig().audio.enableCompressedAudio = false;
    cfg.GetConfig().gameplay.fastText = true;
    cfg.GetConfig().gameplay.soulDropMultiplier = 2.5f;
    cfg.GetConfig().gameplay.showEnemyHpBars = true;
    cfg.GetConfig().gameplay.showEnemyWeaknesses = true;
    cfg.GetConfig().gameplay.showInteractiveCastleMap = true;
    cfg.GetConfig().gameplay.castleMapShowUnvisited = false;
    cfg.GetConfig().gameplay.castleMapShowPickups = false;
    cfg.GetConfig().gameplay.castleMapShowMissingSouls = false;
    cfg.GetConfig().gameplay.castleMapShowBosses = false;
    cfg.GetConfig().gameplay.castleMapShowSecretWalls = false;
    cfg.GetConfig().gameplay.deathQuickRetry = true;
    cfg.GetConfig().gameplay.bossQuickRetry = true;
    cfg.GetConfig().gameplay.autoSaveOnRoomChange = true;
    cfg.GetConfig().gameplay.allowSaveAnywhere = true;
    cfg.GetConfig().gameplay.skipIntro = true;
    cfg.GetConfig().gameplay.skipSeenCutscenes = true;
    cfg.GetConfig().cheats.freezeEnemies = true;
    cfg.GetConfig().cheats.noclip = true;
    cfg.GetConfig().saveStates.currentSlot = 4;
    cfg.GetConfig().saveStates.generateThumbnails = false;
    cfg.GetConfig().saveStates.showSaveStateBrowser = true;
    cfg.GetConfig().developer.showHitboxes = true;
    cfg.GetConfig().developer.showQuickOverlay = true;
    cfg.GetConfig().developer.showPerfProfiler = true;
    cfg.GetConfig().developer.enableCrashDumps = false;
    cfg.GetConfig().accessibility.uiScale = 1.4f;
    cfg.GetConfig().accessibility.textScale = 1.3f;
    cfg.GetConfig().accessibility.reduceFlashing = true;
    cfg.GetConfig().accessibility.reduceScreenShake = true;
    cfg.GetConfig().accessibility.highContrastMode = true;
    cfg.GetConfig().accessibility.holdToTurbo = true;
    cfg.GetConfig().accessibility.steamDeckAutoOptimize = false;
    cfg.GetConfig().achievements.enableAchievements = false;
    cfg.GetConfig().achievements.showUnlockToasts = false;
    cfg.GetConfig().mods.enableMods = true;
    cfg.GetConfig().mods.modsDirectory = "custom_mods";
    cfg.GetConfig().mods.modEnabledOverrides["hd_pack"] = true;
    cfg.GetConfig().practice.enablePracticeTools = true;
    cfg.GetConfig().practice.enableDebugMenus = true;
    cfg.GetConfig().practice.selectedWarpPreset = 11;
    cfg.GetConfig().randomizer.enableRandomizer = true;
    cfg.GetConfig().randomizer.seed = 987654321u;
    cfg.GetConfig().randomizer.randomizeEnemies = false;
    cfg.GetConfig().network.enableSoulTradeNet = true;
    cfg.GetConfig().network.isHost = false;
    cfg.GetConfig().network.hostAddress = "192.168.1.50";
    cfg.GetConfig().network.port = 19999;

    const std::string tempFile = "test_config_temp.ini";
    bool saved = cfg.SaveToFile(tempFile);
    assert(saved);

    // Reset and reload
    cfg.ResetToDefaults();
    assert(cfg.GetConfig().display.windowWidth == 960);
    assert(cfg.GetConfig().developer.showHitboxes == false);

    bool loaded = cfg.LoadFromFile(tempFile);
    assert(loaded);

    assert(cfg.GetConfig().paths.promptRomPickerOnLaunch == true);
    assert(cfg.GetConfig().paths.showLauncherOnLaunch == true);
    assert(cfg.GetConfig().display.windowWidth == 1920);
    assert(cfg.GetConfig().display.windowHeight == 1080);
    assert(cfg.GetConfig().display.targetRefreshRate == 144);
    assert(cfg.GetConfig().display.frameInterpolation == true);
    assert(cfg.GetConfig().display.integerScaling == true);
    assert(cfg.GetConfig().display.aspectRatio == aria::config::AspectRatioMode::Authentic_3_2);
    assert(cfg.GetConfig().display.screenScaleMode == aria::config::ScreenScaleMode::FillStretch);
    assert(cfg.GetConfig().controls.analogToDpad == false);
    assert(std::fabs(cfg.GetConfig().controls.analogDeadzone - 0.40f) < 0.001f);
    assert(cfg.GetConfig().controls.touchControlsMode == aria::config::TouchControlsMode::AlwaysOn);
    assert(cfg.GetConfig().controls.showTouchControls == true);
    assert(cfg.GetConfig().graphics.enableHdPack == true);
    assert(cfg.GetConfig().graphics.activeHdPackName == "gothic_4x");
    assert(cfg.GetConfig().graphics.hdPacksDirectory == "custom_hd_packs");
    assert(cfg.GetConfig().graphics.hdPackSprites == false);
    assert(cfg.GetConfig().graphics.hdPackBackgrounds == true);
    assert(cfg.GetConfig().graphics.hdPackUi == false);
    assert(cfg.GetConfig().graphics.hdPackFonts == false);
    assert(cfg.GetConfig().graphics.hdPackLinearFilter == false);
    assert(cfg.GetConfig().graphics.hdPackMaskNativeOam == false);
    assert(cfg.GetConfig().graphics.hdPackDumpLiveAssets == true);
    assert(cfg.GetConfig().graphics.enableCustomTtfFont == false);
    assert(cfg.GetConfig().graphics.customTtfFontPath == "fonts/castlevania.ttf");
    assert(std::fabs(cfg.GetConfig().graphics.customTtfSizePx - 32.0f) < 0.01f);
    assert(cfg.GetConfig().audio.mode == aria::config::AudioMode::Replacement);
    assert(std::fabs(cfg.GetConfig().audio.musicVolume - 0.65f) < 0.001f);
    assert(std::fabs(cfg.GetConfig().audio.sfxVolume - 0.9f) < 0.001f);
    assert(cfg.GetConfig().audio.launcherMusic == false);
    assert(std::fabs(cfg.GetConfig().audio.launcherMusicVolume - 0.45f) < 0.001f);
    assert(cfg.GetConfig().audio.replacementMusicPack == "orchestral_ost");
    assert(cfg.GetConfig().audio.enableCompressedAudio == false);
    assert(cfg.GetConfig().gameplay.fastText == true);
    assert(cfg.GetConfig().gameplay.soulDropMultiplier == 2.5f);
    assert(cfg.GetConfig().gameplay.showEnemyHpBars == true);
    assert(cfg.GetConfig().gameplay.showEnemyWeaknesses == true);
    assert(cfg.GetConfig().gameplay.showInteractiveCastleMap == true);
    assert(cfg.GetConfig().gameplay.castleMapShowUnvisited == false);
    assert(cfg.GetConfig().gameplay.castleMapShowPickups == false);
    assert(cfg.GetConfig().gameplay.castleMapShowMissingSouls == false);
    assert(cfg.GetConfig().gameplay.castleMapShowBosses == false);
    assert(cfg.GetConfig().gameplay.castleMapShowSecretWalls == false);
    assert(cfg.GetConfig().gameplay.deathQuickRetry == true);
    assert(cfg.GetConfig().gameplay.bossQuickRetry == true);
    assert(cfg.GetConfig().gameplay.autoSaveOnRoomChange == true);
    assert(cfg.GetConfig().gameplay.allowSaveAnywhere == true);
    assert(cfg.GetConfig().gameplay.skipIntro == true);
    assert(cfg.GetConfig().gameplay.skipSeenCutscenes == true);
    assert(cfg.GetConfig().cheats.freezeEnemies == true);
    assert(cfg.GetConfig().cheats.noclip == true);
    assert(cfg.GetConfig().saveStates.currentSlot == 4);
    assert(cfg.GetConfig().saveStates.generateThumbnails == false);
    assert(cfg.GetConfig().saveStates.showSaveStateBrowser == true);
    assert(cfg.GetConfig().developer.showHitboxes == true);
    assert(cfg.GetConfig().developer.showQuickOverlay == true);
    assert(cfg.GetConfig().developer.showPerfProfiler == true);
    assert(cfg.GetConfig().developer.enableCrashDumps == false);
    assert(std::fabs(cfg.GetConfig().accessibility.uiScale - 1.4f) < 0.01f);
    assert(std::fabs(cfg.GetConfig().accessibility.textScale - 1.3f) < 0.01f);
    assert(cfg.GetConfig().accessibility.reduceFlashing == true);
    assert(cfg.GetConfig().accessibility.reduceScreenShake == true);
    assert(cfg.GetConfig().accessibility.highContrastMode == true);
    assert(cfg.GetConfig().accessibility.holdToTurbo == true);
    assert(cfg.GetConfig().accessibility.steamDeckAutoOptimize == false);
    assert(cfg.GetConfig().achievements.enableAchievements == false);
    assert(cfg.GetConfig().achievements.showUnlockToasts == false);
    assert(cfg.GetConfig().mods.enableMods == true);
    assert(cfg.GetConfig().mods.modsDirectory == "custom_mods");
    assert(cfg.GetConfig().mods.modEnabledOverrides.at("hd_pack") == true);
    assert(cfg.GetConfig().practice.enablePracticeTools == true);
    assert(cfg.GetConfig().practice.enableDebugMenus == true);
    assert(cfg.GetConfig().practice.selectedWarpPreset == 11);
    assert(cfg.GetConfig().randomizer.enableRandomizer == true);
    assert(cfg.GetConfig().randomizer.seed == 987654321u);
    assert(cfg.GetConfig().randomizer.randomizeEnemies == false);
    assert(cfg.GetConfig().network.enableSoulTradeNet == true);
    assert(cfg.GetConfig().network.isHost == false);
    assert(cfg.GetConfig().network.hostAddress == "192.168.1.50");
    assert(cfg.GetConfig().network.port == 19999);

    std::remove(tempFile.c_str());
    std::cout << "[PASS] TestConfigSaveLoadRoundtrip\n";
}

int main() {
    std::cout << "--- Running ConfigSystem Unit Tests ---\n";
    TestDefaultConfig();
    TestConfigSaveLoadRoundtrip();
    std::cout << "--- All ConfigSystem Tests Passed! ---\n";
    return 0;
}
