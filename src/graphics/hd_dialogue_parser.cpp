#include "graphics/hd_dialogue_parser.hpp"
#include "symbols/cvaos_symbols.hpp"

#include <algorithm>
#include <cstring>

namespace aria::graphics {
namespace {

using namespace aria::symbols::cvaos_us;

uint16_t ReadU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t LanguageStride(uint32_t language) {
    if (language == 2) return RomTables::TEXT_LANG_STRIDE;
    if (language == 3) return RomTables::TEXT_LANG_STRIDE * 2u;
    return 0u;
}

// Resolve a GBA ROM pointer (0x08xxxxxx) into a safe offset within [0, romSize).
bool ResolveRomPtr(uint32_t guestAddr, size_t romSize, size_t& outOffset) {
    if (guestAddr < aria::symbols::ROM_BASE) return false;
    const uint32_t off = guestAddr - aria::symbols::ROM_BASE;
    if (off >= romSize) return false;
    outOffset = static_cast<size_t>(off);
    return true;
}

// Resolve localized text pointer from ROM sTextEntries (text12.c:1234).
bool LookupLocalizedEntryPtr(const uint8_t* rom, size_t romSize,
                             uint32_t textId, uint32_t language,
                             uint32_t& outGuestPtr) {
    if (!rom) return false;
    const size_t entryOff = RomTables::TEXT_ENTRIES +
        static_cast<size_t>(textId + LanguageStride(language)) * sizeof(uint32_t);
    if (entryOff + sizeof(uint32_t) > romSize) return false;
    outGuestPtr = ReadU32(rom + entryOff);
    return outGuestPtr >= aria::symbols::ROM_BASE &&
           (outGuestPtr - aria::symbols::ROM_BASE) < romSize;
}

struct PageBuilder {
    std::vector<DialogueLine> lines;
    uint8_t currentColor = 1;
    uint8_t lastLabelId = 0;
    bool hasLabel = false;

    void ClearPage() {
        lines.clear();
        lines.emplace_back();
    }

    void Newline() {
        if (lines.empty()) lines.emplace_back();
        lines.emplace_back();
    }

