#include "ui/settings_rows.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/audio_system.hpp"
#include "config/config_system.hpp"
#include "gameplay/achievement_system.hpp"
#include "gameplay/cheat_system.hpp"
#include "gameplay/grant_system.hpp"
#include "gameplay/practice_randomizer.hpp"
#include "gameplay/qol_system.hpp"
#include "graphics/frame_interpolation.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "graphics/hd_font_renderer.hpp"
#include "mods/mod_manager.hpp"
#include "net/soul_trade_net.hpp"
#include "platform/accessibility_deck.hpp"
#include "platform/diagnostics.hpp"
#include "platform/rom_picker.hpp"
#include "state/save_state_browser.hpp"
#include "ui/rom_picker_ui.hpp"

#include "host_window.h"
#include "recomp_runtime_ui.h"

namespace aria::ui {
namespace {

std::string& ConfigSavePath() {
    static std::string path = "aria_config.ini";
    return path;
}

void PushConfigToSystems() {
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    aria::gameplay::CheatSystem::Get().SetConfig(cfg.cheats);
    aria::gameplay::QolSystem::Get().SetConfig(cfg.gameplay);
    aria::audio::AudioSystem::Get().SetConfig(cfg.audio);
    aria::mods::ModManager::Get().SetConfig(cfg.mods);
    aria::gameplay::PracticeRandomizer::Get().SetPracticeConfig(cfg.practice);
    aria::gameplay::PracticeRandomizer::Get().SetRandomizerConfig(cfg.randomizer);
    aria::graphics::FrameInterpolation::Get().SetEnabled(
        cfg.display.frameInterpolation, cfg.display.targetRefreshRate);
    aria::graphics::HdAssetPackManager::Get().SetConfig(cfg.graphics);
    aria::net::SoulTradeNet::Get().SetConfig(cfg.network);
    aria::platform::AccessibilityAndDeck::Get().SetConfig(cfg.accessibility);
    aria::gameplay::AchievementSystem::Get().SetConfig(cfg.achievements);
    aria::state::SaveStateBrowser::Get().SetGenerateThumbnails(cfg.saveStates.generateThumbnails);
    gbarecomp::HostWindow::set_active_touch_controls_mode(static_cast<int>(cfg.controls.touchControlsMode));
    gbarecomp::HostWindow::set_active_analog_to_dpad(cfg.controls.analogToDpad);
    gbarecomp::HostWindow::set_active_analog_deadzone(cfg.controls.analogDeadzone);
    gbarecomp::HostWindow::set_active_screen_fit_mode(static_cast<int>(cfg.display.screenScaleMode));
    gbarecomp::HostWindow::set_active_integer_scaling(cfg.display.integerScaling);
    const std::filesystem::path cfgDir = std::filesystem::path(ConfigSavePath()).parent_path();
    const std::filesystem::path crashPath = cfgDir.empty() ? std::filesystem::path("aria_crash.log")
                                                           : (cfgDir / "aria_crash.log");
    if (cfg.developer.enableCrashDumps) {
        aria::platform::Diagnostics::Get().InstallCrashHandlers(crashPath);
    } else {
        aria::platform::Diagnostics::Get().UninstallCrashHandlers();
    }
}

void CopyStringToBuf(const std::string& s, char* buf, std::size_t bufLen) {
    const std::size_t copyLen = std::min(s.size(), bufLen - 1);
    std::memcpy(buf, s.data(), copyLen);
    buf[copyLen] = '\0';
}

int RefreshRateToIndex(int hz) {
    if (hz >= 240) return 3;
    if (hz >= 144) return 2;
    if (hz >= 120) return 1;
    return 0;
}

int IndexToRefreshRate(int idx) {
    switch (std::clamp(idx, 0, 3)) {
        case 1: return 120;
        case 2: return 144;
        case 3: return 240;
        default: return 60;
    }
}

constexpr const char* kKeyCheatsEnable     = "cheats.enable";
constexpr const char* kKeyCheatsInfiniteHp = "cheats.infinite_hp";
constexpr const char* kKeyCheatsInfiniteMp = "cheats.infinite_mp";
constexpr const char* kKeyCheatsFreezeEnemies = "cheats.freeze_enemies";
constexpr const char* kKeyCheatsNoclip     = "cheats.noclip";
constexpr const char* kKeyCheatsLevelUpOne = "cheats.level_up_one";
constexpr const char* kKeyCheatsTargetLevel= "cheats.target_level";
constexpr const char* kKeyCheatsSetLevel   = "cheats.set_level";

constexpr const char* kKeyGrantBulletSouls   = "cheats.grant_bullet_souls";
constexpr const char* kKeyGrantGuardianSouls = "cheats.grant_guardian_souls";
constexpr const char* kKeyGrantEnchantSouls  = "cheats.grant_enchant_souls";
constexpr const char* kKeyGrantAbilitySouls  = "cheats.grant_ability_souls";
constexpr const char* kKeyGrantWeapons       = "cheats.grant_weapons";
constexpr const char* kKeyGrantArmor         = "cheats.grant_armor";
constexpr const char* kKeyGrantConsumables   = "cheats.grant_consumables";
constexpr const char* kKeyRevealMap          = "cheats.reveal_map";

// Quality of Life & Modern Gameplay
constexpr const char* kKeyQolQuickLoadouts   = "gameplay.quick_loadouts";
constexpr const char* kKeyQolCycleLoadout    = "gameplay.cycle_loadout";
constexpr const char* kKeyQolSaveLoadoutA    = "gameplay.save_loadout_a";
constexpr const char* kKeyQolSaveLoadoutB    = "gameplay.save_loadout_b";
constexpr const char* kKeyQolSaveLoadoutC    = "gameplay.save_loadout_c";
constexpr const char* kKeyQolFixLuck         = "gameplay.fix_luck";
constexpr const char* kKeyQolSoulPity        = "gameplay.soul_pity";
constexpr const char* kKeyQolPityThreshold   = "gameplay.pity_threshold";
constexpr const char* kKeyQolMiniMap         = "gameplay.transparent_minimap";
constexpr const char* kKeyQolSoulIndicators  = "gameplay.soul_indicators";
constexpr const char* kKeyQolEnemyHpBars     = "gameplay.enemy_hp_bars";
constexpr const char* kKeyQolEnemyWeaknesses = "gameplay.enemy_weaknesses";
constexpr const char* kKeyQolFastDoors       = "gameplay.fast_doors";
constexpr const char* kKeyQolFastText        = "gameplay.fast_text";
constexpr const char* kKeyQolCutsceneFf      = "gameplay.cutscene_ff";
constexpr const char* kKeyQolDeathQuickRetry = "gameplay.death_quick_retry";
constexpr const char* kKeyQolBossQuickRetry  = "gameplay.boss_quick_retry";
constexpr const char* kKeyQolRetryNow        = "gameplay.retry_checkpoint_now";
constexpr const char* kKeyQolAutoSaveRoom    = "gameplay.autosave_room";
constexpr const char* kKeyQolAllowSaveAny    = "gameplay.allow_save_anywhere";
constexpr const char* kKeyQolSaveNow         = "gameplay.save_anywhere_now";
constexpr const char* kKeyQolSkipIntro       = "gameplay.skip_intro";
constexpr const char* kKeyQolSkipSeenScenes  = "gameplay.skip_seen_cutscenes";
constexpr const char* kKeySaveBrowserShow    = "save_states.show_browser";
constexpr const char* kKeySaveBrowserThumbs  = "save_states.generate_thumbnails";
constexpr const char* kKeyCastleMapShow      = "gameplay.castle_map_show";
constexpr const char* kKeyCastleMapUnvisited = "gameplay.castle_map_unvisited";
constexpr const char* kKeyCastleMapPickups   = "gameplay.castle_map_pickups";
constexpr const char* kKeyCastleMapSouls     = "gameplay.castle_map_missing_souls";
constexpr const char* kKeyCastleMapBosses    = "gameplay.castle_map_bosses";
constexpr const char* kKeyCastleMapSecrets   = "gameplay.castle_map_secrets";

// Display & Graphics (incl. Fullscreen Fit, Touch Controls, Analog Stick, 120/144+ Hz Interpolation)
constexpr const char* kKeyDisplayScreenFit             = "display.screen_fit";
constexpr const char* kKeyControlsTouchMode            = "controls.touch_controls_mode";
constexpr const char* kKeyControlsAnalogToDpad         = "controls.analog_to_dpad";
constexpr const char* kKeyControlsAnalogDeadzone       = "controls.analog_deadzone";
constexpr const char* kKeyDisplayIntegerScaling        = "display.integer_scaling";
constexpr const char* kKeyDisplayFilter              = "display.filter";
constexpr const char* kKeyDisplayFrameInterpolation  = "display.frame_interpolation";
constexpr const char* kKeyDisplayTargetRefreshRate   = "display.target_refresh_rate";
constexpr const char* kKeyGraphicsAdaptiveWidescreen = "graphics.adaptive_widescreen";
constexpr const char* kKeyGraphicsHdBackground       = "graphics.hd_background";
constexpr const char* kKeyGraphicsHdFonts            = "graphics.hd_fonts";
constexpr const char* kKeyGraphicsHdDialogue         = "graphics.hd_dialogue";
constexpr const char* kKeyGraphicsCustomTtfEnable    = "graphics.enable_custom_ttf";
constexpr const char* kKeyGraphicsCustomTtfPath      = "graphics.custom_ttf_path";
constexpr const char* kKeyGraphicsCustomTtfSize      = "graphics.custom_ttf_size";
constexpr const char* kKeyGraphicsCustomTtfCycle     = "graphics.cycle_custom_ttf";
constexpr const char* kKeyGraphicsCustomTtfReload    = "graphics.reload_custom_ttf";
// P7 Modular HD Asset Replacement Pipeline
constexpr const char* kKeyHdPackEnable               = "hd_pack.enable";
constexpr const char* kKeyHdPackName                 = "hd_pack.pack_name";
constexpr const char* kKeyHdPackSprites              = "hd_pack.sprites";
constexpr const char* kKeyHdPackMaskOam              = "hd_pack.mask_native_oam";
constexpr const char* kKeyHdPackBackgrounds          = "hd_pack.backgrounds";
constexpr const char* kKeyHdPackUi                   = "hd_pack.ui";
constexpr const char* kKeyHdPackFonts                = "hd_pack.fonts";
constexpr const char* kKeyHdPackLinearFilter         = "hd_pack.linear_filter";
constexpr const char* kKeyHdPackDumpLive             = "hd_pack.dump_live";
constexpr const char* kKeyHdPackCycle                = "hd_pack.cycle_pack";
constexpr const char* kKeyHdPackReload               = "hd_pack.reload";

// P8 Audio & OGG/FLAC/WAV Replacement Soundtrack
constexpr const char* kKeyAudioMode          = "aria_audio.mode";
constexpr const char* kKeyAudioCompressedOst = "aria_audio.compressed_ost";
constexpr const char* kKeyAudioMasterVol     = "aria_audio.master_volume";
constexpr const char* kKeyAudioMusicVol      = "aria_audio.music_volume";
constexpr const char* kKeyAudioSfxVol        = "aria_audio.sfx_volume";
constexpr const char* kKeyAudioMuteUnfocused = "aria_audio.mute_unfocused";
constexpr const char* kKeyAudioLauncherMusic = "aria_audio.launcher_music";
constexpr const char* kKeyAudioMusicPack     = "aria_audio.music_pack";
constexpr const char* kKeyAudioReloadPack    = "aria_audio.reload_pack";

// P6 Modding Engine & VFS
constexpr const char* kKeyModsEnable         = "mods.enable";
constexpr const char* kKeyModsDirectory      = "mods.directory";
constexpr const char* kKeyModsReload         = "mods.reload";

// Practice / Speedrun Warper & Konami Debug Menus
constexpr const char* kKeyPracticeEnable     = "practice.enable";
constexpr const char* kKeyPracticeWarpPreset = "practice.warp_preset";
constexpr const char* kKeyPracticeWarpNow    = "practice.warp_now";
constexpr const char* kKeyPracticeDebugEnable= "practice.enable_debug_menus";
constexpr const char* kKeyPracticeDebugMain  = "practice.launch_debug_master";
constexpr const char* kKeyPracticeDebug1967  = "practice.launch_debug_1967";
constexpr const char* kKeyPracticeDebug2229  = "practice.launch_debug_2229";
constexpr const char* kKeyPracticeDebug2739  = "practice.launch_debug_2739";
constexpr const char* kKeyPracticeDebug4531  = "practice.launch_debug_4531";

// In-Process Seeded Randomizer
constexpr const char* kKeyRandoEnable        = "randomizer.enable";
constexpr const char* kKeyRandoSeed          = "randomizer.seed";
constexpr const char* kKeyRandoEnemies       = "randomizer.enemies";
constexpr const char* kKeyRandoSouls         = "randomizer.souls";
constexpr const char* kKeyRandoItems         = "randomizer.items";
constexpr const char* kKeyRandoSafeLogic     = "randomizer.safe_logic";

// Online Soul Trade over TCP/LAN
constexpr const char* kKeyNetSoulTradeEnable = "network.soul_trade_enable";
constexpr const char* kKeyNetIsHost          = "network.is_host";
constexpr const char* kKeyNetHostAddress     = "network.host_address";
constexpr const char* kKeyNetPort            = "network.port";
constexpr const char* kKeyNetConnectToggle   = "network.connect_toggle";

// P9 Accessibility & Steam Deck
constexpr const char* kKeyAccReduceFlashing  = "accessibility.reduce_flashing";
constexpr const char* kKeyAccReduceShake     = "accessibility.reduce_screen_shake";
constexpr const char* kKeyAccHighContrast    = "accessibility.high_contrast";
constexpr const char* kKeyAccHoldToTurbo     = "accessibility.hold_to_turbo";
constexpr const char* kKeyAccUiScale         = "accessibility.ui_scale";
constexpr const char* kKeyAccTextScale       = "accessibility.text_scale";
constexpr const char* kKeyAccDeckAuto        = "accessibility.steam_deck_auto";
constexpr const char* kKeyAccApplyDeckPreset = "accessibility.apply_steam_deck_preset";
constexpr const char* kKeyAccExportDeckVdf   = "accessibility.export_steam_input";

// P9 Achievements
constexpr const char* kKeyAchEnable          = "achievements.enable";
constexpr const char* kKeyAchShowToasts      = "achievements.show_toasts";
constexpr const char* kKeyAchReset           = "achievements.reset";

// System / Launcher & ROM Selection
constexpr const char* kKeySystemShowLauncher     = "system.show_launcher_on_launch";
constexpr const char* kKeySystemSelectRom        = "system.select_rom";
constexpr const char* kKeySystemPromptRomNext    = "system.prompt_rom_next_launch";

// Developer / Overlays / P9 Profiler & Crash Diagnostics
constexpr const char* kKeyDevQuickOverlay    = "developer.show_quick_overlay";
constexpr const char* kKeyDevPerfProfiler    = "developer.show_perf_profiler";
constexpr const char* kKeyDevCrashDumps      = "developer.enable_crash_dumps";
constexpr const char* kKeyDevExportDiag      = "developer.export_diagnostics";
constexpr const char* kKeyDevShowHitboxes    = "developer.show_hitboxes";

const char* const kAudioModeChoices[] = {
    "Authentic GBA",
    "Enhanced Mixer",
    "Replacement OST",
};

const char* const kDisplayFilterChoices[] = {
    "None",
    "GBA LCD Grid",
    "AGS-001 Frontlit",
    "AGS-101 Backlit",
    "CRT Aperture Grille",
};

const char* const kScreenFitChoices[] = {
    "Fit Aspect",
    "Stretch Fill",
    "Touch Margins",
};

const char* const kTouchControlsModeChoices[] = {
    "Auto (Gamepad)",
    "Always On",
    "Always Off",
};

const char* const kRefreshRateChoices[] = {
    "60 Hz (Native)",
    "120 Hz",
    "144 Hz",
    "240 Hz",
};

const char* const kWarpPresetChoices[] = {
    "Area: Castle Corridor",
    "Area: Chapel",
    "Area: Study",
    "Area: Dance Hall",
    "Area: Inner Quarters",
    "Area: Floating Garden",
    "Area: Clock Tower",
    "Area: Underground Reservoir",
    "Area: The Arena",
    "Area: Top Floor",
    "Area: Chaotic Realm",
    "Boss: Creaking Skull",
    "Boss: Manticore",
    "Boss: Great Armor",
    "Boss: Big Golem",
    "Boss: Headhunter",
    "Boss: Julius Belmont",
    "Boss: Death",
    "Boss: Legion",
    "Boss: Balore",
    "Boss: Graham",
    "Boss: Chaos",
};

const RecompRuntimeUiItem kItems[] = {
    {
        kKeyCheatsEnable, "Cheats", "Enable cheats",
        "Master switch for the cheats below.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsInfiniteHp, "Cheats", "Infinite HP",
        "Keeps HP pinned to its current maximum every frame.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsInfiniteMp, "Cheats", "Infinite MP",
        "Keeps MP pinned to its current maximum every frame.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsFreezeEnemies, "Cheats", "Freeze enemies (Time Stop)",
        "Uses the game's Chronomage timeStopTimer to freeze all enemies and projectiles.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsNoclip, "Cheats", "Noclip (Free-fly)",
        "Glides Soma freely along D-pad directions through walls and ceilings.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsLevelUpOne, "Cheats", "Level up (+1)",
        "Gains exactly one level, applying the same stat growth the game itself would.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCheatsTargetLevel, "Cheats", "Target level",
        "Destination level for \"Set level to target\" below.",
        RECOMP_RUNTIME_UI_INT, 1, aria::gameplay::grant_offsets::kMaxLevel, 1,
        nullptr, 0, nullptr,
    },
    {
        kKeyCheatsSetLevel, "Cheats", "Set level to target",
        "Levels up to the target level above in one step. Never lowers the current level.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantBulletSouls, "Cheats", "Grant all bullet souls",
        "Adds one of every red (bullet) soul to the current save.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantGuardianSouls, "Cheats", "Grant all guardian souls",
        "Adds one of every blue (guardian) soul to the current save.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantEnchantSouls, "Cheats", "Grant all enchant souls",
        "Adds one of every yellow (enchant) soul to the current save.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantAbilitySouls, "Cheats", "Grant all ability souls",
        "Adds every traversal ability soul to the current save.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantWeapons, "Cheats", "Grant all weapons",
        "Puts one of every weapon in the inventory.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantArmor, "Cheats", "Grant all armor and accessories",
        "Puts one of every body armor and accessory in the inventory.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGrantConsumables, "Cheats", "Grant all consumables",
        "Puts one of every consumable item in the inventory.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRevealMap, "Cheats", "Reveal full map",
        "Marks every room in the castle as visited on the map screen.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Modern Gameplay & Controls
    {
        kKeyQolQuickLoadouts, "Gameplay", "Quick loadout presets",
        "Cycle active Soul and Weapon loadout presets with E, [ / ], R3, or L+Select without opening the pause menu.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolCycleLoadout, "Gameplay", "Swap to next loadout preset",
        "Cycles between configured Presets A, B, and C immediately.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSaveLoadoutA, "Gameplay", "Save current gear to Preset A",
        "Stores Soma's currently equipped weapon, armor, accessory, and souls into Preset A.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSaveLoadoutB, "Gameplay", "Save current gear to Preset B",
        "Stores Soma's currently equipped weapon, armor, accessory, and souls into Preset B.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSaveLoadoutC, "Gameplay", "Save current gear to Preset C",
        "Stores Soma's currently equipped weapon, armor, accessory, and souls into Preset C.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolFixLuck, "Gameplay", "Fix Luck stat bug",
        "Corrects the retail GBA formula where Luck reduced drop rates, ensuring Luck properly boosts drop chances.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSoulPity, "Gameplay", "Soul drop pity system",
        "Guarantees a soul drop after consecutive dry kills of an enemy.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolPityThreshold, "Gameplay", "Pity kill threshold",
        "Number of consecutive kills without a soul drop before guaranteed drop occurs.",
        RECOMP_RUNTIME_UI_INT, 5, 100, 5, nullptr, 0, nullptr,
    },
    {
        kKeyQolMiniMap, "Gameplay", "Transparent mini-map",
        "Displays a live transparent castle map overlay in HUD during gameplay.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSoulIndicators, "Gameplay", "Enemy soul ownership indicators",
        "Displays owned soul count (e.g. 1/9) next to enemy health bars.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolEnemyHpBars, "Gameplay", "Floating enemy HP bars",
        "Renders live HP bars and soul indicators directly above active enemies.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolEnemyWeaknesses, "Gameplay", "Enemy elemental weaknesses",
        "Shows elemental weakness (+) and resistance (-) badges from the bestiary table.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolFastDoors, "Gameplay", "Fast room transitions",
        "Bypasses the fade-and-load wait when moving through castle doors for fluid traversal.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolFastText, "Gameplay", "Fast text display",
        "Instantly prints dialogue text without typewriter delays.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolCutsceneFf, "Gameplay", "Cutscene fast-forward",
        "Hold FastForward action or Start to speed through cutscene dialogues.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolDeathQuickRetry, "Gameplay", "Death quick retry",
        "Instantly respawns at the last room entrance with full HP/MP on death instead of Game Over.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolBossQuickRetry, "Gameplay", "Boss quick retry",
        "Instantly retries the current boss arena on death without reloading from a save room.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolRetryNow, "Gameplay", "Retry boss / room checkpoint now",
        "Immediately warps back to the last captured boss or room entrance checkpoint with full HP/MP.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolAutoSaveRoom, "Gameplay", "Auto-save on room change",
        "Automatically writes a retail-compatible native SRAM save whenever entering a safe room.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolAllowSaveAny, "Gameplay", "Allow save anywhere",
        "Enables saving native retail SRAM progress anywhere outside boss fights and transitions (Ctrl+S).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSaveNow, "Gameplay", "Save native SRAM now [Ctrl+S]",
        "Writes current progress, room, and position directly to your active native GBA SRAM slot.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSkipIntro, "Gameplay", "Skip boot & intro logos",
        "Automatically fast-forwards past Konami/Nintendo splash logos and opening intro cutscene.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyQolSkipSeenScenes, "Gameplay", "Skip seen cutscenes",
        "Remembers viewed story dialogues and automatically skips them on repeat runs or retries.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Visual Save-State Browser
    {
        kKeySaveBrowserShow, "Gameplay", "Visual Save-State Browser [F12]",
        "Opens the 10-slot visual save-state grid with live screenshots, stats, notes, and one-click load/save.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeySaveBrowserThumbs, "Gameplay", "Capture save-state thumbnails",
        "Saves a live PNG screenshot and Aria metadata JSON whenever any save-state slot is written.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Interactive Castle Completionist Map & Bestiary/Soul Tracker (read-only)
    {
        kKeyCastleMapShow, "Gameplay", "Interactive Castle Map [N / Shift+M]",
        "Opens the zoomable 64x35 Castle Map & Bestiary/Soul/Item completionist tracker.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCastleMapUnvisited, "Gameplay", "Castle Map: show unvisited rooms",
        "Displays unvisited castle rooms dimly on the tracker map (read-only; never modifies GBA map flags).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCastleMapPickups, "Gameplay", "Castle Map: highlight uncollected items",
        "Marks rooms that still contain uncollected static items, weapons, armor, or soul statues.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCastleMapSouls, "Gameplay", "Castle Map: highlight missing souls",
        "Marks rooms containing enemies whose soul you have not yet collected.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCastleMapBosses, "Gameplay", "Castle Map: show boss markers",
        "Displays boss room icons colored red (alive) or green (defeated).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyCastleMapSecrets, "Gameplay", "Castle Map: highlight secret walls",
        "Highlights unbroken flag-gated secret walls from sGameFlagMapCoordinates.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Display & Sub-Frame Interpolation
    {
        kKeyDisplayScreenFit, "Display", "Fullscreen / Fit",
        "Fit Aspect fills screen height; Stretch Fill fills 100% of edges; Touch Margins leaves side rails for touch controls.",
        RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kScreenFitChoices, 3, nullptr,
    },
    {
        kKeyControlsTouchMode, "Display", "Touch controls",
        "Auto hides virtual buttons when a gamepad is connected; Always On/Off overrides. L3+R3 or long-press always opens Settings.",
        RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kTouchControlsModeChoices, 3, nullptr,
    },
    {
        kKeyControlsAnalogToDpad, "Display", "Left analog movement",
        "Allows moving Soma and navigating menus with the controller's left analog stick in addition to the D-pad.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyControlsAnalogDeadzone, "Display", "Analog deadzone (%)",
        "Thumbstick deadzone threshold before movement registers (10% - 60%).",
        RECOMP_RUNTIME_UI_INT, 10, 60, 5, nullptr, 0, nullptr,
    },
    {
        kKeyDisplayIntegerScaling, "Display", "Integer scaling",
        "Clamps the viewport to whole integer multiples (1x, 2x, 3x, etc.) without fractional shimmer.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDisplayFilter, "Display", "Physical screen filter",
        "Authentic physical display simulation (LCD subpixel grid, AGS-001, AGS-101, CRT aperture).",
        RECOMP_RUNTIME_UI_CHOICE, 0, 4, 1, kDisplayFilterChoices, 5, nullptr,
    },
    {
        kKeyDisplayFrameInterpolation, "Display", "120/144+ Hz sub-frame interpolation",
        "Interpolates 16.16 entity positions and BG camera scroll between 60 Hz logic ticks.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDisplayTargetRefreshRate, "Display", "Interpolation target refresh rate",
        "Target refresh cadence used when sub-frame interpolation is enabled.",
        RECOMP_RUNTIME_UI_CHOICE, 0, 3, 1, kRefreshRateChoices, 4, nullptr,
    },
    // Graphics
    {
        kKeyGraphicsAdaptiveWidescreen, "Graphics", "Adaptive widescreen camera",
        "Dynamically extends camera view horizontally to reveal room geometry without stretching.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsHdBackground, "Graphics", "HD atmospheric background",
        "Replaces flat outdoor backdrops and fills widescreen borders with high-definition painted Gothic scenery.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsHdFonts, "Graphics", "HD vectorized typography",
        "Replaces low-resolution 8x8 font tiles with crisp anti-aliased vectorized text.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsHdDialogue, "Graphics", "HD dialogue styling",
        "Renders sleek high-resolution dialogue box frames and backdrop styling.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsCustomTtfEnable, "Graphics", "Real TTF custom font rasterization",
        "Renders HD dialogue and UI text using a real TrueType (.ttf/.otf) font atlas with kerning.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsCustomTtfPath, "Graphics", "Custom TTF/OTF font file",
        "Path to a .ttf/.otf file (or filename inside fonts/) used when no active HD pack supplies a font.",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsCustomTtfSize, "Graphics", "Custom TTF base size (px)",
        "Base rasterization size for real TrueType typography (12-64 px).",
        RECOMP_RUNTIME_UI_INT, 12, 64, 2, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsCustomTtfCycle, "Graphics", "Cycle discovered fonts/ TTF",
        "Switches custom TTF font to the next .ttf/.otf file found inside the fonts/ directory.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyGraphicsCustomTtfReload, "Graphics", "Reload custom TTF font",
        "Re-rasterizes and uploads the active TrueType or P7 bitmap font atlas immediately.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // P7 Modular HD Asset Replacement Pipeline
    {
        kKeyHdPackEnable, "Graphics", "Enable Modular HD Asset Pack (P7)",
        "Enables runtime HD replacement textures (sprites, backgrounds, UI, fonts) with custom atlas & pivot preservation.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackName, "Graphics", "Active HD pack folder",
        "Pack ID under hd_packs/ (or supplied by active P6 mods) containing pack.json.",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackSprites, "Graphics", "HD Pack: Replace sprites",
        "Replaces matched entity & OAM sprites using pack atlases with exact SpriteFrame pivot preservation.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackMaskOam, "Graphics", "HD Pack: Mask native OAM sprites",
        "Suppresses native low-res GBA OAM sprites underneath P7 HD sprite/portrait replacements at VBlank transfer.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackBackgrounds, "Graphics", "HD Pack: Replace backgrounds",
        "Replaces matched room/area backdrops and tileset hashes with high-resolution artwork.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackUi, "Graphics", "HD Pack: Replace UI & portraits",
        "Replaces dialogue portraits, HUD frames, and matched UI graphics with HD pack assets.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackFonts, "Graphics", "HD Pack: Custom pack fonts",
        "Applies custom typography settings and font scaling defined by the active HD pack.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackLinearFilter, "Graphics", "HD Pack: Smooth linear filtering",
        "Uses bilinear filtering for HD pack textures (turn OFF for crisp nearest-neighbor pixel art).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackDumpLive, "Graphics", "HD Pack: Dump live assets (pack authoring)",
        "Automatically captures newly seen live OAM sprites as PNG + FNV-1a hashes under hd_dumps/.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackCycle, "Graphics", "Cycle active HD pack",
        "Switches to the next discovered modular HD pack under hd_packs/ or P6 mods.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyHdPackReload, "Graphics", "Reload HD asset packs",
        "Rescans hd_packs/ and active P6 mod asset overlays, refreshing GPU texture caches.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // P8 Audio & OGG/FLAC/WAV Replacement Soundtrack
    {
        kKeyAudioMode, "Audio", "Soundtrack mode",
        "Authentic GBA audio, enhanced mixer, or replacement soundtrack pack (FLAC/OGG/WAV).",
        RECOMP_RUNTIME_UI_CHOICE, 0, 2, 1, kAudioModeChoices, 3, nullptr,
    },
    {
        kKeyAudioCompressedOst, "Audio", "Enable OGG & FLAC decoding",
        "Decodes compressed .ogg (Vorbis) and .flac tracks with LOOPSTART/LOOPLENGTH tags alongside .wav.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAudioMasterVol, "Audio", "Master mixer volume (%)",
        "Master volume applied to both BGM and SFX channels.",
        RECOMP_RUNTIME_UI_INT, 0, 100, 5, nullptr, 0, nullptr,
    },
    {
        kKeyAudioMusicVol, "Audio", "Music (BGM) volume (%)",
        "Independent BGM volume (controls native GBA Player 0/1 or replacement OST).",
        RECOMP_RUNTIME_UI_INT, 0, 100, 5, nullptr, 0, nullptr,
    },
    {
        kKeyAudioSfxVol, "Audio", "Sound effects (SFX) volume (%)",
        "Independent GBA SFX volume while keeping BGM unaffected.",
        RECOMP_RUNTIME_UI_INT, 0, 100, 5, nullptr, 0, nullptr,
    },
    {
        kKeyAudioMuteUnfocused, "Audio", "Mute when unfocused",
        "Automatically mutes game audio when the window loses focus.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAudioLauncherMusic, "Audio", "Launcher background music",
        "Plays AriaRecomp's original Gothic Baroque soundtrack on the startup launcher screen.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAudioMusicPack, "Audio", "Replacement OST pack folder",
        "Subfolder under music/ containing replacement FLAC/OGG/WAV tracks and optional pack.ini.",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAudioReloadPack, "Audio", "Reload OST pack",
        "Rescans the configured music/ pack folder and active mod audio overlays.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // P6 Modding Engine
    {
        kKeyModsEnable, "Mods", "Enable modding engine (P6)",
        "Enables mod.json manifest loading, VFS asset/audio overrides, and safe runtime hooks.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyModsDirectory, "Mods", "Mods directory",
        "Directory scanned for mod folders containing mod.json manifests.",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyModsReload, "Mods", "Reload mods",
        "Rescans the mods directory, resolves dependencies, and refreshes audio overlays.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Practice / Speedrun Warper & Konami Debug Menus
    {
        kKeyPracticeEnable, "Practice", "Enable live room & boss warper",
        "Enables instant in-game room and boss arena warping via RoomJump_SetDestination.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeWarpPreset, "Practice", "Warp destination",
        "Select a verified castle area or boss arena to warp to.",
        RECOMP_RUNTIME_UI_CHOICE, 0, 21, 1, kWarpPresetChoices, 22, nullptr,
    },
    {
        kKeyPracticeWarpNow, "Practice", "Warp to destination now",
        "Instantly warps Soma to the selected area or boss arena on the next frame.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebugEnable, "Practice", "Unlock Konami developer debug menus",
        "Enables launching the hidden retail developer debug modes (1967/2229/2739/4531).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebugMain, "Practice", "Launch Master Debug Menu",
        "Opens GAME_MODE_DEBUG with full Konami developer entry list.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebug1967, "Practice", "Launch Debug 1967 (Enemy/Sound/Obj)",
        "Opens GAME_MODE_DEBUG_TEST_MENU (1967).",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebug2229, "Practice", "Launch Debug 2229 (Debug Room)",
        "Opens GAME_MODE_DEBUG_ROOM (2229) playable sandbox room.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebug2739, "Practice", "Launch Debug 2739 (BG/OBJ/SIO Tests)",
        "Opens GAME_MODE_DEBUG_NESTED_MENU (2739).",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyPracticeDebug4531, "Practice", "Launch Debug 4531 (Event Scenes)",
        "Opens GAME_MODE_DEBUG_EVENT_MENU (4531) cutscene selector.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // In-Process Seeded Randomizer
    {
        kKeyRandoEnable, "Randomizer", "Enable in-process randomizer",
        "Deterministically randomizes enemies, soul drops, and pickups in-memory (zero ROM patching).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRandoSeed, "Randomizer", "Randomizer seed",
        "32-bit unsigned seed controlling all deterministic enemy/soul/item shuffles.",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRandoEnemies, "Randomizer", "Randomize regular enemies",
        "Swaps regular castle enemy spawns in RoomEntity_Spawn while preloading their VRAM sprites.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRandoSouls, "Randomizer", "Randomize soul drops",
        "Bijectively shuffles enemy soul drops in SoulPickup_Create.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRandoItems, "Randomizer", "Randomize item drops & room pickups",
        "Shuffles enemy item drops and room item pickups in Pickup_CreateItem / RoomEntity_Spawn.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyRandoSafeLogic, "Randomizer", "Safe progression logic",
        "Preserves bosses and required progression souls/items to prevent softlocks.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Online Soul Trade (TCP/LAN Multi-SIO Bridge)
    {
        kKeyNetSoulTradeEnable, "Network", "Enable Online Soul Trade (TCP/LAN)",
        "Bridges GBA Multi-SIO link state and direct Soul Trade exchange over TCP/LAN.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyNetIsHost, "Network", "Host session (OFF = Join Client)",
        "ON listens as Player 0 (Host); OFF connects as Player 1 (Client) to Host IP.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyNetHostAddress, "Network", "Host IP / address",
        "Target LAN or loopback address when joining as Client (e.g. 127.0.0.1).",
        RECOMP_RUNTIME_UI_TEXT, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyNetPort, "Network", "TCP port",
        "Port used by the Online Soul Trade TCP bridge (default 19890).",
        RECOMP_RUNTIME_UI_INT, 1024, 65535, 1, nullptr, 0, nullptr,
    },
    {
        kKeyNetConnectToggle, "Network", "Start / Connect / Disconnect",
        "Starts listening (Host), connects (Client), or disconnects an active Soul Trade link.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // P9 Accessibility & Steam Deck
    {
        kKeyAccReduceFlashing, "Accessibility", "Reduce flashing (photosensitivity)",
        "Damps rapid whiteout screen flashes and palette inversions while keeping normal dark room fades.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccReduceShake, "Accessibility", "Reduce / disable screen shake",
        "Suppresses camera screen shake impulses during boss slams, explosions, and heavy hits.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccHighContrast, "Accessibility", "High-contrast mode",
        "Boosts visual contrast on the game view and overlays so foreground sprites and HUD pop clearly.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccHoldToTurbo, "Accessibility", "Hold-to-turbo attack",
        "Holding the Attack button pulses strikes automatically to reduce repetitive button mashing.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccUiScale, "Accessibility", "Overlay UI scale (%)",
        "Scales overlay panels, HUD badges, and Steam Deck controls (75% - 200%).",
        RECOMP_RUNTIME_UI_INT, 75, 200, 5, nullptr, 0, nullptr,
    },
    {
        kKeyAccTextScale, "Accessibility", "Overlay text scale (%)",
        "Scales text inside the F10 overlay, achievements toasts, and profiler (75% - 200%).",
        RECOMP_RUNTIME_UI_INT, 75, 200, 5, nullptr, 0, nullptr,
    },
    {
        kKeyAccDeckAuto, "Accessibility", "Auto-optimize for Steam Deck",
        "Automatically detects Steam Deck / SteamOS Gaming Mode on launch and applies handheld scaling.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccApplyDeckPreset, "Accessibility", "Apply Steam Deck 1280x800 preset",
        "Applies 1280x800 borderless, 125% UI/text scale, Steam Deck glyphs, and Quick Loadouts.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAccExportDeckVdf, "Accessibility", "Export Steam Deck Steam Input VDF",
        "Writes profiles/steam_deck_aria.vdf with back-grip bindings (L4 Rewind, R4 Loadout, L5 Map, R5 Overlay).",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // P9 Achievements
    {
        kKeyAchEnable, "Achievements", "Enable in-game achievements",
        "Tracks 19 story, boss, soul, map, and challenge milestones (read-only; paused when cheats are ON).",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAchShowToasts, "Achievements", "Show achievement unlock toasts",
        "Displays a brief celebratory banner when a new achievement is unlocked.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyAchReset, "Achievements", "Reset unlocked achievements",
        "Clears all locally tracked achievement unlocks in aria_achievements.json.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // System / Launcher & ROM Picker
    {
        kKeySystemShowLauncher, "System", "Show launcher on startup",
        "Opens the AriaRecomp launcher screen before starting the game so you can change ROMs or quick settings.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeySystemSelectRom, "System", "Select / change GBA ROM...",
        "Opens the platform file picker to select and verify a Castlevania: Aria of Sorrow (USA v1.0) .gba ROM.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeySystemPromptRomNext, "System", "Open ROM picker on next launch",
        "Clears the remembered ROM path in aria_config.ini so the full ROM picker screen appears on next launch.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    // Developer, Performance Profiler & Crash Diagnostics
    {
        kKeyDevQuickOverlay, "Developer", "Quick Feature Overlay Menu [F10]",
        "Shows the interactive tabbed overlay with live toggles for Mods, Audio, Warper, Debug, Randomizer, Interpolation, Soul Trade, Accessibility, and Achievements.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDevPerfProfiler, "Developer", "Performance Profiler HUD [F11]",
        "Displays live FPS, 1% low, frame-time sparkline graph, and guest room/audio telemetry.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDevCrashDumps, "Developer", "Automatic crash dump logs",
        "Installs fatal crash handlers to write aria_crash.log with guest state breadcrumbs on unexpected faults.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDevExportDiag, "Developer", "Export diagnostic report now",
        "Writes aria_diagnostics.log with live frame-time stats, platform info, and active subsystem states.",
        RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, nullptr, 0, nullptr,
    },
    {
        kKeyDevShowHitboxes, "Developer", "Show hitboxes & hurtboxes [H]",
        "Draws frame-exact player and enemy attack/body boxes from IWRAM gEntityBoxes.",
        RECOMP_RUNTIME_UI_BOOL, 0, 0, 0, nullptr, 0, nullptr,
    },
};

} // namespace

void SetConfigSavePath(std::string path) { ConfigSavePath() = std::move(path); }

void SaveAndPushConfig() {
    aria::config::ConfigSystem::Get().SaveToFile(ConfigSavePath());
    PushConfigToSystems();
}

const void* AriaSettingsItems() { return kItems; }
std::size_t AriaSettingsItemCount() { return sizeof(kItems) / sizeof(kItems[0]); }

int AriaUiGet(const char* key, int* valueOut) {
    if (!key || !valueOut) return 0;
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();

    if (std::strcmp(key, kKeyCheatsEnable) == 0) { *valueOut = cfg.cheats.enableCheats ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCheatsInfiniteHp) == 0) { *valueOut = cfg.cheats.infiniteHP ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCheatsInfiniteMp) == 0) { *valueOut = cfg.cheats.infiniteMP ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCheatsFreezeEnemies) == 0) { *valueOut = cfg.cheats.freezeEnemies ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCheatsNoclip) == 0) { *valueOut = cfg.cheats.noclip ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCheatsTargetLevel) == 0) {
        *valueOut = std::clamp(cfg.cheats.targetLevel, 1, aria::gameplay::grant_offsets::kMaxLevel);
        return 1;
    }

    if (std::strcmp(key, kKeyQolQuickLoadouts) == 0) { *valueOut = cfg.gameplay.enableQuickLoadouts ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolFixLuck) == 0) { *valueOut = cfg.gameplay.fixLuckStat ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolSoulPity) == 0) { *valueOut = cfg.gameplay.farmPitySystem ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolPityThreshold) == 0) { *valueOut = cfg.gameplay.soulPityThreshold; return 1; }
    if (std::strcmp(key, kKeyQolMiniMap) == 0) { *valueOut = cfg.gameplay.transparentMiniMap ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolSoulIndicators) == 0) { *valueOut = cfg.gameplay.enemySoulIndicators ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolEnemyHpBars) == 0) { *valueOut = cfg.gameplay.showEnemyHpBars ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolEnemyWeaknesses) == 0) { *valueOut = cfg.gameplay.showEnemyWeaknesses ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolFastDoors) == 0) { *valueOut = cfg.gameplay.fastDoorTransitions ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolFastText) == 0) { *valueOut = cfg.gameplay.fastText ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolCutsceneFf) == 0) { *valueOut = cfg.gameplay.cutsceneFastForward ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolDeathQuickRetry) == 0) { *valueOut = cfg.gameplay.deathQuickRetry ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolBossQuickRetry) == 0) { *valueOut = cfg.gameplay.bossQuickRetry ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolAutoSaveRoom) == 0) { *valueOut = cfg.gameplay.autoSaveOnRoomChange ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolAllowSaveAny) == 0) { *valueOut = cfg.gameplay.allowSaveAnywhere ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolSkipIntro) == 0) { *valueOut = cfg.gameplay.skipIntro ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyQolSkipSeenScenes) == 0) { *valueOut = cfg.gameplay.skipSeenCutscenes ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeySaveBrowserShow) == 0) { *valueOut = cfg.saveStates.showSaveStateBrowser ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeySaveBrowserThumbs) == 0) { *valueOut = cfg.saveStates.generateThumbnails ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapShow) == 0) { *valueOut = cfg.gameplay.showInteractiveCastleMap ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapUnvisited) == 0) { *valueOut = cfg.gameplay.castleMapShowUnvisited ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapPickups) == 0) { *valueOut = cfg.gameplay.castleMapShowPickups ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapSouls) == 0) { *valueOut = cfg.gameplay.castleMapShowMissingSouls ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapBosses) == 0) { *valueOut = cfg.gameplay.castleMapShowBosses ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyCastleMapSecrets) == 0) { *valueOut = cfg.gameplay.castleMapShowSecretWalls ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyDisplayScreenFit) == 0) { *valueOut = static_cast<int>(cfg.display.screenScaleMode); return 1; }
    if (std::strcmp(key, kKeyControlsTouchMode) == 0) { *valueOut = static_cast<int>(cfg.controls.touchControlsMode); return 1; }
    if (std::strcmp(key, kKeyControlsAnalogToDpad) == 0) { *valueOut = cfg.controls.analogToDpad ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyControlsAnalogDeadzone) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.controls.analogDeadzone, 0.10f, 0.60f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyDisplayIntegerScaling) == 0) { *valueOut = cfg.display.integerScaling ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyDisplayFilter) == 0) { *valueOut = static_cast<int>(cfg.display.displayFilter); return 1; }
    if (std::strcmp(key, kKeyDisplayFrameInterpolation) == 0) { *valueOut = cfg.display.frameInterpolation ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyControlsAnalogDeadzone) == 0) {
        return cfg.controls.analogToDpad ? 1 : 0;
    }
    if (std::strcmp(key, kKeyDisplayTargetRefreshRate) == 0) { *valueOut = RefreshRateToIndex(cfg.display.targetRefreshRate); return 1; }

    if (std::strcmp(key, kKeyGraphicsAdaptiveWidescreen) == 0) { *valueOut = cfg.graphics.adaptiveWidescreen ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyGraphicsHdBackground) == 0) { *valueOut = cfg.graphics.hdBackgrounds ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyGraphicsHdFonts) == 0) { *valueOut = cfg.graphics.hdFonts ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyGraphicsHdDialogue) == 0) { *valueOut = cfg.graphics.hdDialogueBox ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyGraphicsCustomTtfEnable) == 0) { *valueOut = cfg.graphics.enableCustomTtfFont ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyGraphicsCustomTtfSize) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.graphics.customTtfSizePx, 12.0f, 64.0f)));
        return 1;
    }
    if (std::strcmp(key, kKeyHdPackEnable) == 0) { *valueOut = cfg.graphics.enableHdPack ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackSprites) == 0) { *valueOut = cfg.graphics.hdPackSprites ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackMaskOam) == 0) { *valueOut = cfg.graphics.hdPackMaskNativeOam ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackBackgrounds) == 0) { *valueOut = cfg.graphics.hdPackBackgrounds ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackUi) == 0) { *valueOut = cfg.graphics.hdPackUi ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackFonts) == 0) { *valueOut = cfg.graphics.hdPackFonts ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackLinearFilter) == 0) { *valueOut = cfg.graphics.hdPackLinearFilter ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyHdPackDumpLive) == 0) { *valueOut = cfg.graphics.hdPackDumpLiveAssets ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyAudioMode) == 0) { *valueOut = static_cast<int>(cfg.audio.mode); return 1; }
    if (std::strcmp(key, kKeyAudioCompressedOst) == 0) { *valueOut = cfg.audio.enableCompressedAudio ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAudioMasterVol) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.audio.masterVolume, 0.0f, 1.0f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyAudioMusicVol) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.audio.musicVolume, 0.0f, 1.0f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyAudioSfxVol) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.audio.sfxVolume, 0.0f, 1.0f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyAudioMuteUnfocused) == 0) { *valueOut = cfg.audio.muteOnUnfocused ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAudioLauncherMusic) == 0) { *valueOut = cfg.audio.launcherMusic ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeySystemShowLauncher) == 0) { *valueOut = cfg.paths.showLauncherOnLaunch ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyModsEnable) == 0) { *valueOut = cfg.mods.enableMods ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyPracticeEnable) == 0) { *valueOut = cfg.practice.enablePracticeTools ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyPracticeWarpPreset) == 0) { *valueOut = std::clamp(cfg.practice.selectedWarpPreset, 0, 21); return 1; }
    if (std::strcmp(key, kKeyPracticeDebugEnable) == 0) { *valueOut = cfg.practice.enableDebugMenus ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyRandoEnable) == 0) { *valueOut = cfg.randomizer.enableRandomizer ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyRandoEnemies) == 0) { *valueOut = cfg.randomizer.randomizeEnemies ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyRandoSouls) == 0) { *valueOut = cfg.randomizer.randomizeSoulDrops ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyRandoItems) == 0) { *valueOut = cfg.randomizer.randomizeItemPickups ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyRandoSafeLogic) == 0) { *valueOut = cfg.randomizer.safeLogic ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyNetSoulTradeEnable) == 0) { *valueOut = cfg.network.enableSoulTradeNet ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyNetIsHost) == 0) { *valueOut = cfg.network.isHost ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyNetPort) == 0) { *valueOut = std::clamp(cfg.network.port, 1024, 65535); return 1; }

    if (std::strcmp(key, kKeyAccReduceFlashing) == 0) { *valueOut = cfg.accessibility.reduceFlashing ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAccReduceShake) == 0) { *valueOut = cfg.accessibility.reduceScreenShake ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAccHighContrast) == 0) { *valueOut = cfg.accessibility.highContrastMode ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAccHoldToTurbo) == 0) { *valueOut = cfg.accessibility.holdToTurbo ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAccUiScale) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.accessibility.uiScale, 0.75f, 2.0f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyAccTextScale) == 0) {
        *valueOut = static_cast<int>(std::lround(std::clamp(cfg.accessibility.textScale, 0.75f, 2.0f) * 100.0f));
        return 1;
    }
    if (std::strcmp(key, kKeyAccDeckAuto) == 0) { *valueOut = cfg.accessibility.steamDeckAutoOptimize ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyAchEnable) == 0) { *valueOut = cfg.achievements.enableAchievements ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyAchShowToasts) == 0) { *valueOut = cfg.achievements.showUnlockToasts ? 1 : 0; return 1; }

    if (std::strcmp(key, kKeyDevQuickOverlay) == 0) { *valueOut = cfg.developer.showQuickOverlay ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyDevPerfProfiler) == 0) { *valueOut = cfg.developer.showPerfProfiler ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyDevCrashDumps) == 0) { *valueOut = cfg.developer.enableCrashDumps ? 1 : 0; return 1; }
    if (std::strcmp(key, kKeyDevShowHitboxes) == 0) { *valueOut = cfg.developer.showHitboxes ? 1 : 0; return 1; }
    return 0;
}

