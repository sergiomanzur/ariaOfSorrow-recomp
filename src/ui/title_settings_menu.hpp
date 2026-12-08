#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aria::ui {

struct TitleSettingsRenderState {
    bool visible = false;
    bool selected = false;
    uint8_t nativeCount = 2;
    int32_t slideOffset = 0; // 16.16 fixed-point from TitleMenuWork::slideOffset
    float fadeAlpha = 1.0f;  // 1.0 during stage 8, fades 1.0 -> 0.0 during stage 9
};

// Manages the native-feeling "SETTINGS" entry below "SOUL TRADE" on the
// Title Screen (GameModeTitleScreenUpdate, entityData[0x14]).
// Strictly pure state logic (no SDL/ImGui dependency) so it lives in aria_core
// and is covered directly by unit tests.
class TitleSettingsMenu {
public:
    static TitleSettingsMenu& Get();

    void Reset();

    // Called on entry to GameModeTitleScreenUpdate (0x0800312C).
    // Returns true if the player activated "SETTINGS" (via A/Start or pointer)
    // and the caller should open the runtime Settings Overlay.
    bool OnTitleScreenUpdate(uint8_t* ewram, size_t ewramSize,
                             uint16_t bldY, bool runtimeUiOpen);

    // Called once per frame from AriaEwramFrameWrite to ensure visibility
    // clears immediately when leaving TopGameMode::TitleScreen.
    void SyncFromFrame(const uint8_t* ewram, size_t ewramSize);

    // Triggered by tapping/clicking the "SETTINGS" option directly on screen.
    void RequestSelectAndOpen();

    TitleSettingsRenderState GetRenderState() const { return m_render; }
    bool IsSelected() const { return m_selected; }

private:
    TitleSettingsMenu() = default;

    TitleSettingsRenderState m_render{};
    bool m_selected = false;
    bool m_prevRuntimeUiOpen = false;
    int m_suppressConfirmFrames = 0;
    std::atomic<bool> m_pendingPointerOpen{false};
};

} // namespace aria::ui
