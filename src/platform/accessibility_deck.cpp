#include "platform/accessibility_deck.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "symbols/cvaos_symbols.hpp"

namespace aria::platform {
namespace {

using namespace aria::symbols::cvaos_us;

constexpr uint16_t kBldCntModeMask = 0x00C0u;
constexpr uint16_t kBldCntBrightnessIncrease = 0x0080u; // Whiteout flash mode
constexpr uint32_t kSolidColorFadeBit = 1u << 16;
constexpr int32_t kMaxFlashBlendFloor = 0x00009000; // Min base weight (~56% base / 44% flash)
constexpr uint8_t kBrightThreshold = 20;            // BGR555 component >= 20/31 considered bright flash
constexpr uint8_t kDampedBrightMax = 14;            // Softened flash cap (14/31)

// Precomputed 256-entry high-contrast S-curve LUT (stronger dark/light separation).
const uint8_t* HighContrastLut() {
    static uint8_t lut[256];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 256; ++i) {
            const double x = static_cast<double>(i) / 255.0;
            // Smoothstep-blended contrast curve + subtle shadow lift so silhouettes pop
            const double sCurve = x * x * (3.0 - 2.0 * x);
            const double boosted = std::clamp((x * 0.45 + sCurve * 0.55) * 1.06, 0.0, 1.0);
            lut[i] = static_cast<uint8_t>(std::lround(boosted * 255.0));
        }
        init = true;
    }
    return lut;
}

} // namespace

AccessibilityAndDeck& AccessibilityAndDeck::Get() {
    static AccessibilityAndDeck instance;
    return instance;
}

void AccessibilityAndDeck::SetConfig(const config::AccessibilityConfig& cfg) {
    m_config = cfg;
    m_config.uiScale = std::clamp(m_config.uiScale, 0.75f, 2.0f);
    m_config.textScale = std::clamp(m_config.textScale, 0.75f, 2.0f);
}

float AccessibilityAndDeck::GetUiScale() const {
    return std::clamp(m_config.uiScale, 0.75f, 2.0f);
}

float AccessibilityAndDeck::GetTextScale() const {
    return std::clamp(m_config.textScale, 0.75f, 2.0f);
}

bool AccessibilityAndDeck::DampBrightPaletteFade(uint8_t* ewram, size_t ewramSize, uint32_t paletteBufOff) {
    const uint32_t fadeOff = paletteBufOff + Ewram::PALETTE_FADE_OFF;
    if (fadeOff + 0x11Cu > ewramSize) return false;

    uint32_t activeMask = 0;
    std::memcpy(&activeMask, ewram + fadeOff + Ewram::PAL_FADE_ACTIVE, 4);
    if ((activeMask & kSolidColorFadeBit) == 0) return false;

    uint8_t& r = ewram[fadeOff + Ewram::PAL_FADE_COLOR_R];
    uint8_t& g = ewram[fadeOff + Ewram::PAL_FADE_COLOR_G];
    uint8_t& b = ewram[fadeOff + Ewram::PAL_FADE_COLOR_B];

    // Only dampen bright white/yellow strobe flashes; never touch fade-to-black (0,0,0)!
    if (r < kBrightThreshold || g < kBrightThreshold || b < kBrightThreshold) {
        return false;
    }

    r = std::min(r, kDampedBrightMax);
    g = std::min(g, kDampedBrightMax);
    b = std::min(b, kDampedBrightMax);

    int32_t weight = 0;
    int32_t target = 0;
    std::memcpy(&weight, ewram + fadeOff + Ewram::PAL_FADE_WEIGHT_16, 4);
    std::memcpy(&target, ewram + fadeOff + Ewram::PAL_FADE_TARGET_16, 4);
    if (weight < kMaxFlashBlendFloor) {
        weight = kMaxFlashBlendFloor;
        std::memcpy(ewram + fadeOff + Ewram::PAL_FADE_WEIGHT_16, &weight, 4);
    }
    if (target < kMaxFlashBlendFloor) {
        target = kMaxFlashBlendFloor;
        std::memcpy(ewram + fadeOff + Ewram::PAL_FADE_TARGET_16, &target, 4);
    }
    return true;
}