int AriaUiSet(const char* key, int value) {
    if (!key) return 0;
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();

    if (std::strcmp(key, kKeyCheatsEnable) == 0) { cfg.cheats.enableCheats = value != 0; }
    else if (std::strcmp(key, kKeyCheatsInfiniteHp) == 0) { cfg.cheats.infiniteHP = value != 0; }
    else if (std::strcmp(key, kKeyCheatsInfiniteMp) == 0) { cfg.cheats.infiniteMP = value != 0; }
    else if (std::strcmp(key, kKeyCheatsFreezeEnemies) == 0) { cfg.cheats.freezeEnemies = value != 0; }
    else if (std::strcmp(key, kKeyCheatsNoclip) == 0) { cfg.cheats.noclip = value != 0; }
    else if (std::strcmp(key, kKeyCheatsTargetLevel) == 0) {
        cfg.cheats.targetLevel = std::clamp(value, 1, aria::gameplay::grant_offsets::kMaxLevel);
    } else if (std::strcmp(key, kKeyQolQuickLoadouts) == 0) { cfg.gameplay.enableQuickLoadouts = value != 0; }
    else if (std::strcmp(key, kKeyQolFixLuck) == 0) { cfg.gameplay.fixLuckStat = value != 0; }
    else if (std::strcmp(key, kKeyQolSoulPity) == 0) { cfg.gameplay.farmPitySystem = value != 0; }
    else if (std::strcmp(key, kKeyQolPityThreshold) == 0) { cfg.gameplay.soulPityThreshold = std::clamp(value, 5, 100); }
    else if (std::strcmp(key, kKeyQolMiniMap) == 0) { cfg.gameplay.transparentMiniMap = value != 0; }
    else if (std::strcmp(key, kKeyQolSoulIndicators) == 0) { cfg.gameplay.enemySoulIndicators = value != 0; }
    else if (std::strcmp(key, kKeyQolEnemyHpBars) == 0) { cfg.gameplay.showEnemyHpBars = value != 0; }
    else if (std::strcmp(key, kKeyQolEnemyWeaknesses) == 0) { cfg.gameplay.showEnemyWeaknesses = value != 0; }
    else if (std::strcmp(key, kKeyQolFastDoors) == 0) { cfg.gameplay.fastDoorTransitions = value != 0; }
    else if (std::strcmp(key, kKeyQolFastText) == 0) { cfg.gameplay.fastText = value != 0; }
    else if (std::strcmp(key, kKeyQolCutsceneFf) == 0) { cfg.gameplay.cutsceneFastForward = value != 0; }
    else if (std::strcmp(key, kKeyQolDeathQuickRetry) == 0) { cfg.gameplay.deathQuickRetry = value != 0; }
    else if (std::strcmp(key, kKeyQolBossQuickRetry) == 0) { cfg.gameplay.bossQuickRetry = value != 0; }
    else if (std::strcmp(key, kKeyQolAutoSaveRoom) == 0) { cfg.gameplay.autoSaveOnRoomChange = value != 0; }
    else if (std::strcmp(key, kKeyQolAllowSaveAny) == 0) { cfg.gameplay.allowSaveAnywhere = value != 0; }
    else if (std::strcmp(key, kKeyQolSkipIntro) == 0) { cfg.gameplay.skipIntro = value != 0; }
    else if (std::strcmp(key, kKeyQolSkipSeenScenes) == 0) { cfg.gameplay.skipSeenCutscenes = value != 0; }
    else if (std::strcmp(key, kKeySaveBrowserShow) == 0) { cfg.saveStates.showSaveStateBrowser = value != 0; }
    else if (std::strcmp(key, kKeySaveBrowserThumbs) == 0) { cfg.saveStates.generateThumbnails = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapShow) == 0) { cfg.gameplay.showInteractiveCastleMap = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapUnvisited) == 0) { cfg.gameplay.castleMapShowUnvisited = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapPickups) == 0) { cfg.gameplay.castleMapShowPickups = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapSouls) == 0) { cfg.gameplay.castleMapShowMissingSouls = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapBosses) == 0) { cfg.gameplay.castleMapShowBosses = value != 0; }
    else if (std::strcmp(key, kKeyCastleMapSecrets) == 0) { cfg.gameplay.castleMapShowSecretWalls = value != 0; }
    else if (std::strcmp(key, kKeyDisplayScreenFit) == 0) {
        cfg.display.screenScaleMode = static_cast<aria::config::ScreenScaleMode>(std::clamp(value, 0, 2));
    } else if (std::strcmp(key, kKeyControlsTouchMode) == 0) {
        cfg.controls.touchControlsMode = static_cast<aria::config::TouchControlsMode>(std::clamp(value, 0, 2));
        cfg.controls.showTouchControls = (cfg.controls.touchControlsMode != aria::config::TouchControlsMode::AlwaysOff);
    } else if (std::strcmp(key, kKeyControlsAnalogToDpad) == 0) {
        cfg.controls.analogToDpad = value != 0;
    } else if (std::strcmp(key, kKeyControlsAnalogDeadzone) == 0) {
        cfg.controls.analogDeadzone = static_cast<float>(std::clamp(value, 10, 60)) / 100.0f;
    } else if (std::strcmp(key, kKeyDisplayIntegerScaling) == 0) { cfg.display.integerScaling = value != 0; }
    else if (std::strcmp(key, kKeyDisplayFilter) == 0) {
        cfg.display.displayFilter = static_cast<aria::config::DisplayFilter>(std::clamp(value, 0, 4));
    } else if (std::strcmp(key, kKeyDisplayFrameInterpolation) == 0) {
        cfg.display.frameInterpolation = value != 0;
        if (cfg.display.frameInterpolation && cfg.display.targetRefreshRate <= 60) {
            cfg.display.targetRefreshRate = 120;
        }
    } else if (std::strcmp(key, kKeyDisplayTargetRefreshRate) == 0) {
        cfg.display.targetRefreshRate = IndexToRefreshRate(value);
    } else if (std::strcmp(key, kKeyGraphicsAdaptiveWidescreen) == 0) { cfg.graphics.adaptiveWidescreen = value != 0; }
    else if (std::strcmp(key, kKeyGraphicsHdBackground) == 0) { cfg.graphics.hdBackgrounds = value != 0; }
    else if (std::strcmp(key, kKeyGraphicsHdFonts) == 0) { cfg.graphics.hdFonts = value != 0; }
    else if (std::strcmp(key, kKeyGraphicsHdDialogue) == 0) { cfg.graphics.hdDialogueBox = value != 0; }
    else if (std::strcmp(key, kKeyGraphicsCustomTtfEnable) == 0) {
        cfg.graphics.enableCustomTtfFont = value != 0;
        aria::graphics::HdFontRenderer::Get().ForceReload();
    } else if (std::strcmp(key, kKeyGraphicsCustomTtfSize) == 0) {
        cfg.graphics.customTtfSizePx = static_cast<float>(std::clamp(value, 12, 64));
        aria::graphics::HdFontRenderer::Get().ForceReload();
    } else if (std::strcmp(key, kKeyHdPackEnable) == 0) {
        cfg.graphics.enableHdPack = value != 0;
        aria::graphics::HdFontRenderer::Get().ForceReload();
    } else if (std::strcmp(key, kKeyHdPackSprites) == 0) { cfg.graphics.hdPackSprites = value != 0; }
    else if (std::strcmp(key, kKeyHdPackMaskOam) == 0) { cfg.graphics.hdPackMaskNativeOam = value != 0; }
    else if (std::strcmp(key, kKeyHdPackBackgrounds) == 0) { cfg.graphics.hdPackBackgrounds = value != 0; }
    else if (std::strcmp(key, kKeyHdPackUi) == 0) { cfg.graphics.hdPackUi = value != 0; }
    else if (std::strcmp(key, kKeyHdPackFonts) == 0) { cfg.graphics.hdPackFonts = value != 0; }
    else if (std::strcmp(key, kKeyHdPackLinearFilter) == 0) { cfg.graphics.hdPackLinearFilter = value != 0; }
    else if (std::strcmp(key, kKeyHdPackDumpLive) == 0) { cfg.graphics.hdPackDumpLiveAssets = value != 0; }
    else if (std::strcmp(key, kKeyAudioMode) == 0) {
        cfg.audio.mode = static_cast<aria::config::AudioMode>(std::clamp(value, 0, 2));
    } else if (std::strcmp(key, kKeyAudioCompressedOst) == 0) { cfg.audio.enableCompressedAudio = value != 0; }
    else if (std::strcmp(key, kKeyAudioMasterVol) == 0) { cfg.audio.masterVolume = static_cast<float>(std::clamp(value, 0, 100)) / 100.0f; }
    else if (std::strcmp(key, kKeyAudioMusicVol) == 0) { cfg.audio.musicVolume = static_cast<float>(std::clamp(value, 0, 100)) / 100.0f; }
    else if (std::strcmp(key, kKeyAudioSfxVol) == 0) { cfg.audio.sfxVolume = static_cast<float>(std::clamp(value, 0, 100)) / 100.0f; }
    else if (std::strcmp(key, kKeyAudioMuteUnfocused) == 0) { cfg.audio.muteOnUnfocused = value != 0; }
    else if (std::strcmp(key, kKeyAudioLauncherMusic) == 0) { cfg.audio.launcherMusic = value != 0; }
    else if (std::strcmp(key, kKeySystemShowLauncher) == 0) { cfg.paths.showLauncherOnLaunch = value != 0; }
    else if (std::strcmp(key, kKeyModsEnable) == 0) { cfg.mods.enableMods = value != 0; }
    else if (std::strcmp(key, kKeyPracticeEnable) == 0) { cfg.practice.enablePracticeTools = value != 0; }
    else if (std::strcmp(key, kKeyPracticeWarpPreset) == 0) { cfg.practice.selectedWarpPreset = std::clamp(value, 0, 21); }
    else if (std::strcmp(key, kKeyPracticeDebugEnable) == 0) { cfg.practice.enableDebugMenus = value != 0; }
    else if (std::strcmp(key, kKeyRandoEnable) == 0) { cfg.randomizer.enableRandomizer = value != 0; }
    else if (std::strcmp(key, kKeyRandoEnemies) == 0) { cfg.randomizer.randomizeEnemies = value != 0; }
    else if (std::strcmp(key, kKeyRandoSouls) == 0) { cfg.randomizer.randomizeSoulDrops = value != 0; }
    else if (std::strcmp(key, kKeyRandoItems) == 0) { cfg.randomizer.randomizeItemPickups = value != 0; }
    else if (std::strcmp(key, kKeyRandoSafeLogic) == 0) { cfg.randomizer.safeLogic = value != 0; }
    else if (std::strcmp(key, kKeyNetSoulTradeEnable) == 0) { cfg.network.enableSoulTradeNet = value != 0; }
    else if (std::strcmp(key, kKeyNetIsHost) == 0) { cfg.network.isHost = value != 0; }
    else if (std::strcmp(key, kKeyNetPort) == 0) { cfg.network.port = std::clamp(value, 1024, 65535); }
    else if (std::strcmp(key, kKeyAccReduceFlashing) == 0) { cfg.accessibility.reduceFlashing = value != 0; }
    else if (std::strcmp(key, kKeyAccReduceShake) == 0) { cfg.accessibility.reduceScreenShake = value != 0; }
    else if (std::strcmp(key, kKeyAccHighContrast) == 0) { cfg.accessibility.highContrastMode = value != 0; }
    else if (std::strcmp(key, kKeyAccHoldToTurbo) == 0) { cfg.accessibility.holdToTurbo = value != 0; }
    else if (std::strcmp(key, kKeyAccUiScale) == 0) {
        cfg.accessibility.uiScale = static_cast<float>(std::clamp(value, 75, 200)) / 100.0f;
    } else if (std::strcmp(key, kKeyAccTextScale) == 0) {
        cfg.accessibility.textScale = static_cast<float>(std::clamp(value, 75, 200)) / 100.0f;
    } else if (std::strcmp(key, kKeyAccDeckAuto) == 0) { cfg.accessibility.steamDeckAutoOptimize = value != 0; }
    else if (std::strcmp(key, kKeyAchEnable) == 0) { cfg.achievements.enableAchievements = value != 0; }
    else if (std::strcmp(key, kKeyAchShowToasts) == 0) { cfg.achievements.showUnlockToasts = value != 0; }
    else if (std::strcmp(key, kKeyDevQuickOverlay) == 0) { cfg.developer.showQuickOverlay = value != 0; }
    else if (std::strcmp(key, kKeyDevPerfProfiler) == 0) { cfg.developer.showPerfProfiler = value != 0; }
    else if (std::strcmp(key, kKeyDevCrashDumps) == 0) { cfg.developer.enableCrashDumps = value != 0; }
    else if (std::strcmp(key, kKeyDevShowHitboxes) == 0) { cfg.developer.showHitboxes = value != 0; }
    else {
        return 0;
    }

    SaveAndPushConfig();
    return 1;
}

