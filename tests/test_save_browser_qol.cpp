#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "config/config_system.hpp"
#include "gameplay/cheat_system.hpp"
#include "gameplay/qol_system.hpp"
#include "state/save_state_browser.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace fs = std::filesystem;

namespace {

template <typename T>
T ReadLe(const uint8_t* p) {
    T v{};
    std::memcpy(&v, p, sizeof(v));
    return v;
}

template <typename T>
void WriteLe(uint8_t* p, T v) {
    std::memcpy(p, &v, sizeof(v));
}

} // namespace

int main() {
    using namespace aria::gameplay;
    using namespace aria::state;
    using namespace aria::symbols::cvaos_us;

    std::cout << "Running SaveBrowserQolTest (Retry, Save Anywhere, Auto-Save, Skip, Cheats, Visual Browser)...\n";

    const fs::path workRoot = fs::temp_directory_path() / "aria_save_browser_qol_test";
    std::error_code ec;
    fs::remove_all(workRoot, ec);
    fs::create_directories(workRoot, ec);

    std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
    std::vector<uint8_t> sram(aria::symbols::SRAM_SIZE, 0);
    GuestSramAccess sramAcc;
    sramAcc.read8 = [&](uint32_t off) -> uint8_t {
        return (off < sram.size()) ? sram[off] : 0;
    };
    sramAcc.write8 = [&](uint32_t off, uint8_t v) {
        if (off < sram.size()) sram[off] = v;
    };

    // Helper: set valid active gameplay state
    auto initGameplay = [&](uint8_t area, uint8_t room, uint32_t roomDef, int16_t px, int16_t py) {
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        ewram[Ewram::CURRENT_AREA] = area;
        ewram[Ewram::CURRENT_ROOM] = room;
        WriteLe<uint32_t>(ewram.data() + Ewram::CURRENT_ROOM_DEF, roomDef);
        WriteLe<uint16_t>(ewram.data() + Ewram::MAX_HP, 500);
        WriteLe<int16_t>(ewram.data() + Ewram::CURRENT_HP, 420);
        WriteLe<uint16_t>(ewram.data() + Ewram::MAX_MP, 240);
        WriteLe<int16_t>(ewram.data() + Ewram::CURRENT_MP, 150);
        ewram[Ewram::CURRENT_LEVEL] = 32;
        WriteLe<uint32_t>(ewram.data() + Ewram::CURRENT_GOLD, 12345u);
        WriteLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X, static_cast<int32_t>(px) << 16);
        WriteLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_Y, static_cast<int32_t>(py) << 16);
        WriteLe<uint16_t>(ewram.data() + Ewram::BG1_INFO + 0x06, 64);
        WriteLe<uint16_t>(ewram.data() + Ewram::BG1_INFO + 0x0A, 128);
        WriteLe<uint16_t>(ewram.data() + Ewram::BG1_INFO + 0x16, 480);
        WriteLe<uint16_t>(ewram.data() + Ewram::BG1_INFO + 0x18, 320);
        // Point BG1 metadata at a tiny 1-cell-high header inside EWRAM to verify -0x30 camera adjustment
        constexpr uint32_t kFakeMetaOff = 0x3F000;
        ewram[kFakeMetaOff + 0] = 2; // widthCells = 2
        ewram[kFakeMetaOff + 1] = 1; // heightCells = 1 (< 2 -> savedCameraY -= 0x30)
        WriteLe<uint32_t>(ewram.data() + Ewram::BG1_INFO, aria::symbols::EWRAM_BASE + kFakeMetaOff);
    };

    // =========================================================================
    // 1. Native Retail SRAM Save Anywhere & Auto-Save on Room Change
    // =========================================================================
    {
        auto& qol = QolSystem::Get();
        aria::config::GameplayConfig gCfg{};
        gCfg.allowSaveAnywhere = true;
        gCfg.autoSaveOnRoomChange = true;
        qol.Initialize(gCfg);
        qol.ResetSessionTracking();

        initGameplay(0, 3, 0x08510000u, 96, 112);
        ewram[Ewram::CURRENT_SAVE_SLOT] = 0; // File 1

        // First Update sees new room (0,3) -> triggers Auto-Save on Room Change!
        qol.Update(ewram.data(), ewram.size(), nullptr, &sramAcc);
        assert(qol.GetTelemetry().autoSaves == 1);
        assert(std::memcmp(sram.data(), "CASTLEVANIA2-010", 16) == 0);
        assert((sram[0x10] & 0x01u) == 0); // Slot 0 unlocked after save
        assert(ReadLe<uint32_t>(ewram.data() + Ewram::ROOM_DATA) == 0x08510000u);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::SAVED_PLAYER_X) == 96);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::SAVED_PLAYER_Y) == 112);
        assert(ReadLe<uint16_t>(ewram.data() + Ewram::SAVED_CAMERA_X) == 64);
        assert(ReadLe<uint16_t>(ewram.data() + Ewram::SAVED_CAMERA_Y) == static_cast<uint16_t>(128 - 0x30));
        assert(ewram[Ewram::SAVE_LEVEL] == 32);
        assert(ReadLe<uint32_t>(ewram.data() + Ewram::SAVE_GOLD) == 12345u);

        // Verify SRAM slot 0 header block (+0x190) has exact gold/level!
        const uint32_t slot0Header = 0x10u + 0x190u;
        assert(sram[slot0Header + 0x0C] == 32);
        assert(ReadLe<uint32_t>(sram.data() + slot0Header + 0x14) == 12345u);

        // Boss fight MUST block Save Anywhere!
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, StateFlags::BOSS_FIGHT);
        std::string status;
        assert(!qol.PerformSaveAnywhere(ewram.data(), ewram.size(), sramAcc, &status));
        assert(status.find("boss") != std::string::npos);

        // Clear boss fight -> manual RequestSaveAnywhere succeeds!
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, 0);
        qol.RequestSaveAnywhere();
        qol.Update(ewram.data(), ewram.size(), nullptr, &sramAcc);
        assert(qol.GetTelemetry().manualSaves == 1);
    }

    // =========================================================================
    // 2. Boss Quick Retry & Death Quick Retry (preserving Chaos scripted defeat)
    // =========================================================================
    {
        auto& qol = QolSystem::Get();
        aria::config::GameplayConfig gCfg{};
        gCfg.deathQuickRetry = true;
        gCfg.bossQuickRetry = true;
        qol.Initialize(gCfg);
        qol.ResetSessionTracking();

        // Enter regular room (0, 3) -> captures room checkpoint
        initGameplay(0, 3, 0x08510000u, 80, 120);
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, 0);
        qol.Update(ewram.data(), ewram.size());
        assert(qol.GetTelemetry().hasRoomCheckpoint);

        // Enter boss arena (0, 10) & start boss fight -> captures boss checkpoint
        initGameplay(0, 10, 0x08510A00u, 48, 128);
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, StateFlags::BOSS_FIGHT);
        qol.Update(ewram.data(), ewram.size());
        assert(qol.GetTelemetry().hasBossCheckpoint);
        assert(qol.GetTelemetry().lastBossArea == 0 && qol.GetTelemetry().lastBossRoom == 10);

        // Simulate Soma dying in boss fight
        WriteLe<int16_t>(ewram.data() + Ewram::CURRENT_HP, 0);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Death);
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, StateFlags::BOSS_FIGHT | StateFlags::PLAYER_DEAD);
        qol.Update(ewram.data(), ewram.size());

        // Boss Quick Retry must restore full HP/MP and jump right back to boss room!
        assert(qol.GetTelemetry().bossRetries == 1);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::CURRENT_HP) == 500);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::CURRENT_MP) == 240);
        assert(ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::RoomJump));
        assert(ReadLe<uint32_t>(ewram.data() + Ewram::ROOM_JUMP_DEST) == 0x08510A00u);
        assert((ReadLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS) & StateFlags::PLAYER_DEAD) == 0);

        // Enter normal room (2, 12) and die -> Death Quick Retry fires!
        initGameplay(2, 12, 0x08512C00u, 72, 100);
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, 0);
        qol.Update(ewram.data(), ewram.size());

        WriteLe<int16_t>(ewram.data() + Ewram::CURRENT_HP, 0);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Death);
        qol.Update(ewram.data(), ewram.size());
        assert(qol.GetTelemetry().deathRetries == 1);
        assert(ReadLe<uint32_t>(ewram.data() + Ewram::ROOM_JUMP_DEST) == 0x08512C00u);

        // Scripted Chaos defeat (STATE_CHAOS_FIGHT) MUST NOT be intercepted!
        initGameplay(11, 20, 0x0851FF00u, 100, 100);
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, StateFlags::CHAOS_FIGHT);
        qol.Update(ewram.data(), ewram.size());
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Death);
        qol.Update(ewram.data(), ewram.size());
        assert(ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::Death));
    }

    // =========================================================================
    // 3. Skip Boot/Intro & Skip Seen Cutscenes (with persistence)
    // =========================================================================
    {
        auto& qol = QolSystem::Get();
        aria::config::GameplayConfig gCfg{};
        gCfg.skipIntro = true;
        gCfg.skipSeenCutscenes = true;
        qol.Initialize(gCfg);
        qol.ResetSessionTracking();
        const fs::path seenFile = workRoot / "aria_seen_cutscenes.txt";
        qol.SetSeenCutscenesPath(seenFile);

        // Skip Intro during KonamiLogo stage 3
        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::KonamiLogo);
        ewram[Ewram::GAME_MODE_STAGE] = 3;
        WriteLe<uint16_t>(ewram.data() + Ewram::GAME_MODE_TIMER, 240);
        WriteLe<uint16_t>(ewram.data() + Ewram::INPUT_NEW, 0);
        uint16_t bldY = 4;
        qol.Update(ewram.data(), ewram.size(), &bldY);
        assert((ReadLe<uint16_t>(ewram.data() + Ewram::INPUT_NEW) & 0x0008u) != 0);
        assert(ReadLe<uint16_t>(ewram.data() + Ewram::GAME_MODE_TIMER) == 1);

        // First viewing of cutscene 0x08520000: MUST NOT skip, records on close!
        initGameplay(0, 3, 0x08510000u, 80, 120);
        WriteLe<uint32_t>(ewram.data() + Ewram::CONVERSATION_TEXT, 0x08520000u);
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 0;
        ewram[Ewram::TEXT_WINDOW_OPENING] = 36;
        ewram[Ewram::TEXT_WINDOW_STATE] = 4;
        qol.Update(ewram.data(), ewram.size());
        assert((ewram[Ewram::TEXT_WINDOW_STATE] & 0x0Fu) == 4); // Not skipped first time

        // Close dialogue -> persists seen cutscene pointer
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 255;
        ewram[Ewram::TEXT_WINDOW_OPENING] = 0;
        qol.Update(ewram.data(), ewram.size());
        assert(qol.GetTelemetry().seenCutscenesCount == 1);
        assert(fs::exists(seenFile));

        // Reload seen list and replay same cutscene -> MUST auto-skip (state = 5)!
        qol.ResetSessionTracking();
        assert(qol.LoadSeenCutscenes());
        WriteLe<uint32_t>(ewram.data() + Ewram::CONVERSATION_TEXT, 0x08520000u);
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 0;
        ewram[Ewram::TEXT_WINDOW_OPENING] = 36;
        ewram[Ewram::TEXT_WINDOW_STATE] = 4;
        qol.Update(ewram.data(), ewram.size());
        assert((ewram[Ewram::TEXT_WINDOW_STATE] & 0x0Fu) == 5);
        assert(qol.GetTelemetry().cutscenesSkipped == 1);
    }

    // =========================================================================
    // 4. Extra Cheats: Freeze Enemies (timeStopTimer) & Noclip (Free-Fly)
    // =========================================================================
    {
        auto& cheats = CheatSystem::Get();
        aria::config::CheatsConfig cCfg{};
        cCfg.enableCheats = true;
        cCfg.freezeEnemies = true;
        cCfg.noclip = true;
        cheats.SetConfig(cCfg);

        initGameplay(0, 3, 0x08510000u, 100, 100);
        WriteLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::VEL_Y, 4 << 16);
        WriteLe<uint16_t>(ewram.data() + Ewram::INPUT_HELD, 0x0010u | 0x0040u); // Right + Up

        cheats.ApplyFrameCheats(ewram.data(), ewram.size(), nullptr, 0);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::TIME_STOP_TIMER) == 60);
        assert((ReadLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_X) >> 16) == 103);
        assert((ReadLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::POS_Y) >> 16) == 97);
        assert(ReadLe<int32_t>(ewram.data() + Ewram::ENTITY_ARRAY + EntityOffsets::VEL_Y) == 0);

        // Disabling Freeze Enemies must cleanly release timeStopTimer to 0!
        cCfg.freezeEnemies = false;
        cheats.SetConfig(cCfg);
        cheats.ApplyFrameCheats(ewram.data(), ewram.size(), nullptr, 0);
        assert(ReadLe<int16_t>(ewram.data() + Ewram::TIME_STOP_TIMER) == 0);

        cCfg.enableCheats = false;
        cheats.SetConfig(cCfg);
    }

    // =========================================================================
    // 5. Visual Save-State Browser (Thumbnails, Metadata JSON, Notes, Delete)
    // =========================================================================
    {
        auto& browser = SaveStateBrowser::Get();
        browser.Reset();
        const fs::path fakeRom = workRoot / "Castlevania - Aria of Sorrow (USA).gba";
        browser.SetRomPath(fakeRom);

        // Create a dummy .state1 file mimicking gbarecomp save_state output
        {
            std::ofstream sf(browser.GetStatePath(1), std::ios::binary);
            sf << "GBAS_FAKE_STATE_PAYLOAD_1234567890";
        }

        // Capture a live 240x160 RGB888 framebuffer
        std::vector<uint8_t> rgb(240u * 160u * 3u, 0);
        for (size_t i = 0; i < 240u * 160u; ++i) {
            rgb[i * 3 + 0] = 40;
            rgb[i * 3 + 1] = 120;
            rgb[i * 3 + 2] = 210;
        }
        browser.CaptureLiveFramebuffer(rgb.data(), 240, 160);

        // Populate Clock Tower Hard Mode boss fight state
        initGameplay(6, 7, 0x08516700u, 80, 100);
        ewram[Ewram::DIFFICULTY_BYTE] = 0x10u; // Hard Mode
        WriteLe<uint32_t>(ewram.data() + Ewram::IN_GAME_TIMER, (3600u + 120u + 3u) * 60u); // 01:02:03
        WriteLe<uint32_t>(ewram.data() + Ewram::STATE_FLAGS, StateFlags::BOSS_FIGHT);

        assert(browser.SaveSlotSidecar(1, ewram.data(), ewram.size(), "Before Death Boss"));
        assert(fs::exists(browser.GetMetaPath(1)));
        assert(fs::exists(browser.GetThumbnailPath(1)));

        // Reload from disk in fresh state and verify every single metadata & PNG pixel field!
        browser.RefreshSlots();
        const auto s1 = browser.GetSlot(1);
        assert(s1.exists && s1.hasMetadata && s1.hasThumbnail);
        assert(s1.areaId == 6 && s1.roomId == 7 && s1.areaName == "Clock Tower");
        assert(s1.character == "Soma" && s1.difficulty == "Hard");
        assert(s1.level == 32 && s1.hp == 420 && s1.maxHp == 500 && s1.gold == 12345u);
        assert(s1.inBossFight == true);
        assert(SaveStateBrowser::FormatPlaytime(s1.playtimeFrames) == "01:02:03");
        assert(s1.note == "Before Death Boss");

        SaveSlotThumbnailRgba thumb;
        assert(browser.GetSlotThumbnail(1, thumb));
        assert(thumb.width == 240 && thumb.height == 160);
        assert(thumb.rgba[0] == 40 && thumb.rgba[1] == 120 && thumb.rgba[2] == 210 && thumb.rgba[3] == 255);

        // Rename note & verify persistence
        assert(browser.SetSlotNote(1, "Death No-Hit Practice"));
        browser.RefreshSlots();
        assert(browser.GetSlot(1).note == "Death No-Hit Practice");

        // Delete slot -> removes .state1, .meta.json, and .png
        assert(browser.DeleteSlot(1));
        assert(!fs::exists(browser.GetStatePath(1)));
        assert(!fs::exists(browser.GetMetaPath(1)));
        assert(!fs::exists(browser.GetThumbnailPath(1)));
        assert(!browser.GetSlot(1).exists);

        browser.Reset();
    }

    fs::remove_all(workRoot, ec);
    std::cout << "All SaveBrowserQolTest assertions PASSED!\n";
    return 0;
}
