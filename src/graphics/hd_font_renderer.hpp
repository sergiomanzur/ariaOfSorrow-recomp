#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "graphics/hd_font_atlas.hpp"

#if defined(GBARECOMP_RUNTIME_UI)
#include <imgui.h>
struct SDL_Renderer;
struct SDL_Texture;
#endif

namespace aria::graphics {

// GPU SDL_Texture-backed real TrueType (.ttf/.otf) & P7 Bitmap font renderer.
// Hot-reloads fonts dynamically on any frame without mutating ImGui's font atlas.
class HdFontRenderer {
public:
    static HdFontRenderer& Get();

    void SetSearchDirs(const std::vector<std::filesystem::path>& dirs);
    void ForceReload();
    void Shutdown();

    // Sync active font source from P7 HD Pack (priority 1) or GraphicsConfig customTtfFontPath (priority 2).
    // Safe to call every frame during overlay render; strictly zero-work when source hasn't changed.
    void SyncActiveFont();

    // Cycle through discovered fonts/ directory .ttf/.otf files into customTtfFontPath.
    bool CycleDiscoveredFont(std::string& inOutPath, int delta = 1);
    std::vector<std::filesystem::path> GetDiscoveredFonts() const;

    bool HasActiveFont() const { return m_atlas.IsLoaded() && m_gpuTexture != nullptr; }
    HdFontMetricsSummary GetStatus() const;

#if defined(GBARECOMP_RUNTIME_UI)
    ImVec2 MeasureText(const std::string& utf8Text, float fontSizePx) const;
    void DrawText(ImDrawList* drawList,
                  const std::string& utf8Text,
                  const ImVec2& pos,
                  float fontSizePx,
                  ImU32 color,
                  ImU32 shadowColor = 0,
                  float shadowOffset = 1.2f,
                  float maxRightX = 0.0f) const;
#endif

private:
    HdFontRenderer() = default;
    ~HdFontRenderer();

    void DestroyGpuTexture();
    bool UploadAtlasToGpu();
    std::filesystem::path ResolveCustomFontPath(const std::string& pathStr) const;

    HdFontAtlas m_atlas;
    std::vector<std::filesystem::path> m_searchDirs;
    std::string m_loadedKey;
    uint64_t m_loadedPackGen = 0;
    float m_loadedBakeSize = 0.0f;
    bool m_dirty = true;

#if defined(GBARECOMP_RUNTIME_UI)
    SDL_Renderer* m_renderer = nullptr;
    SDL_Texture* m_gpuTexture = nullptr;
#else
    void* m_gpuTexture = nullptr;
#endif
};

} // namespace aria::graphics