    void AppendByte(uint8_t ch) {
        if (lines.empty()) lines.emplace_back();
        auto& line = lines.back();
        if (line.spans.empty() || line.spans.back().colorIndex != currentColor) {
            DialogueTextSpan span;
            span.colorIndex = currentColor;
            line.spans.push_back(std::move(span));
        }
        HdDialogueParser::AppendGbaCharUtf8(ch, line.spans.back().text);
    }
};

// Replay the command stream of `streamAddr` up to `limitOffset` bytes past the
// 2-byte header, mirroring TextWindow_Update() (text_window.c:258-380).
void ReplayCommandStream(const uint8_t* rom, size_t romSize,
                         uint32_t streamAddr, size_t limitOffset,
                         uint32_t language, PageBuilder& builder,
                         int depth = 0) {
    if (depth > 3) return; // guard against malformed recursive CMD 1
    size_t romOff = 0;
    if (!ResolveRomPtr(streamAddr, romSize, romOff) || romOff + 2 >= romSize) {
        return;
    }
    const uint8_t* commands = rom + romOff + 2;
    const size_t maxBytes = std::min<size_t>(limitOffset, romSize - (romOff + 2));
    // Hard cap to prevent runaway scans if guest memory holds garbage
    const size_t cappedMax = std::min<size_t>(maxBytes, 4096u);

    size_t i = 0;
    while (i < cappedMax) {
        const uint8_t c = commands[i];
        if (c & 0xE0u) {
            builder.AppendByte(c);
            ++i;
            continue;
        }
        switch (c) {
            case 1: { // Insert nested localized text stream (text_window.c:319)
                if (i + 1 < cappedMax) {
                    const uint8_t nestedId = commands[i + 1];
                    uint32_t nestedAddr = 0;
                    if (LookupLocalizedEntryPtr(rom, romSize, nestedId, language, nestedAddr)) {
                        // A completed CMD 1 before limitOffset ran all the way to its CMD 10 terminator.
                        size_t nestedOff = 0;
                        if (ResolveRomPtr(nestedAddr, romSize, nestedOff) && nestedOff + 2 < romSize) {
                            const uint8_t* nestedCmd = rom + nestedOff + 2;
                            size_t nLen = 0;
                            const size_t nAvail = std::min<size_t>(romSize - (nestedOff + 2), 512u);
                            while (nLen < nAvail && nestedCmd[nLen] != 10) {
                                if (nestedCmd[nLen] == 1 || nestedCmd[nLen] == 2 ||
                                    nestedCmd[nLen] == 3 || nestedCmd[nLen] == 7 ||
                                    nestedCmd[nLen] == 8) {
                                    nLen += 2;
                                } else {
                                    ++nLen;
                                }
                            }
                            ReplayCommandStream(rom, romSize, nestedAddr, nLen, language, builder, depth + 1);
                        }
                    }
                    i += 2;
                } else {
                    ++i;
                }
                break;
            }
            case 2: // Script sync / pause (2 bytes)
                i += 2;
                break;
            case 3: // Open portrait window (2 bytes) -> starts a fresh page
                builder.ClearPage();
                builder.currentColor = 1;
                i += 2;
                break;
            case 4: // Close portrait window -> clears current box
                builder.ClearPage();
                ++i;
                break;
            case 5: // Wait for A button (end of page; once past CMD 5, next text starts cleanly if CMD 9/3 follows)
                ++i;
                break;
            case 6: // Newline
                builder.Newline();
                ++i;
                break;
            case 7: // Speaker nameplate label ID (2 bytes)
                if (i + 1 < cappedMax) {
                    builder.lastLabelId = commands[i + 1];
                    builder.hasLabel = true;
                    i += 2;
                } else {
                    ++i;
                }
                break;
            case 8: // Foreground text color (2 bytes)
                if (i + 1 < cappedMax) {
                    builder.currentColor = commands[i + 1];
                    i += 2;
                } else {
                    ++i;
                }
                break;
            case 9: // Clear dialogue region (new page without closing box)
                builder.ClearPage();
                ++i;
                break;
            case 10: // Stream terminator
                return;
            default:
                ++i;
                break;
        }
    }
}

} // namespace

void HdDialogueParser::AppendGbaCharUtf8(uint8_t ch, std::string& out) {
    if (ch < 0x20u) return;
    if (ch < 0x7Fu) {
        out.push_back(static_cast<char>(ch));
        return;
    }
    // GBA AoS text encoding uses ISO-8859-1 for French/German accents (0xC0..0xFF)
    // and 0x91 for typographic apostrophe.
    if (ch == 0x91u || ch == 0x92u) {
        out.push_back('\'');
        return;
    }
    if (ch >= 0xA0u) {
        out.push_back(static_cast<char>(0xC0u | (ch >> 6)));
        out.push_back(static_cast<char>(0x80u | (ch & 0x3Fu)));
    }
}

std::string HdDialogueParser::DecodeLocalizedLabel(const uint8_t* rom, size_t romSize,
                                                   uint32_t textId, uint32_t language) {
    uint32_t guestPtr = 0;
    if (!LookupLocalizedEntryPtr(rom, romSize, textId, language, guestPtr)) {
        return "";
    }
    size_t romOff = 0;
    if (!ResolveRomPtr(guestPtr, romSize, romOff) || romOff + 2 >= romSize) {
        return "";
    }
    std::string out;
    const size_t limit = std::min<size_t>(romSize, romOff + 2 + 64);
    for (size_t i = romOff + 2; i < limit; ++i) {
        const uint8_t b = rom[i];
        if (!(b & 0xE0u)) break;
        AppendGbaCharUtf8(b, out);
    }
    return out;
}

bool HdDialogueParser::ExtractFromGuest(const uint8_t* ewram, size_t ewramSize,
                                        const uint8_t* rom, size_t romSize,
                                        DialogueSnapshot& outSnapshot) {
    outSnapshot = DialogueSnapshot{};
    if (!ewram || ewramSize < Ewram::LANGUAGE + 4 || !rom || romSize < RomTables::TEXT_ENTRIES + 4) {
        return false;
    }

    const uint32_t stateFlags = ReadU32(ewram + Ewram::STATE_FLAGS);
    const uint8_t windowPause = ewram[Ewram::TEXT_WINDOW_PAUSE];
    const uint8_t opening = ewram[Ewram::TEXT_WINDOW_OPENING];
    const uint8_t stateAndLabel = ewram[Ewram::TEXT_WINDOW_STATE];
    const uint8_t windowState = stateAndLabel & 0x0Fu;
    const uint8_t labelIdField = (stateAndLabel >> 4) & 0x0Fu;
    const uint32_t convPtr = ReadU32(ewram + Ewram::CONVERSATION_TEXT);
    const uint32_t insertedPtr = ReadU32(ewram + Ewram::INSERTED_TEXT_ADDR);
    const uint16_t convOffset = ReadU16(ewram + Ewram::CONVERSATION_OFFSET);
    const uint8_t insertedOffset = ewram[Ewram::INSERTED_TEXT_OFFSET];
    const uint8_t portraitId = ewram[Ewram::TEXT_WINDOW_PORTRAIT];
    const uint32_t language = ReadU32(ewram + Ewram::LANGUAGE);

    // Must be in an active event text window that hasn't been closed (pause == 255)
    // and is currently visible/animating (opening > 0) with a valid ROM text stream.
    if (!(stateFlags & StateFlags::EVENT_RUNNING)) return false;
    if (windowPause == 255 || opening == 0 || windowState >= 5) return false;
    if (convPtr < aria::symbols::ROM_BASE) return false;

    PageBuilder builder;
    builder.ClearPage();

    // Replay main stream up to conversationTextOffset.
    // When a nested CMD 1 stream is currently mid-print (insertedPtr != 0),
    // conversationTextOffset still points AT the CMD 1 byte, so replay main up
    // to convOffset (excluding the unfinished CMD 1) and then replay the nested
    // stream up to insertedOffset!
    ReplayCommandStream(rom, romSize, convPtr, convOffset, language, builder, 0);
    if (insertedPtr >= aria::symbols::ROM_BASE) {
        ReplayCommandStream(rom, romSize, insertedPtr, insertedOffset, language, builder, 1);
    }

    // Drop trailing completely-empty lines caused by trailing <CMD6> before <CMD5>
    while (!builder.lines.empty()) {
        bool lineHasText = false;
        for (const auto& sp : builder.lines.back().spans) {
            if (!sp.text.empty()) {
                lineHasText = true;
                break;
            }
        }
        if (!lineHasText) {
            builder.lines.pop_back();
        } else {
            break;
        }
    }

    const uint8_t resolvedLabelId = builder.hasLabel ? builder.lastLabelId : labelIdField;
    std::string speaker;
    if (resolvedLabelId != 0) {
        speaker = DecodeLocalizedLabel(rom, romSize, resolvedLabelId, language);
    }

    // Flatten plainText for callers / tests / TCP inspection
    std::string plain;
    for (size_t li = 0; li < builder.lines.size(); ++li) {
        if (li > 0) plain.push_back('\n');
        for (const auto& sp : builder.lines[li].spans) {
            plain += sp.text;
        }
    }

    outSnapshot.active = true;
    outSnapshot.waitingForInput = (windowState == 1);
    outSnapshot.textWindowState = windowState;
    outSnapshot.openingAmount = std::min<uint8_t>(opening, 36);
    outSnapshot.portraitId = portraitId;
    outSnapshot.speakerLabelId = resolvedLabelId;
    outSnapshot.speakerName = std::move(speaker);
    outSnapshot.lines = std::move(builder.lines);
    outSnapshot.plainText = std::move(plain);
    return true;
}

} // namespace aria::graphics
