#include "graphics/hd_font_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>

#include "config/config_system.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "mods/mod_manager.hpp"

#if defined(GBARECOMP_RUNTIME_UI)
#include <SDL.h>
#endif

namespace aria::graphics {

HdFontRenderer& HdFontRenderer::Get() {
    static HdFontRenderer instance;
    return instance;
}

HdFontRenderer::~HdFontRenderer() {
    DestroyGpuTexture();
}

void HdFontRenderer::SetSearchDirs(const std::vector<std::filesystem::path>& dirs) {
    m_searchDirs = dirs;
}

void HdFontRenderer::ForceReload() {
    m_dirty = true;
}

void HdFontRenderer::Shutdown() {
    DestroyGpuTexture();
    m_atlas.Clear();
    m_loadedKey.clear();
    m_dirty = true;
}

void HdFontRenderer::DestroyGpuTexture() {
#if defined(GBARECOMP_RUNTIME_UI)
    if (m_gpuTexture) {
        SDL_DestroyTexture(m_gpuTexture);
        m_gpuTexture = nullptr;
    }
#else
    m_gpuTexture = nullptr;
#endif
}

std::filesystem::path HdFontRenderer::ResolveCustomFontPath(const std::string& pathStr) const {
    if (pathStr.empty()) return {};
    std::error_code ec;
    const std::filesystem::path p(pathStr);
    if (std::filesystem::exists(p, ec) && std::filesystem::is_regular_file(p, ec)) {
        return p;
    }

    // Check P6 Mod VFS overrides (fonts/<name> or direct relative path)
    const auto& modMgr = aria::mods::ModManager::Get();
    if (modMgr.IsEnabled()) {
        if (auto m1 = modMgr.ResolveAssetPath(pathStr)) return *m1;
        if (auto m2 = modMgr.ResolveAssetPath("fonts/" + pathStr)) return *m2;
    }

    // Check searchDirs/ and searchDirs/fonts/
    for (const auto& base : m_searchDirs) {
        const auto c1 = base / p;
        if (std::filesystem::exists(c1, ec) && std::filesystem::is_regular_file(c1, ec)) {
            return c1;
        }
        const auto c2 = base / "fonts" / p;
        if (std::filesystem::exists(c2, ec) && std::filesystem::is_regular_file(c2, ec)) {
            return c2;
        }
    }
    return {};
}

bool HdFontRenderer::UploadAtlasToGpu() {
#if defined(GBARECOMP_RUNTIME_UI)
    DestroyGpuTexture();
    if (!m_atlas.IsLoaded() || m_atlas.GetAtlasWidth() <= 0 || m_atlas.GetAtlasHeight() <= 0) {
        return false;
    }

    if (!m_renderer) {
        SDL_Window* win = SDL_GetKeyboardFocus();
        if (!win) win = SDL_GetMouseFocus();
        if (!win) {
            for (Uint32 id = 1; id <= 16; ++id) {
                win = SDL_GetWindowFromID(id);
                if (win) break;
            }
        }
        if (win) {
            m_renderer = SDL_GetRenderer(win);
        }
    }
    if (!m_renderer) return false;

    SDL_Texture* tex = SDL_CreateTexture(m_renderer,
                                         SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_STATIC,
                                         m_atlas.GetAtlasWidth(),
                                         m_atlas.GetAtlasHeight());
    if (!tex) return false;

    SDL_UpdateTexture(tex, nullptr, m_atlas.GetAtlasRgba().data(), m_atlas.GetAtlasWidth() * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, m_atlas.IsBitmap() ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    m_gpuTexture = tex;
    return true;
#else
    return false;
#endif
}

void HdFontRenderer::SyncActiveFont() {
    const auto& gfx = aria::config::ConfigSystem::Get().GetConfig().graphics;
    auto& packMgr = HdAssetPackManager::Get();
    const uint64_t packGen = packMgr.GetTextureGeneration();

    // Priority 1: Active P7 HD Pack custom TTF font
    std::filesystem::path desiredTtf;
    float desiredBakePx = std::clamp(gfx.customTtfSizePx * 1.5f, 24.0f, 72.0f);
    std::string desiredKey;
    bool wantBitmap = false;
    uint32_t bmpTexId = 0;
    int bmpGW = 0, bmpGH = 0, bmpFirst = 32;
    float bmpScale = 1.0f;

    if (gfx.enableHdPack && gfx.hdPackFonts) {
        float packSizePx = 22.0f;
        float packScale = 1.0f;
        if (packMgr.GetActiveCustomFont(desiredTtf, packSizePx, packScale)) {
            desiredBakePx = std::clamp(packSizePx * 1.6f, 24.0f, 72.0f);
            desiredKey = "pack_ttf:" + desiredTtf.string();
        } else if (packMgr.GetActiveBitmapFont(bmpTexId, bmpGW, bmpGH, bmpFirst, bmpScale)) {
            wantBitmap = true;
            desiredKey = "pack_bmp:" + std::to_string(packGen) + ":" + std::to_string(bmpTexId);
        }
    }

    // Priority 2: User standalone custom TTF font path
    if (desiredKey.empty() && gfx.enableCustomTtfFont && !gfx.customTtfFontPath.empty()) {
        desiredTtf = ResolveCustomFontPath(gfx.customTtfFontPath);
        if (!desiredTtf.empty()) {
            desiredBakePx = std::clamp(gfx.customTtfSizePx * 1.6f, 24.0f, 72.0f);
            desiredKey = "user_ttf:" + desiredTtf.string();
        }
    }

    if (desiredKey.empty()) {
        if (m_atlas.IsLoaded() || m_gpuTexture) {
            DestroyGpuTexture();
            m_atlas.Clear();
            m_loadedKey.clear();
        }
        m_dirty = false;
        return;
    }

    const bool sameSource = !m_dirty &&
                            (desiredKey == m_loadedKey) &&
                            (packGen == m_loadedPackGen) &&
                            (std::fabs(desiredBakePx - m_loadedBakeSize) < 1.0f);
    if (sameSource && m_gpuTexture != nullptr) {
        return;
    }

    m_dirty = false;
    m_loadedKey = desiredKey;
    m_loadedPackGen = packGen;
    m_loadedBakeSize = desiredBakePx;

    bool loadedOk = false;
    if (wantBitmap) {
        HdTextureRgba texData;
        if (packMgr.GetTextureData(bmpTexId, texData) && !texData.rgba.empty()) {
            loadedOk = m_atlas.LoadFromBitmapAtlas(texData.rgba.data(), texData.width, texData.height,
                                                   bmpGW, bmpGH, bmpFirst, texData.key);
        }
    } else if (!desiredTtf.empty()) {
        std::string err;
        loadedOk = m_atlas.LoadFromTtfFile(desiredTtf, desiredBakePx, &err);
        if (!loadedOk) {
            std::cerr << "[WARN] HdFontRenderer failed to load TTF '" << desiredTtf.string()
                      << "': " << err << "\n";
        }
    }

    if (loadedOk) {
        if (UploadAtlasToGpu()) {
            std::cout << "[INFO] HdFontRenderer loaded '" << m_atlas.GetFamilyName()
                      << "' (" << m_atlas.GetAtlasWidth() << "x" << m_atlas.GetAtlasHeight()
                      << ", " << m_atlas.GetGlyphCount() << " glyphs)\n";
        }
    } else {
        DestroyGpuTexture();
        m_atlas.Clear();
    }
}

std::vector<std::filesystem::path> HdFontRenderer::GetDiscoveredFonts() const {
    return HdFontAtlas::DiscoverFontFiles(m_searchDirs);
}

bool HdFontRenderer::CycleDiscoveredFont(std::string& inOutPath, int delta) {
    const auto fonts = GetDiscoveredFonts();
    if (fonts.empty()) return false;

    int curIdx = -1;
    for (size_t i = 0; i < fonts.size(); ++i) {
        if (fonts[i].string() == inOutPath || fonts[i].filename().string() == inOutPath) {
            curIdx = static_cast<int>(i);
            break;
        }
    }
    const int n = static_cast<int>(fonts.size());
    const int next = (curIdx < 0) ? 0 : (((curIdx + delta) % n + n) % n);
    inOutPath = fonts[static_cast<size_t>(next)].string();
    m_dirty = true;
    return true;
}

HdFontMetricsSummary HdFontRenderer::GetStatus() const {
    return m_atlas.GetSummary();
}

#if defined(GBARECOMP_RUNTIME_UI)
ImVec2 HdFontRenderer::MeasureText(const std::string& utf8Text, float fontSizePx) const {
    float w = 0.0f, h = fontSizePx;
    m_atlas.MeasureTextUtf8(utf8Text, fontSizePx, w, h);
    return ImVec2(w, h);
}

void HdFontRenderer::DrawText(ImDrawList* drawList,
                              const std::string& utf8Text,
                              const ImVec2& pos,
                              float fontSizePx,
                              ImU32 color,
                              ImU32 shadowColor,
                              float shadowOffset,
                              float maxRightX) const {
    if (!drawList || !m_gpuTexture || !m_atlas.IsLoaded() || utf8Text.empty()) {
        return;
    }
    thread_local std::vector<HdTextGlyphQuad> quads;
    m_atlas.EmitTextQuadsUtf8(utf8Text, pos.x, pos.y, fontSizePx, quads, maxRightX);
    if (quads.empty()) return;

    const ImTextureID texId = reinterpret_cast<ImTextureID>(m_gpuTexture);
    if ((shadowColor & 0xFF000000u) != 0u) {
        for (const auto& q : quads) {
            drawList->AddImage(texId,
                               ImVec2(q.x0 + shadowOffset, q.y0 + shadowOffset),
                               ImVec2(q.x1 + shadowOffset, q.y1 + shadowOffset),
                               ImVec2(q.u0, q.v0),
                               ImVec2(q.u1, q.v1),
                               shadowColor);
        }
    }
    for (const auto& q : quads) {
        drawList->AddImage(texId,
                           ImVec2(q.x0, q.y0),
                           ImVec2(q.x1, q.y1),
                           ImVec2(q.u0, q.v0),
                           ImVec2(q.u1, q.v1),
                           color);
    }
}
#endif

} // namespace aria::graphics
