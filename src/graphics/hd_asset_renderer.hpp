#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#if defined(GBARECOMP_RUNTIME_UI)
#include "imgui.h"
#include "graphics/hd_asset_pack.hpp"

struct SDL_Renderer;
struct SDL_Texture;

namespace aria::graphics {

// GPU-accelerated high-resolution texture cache and ImGui quad renderer for P7
// modular HD asset packs. Draws replacement quads via ImGui::GetBackgroundDrawList
// at native host display resolution (1080p/1440p/4K) directly onto the SDL_Renderer2
// viewport without modifying gbarecomp or recomp-ui internals.
class HdAssetRenderer {
public:
    static HdAssetRenderer& Get();

    // Render all active P7 HD replacement quads inside the game viewport rectangle.
    void RenderQuads(ImDrawList* drawList,
                     const std::vector<HdDrawQuad>& quads,
                     float vpX, float vpY, float vpW, float vpH,
                     int logicalBaseW, int logicalBaseH,
                     bool linearFilter);

    // Release all cached SDL_Texture handles (e.g. on pack reload or shutdown).
    void ClearCache();

private:
    HdAssetRenderer() = default;
    ~HdAssetRenderer();

    SDL_Renderer* DiscoverSdlRenderer();
    SDL_Texture* GetOrUploadTexture(SDL_Renderer* renderer, uint32_t textureId, bool linearFilter);

    SDL_Renderer* m_renderer = nullptr;
    uint64_t m_cachedGeneration = 0;
    bool m_cachedLinearFilter = true;
    std::unordered_map<uint32_t, SDL_Texture*> m_gpuTextures;
};

} // namespace aria::graphics
#endif