void AccessibilityAndDeck::ApplyFrameAccessibility(uint8_t* ewram, size_t ewramSize,
                                                   uint16_t* bldCntIo, uint16_t* bldYIo,
                                                   uint64_t frameCount) {
    if (!ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return;

    // 1. Reduce / Disable Screen Shake (verified ewram.h:1190-1193, 1664-1665)
    if (m_config.reduceScreenShake) {
        const bool hadShake =
            ewram[Ewram::SCREEN_SHAKE_TIMER] != 0 ||
            ewram[Ewram::SCREEN_SHAKE_PRIO] != 0 ||
            ewram[Ewram::SCREEN_SHAKE_OFS_X] != 0 ||
            ewram[Ewram::SCREEN_SHAKE_OFS_Y] != 0;
        if (hadShake) {
            ewram[Ewram::SCREEN_SHAKE_PRIO] = 0;
            ewram[Ewram::SCREEN_SHAKE_TIMER] = 0;
            ewram[Ewram::SCREEN_SHAKE_X] = 0;
            ewram[Ewram::SCREEN_SHAKE_Y] = 0;
            ewram[Ewram::SCREEN_SHAKE_OFS_X] = 0;
            ewram[Ewram::SCREEN_SHAKE_OFS_Y] = 0;
            ++m_telemetry.shakesSuppressed;
        }
    }

    // 2. Reduce Flashing (Photosensitivity Protection)
    if (m_config.reduceFlashing) {
        bool damped = false;

        // Suppress color-inversion flashes (ewram.h:1724: paletteInvert == 1 turns off)
        uint32_t palInvert = 0;
        std::memcpy(&palInvert, ewram + Ewram::PALETTE_INVERT, 4);
        if (palInvert > 1u) {
            const uint32_t off = 1u;
            std::memcpy(ewram + Ewram::PALETTE_INVERT, &off, 4);
            damped = true;
        }

        // Dampen bright full-screen solid color fades on OBJ and BG palette buffers
        if (DampBrightPaletteFade(ewram, ewramSize, Ewram::OBJ_PALETTE)) damped = true;
        if (DampBrightPaletteFade(ewram, ewramSize, Ewram::BG_PALETTE)) damped = true;

        // Dampen hardware whiteout brightness-increase blend (BLDCNT bits 6..7 == 2)
        if (bldCntIo && bldYIo && ((*bldCntIo & kBldCntModeMask) == kBldCntBrightnessIncrease)) {
            if (*bldYIo > 4u) {
                *bldYIo = 4u;
                damped = true;
            }
        }

        if (damped) {
            ++m_telemetry.flashesDamped;
        }
    }

    // 3. Hold-to-Turbo Attack Accessibility (only during active InGame Playing)
    if (m_config.holdToTurbo && (frameCount % 6u == 0u)) {
        const bool inPlaying =
            ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::InGame) &&
            ewram[Ewram::SUB_MODE] == static_cast<uint8_t>(InGameSubMode::Playing) &&
            (ewram[Ewram::PAUSED_FLAGS] & 0x01u) == 0;
        if (inPlaying) {
            uint16_t held = 0;
            uint16_t newIn = 0;
            std::memcpy(&held, ewram + Ewram::INPUT_HELD, 2);
            std::memcpy(&newIn, ewram + Ewram::INPUT_NEW, 2);
            // GBA KEY_B (Attack default) is bit 1 (0x0002)
            constexpr uint16_t kKeyB = 0x0002u;
            if ((held & kKeyB) != 0 && (newIn & kKeyB) == 0) {
                newIn |= kKeyB;
                std::memcpy(ewram + Ewram::INPUT_NEW, &newIn, 2);
                // Also mirror into inputData.playerNewInput (+0x0001E)
                uint16_t playerNew = 0;
                std::memcpy(&playerNew, ewram + 0x0001Eu, 2);
                playerNew |= kKeyB;
                std::memcpy(ewram + 0x0001Eu, &playerNew, 2);
                ++m_telemetry.turboPulsesInjected;
            }
        }
    }
}

void AccessibilityAndDeck::ApplyFramebufferHighContrast(uint8_t* rgb, int width, int height) const {
    if (!m_config.highContrastMode || !rgb || width <= 0 || height <= 0) return;
    const uint8_t* lut = HighContrastLut();
    const size_t totalBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 3u;
    for (size_t i = 0; i < totalBytes; ++i) {
        rgb[i] = lut[rgb[i]];
    }
}

