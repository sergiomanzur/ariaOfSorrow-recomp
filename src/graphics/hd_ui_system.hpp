#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "graphics/hd_dialogue_parser.hpp"

struct ImDrawList;

namespace aria::graphics {

struct CapturedText {
    uint16_t tileX = 0;
    uint16_t tileY = 0;
    uint8_t tileInfo = 0;
    std::string text;
    uint64_t lastSeenFrame = 0;
    bool isDialogue = false;
};

class HdUiSystem {
public:
    static HdUiSystem& Get() {
        static HdUiSystem instance;
        return instance;
    }

    // Hooked from BgCmdBuffer_WriteString (0x0800125C / 0x0800148C)
    void OnWriteString(uint16_t tileX, uint16_t tileY, uint8_t tileInfo,
                       const char* str, uint64_t currentFrame);

    // Hooked from TextWindow_Begin (0x08067934) and TextWindow_Close (0x08067898)
    void OnTextWindowBegin(int32_t textId, uint64_t currentFrame);
    void OnTextWindowClose();

    // Guest-thread per-frame sync: decodes the live TextWindow command stream
    // directly from EWRAM + ROM so savestates, rewind, fast-text, and EN/FR/DE
    // stay 100% synchronized.
    void SyncDialogueFromGuest(const uint8_t* ewram, size_t ewramSize,
                               const uint8_t* rom, size_t romSize,
                               uint64_t currentFrame);

    // Render HD story dialogue (leaving portrait at GBA x=8..42 untouched) and
    // any active BgCmdBuffer_WriteString overlays on top of the viewport.
    void RenderOverlay(ImDrawList* drawList,
                       float vpX, float vpY, float vpW, float vpH,
                       int baseW = 240, int baseH = 160,
                       uint64_t currentFrame = 0,
                       bool hdFonts = true,
                       bool hdDialogueBox = true);

    void Clear();

    size_t GetActiveTextCount() const;
    DialogueSnapshot GetDialogueSnapshot() const;

private:
    HdUiSystem() = default;

    mutable std::mutex m_mutex;
    std::vector<CapturedText> m_activeTexts;
    DialogueSnapshot m_dialogue;
    int32_t m_lastBeginTextId = -1;
    uint64_t m_lastDialogueFrame = 0;
};

} // namespace aria::graphics
