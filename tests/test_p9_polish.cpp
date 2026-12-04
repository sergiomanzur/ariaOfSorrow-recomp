#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "config/config_system.hpp"
#include "gameplay/achievement_system.hpp"
#include "platform/accessibility_deck.hpp"
#include "platform/diagnostics.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace fs = std::filesystem;

int main() {
    std::cout << "Running P9PolishTest (Accessibility, Steam Deck, Achievements, Profiler, Diagnostics)...\n";
    using namespace aria::platform;
    using namespace aria::gameplay;
    using namespace aria::symbols::cvaos_us;

    // =========================================================================
    // 1. Accessibility: Screen Shake, Reduce Flashing (bright vs dark fade!),
    //    Hold-to-Turbo, High-Contrast LUT, and Faithful zero-touch when OFF.
    // =========================================================================
    {
        auto& acc = AccessibilityAndDeck::Get();
        acc.Reset();

        std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);

        // Seed active screen shake + bright white flash + paletteInvert strobe + hardware whiteout
        ewram[Ewram::SCREEN_SHAKE_PRIO] = 3;
        ewram[Ewram::SCREEN_SHAKE_TIMER] = 20;
        ewram[Ewram::SCREEN_SHAKE_OFS_X] = 4;
        ewram[Ewram::SCREEN_SHAKE_OFS_Y] = static_cast<uint8_t>(static_cast<int8_t>(-3));

        const uint32_t palInvOn = 0x10000u;
        std::memcpy(ewram.data() + Ewram::PALETTE_INVERT, &palInvOn, 4);

        const uint32_t bgFadeOff = Ewram::BG_PALETTE + Ewram::PALETTE_FADE_OFF;
        const uint32_t solidMask = 1u << 16;
        std::memcpy(ewram.data() + bgFadeOff + Ewram::PAL_FADE_ACTIVE, &solidMask, 4);
        ewram[bgFadeOff + Ewram::PAL_FADE_COLOR_R] = 31;
        ewram[bgFadeOff + Ewram::PAL_FADE_COLOR_G] = 31;
        ewram[bgFadeOff + Ewram::PAL_FADE_COLOR_B] = 31;
        const int32_t zeroWeight = 0;
        std::memcpy(ewram.data() + bgFadeOff + Ewram::PAL_FADE_WEIGHT_16, &zeroWeight, 4);

        // OBJ palette has a normal fade-to-black (0,0,0) -> MUST NOT be altered!
        const uint32_t objFadeOff = Ewram::OBJ_PALETTE + Ewram::PALETTE_FADE_OFF;
        std::memcpy(ewram.data() + objFadeOff + Ewram::PAL_FADE_ACTIVE, &solidMask, 4);
        ewram[objFadeOff + Ewram::PAL_FADE_COLOR_R] = 0;
        ewram[objFadeOff + Ewram::PAL_FADE_COLOR_G] = 0;
        ewram[objFadeOff + Ewram::PAL_FADE_COLOR_B] = 0;
        std::memcpy(ewram.data() + objFadeOff + Ewram::PAL_FADE_WEIGHT_16, &zeroWeight, 4);

        uint16_t bldCntWhite = 0x00BFu; // bits 6..7 == 2 (brightness increase = whiteout)
        uint16_t bldY = 16;

        // With all toggles OFF, nothing is modified (Faithful Core)
        acc.ApplyFrameAccessibility(ewram.data(), ewram.size(), &bldCntWhite, &bldY, 6);
        assert(ewram[Ewram::SCREEN_SHAKE_TIMER] == 20);
        assert(bldY == 16);

        // Enable Accessibility mitigations
        aria::config::AccessibilityConfig acfg;
        acfg.reduceScreenShake = true;
        acfg.reduceFlashing = true;
        acfg.highContrastMode = true;
        acfg.holdToTurbo = true;
        acfg.uiScale = 1.5f;
        acfg.textScale = 1.35f;
        acc.SetConfig(acfg);

        // Hold B button (0x0002) with newInput == 0
        const uint16_t heldB = 0x0002u;
        std::memcpy(ewram.data() + Ewram::INPUT_HELD, &heldB, 2);

        acc.ApplyFrameAccessibility(ewram.data(), ewram.size(), &bldCntWhite, &bldY, 12);

        // Screen shake cleared
        assert(ewram[Ewram::SCREEN_SHAKE_TIMER] == 0);
        assert(ewram[Ewram::SCREEN_SHAKE_OFS_X] == 0);
        assert(ewram[Ewram::SCREEN_SHAKE_OFS_Y] == 0);

        // Palette invert clamped to 1 (off)
        uint32_t palInvAfter = 0;
        std::memcpy(&palInvAfter, ewram.data() + Ewram::PALETTE_INVERT, 4);
        assert(palInvAfter == 1u);

        // Bright BG white flash damped, dark OBJ fade untouched!
        assert(ewram[bgFadeOff + Ewram::PAL_FADE_COLOR_R] <= 14);
        int32_t bgWeightAfter = 0, objWeightAfter = 0;
        std::memcpy(&bgWeightAfter, ewram.data() + bgFadeOff + Ewram::PAL_FADE_WEIGHT_16, 4);
        std::memcpy(&objWeightAfter, ewram.data() + objFadeOff + Ewram::PAL_FADE_WEIGHT_16, 4);
        assert(bgWeightAfter >= 0x9000);
        assert(objWeightAfter == 0); // Normal dark fade preserved!

        // Hardware whiteout bldY clamped to <= 4; darkness fade (0x00FF) untouched
        assert(bldY <= 4);
        uint16_t bldCntDark = 0x00FFu;
        uint16_t bldYDark = 16;
        acc.ApplyFrameAccessibility(ewram.data(), ewram.size(), &bldCntDark, &bldYDark, 13);
        assert(bldYDark == 16);

        // Hold-to-turbo pulsed KEY_B into inputData.newInput
        uint16_t newIn = 0;
        std::memcpy(&newIn, ewram.data() + Ewram::INPUT_NEW, 2);
        assert((newIn & 0x0002u) != 0);

        // High-contrast framebuffer enhancement modifies midtones cleanly
        uint8_t rgb[6] = {20, 128, 220, 0, 255, 64};
        acc.ApplyFramebufferHighContrast(rgb, 2, 1);
        assert(rgb[0] < 20);  // dark gets deeper
        assert(rgb[2] > 220); // bright pops more
        assert(rgb[4] == 255);

        const auto tel = acc.GetTelemetry();
        assert(tel.shakesSuppressed >= 1);
        assert(tel.flashesDamped >= 1);
        assert(tel.turboPulsesInjected >= 1);

        // Steam Deck preset & VDF export
        aria::config::AriaConfig fullCfg;
        AccessibilityAndDeck::ApplySteamDeckPreset(fullCfg);
        assert(fullCfg.display.windowWidth == 1280 && fullCfg.display.windowHeight == 800);
        assert(fullCfg.controls.glyphStyle == aria::config::GlyphStyle::SteamDeck);
        assert(std::fabs(fullCfg.accessibility.uiScale - 1.25f) < 0.01f);

        const fs::path vdfPath = fs::temp_directory_path() / "aria_test_steam_deck.vdf";
        assert(AccessibilityAndDeck::ExportSteamInputProfile(vdfPath));
        assert(fs::exists(vdfPath) && fs::file_size(vdfPath) > 200);
        fs::remove(vdfPath);
        acc.Reset();
    }

    // =========================================================================
    // 2. Achievements Engine: Exact decomp completion math, cheat-lockout,
    //    unlock triggers, toast queue, and JSON persistence roundtrip.
    // =========================================================================
    {
        auto& ach = AchievementSystem::Get();
        ach.Reset();
        const fs::path achFile = fs::temp_directory_path() / "aria_test_achievements.json";
        std::error_code ec;
        fs::remove(achFile, ec);
        ach.SetSavePath(achFile);

        std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        ewram[Ewram::CURRENT_AREA] = 0;
        ewram[Ewram::CURRENT_ROOM] = 0; // Hakuba Shrine prologue — must NOT unlock castle_corridor yet
        assert(ach.UpdateFromGuest(ewram.data(), ewram.size(), false) == 0);

        ewram[Ewram::CURRENT_ROOM] = 3; // Castle Corridor
        ewram[Ewram::CURRENT_LEVEL] = 55;
        const uint32_t gold = 150000u;
        std::memcpy(ewram.data() + Ewram::CURRENT_GOLD, &gold, 4);
        const uint16_t bosses = BossDefeatedFlags::CREAKING_SKULL | BossDefeatedFlags::DEATH | BossDefeatedFlags::CHAOS;
        std::memcpy(ewram.data() + Ewram::BOSS_EVENT_FLAGS, &bosses, 2);

        // Populate all 114 collectible souls (55 Red + 24 Blue + 35 Yellow)
        auto giveSouls = [&](uint32_t baseOff, int count) {
            for (int i = 0; i < count; ++i) {
                const uint32_t byteOff = baseOff + static_cast<uint32_t>(i >> 1);
                ewram[byteOff] |= (i & 1) ? 0x10u : 0x01u;
            }
        };
        giveSouls(Ewram::RED_SOUL_INV, 0x37);
        giveSouls(Ewram::BLUE_SOUL_INV, 0x18);
        giveSouls(Ewram::YELLOW_SOUL_INV, 0x23);
        assert(AchievementSystem::CountUniqueSouls(ewram.data(), ewram.size()) == 114);
        assert(AchievementSystem::ComputeSoulCompletionTenths(ewram.data(), ewram.size()) == 1000);

        // Populate 848 visited map cells (0x350) -> exact 100.0% map completion
        int remaining = 0x350;
        for (int half = 0; half < 2 && remaining > 0; ++half) {
            for (int row = 0; row < 40 && remaining > 0; ++row) {
                const uint32_t off = Ewram::MAP_CELLS + static_cast<uint32_t>((half * 40 + row) * 8);
                uint32_t mask = 0;
                for (int bit = 0; bit < 32 && remaining > 0; ++bit) {
                    mask |= (1u << bit);
                    --remaining;
                }
                std::memcpy(ewram.data() + off, &mask, 4);
            }
        }
        assert(AchievementSystem::ComputeMapCompletionTenths(ewram.data(), ewram.size()) == 1000);

        // Cheats master gate alone with zero active cheats must NOT block achievements;
        // enabling any actual cheat (e.g. infiniteHP) MUST block unlocking!
        aria::config::CheatsConfig cheatCfg{};
        cheatCfg.enableCheats = true;
        assert(!cheatCfg.AnyActiveCheat());
        cheatCfg.infiniteHP = true;
        assert(cheatCfg.AnyActiveCheat());
        assert(ach.UpdateFromGuest(ewram.data(), ewram.size(), cheatCfg.AnyActiveCheat()) == 0);
        assert(ach.GetSummary().blockedByCheats == true);
        assert(ach.GetSummary().unlockedCount == 0);

        // Cheats off -> unlocks Castle Corridor + First Soul + 3 Bosses + 50%/100% Souls + 100% Map + Lv50 + 100kG = 10!
        // Run 15 frames to exercise the 15-frame soul/map completion polling cadence.
        size_t newlyUnlocked = 0;
        for (int f = 0; f < 15; ++f) {
            newlyUnlocked += ach.UpdateFromGuest(ewram.data(), ewram.size(), false);
        }
        assert(newlyUnlocked == 10);
        assert(ach.GetSummary().unlockedCount == 10);

        ActiveToast toast;
        assert(ach.GetActiveToast(toast));
        assert(toast.remainingSec > 4.0f);

        // Reload from persisted JSON file in clean state
        ach.Reset();
        ach.SetSavePath(achFile);
        assert(ach.LoadFromDisk());
        assert(ach.GetSummary().unlockedCount == 10);

        ach.ResetProgress(true);
        assert(!fs::exists(achFile));
        ach.Reset();
    }

    // =========================================================================
    // 3. Performance Profiler & Crash Diagnostics Report Export
    // =========================================================================
    {
        auto& diag = Diagnostics::Get();
        diag.Reset();
        diag.SetBuildAndRomInfo("abd71fe01ebb201bcc133074db1dd8c5253776c7", "C:/AriaRecomp");

        for (int i = 0; i < 99; ++i) {
            diag.RecordFrameDeltaMs(16.67f);
        }
        diag.RecordFrameDeltaMs(33.33f); // 1 jank frame (>22ms) -> p99 = 33.33ms (1% low = 30 FPS)

        const PerfSnapshot perf = diag.GetPerfSnapshot();
        assert(perf.sampleCount == 100);
        assert(perf.totalFrames == 100);
        assert(perf.jankFrames == 1);
        assert(perf.avgFps > 58.0f && perf.avgFps < 61.0f);
        assert(perf.p99FrameMs >= 33.0f);
        assert(perf.onePercentLowFps > 29.0f && perf.onePercentLowFps < 31.0f);

        GuestBreadcrumb crumb{1234, 4, 1, 6, 7, 0x0800F1FCu};
        diag.UpdateBreadcrumb(crumb);
        const GuestBreadcrumb readBack = diag.GetBreadcrumb();
        assert(readBack.frameCount == 1234 && readBack.areaId == 6 && readBack.roomId == 7 && readBack.guestPc == 0x0800F1FCu);

        const fs::path reportPath = fs::temp_directory_path() / "aria_test_diag.log";
        assert(diag.WriteDiagnosticReport(reportPath, "Unit Test"));
        {
            std::ifstream ifs(reportPath);
            std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            assert(content.find("AriaRecomp Diagnostic & Performance Report") != std::string::npos);
            assert(content.find("Area 6, Room 7") != std::string::npos);
            assert(content.find("abd71fe01ebb201bcc133074db1dd8c5253776c7") != std::string::npos);
        }
        fs::remove(reportPath);

        const fs::path crashPath = fs::temp_directory_path() / "aria_test_crash.log";
        diag.InstallCrashHandlers(crashPath);
        assert(diag.AreCrashHandlersInstalled());
        diag.UninstallCrashHandlers();
        assert(!diag.AreCrashHandlersInstalled());
        diag.Reset();
    }

    std::cout << "All P9PolishTest assertions passed!\n";
    return 0;
}