int AriaUiAction(const char* key) {
    if (!key) return 0;
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();

    if (std::strcmp(key, kKeyAudioReloadPack) == 0) {
        aria::audio::AudioSystem::Get().LoadMusicPack(cfg.audio.replacementMusicPack);
        return 1;
    }
    if (std::strcmp(key, kKeyModsReload) == 0) {
        aria::mods::ModManager::Get().ScanAndLoad(std::filesystem::path(cfg.mods.modsDirectory));
        if (cfg.audio.mode == aria::config::AudioMode::Replacement) {
            aria::audio::AudioSystem::Get().LoadMusicPack(cfg.audio.replacementMusicPack);
        }
        aria::graphics::HdAssetPackManager::Get().ScanAndLoad();
        return 1;
    }
    if (std::strcmp(key, kKeyHdPackCycle) == 0) {
        if (aria::graphics::HdAssetPackManager::Get().CycleActivePack(1)) {
            auto& fullCfg = aria::config::ConfigSystem::Get().GetConfig();
            fullCfg.graphics.activeHdPackName =
                aria::graphics::HdAssetPackManager::Get().GetSummary().activePackId;
            SaveAndPushConfig();
            return 1;
        }
        return 0;
    }
    if (std::strcmp(key, kKeyHdPackReload) == 0) {
        aria::graphics::HdAssetPackManager::Get().ScanAndLoad();
        aria::graphics::HdFontRenderer::Get().ForceReload();
        return 1;
    }
    if (std::strcmp(key, kKeyGraphicsCustomTtfCycle) == 0) {
        auto& fullCfg = aria::config::ConfigSystem::Get().GetConfig();
        if (aria::graphics::HdFontRenderer::Get().CycleDiscoveredFont(fullCfg.graphics.customTtfFontPath, 1)) {
            SaveAndPushConfig();
            return 1;
        }
        return 0;
    }
    if (std::strcmp(key, kKeyGraphicsCustomTtfReload) == 0) {
        aria::graphics::HdFontRenderer::Get().ForceReload();
        return 1;
    }
    if (std::strcmp(key, kKeyQolRetryNow) == 0) {
        aria::gameplay::QolSystem::Get().RequestQuickRetry(true);
        return 1;
    }
    if (std::strcmp(key, kKeyQolSaveNow) == 0) {
        if (!cfg.gameplay.allowSaveAnywhere) return 0;
        aria::gameplay::QolSystem::Get().RequestSaveAnywhere();
        return 1;
    }
    if (std::strcmp(key, kKeyQolCycleLoadout) == 0) {
        if (!cfg.gameplay.enableQuickLoadouts) return 0;
        aria::gameplay::QolSystem::Get().RequestCycleLoadout(1);
        return 1;
    }
    if (std::strcmp(key, kKeyQolSaveLoadoutA) == 0) {
        aria::gameplay::QolSystem::Get().RequestSaveLoadout(0);
        return 1;
    }
    if (std::strcmp(key, kKeyQolSaveLoadoutB) == 0) {
        aria::gameplay::QolSystem::Get().RequestSaveLoadout(1);
        return 1;
    }
    if (std::strcmp(key, kKeyQolSaveLoadoutC) == 0) {
        aria::gameplay::QolSystem::Get().RequestSaveLoadout(2);
        return 1;
    }
    if (std::strcmp(key, kKeyPracticeWarpNow) == 0) {
        if (!cfg.practice.enablePracticeTools) return 0;
        return aria::gameplay::PracticeRandomizer::Get().RequestPresetWarp(
            static_cast<size_t>(std::max(0, cfg.practice.selectedWarpPreset)), true) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyPracticeDebugMain) == 0) {
        return aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            aria::gameplay::DebugMenuKind::MasterDebugMenu) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyPracticeDebug1967) == 0) {
        return aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            aria::gameplay::DebugMenuKind::TestMenu1967) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyPracticeDebug2229) == 0) {
        return aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            aria::gameplay::DebugMenuKind::DebugRoom2229) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyPracticeDebug2739) == 0) {
        return aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            aria::gameplay::DebugMenuKind::NestedMenu2739) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyPracticeDebug4531) == 0) {
        return aria::gameplay::PracticeRandomizer::Get().RequestDebugMenu(
            aria::gameplay::DebugMenuKind::EventMenu4531) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyAccApplyDeckPreset) == 0) {
        auto& fullCfg = aria::config::ConfigSystem::Get().GetConfig();
        aria::platform::AccessibilityAndDeck::ApplySteamDeckPreset(fullCfg);
        SaveAndPushConfig();
        return 1;
    }
    if (std::strcmp(key, kKeyAccExportDeckVdf) == 0) {
        const std::filesystem::path dir = std::filesystem::path(ConfigSavePath()).parent_path();
        const std::filesystem::path vdfPath = dir.empty()
            ? std::filesystem::path("profiles/steam_deck_aria.vdf")
            : (dir / "profiles" / "steam_deck_aria.vdf");
        return aria::platform::AccessibilityAndDeck::ExportSteamInputProfile(vdfPath) ? 1 : 0;
    }
    if (std::strcmp(key, kKeyAchReset) == 0) {
        aria::gameplay::AchievementSystem::Get().ResetProgress(false);
        return 1;
    }
    if (std::strcmp(key, kKeySystemSelectRom) == 0) {
        const std::filesystem::path dir = std::filesystem::path(ConfigSavePath()).parent_path();
        return TriggerInGameRomPicker(dir.empty()
            ? aria::platform::RomPicker::GetExecutableDir(nullptr)
            : dir) ? 1 : 0;
    }
    if (std::strcmp(key, kKeySystemPromptRomNext) == 0) {
        auto& fullCfg = aria::config::ConfigSystem::Get().GetConfig();
        fullCfg.paths.promptRomPickerOnLaunch = true;
        SaveAndPushConfig();
        return 1;
    }
    if (std::strcmp(key, kKeyDevExportDiag) == 0) {
        const std::filesystem::path dir = std::filesystem::path(ConfigSavePath()).parent_path();
        const std::filesystem::path reportPath = dir.empty()
            ? std::filesystem::path("aria_diagnostics.log")
            : (dir / "aria_diagnostics.log");
        return aria::platform::Diagnostics::Get().WriteDiagnosticReport(reportPath, "Settings Menu Export") ? 1 : 0;
    }
    if (std::strcmp(key, kKeyNetConnectToggle) == 0) {
        if (!cfg.network.enableSoulTradeNet) return 0;
        auto& net = aria::net::SoulTradeNet::Get();
        const auto st = net.GetStatus();
        if (st.state == aria::net::LinkConnectionState::Connected ||
            st.state == aria::net::LinkConnectionState::Listening ||
            st.state == aria::net::LinkConnectionState::Connecting) {
            net.Disconnect();
        } else if (cfg.network.isHost) {
            net.StartHost(static_cast<uint16_t>(std::clamp(cfg.network.port, 1024, 65535)));
        } else {
            net.ConnectToHost(cfg.network.hostAddress,
                              static_cast<uint16_t>(std::clamp(cfg.network.port, 1024, 65535)));
        }
        return 1;
    }

    using aria::gameplay::GrantKind;
    struct Entry { const char* key; GrantKind kind; };
    static const Entry kGrants[] = {
        {kKeyGrantBulletSouls,   GrantKind::BulletSouls},
        {kKeyGrantGuardianSouls, GrantKind::GuardianSouls},
        {kKeyGrantEnchantSouls,  GrantKind::EnchantSouls},
        {kKeyGrantAbilitySouls,  GrantKind::AbilitySouls},
        {kKeyGrantWeapons,       GrantKind::Weapons},
        {kKeyGrantArmor,         GrantKind::ArmorAndAccessories},
        {kKeyGrantConsumables,   GrantKind::Consumables},
        {kKeyRevealMap,          GrantKind::RevealMap},
        {kKeyCheatsLevelUpOne,   GrantKind::LevelUpOne},
    };
    if (!cfg.cheats.enableCheats) return 0;
    if (std::strcmp(key, kKeyCheatsSetLevel) == 0) {
        aria::gameplay::GrantSystem::Get().RequestSetLevel(cfg.cheats.targetLevel);
        return 1;
    }
    for (const auto& entry : kGrants) {
        if (std::strcmp(key, entry.key) == 0) {
            aria::gameplay::GrantSystem::Get().Request(entry.kind);
            return 1;
        }
    }
    return 0;
}