SteamDeckInfo AccessibilityAndDeck::DetectSteamDeck(int displayW, int displayH) {
    SteamDeckInfo info;
    const char* steamDeckEnv = std::getenv("SteamDeck");
    const char* steamGamepadUi = std::getenv("SteamGamepadUI");
    const char* steamTenfoot = std::getenv("SteamTenfoot");

    if (steamDeckEnv && std::strcmp(steamDeckEnv, "1") == 0) {
        info.isSteamDeck = true;
        info.isGamingMode = (steamGamepadUi && std::strcmp(steamGamepadUi, "1") == 0);
        info.detectionReason = "SteamDeck=1 environment variable";
        return info;
    }

    if (steamGamepadUi && std::strcmp(steamGamepadUi, "1") == 0 &&
        displayW == 1280 && displayH == 800) {
        info.isSteamDeck = true;
        info.isGamingMode = true;
        info.detectionReason = "SteamGamepadUI=1 + 1280x800 handheld panel";
        return info;
    }

    if (steamTenfoot && std::strcmp(steamTenfoot, "1") == 0 &&
        displayW == 1280 && displayH == 800) {
        info.isSteamDeck = true;
        info.isGamingMode = true;
        info.detectionReason = "Steam Big Picture 1280x800";
        return info;
    }

    info.detectionReason = "Desktop PC";
    return info;
}

void AccessibilityAndDeck::ApplySteamDeckPreset(config::AriaConfig& cfg) {
    cfg.display.windowWidth = 1280;
    cfg.display.windowHeight = 800;
    cfg.display.borderless = true;
    cfg.display.vsync = true;
    cfg.display.aspectRatio = config::AspectRatioMode::Widescreen_16_10;
    cfg.graphics.adaptiveWidescreen = true;
    cfg.controls.glyphStyle = config::GlyphStyle::SteamDeck;
    cfg.controls.vibration = true;
    cfg.gameplay.enableQuickLoadouts = true;
    cfg.accessibility.uiScale = 1.25f;
    cfg.accessibility.textScale = 1.25f;
    cfg.accessibility.steamDeckAutoOptimize = true;
}

bool AccessibilityAndDeck::ExportSteamInputProfile(const std::filesystem::path& outputPath) {
    std::error_code ec;
    if (outputPath.has_parent_path()) {
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }
    std::ofstream f(outputPath);
    if (!f.is_open()) return false;

    f << "\"controller_mappings\"\n"
      << "{\n"
      << "\t\"version\"\t\t\"3\"\n"
      << "\t\"revision\"\t\t\"1\"\n"
      << "\t\"title\"\t\t\"AriaRecomp Official Steam Deck Layout\"\n"
      << "\t\"description\"\t\t\"Native Castlevania: Aria of Sorrow PC Port — Back Grips mapped to Rewind (L4), Quick Loadout (R4), Mini-Map (L5), and F10 Feature Overlay (R5).\"\n"
      << "\t\"controller_type\"\t\t\"controller_neptune\"\n"
      << "\t\"group\"\n"
      << "\t{\n"
      << "\t\t\"id\"\t\t\"0\"\n"
      << "\t\t\"mode\"\t\t\"four_buttons\"\n"
      << "\t\t\"inputs\"\n"
      << "\t\t{\n"
      << "\t\t\t\"button_a\"\t\t\"Jump (GBA A / Z)\"\n"
      << "\t\t\t\"button_b\"\t\t\"Attack (GBA B / X)\"\n"
      << "\t\t\t\"button_x\"\t\t\"Quick Loadout Cycle (Q)\"\n"
      << "\t\t\t\"button_y\"\t\t\"Bullet / Guardian Soul (A)\"\n"
      << "\t\t}\n"
      << "\t}\n"
      << "\t\"back_grips\"\n"
      << "\t{\n"
      << "\t\t\"L4\"\t\t\"key_press R (10s Rewind)\"\n"
      << "\t\t\"R4\"\t\t\"key_press Q (Cycle Quick Loadout)\"\n"
      << "\t\t\"L5\"\t\t\"key_press M (Toggle Transparent Mini-Map)\"\n"
      << "\t\t\"R5\"\t\t\"key_press F10 (Toggle Feature Overlay)\"\n"
      << "\t}\n"
      << "\t\"menu_buttons\"\n"
      << "\t{\n"
      << "\t\t\"Start\"\t\t\"GBA Start (Pause / Equip Menu)\"\n"
      << "\t\t\"Select\"\t\t\"GBA Select (Castle Map)\"\n"
      << "\t\t\"L1\"\t\t\"Backdash (GBA L)\"\n"
      << "\t\t\"R1\"\t\t\"Guardian Soul (GBA R)\"\n"
      << "\t\t\"L2\"\t\t\"Cycle Quick Loadout\"\n"
      << "\t\t\"R2\"\t\t\"Toggle Settings Menu (Escape)\"\n"
      << "\t}\n"
      << "}\n";
    return static_cast<bool>(f);
}

void AccessibilityAndDeck::Reset() {
    m_config = config::AccessibilityConfig{};
    m_telemetry = AccessibilityTelemetry{};
}

} // namespace aria::platform
