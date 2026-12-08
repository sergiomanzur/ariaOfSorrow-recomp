#include "ui/title_settings_menu.hpp"

#include <algorithm>
#include <cstring>

#include "symbols/cvaos_symbols.hpp"

namespace aria::ui {
namespace {

constexpr uint16_t kKeyA     = 0x0001u;
constexpr uint16_t kKeyB     = 0x0002u;
constexpr uint16_t kKeyStart = 0x0008u;
constexpr uint16_t kKeyUp    = 0x0040u;
constexpr uint16_t kKeyDown  = 0x0080u;
constexpr uint16_t kTitleTimerResetFrames = 10u * 60u; // game_modes.c:1181

uint16_t ReadU16(const uint8_t* mem, uint32_t off) {
    uint16_t v = 0;
    std::memcpy(&v, mem + off, sizeof(v));
    return v;
}

void WriteU16(uint8_t* mem, uint32_t off, uint16_t v) {
    std::memcpy(mem + off, &v, sizeof(v));
}

uint32_t ReadU32(const uint8_t* mem, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, mem + off, sizeof(v));
    return v;
}

int32_t ReadS32(const uint8_t* mem, uint32_t off) {
    int32_t v = 0;
    std::memcpy(&v, mem + off, sizeof(v));
    return v;
}

} // namespace

TitleSettingsMenu& TitleSettingsMenu::Get() {
    static TitleSettingsMenu instance;
    return instance;
}

void TitleSettingsMenu::Reset() {
    m_render = {};
    m_selected = false;
    m_prevRuntimeUiOpen = false;
    m_suppressConfirmFrames = 0;
    m_pendingPointerOpen.store(false, std::memory_order_relaxed);
}

void TitleSettingsMenu::RequestSelectAndOpen() {
    m_pendingPointerOpen.store(true, std::memory_order_relaxed);
}

void TitleSettingsMenu::SyncFromFrame(const uint8_t* ewram, size_t ewramSize) {
    using namespace aria::symbols::cvaos_us;
    if (!ewram || ewramSize < Ewram::ENTITY_ARRAY + (EntitySlots::TITLE_MENU + 1) * Ewram::ENTITY_SIZE) {
        m_render.visible = false;
        m_selected = false;
        return;
    }
    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t stage = ewram[Ewram::GAME_MODE_STAGE];
    if (gameMode != static_cast<uint8_t>(TopGameMode::TitleScreen) ||
        (stage != 8u && stage != 9u)) {
        m_render.visible = false;
        m_render.selected = false;
        m_selected = false;
        m_suppressConfirmFrames = 0;
        m_pendingPointerOpen.store(false, std::memory_order_relaxed);
    }
}