int AriaUiEnabled(const char* key) {
    if (!key) return 1;
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();

    if (std::strncmp(key, "gameplay.", 9) == 0) {
        if (std::strcmp(key, kKeyQolCycleLoadout) == 0 ||
            std::strcmp(key, kKeyQolSaveLoadoutA) == 0 ||
            std::strcmp(key, kKeyQolSaveLoadoutB) == 0 ||
            std::strcmp(key, kKeyQolSaveLoadoutC) == 0) {
            return cfg.gameplay.enableQuickLoadouts ? 1 : 0;
        }
        if (std::strcmp(key, kKeyQolPityThreshold) == 0) return cfg.gameplay.farmPitySystem ? 1 : 0;
        if (std::strcmp(key, kKeyQolSaveNow) == 0) return cfg.gameplay.allowSaveAnywhere ? 1 : 0;
        return 1;
    }
    if (std::strcmp(key, kKeyControlsAnalogDeadzone) == 0) {
        return cfg.controls.analogToDpad ? 1 : 0;
    }
    if (std::strcmp(key, kKeyDisplayTargetRefreshRate) == 0) {
        return cfg.display.frameInterpolation ? 1 : 0;
    }
    if (std::strncmp(key, "aria_audio.", 11) == 0) {
        if (std::strcmp(key, kKeyAudioMusicPack) == 0 ||
            std::strcmp(key, kKeyAudioReloadPack) == 0 ||
            std::strcmp(key, kKeyAudioCompressedOst) == 0) {
            return cfg.audio.mode == aria::config::AudioMode::Replacement ? 1 : 0;
        }
        return 1;
    }
    if (std::strncmp(key, "mods.", 5) == 0) {
        if (std::strcmp(key, kKeyModsEnable) == 0) return 1;
        return cfg.mods.enableMods ? 1 : 0;
    }
    if (std::strncmp(key, "hd_pack.", 8) == 0) {
        if (std::strcmp(key, kKeyHdPackEnable) == 0 ||
            std::strcmp(key, kKeyHdPackDumpLive) == 0 ||
            std::strcmp(key, kKeyHdPackReload) == 0) {
            return 1;
        }
        return cfg.graphics.enableHdPack ? 1 : 0;
    }
    if (std::strncmp(key, "practice.", 9) == 0) {
        if (std::strcmp(key, kKeyPracticeEnable) == 0 ||
            std::strcmp(key, kKeyPracticeDebugEnable) == 0) return 1;
        if (std::strcmp(key, kKeyPracticeWarpPreset) == 0 ||
            std::strcmp(key, kKeyPracticeWarpNow) == 0) {
            return cfg.practice.enablePracticeTools ? 1 : 0;
        }
        return cfg.practice.enableDebugMenus ? 1 : 0;
    }
    if (std::strncmp(key, "randomizer.", 11) == 0) {
        if (std::strcmp(key, kKeyRandoEnable) == 0) return 1;
        return cfg.randomizer.enableRandomizer ? 1 : 0;
    }
    if (std::strncmp(key, "achievements.", 13) == 0) {
        if (std::strcmp(key, kKeyAchEnable) == 0 || std::strcmp(key, kKeyAchReset) == 0) return 1;
        return cfg.achievements.enableAchievements ? 1 : 0;
    }
    if (std::strncmp(key, "network.", 8) == 0) {
        if (std::strcmp(key, kKeyNetSoulTradeEnable) == 0) return 1;
        if (std::strcmp(key, kKeyNetHostAddress) == 0) {
            return (cfg.network.enableSoulTradeNet && !cfg.network.isHost) ? 1 : 0;
        }
        return cfg.network.enableSoulTradeNet ? 1 : 0;
    }

    const bool ownsCheat = std::strncmp(key, "cheats.", 7) == 0;
    if (!ownsCheat) return 1;
    if (std::strcmp(key, kKeyCheatsEnable) == 0) return 1;

    static const char* const kGatedCheats[] = {
        kKeyCheatsInfiniteHp,   kKeyCheatsInfiniteMp,
        kKeyCheatsFreezeEnemies, kKeyCheatsNoclip,
        kKeyGrantBulletSouls,   kKeyGrantGuardianSouls,
        kKeyGrantEnchantSouls,  kKeyGrantAbilitySouls,
        kKeyGrantWeapons,       kKeyGrantArmor,
        kKeyGrantConsumables,   kKeyRevealMap,
        kKeyCheatsLevelUpOne,   kKeyCheatsTargetLevel,
        kKeyCheatsSetLevel,
    };
    for (const char* gated : kGatedCheats) {
        if (std::strcmp(key, gated) == 0) return cfg.cheats.enableCheats ? 1 : 0;
    }
    return 0;
}

