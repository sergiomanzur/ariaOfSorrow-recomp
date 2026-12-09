#include "graphics/hd_background_system.hpp"
#include "symbols/cvaos_symbols.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <cmath>
#include <algorithm>
#include <cstring>

namespace aria::graphics {

HdBackgroundSystem::HdBackgroundSystem() {
    LoadBackgroundAssets();
}

bool HdBackgroundSystem::LoadBackgroundAssets(const std::string& basePath) {
    if (m_isLoaded) return true;

    std::vector<std::string> searchPaths = {
        basePath + "assets/backgrounds/castle_eclipsed_moon_hd.bin",
        "assets/backgrounds/castle_eclipsed_moon_hd.bin",
        "../assets/backgrounds/castle_eclipsed_moon_hd.bin"
    };

    std::string foundPath;
    for (const auto& p : searchPaths) {
        if (!p.empty() && std::filesystem::exists(p)) {
            foundPath = p;
            break;
        }
    }

    if (foundPath.empty()) {
        std::cerr << "[WARN] HD Background asset not found: castle_eclipsed_moon_hd.bin\n";
        return false;
    }

    std::ifstream file(foundPath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    file.seekg(0, std::ios::end);
    size_t fileSize = static_cast<size_t>(file.tellg());
    file.seekg(0, std::ios::beg);

    char magic[4] = {0};
    file.read(magic, 4);
    if (magic[0] == 'H' && magic[1] == 'D' && magic[2] == 'B' && magic[3] == 'G') {
        uint32_t w = 0, h = 0, c = 0;
        file.read(reinterpret_cast<char*>(&w), sizeof(w));
        file.read(reinterpret_cast<char*>(&h), sizeof(h));
        file.read(reinterpret_cast<char*>(&c), sizeof(c));
        if (w > 0 && h > 0 && c == 3) {
            m_bgWidth = static_cast<int>(w);
            m_bgHeight = static_cast<int>(h);
        }
    } else {
        file.seekg(0, std::ios::beg);
        if (fileSize == 1024 * 640 * 3) {
            m_bgWidth = 1024;
            m_bgHeight = 640;
        } else if (fileSize == 480 * 270 * 3) {
            m_bgWidth = 480;
            m_bgHeight = 270;
        }
    }

    size_t expectedBytes = static_cast<size_t>(m_bgWidth * m_bgHeight * 3);
    m_bgRgb.resize(expectedBytes);
    file.read(reinterpret_cast<char*>(m_bgRgb.data()), expectedBytes);

    if (file.gcount() == static_cast<std::streamsize>(expectedBytes)) {
        m_isLoaded = true;
        std::cout << "[INFO] Loaded authentic HD Background asset: " << foundPath << " (" 
                  << m_bgWidth << "x" << m_bgHeight << ")\n";
        return true;
    }

    m_bgRgb.clear();
    return false;
}

void HdBackgroundSystem::CompositeToFramebuffer(uint8_t* rgb, int width, int height,
                                                const uint8_t* ewram, size_t ewramSize,
                                                uint64_t /*frameCount*/,
                                                bool pillarboxLeft,
                                                bool pillarboxRight,
                                                const uint8_t* backdropRgb) {
    if (!m_isLoaded || !rgb || width <= 0 || height <= 0 || m_bgRgb.empty()) {
        return;
    }

    // Safety check: strictly require active in-game play (never title screen,
    // menus, map screen, pause menu, shop, death, or room transitions).
    using namespace aria::symbols::cvaos_us;
    if (!ewram || ewramSize < Ewram::BG1_INFO + 12) {
        return;
    }

    if (ewram[Ewram::GAME_MODE] != static_cast<uint8_t>(TopGameMode::InGame)) {
        return;
    }

    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    if (subMode != static_cast<uint8_t>(InGameSubMode::Playing)) {
        return;
    }

    uint32_t bg1Meta = 0;
    std::memcpy(&bg1Meta, ewram + Ewram::BG1_INFO, sizeof(bg1Meta));
    if (bg1Meta == 0 || bg1Meta < aria::symbols::EWRAM_BASE) {
        return;
    }

    uint16_t camX16 = 0, camY16 = 0;
    std::memcpy(&camX16, ewram + Ewram::BG1_INFO + 0x06, sizeof(camX16));
    std::memcpy(&camY16, ewram + Ewram::BG1_INFO + 0x0A, sizeof(camY16));
    int camX = camX16;
    int camY = camY16;

    // Parallax scrolling
    int scrollX = static_cast<int>(camX * 0.12f);
    int scrollY = static_cast<int>(camY * 0.06f);

    const bool isWide = (width > 240);
    const int marginW = isWide ? (width - 240) / 2 : 0;

    // Only apply sky-backdrop blending when the room actually uses a luminous
    // outdoor blue/indigo GBA backdrop palette entry (PAL[0]), never on black
    // indoor rooms or solid stone ceilings/walls.
    bool allowSkyBlend = false;
    uint8_t skyR = 0, skyG = 0, skyB = 0;
    if (backdropRgb) {
        skyR = backdropRgb[0];
        skyG = backdropRgb[1];
        skyB = backdropRgb[2];
        const bool isOutdoorBlueSky =
            (skyB >= 80 && skyB > skyR + 12 && skyB >= skyG && skyR <= 140 && skyG <= 150);
        allowSkyBlend = isOutdoorBlueSky;
    }

    if (!pillarboxLeft && !pillarboxRight && !allowSkyBlend) {
        return;
    }

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int pxIndex = (y * width + x) * 3;
            const uint8_t r = rgb[pxIndex + 0];
            const uint8_t g = rgb[pxIndex + 1];
            const uint8_t b = rgb[pxIndex + 2];

            // 1. Pillarbox side bars ONLY: never overwrite active Adaptive Widescreen columns.
            const bool inPillarbox =
                (marginW > 0) &&
                ((pillarboxLeft && x < marginW) ||
                 (pillarboxRight && x >= width - marginW));

            // 2. Validated outdoor sky backdrop pixels only (exact PAL[0] match,
            // never inside the top-left HUD bar or foreground geometry).
            const int nativeX = x - marginW;
            const bool inHudArea = (y < 24 && nativeX >= 0 && nativeX < 136);
            const bool isSkyBackdrop =
                allowSkyBlend && !inPillarbox && !inHudArea && (y < 96) &&
                (std::abs(static_cast<int>(r) - static_cast<int>(skyR)) <= 2) &&
                (std::abs(static_cast<int>(g) - static_cast<int>(skyG)) <= 2) &&
                (std::abs(static_cast<int>(b) - static_cast<int>(skyB)) <= 2);

            if (inPillarbox || isSkyBackdrop) {
                int srcX = ((x * m_bgWidth) / width + scrollX) % m_bgWidth;
                if (srcX < 0) srcX += m_bgWidth;

                int srcY = ((y * m_bgHeight) / height + scrollY) % m_bgHeight;
                if (srcY < 0) srcY += m_bgHeight;

                const int bgIndex = (srcY * m_bgWidth + srcX) * 3;
                const uint8_t bgR = m_bgRgb[bgIndex + 0];
                const uint8_t bgG = m_bgRgb[bgIndex + 1];
                const uint8_t bgB = m_bgRgb[bgIndex + 2];

                if (inPillarbox) {
                    // Subtle darkened gothic framing inside black pillarbox bars only
                    rgb[pxIndex + 0] = static_cast<uint8_t>((bgR * 45) / 100);
                    rgb[pxIndex + 1] = static_cast<uint8_t>((bgG * 45) / 100);
                    rgb[pxIndex + 2] = static_cast<uint8_t>((bgB * 45) / 100);
                } else {
                    // Subtle atmospheric celestial blend over outdoor sky backdrop
                    rgb[pxIndex + 0] = static_cast<uint8_t>((bgR * 65 + r * 35) / 100);
                    rgb[pxIndex + 1] = static_cast<uint8_t>((bgG * 65 + g * 35) / 100);
                    rgb[pxIndex + 2] = static_cast<uint8_t>((bgB * 65 + b * 35) / 100);
                }
            }
        }
    }
}

} // namespace aria::graphics
