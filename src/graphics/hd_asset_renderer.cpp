#include "graphics/hd_asset_renderer.hpp"

#if defined(GBARECOMP_RUNTIME_UI)
#include <algorithm>
#include <SDL.h>

namespace aria::graphics {

HdAssetRenderer& HdAssetRenderer::Get() {
    static HdAssetRenderer instance;
    return instance;
}

HdAssetRenderer::~HdAssetRenderer() {
    ClearCache();
}

void HdAssetRenderer::ClearCache() {
    for (auto& [id, tex] : m_gpuTextures) {
        if (tex) {
            SDL_DestroyTexture(tex);
        }
    }
    m_gpuTextures.clear();
    m_cachedGeneration = 0;
}

SDL_Renderer* HdAssetRenderer::DiscoverSdlRenderer() {
    if (m_renderer) return m_renderer;

    // Locate the active host SDL_Window via public SDL2 APIs (zero internal coupling).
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
    return m_renderer;
}

SDL_Texture* HdAssetRenderer::GetOrUploadTexture(SDL_Renderer* renderer,
                                                 uint32_t textureId,
                                                 bool linearFilter) {
    if (!renderer || textureId == 0) return nullptr;

    const uint64_t gen = HdAssetPackManager::Get().GetTextureGeneration();
    if (gen != m_cachedGeneration) {
        ClearCache();
        m_cachedGeneration = gen;
        m_cachedLinearFilter = linearFilter;
    } else if (linearFilter != m_cachedLinearFilter) {
        m_cachedLinearFilter = linearFilter;
        const SDL_ScaleMode mode = linearFilter ? SDL_ScaleModeLinear : SDL_ScaleModeNearest;
        for (auto& [id, tex] : m_gpuTextures) {
            if (tex) SDL_SetTextureScaleMode(tex, mode);
        }
    }

    auto it = m_gpuTextures.find(textureId);
    if (it != m_gpuTextures.end()) {
        return it->second;
    }

    HdTextureRgba cpuTex;
    if (!HdAssetPackManager::Get().GetTextureData(textureId, cpuTex) ||
        cpuTex.width <= 0 || cpuTex.height <= 0 || cpuTex.rgba.empty()) {
        return nullptr;
    }

    SDL_Texture* sdlTex = SDL_CreateTexture(renderer,
                                            SDL_PIXELFORMAT_RGBA32,
                                            SDL_TEXTUREACCESS_STATIC,
                                            cpuTex.width,
                                            cpuTex.height);
    if (!sdlTex) {
        return nullptr;
    }
    SDL_UpdateTexture(sdlTex, nullptr, cpuTex.rgba.data(), cpuTex.width * 4);
    SDL_SetTextureBlendMode(sdlTex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(sdlTex, linearFilter ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    m_gpuTextures[textureId] = sdlTex;
    return sdlTex;
}

void HdAssetRenderer::RenderQuads(ImDrawList* drawList,
                                  const std::vector<HdDrawQuad>& quads,
                                  float vpX, float vpY, float vpW, float vpH,
                                  int logicalBaseW, int logicalBaseH,
                                  bool linearFilter) {
    if (!drawList || quads.empty() || logicalBaseW <= 0 || logicalBaseH <= 0 ||
        vpW <= 0.0f || vpH <= 0.0f) {
        return;
    }

    SDL_Renderer* renderer = DiscoverSdlRenderer();
    if (!renderer) return;

    const float sx = vpW / static_cast<float>(logicalBaseW);
    const float sy = vpH / static_cast<float>(logicalBaseH);

    drawList->PushClipRect(ImVec2(vpX, vpY), ImVec2(vpX + vpW, vpY + vpH), true);
    for (const auto& q : quads) {
        SDL_Texture* tex = GetOrUploadTexture(renderer, q.textureId, linearFilter);
        if (!tex) continue;

        const ImVec2 p0(vpX + q.x[0] * sx, vpY + q.y[0] * sy);
        const ImVec2 p1(vpX + q.x[1] * sx, vpY + q.y[1] * sy);
        const ImVec2 p2(vpX + q.x[2] * sx, vpY + q.y[2] * sy);
        const ImVec2 p3(vpX + q.x[3] * sx, vpY + q.y[3] * sy);

        const ImVec2 uv0(q.u[0], q.v[0]);
        const ImVec2 uv1(q.u[1], q.v[1]);
        const ImVec2 uv2(q.u[2], q.v[2]);
        const ImVec2 uv3(q.u[3], q.v[3]);

        const uint8_t alpha = static_cast<uint8_t>(std::clamp(q.opacity, 0.0f, 1.0f) * 255.0f);
        drawList->AddImageQuad(reinterpret_cast<ImTextureID>(tex),
                               p0, p1, p2, p3,
                               uv0, uv1, uv2, uv3,
                               IM_COL32(255, 255, 255, alpha));
    }
    drawList->PopClipRect();
}

} // namespace aria::graphics
#endif