int AriaUiGetText(const char* key, char* buf, std::size_t bufLen) {
    if (!key || !buf || bufLen == 0) return 0;
    const auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (std::strcmp(key, kKeyAudioMusicPack) == 0) {
        CopyStringToBuf(cfg.audio.replacementMusicPack, buf, bufLen);
        return 1;
    }
    if (std::strcmp(key, kKeyModsDirectory) == 0) {
        CopyStringToBuf(cfg.mods.modsDirectory, buf, bufLen);
        return 1;
    }
    if (std::strcmp(key, kKeyRandoSeed) == 0) {
        CopyStringToBuf(std::to_string(cfg.randomizer.seed), buf, bufLen);
        return 1;
    }
    if (std::strcmp(key, kKeyNetHostAddress) == 0) {
        CopyStringToBuf(cfg.network.hostAddress, buf, bufLen);
        return 1;
    }
    if (std::strcmp(key, kKeyHdPackName) == 0) {
        CopyStringToBuf(cfg.graphics.activeHdPackName, buf, bufLen);
        return 1;
    }
    if (std::strcmp(key, kKeyGraphicsCustomTtfPath) == 0) {
        CopyStringToBuf(cfg.graphics.customTtfFontPath, buf, bufLen);
        return 1;
    }
    return 0;
}