bool TitleSettingsMenu::OnTitleScreenUpdate(uint8_t* ewram, size_t ewramSize,
                                            uint16_t bldY, bool runtimeUiOpen) {
    using namespace aria::symbols::cvaos_us;

    constexpr uint32_t kMenuBase =
        Ewram::ENTITY_ARRAY + static_cast<uint32_t>(EntitySlots::TITLE_MENU * Ewram::ENTITY_SIZE);
    if (!ewram || ewramSize < kMenuBase + Ewram::ENTITY_SIZE) {
        m_render = {};
        m_selected = false;
        return false;
    }

    const uint8_t gameMode = ewram[Ewram::GAME_MODE];
    const uint8_t stage = ewram[Ewram::GAME_MODE_STAGE];
    if (gameMode != static_cast<uint8_t>(TopGameMode::TitleScreen)) {
        Reset();
        return false;
    }

    const uint32_t updateFunc = ReadU32(ewram, kMenuBase + EntityOffsets::UPDATE_FUNC);
    const uint8_t count = ewram[kMenuBase + TitleMenuOffsets::COUNT];
    const uint8_t confirmed = ewram[kMenuBase + TitleMenuOffsets::CONFIRMED];
    const uint8_t first = ewram[kMenuBase + TitleMenuOffsets::FIRST];
    const uint8_t sliding = ewram[kMenuBase + TitleMenuOffsets::SLIDING];
    const int32_t slideOffset = ReadS32(ewram, kMenuBase + TitleMenuOffsets::SLIDE_OFFSET);
    auto* cursorPtr = reinterpret_cast<int8_t*>(ewram + kMenuBase + TitleMenuOffsets::CURSOR);

    // Stage 9: fading out after confirming GAME START / SOUL TRADE.
    // Keep rendering "SETTINGS" fading smoothly to black if we came from page 0.
    if (stage == 9u) {
        m_selected = false;
        m_prevRuntimeUiOpen = runtimeUiOpen;
        m_pendingPointerOpen.store(false, std::memory_order_relaxed);
        if (updateFunc != 0 && first == 0 && count >= 2) {
            m_render.visible = true;
            m_render.selected = false;
            m_render.nativeCount = count;
            m_render.slideOffset = slideOffset;
            m_render.fadeAlpha = 1.0f - std::clamp(static_cast<float>(bldY) / 16.0f, 0.0f, 1.0f);
        } else {
            m_render = {};
        }
        return false;
    }

    // Stages 0..7 (logo zoom / wave animation before TitleScreenMenu_Create).
    if (stage != 8u || updateFunc == 0 || first != 0 || count < 2) {
        m_render = {};
        m_selected = false;
        m_prevRuntimeUiOpen = runtimeUiOpen;
        m_pendingPointerOpen.store(false, std::memory_order_relaxed);
        return false;
    }

    // Active Title Screen menu (stage 8, page 0: GAME START, SOUL TRADE[, SPECIAL], SETTINGS).
    m_render.visible = true;
    m_render.nativeCount = count;
    m_render.slideOffset = slideOffset;
    m_render.fadeAlpha = 1.0f;

    if (m_prevRuntimeUiOpen && !runtimeUiOpen) {
        m_suppressConfirmFrames = 10;
    }
    m_prevRuntimeUiOpen = runtimeUiOpen;

    // While the Settings Overlay is open over the Title Screen, keep the
    // 10-second attract-mode timer topped up so the intro demo never interrupts.
    if (runtimeUiOpen) {
        WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        WriteU16(ewram, Ewram::GAME_MODE_COUNTER, 0);
        if (m_selected) {
            *cursorPtr = -1;
        }
        m_render.selected = m_selected;
        return false;
    }

    if (confirmed != 0) {
        m_selected = false;
        m_render.selected = false;
        return false;
    }

    if (sliding != 0) {
        m_selected = false;
        m_render.selected = false;
        return false;
    }

    uint16_t newInput = ReadU16(ewram, Ewram::INPUT_NEW);
    uint16_t repeatedInput = ReadU16(ewram, Ewram::INPUT_REPEATED);
    uint16_t timer = ReadU16(ewram, Ewram::GAME_MODE_TIMER);
    const uint16_t counter = ReadU16(ewram, Ewram::GAME_MODE_COUNTER);

    if (m_suppressConfirmFrames > 0) {
        --m_suppressConfirmFrames;
        newInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart | kKeyB));
        repeatedInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart | kKeyB));
        WriteU16(ewram, Ewram::INPUT_NEW, newInput);
        WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
        WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        timer = kTitleTimerResetFrames;
    }

    if (m_pendingPointerOpen.exchange(false, std::memory_order_relaxed)) {
        m_selected = true;
        *cursorPtr = -1;
        newInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart));
        repeatedInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart | kKeyUp | kKeyDown));
        WriteU16(ewram, Ewram::INPUT_NEW, newInput);
        WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
        WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        m_render.selected = true;
        return true;
    }

    bool openRequested = false;
    const int8_t lastNative = static_cast<int8_t>(count - 1);

    if (!m_selected) {
        // Clamp any unexpected negative cursor safely.
        if (*cursorPtr < 0 || *cursorPtr > lastNative) {
            *cursorPtr = 0;
        }
        if ((repeatedInput & kKeyDown) && *cursorPtr == lastNative) {
            m_selected = true;
            *cursorPtr = -1;
            repeatedInput &= static_cast<uint16_t>(~(kKeyDown | kKeyUp));
            WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        } else if ((repeatedInput & kKeyUp) && *cursorPtr == 0) {
            m_selected = true;
            *cursorPtr = -1;
            repeatedInput &= static_cast<uint16_t>(~(kKeyDown | kKeyUp));
            WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        }
    } else {
        // Release selection cleanly if the natural 10-second demo timer fires
        // so GameModeTitleScreenUpdate never indexes sTitleScreenNextGameMode[-1].
        if (timer <= 1u || counter != 0u) {
            m_selected = false;
            *cursorPtr = 0;
        } else if (repeatedInput & kKeyDown) {
            // Wrap from SETTINGS down to GAME START (index 0).
            m_selected = false;
            *cursorPtr = 0;
            repeatedInput &= static_cast<uint16_t>(~(kKeyDown | kKeyUp));
            WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        } else if (repeatedInput & kKeyUp) {
            // Move up from SETTINGS to SOUL TRADE (or SPECIAL when unlocked).
            m_selected = false;
            *cursorPtr = lastNative;
            repeatedInput &= static_cast<uint16_t>(~(kKeyDown | kKeyUp));
            WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
        } else if (newInput & (kKeyA | kKeyStart)) {
            // Confirm SETTINGS -> open the runtime Settings Overlay instead of
            // transitioning out of the Title Screen.
            newInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart));
            repeatedInput &= static_cast<uint16_t>(~(kKeyA | kKeyStart | kKeyDown | kKeyUp));
            WriteU16(ewram, Ewram::INPUT_NEW, newInput);
            WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            WriteU16(ewram, Ewram::GAME_MODE_TIMER, kTitleTimerResetFrames);
            *cursorPtr = -1;
            openRequested = true;
        } else {
            // Keep cursor at -1 so native TitleScreenMenu_Draw draws GAME START
            // and SOUL TRADE with unselected palette 0xC.
            *cursorPtr = -1;
            if (repeatedInput & (kKeyDown | kKeyUp)) {
                repeatedInput &= static_cast<uint16_t>(~(kKeyDown | kKeyUp));
                WriteU16(ewram, Ewram::INPUT_REPEATED, repeatedInput);
            }
        }
    }

    m_render.selected = m_selected;
    return openRequested;
}

} // namespace aria::ui
