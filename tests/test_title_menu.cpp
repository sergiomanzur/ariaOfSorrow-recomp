#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

#include "../src/ui/title_settings_menu.hpp"
#include "../symbols/cvaos_symbols.hpp"

using namespace aria::symbols::cvaos_us;

namespace {

constexpr uint32_t kMenuBase =
    Ewram::ENTITY_ARRAY + static_cast<uint32_t>(EntitySlots::TITLE_MENU * Ewram::ENTITY_SIZE);
constexpr uint16_t kKeyA     = 0x0001u;
constexpr uint16_t kKeyStart = 0x0008u;
constexpr uint16_t kKeyUp    = 0x0040u;
constexpr uint16_t kKeyDown  = 0x0080u;

void WriteU16(std::vector<uint8_t>& mem, uint32_t off, uint16_t v) {
    std::memcpy(mem.data() + off, &v, sizeof(v));
}

uint16_t ReadU16(const std::vector<uint8_t>& mem, uint32_t off) {
    uint16_t v = 0;
    std::memcpy(&v, mem.data() + off, sizeof(v));
    return v;
}

void WriteU32(std::vector<uint8_t>& mem, uint32_t off, uint32_t v) {
    std::memcpy(mem.data() + off, &v, sizeof(v));
}

std::vector<uint8_t> MakeTitleEwram(uint8_t nativeCount = 2) {
    std::vector<uint8_t> ewram(0x26000, 0);
    ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::TitleScreen);
    ewram[Ewram::GAME_MODE_STAGE] = 8;
    WriteU16(ewram, Ewram::GAME_MODE_TIMER, 600);
    WriteU32(ewram, kMenuBase + EntityOffsets::UPDATE_FUNC, Functions::TITLE_SCREEN_MENU_UPDATE);
    ewram[kMenuBase + TitleMenuOffsets::CURSOR] = 0;
    ewram[kMenuBase + TitleMenuOffsets::COUNT] = nativeCount;
    ewram[kMenuBase + TitleMenuOffsets::CONFIRMED] = 0;
    ewram[kMenuBase + TitleMenuOffsets::FIRST] = 0;
    ewram[kMenuBase + TitleMenuOffsets::SLIDING] = 0;
    return ewram;
}

void TestTwoOptionNavigationAndConfirm() {
    auto& menu = aria::ui::TitleSettingsMenu::Get();
    menu.Reset();

    auto ewram = MakeTitleEwram(2); // GAME START (0), SOUL TRADE (1), SETTINGS (2)

    // Initial idle frame on GAME START
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(menu.GetRenderState().visible);
    assert(!menu.IsSelected());
    assert(menu.GetRenderState().nativeCount == 2);
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == 0);

    // Move native cursor to SOUL TRADE (1), then press DOWN -> selects SETTINGS
    ewram[kMenuBase + TitleMenuOffsets::CURSOR] = 1;
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyDown);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(menu.IsSelected());
    assert(menu.GetRenderState().selected);
    // Native cursor set to -1 so neither GAME START nor SOUL TRADE highlights
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == -1);
    // KEY_DOWN consumed so TitleScreenMenu_Update does not wrap cursor
    assert((ReadU16(ewram, Ewram::INPUT_REPEATED) & kKeyDown) == 0);

    // Press A on SETTINGS -> opens Settings Overlay and strips KEY_A so title
    // screen does not confirm GAME START / SOUL TRADE
    WriteU16(ewram, Ewram::INPUT_NEW, kKeyA);
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyA);
    assert(menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert((ReadU16(ewram, Ewram::INPUT_NEW) & (kKeyA | kKeyStart)) == 0);
    assert(menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == -1);

    // While Settings Overlay is open, 10s attract-mode timer stays pinned to 600
    WriteU16(ewram, Ewram::GAME_MODE_TIMER, 5);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, true));
    assert(ReadU16(ewram, Ewram::GAME_MODE_TIMER) == 600);

    // Closing Settings Overlay suppresses A/Start briefly so no accidental trigger
    WriteU16(ewram, Ewram::INPUT_NEW, kKeyStart);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert((ReadU16(ewram, Ewram::INPUT_NEW) & kKeyStart) == 0);

    // Press DOWN on SETTINGS -> wraps cleanly to GAME START (cursor = 0)
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyDown);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(!menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == 0);

    // Press UP from GAME START (0) -> wraps directly to SETTINGS
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyUp);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == -1);

    // Press UP from SETTINGS -> returns to SOUL TRADE (1)
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyUp);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(!menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == 1);

    std::cout << "[PASS] TestTwoOptionNavigationAndConfirm\n";
}

void TestExtraUnlockedAndTimeoutSafety() {
    auto& menu = aria::ui::TitleSettingsMenu::Get();
    menu.Reset();

    // Unlocked Extra mode has 3 native items (GAME START=0, SOUL TRADE=1, SPECIAL=2)
    auto ewram = MakeTitleEwram(3);
    ewram[kMenuBase + TitleMenuOffsets::CURSOR] = 2;
    WriteU16(ewram, Ewram::INPUT_REPEATED, kKeyDown);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(menu.IsSelected());
    assert(menu.GetRenderState().nativeCount == 3);

    // If attract-mode demo timer hits 1, SETTINGS releases cleanly to cursor=0
    // so GameModeTitleScreenUpdate never reads sTitleScreenNextGameMode[-1]
    WriteU16(ewram, Ewram::GAME_MODE_TIMER, 1);
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(!menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == 0);

    // Stage 9 fade-out smoothly reduces fadeAlpha based on bldY (0..16)
    ewram[Ewram::GAME_MODE_STAGE] = 9;
    ewram[kMenuBase + TitleMenuOffsets::CONFIRMED] = 1;
    assert(!menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 8, false));
    assert(menu.GetRenderState().visible);
    assert(std::fabs(menu.GetRenderState().fadeAlpha - 0.5f) < 0.01f);

    // Leaving TitleScreen hides overlay immediately
    ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::MainMenu);
    menu.SyncFromFrame(ewram.data(), ewram.size());
    assert(!menu.GetRenderState().visible);

    std::cout << "[PASS] TestExtraUnlockedAndTimeoutSafety\n";
}

void TestPointerOpenRequest() {
    auto& menu = aria::ui::TitleSettingsMenu::Get();
    menu.Reset();

    auto ewram = MakeTitleEwram(2);
    menu.RequestSelectAndOpen();
    assert(menu.OnTitleScreenUpdate(ewram.data(), ewram.size(), 16, false));
    assert(menu.IsSelected());
    assert(static_cast<int8_t>(ewram[kMenuBase + TitleMenuOffsets::CURSOR]) == -1);

    std::cout << "[PASS] TestPointerOpenRequest\n";
}

} // namespace

int main() {
    std::cout << "--- Running TitleSettingsMenu Unit Tests ---\n";
    TestTwoOptionNavigationAndConfirm();
    TestExtraUnlockedAndTimeoutSafety();
    TestPointerOpenRequest();
    std::cout << "--- All TitleSettingsMenu Tests Passed! ---\n";
    return 0;
}