int AriaUiSetText(const char* key, const char* value) {
    if (!key || !value) return 0;
    auto& cfg = aria::config::ConfigSystem::Get().GetConfig();
    if (std::strcmp(key, kKeyHdPackName) == 0) {
        cfg.graphics.activeHdPackName = value;
        SaveAndPushConfig();
        aria::graphics::HdAssetPackManager::Get().ScanAndLoad();
        aria::graphics::HdFontRenderer::Get().ForceReload();
        return 1;
    }
    if (std::strcmp(key, kKeyGraphicsCustomTtfPath) == 0) {
        cfg.graphics.customTtfFontPath = value;
        SaveAndPushConfig();
        aria::graphics::HdFontRenderer::Get().ForceReload();
        return 1;
    }
    if (std::strcmp(key, kKeyAudioMusicPack) == 0) {
        cfg.audio.replacementMusicPack = value;
        SaveAndPushConfig();
        return 1;
    }
    if (std::strcmp(key, kKeyModsDirectory) == 0) {
        cfg.mods.modsDirectory = value;
        SaveAndPushConfig();
        aria::mods::ModManager::Get().ScanAndLoad(std::filesystem::path(cfg.mods.modsDirectory));
        return 1;
    }
    if (std::strcmp(key, kKeyRandoSeed) == 0) {
        try {
            cfg.randomizer.seed = static_cast<uint32_t>(std::stoul(value));
            SaveAndPushConfig();
            return 1;
        } catch (...) {
            return 0;
        }
    }
    if (std::strcmp(key, kKeyNetHostAddress) == 0) {
        cfg.network.hostAddress = value;
        SaveAndPushConfig();
        return 1;
    }
    return 0;
}

} // namespace aria::ui
