#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aria::graphics {

struct DialogueTextSpan {
    std::string text;      // UTF-8 text segment (no newlines)
    uint8_t colorIndex = 1; // From TextWindow command 0x08 (1=white, 2=gold, 3=cyan, ...)
};

struct DialogueLine {
    std::vector<DialogueTextSpan> spans;
};

struct DialogueSnapshot {
    bool active = false;
    bool waitingForInput = false; // textWindowState == 1 (blinking advance cursor)
    uint8_t textWindowState = 0;  // 0=print, 1=wait A, 2=opening, 3=closing, 4=delay
    uint8_t openingAmount = 0;    // 0..36 (TextWindow_AdjustOpening)
    uint8_t portraitId = 0;       // From CMD 0x03 (gameState.pad_4CE[0])
    uint8_t speakerLabelId = 0;   // From CMD 0x07 (gameState.textWindowLabelId)
    std::string speakerName;      // UTF-8 decoded localized speaker name
    std::vector<DialogueLine> lines;
    std::string plainText;        // Flattened lines joined by '\n' (handy for tests/TCP)
};

// Pure decomp-backed decoder for Castlevania: Aria of Sorrow's TextWindow
// command stream (third_party/cvaos/src/menu/text_window.c + text12.c).
// Derives the exact currently visible dialogue page directly from live EWRAM
// and ROM bytes so savestate loads, rewind, fast-text, and EN/FR/DE all stay
// 100% synchronized with zero stale state.
class HdDialogueParser {
public:
    // Decode a single localized entry from ROM sTextEntries (EN/FR/DE) as UTF-8,
    // stopping at control bytes < 0x20 (used for speaker labels, item/enemy names).
    static std::string DecodeLocalizedLabel(const uint8_t* rom, size_t romSize,
                                            uint32_t textId, uint32_t language);

    // Convert a single GBA Latin-1 text byte (>= 0x20) into UTF-8 appended to `out`.
    static void AppendGbaCharUtf8(uint8_t ch, std::string& out);

    // Parse live guest EWRAM + ROM state into a DialogueSnapshot.
    // Returns true if an active dialogue box is currently open or opening.
    static bool ExtractFromGuest(const uint8_t* ewram, size_t ewramSize,
                                 const uint8_t* rom, size_t romSize,
                                 DialogueSnapshot& outSnapshot);
};

} // namespace aria::graphics
