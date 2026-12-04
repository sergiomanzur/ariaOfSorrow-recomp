#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace aria::graphics {

struct HdGlyphMetrics {
    uint32_t codepoint = 0;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
    float xOff = 0.0f;    // Offset from pen X at bakedPixelHeight
    float yOff = 0.0f;    // Offset from baseline Y at bakedPixelHeight
    float width = 0.0f;   // Quad width at bakedPixelHeight
    float height = 0.0f;  // Quad height at bakedPixelHeight
    float xAdvance = 0.0f;// Horizontal advance at bakedPixelHeight
    bool valid = false;
};

struct HdTextGlyphQuad {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
};

struct HdFontMetricsSummary {
    bool loaded = false;
    bool isBitmap = false;
    std::string sourcePath;
    std::string familyName;
    float bakedPixelHeight = 0.0f;
    int atlasWidth = 0;
    int atlasHeight = 0;
    size_t glyphCount = 0;
};

// Pure CPU TrueType (.ttf / .otf) & P7 Bitmap Font Atlas rasterizer.
// Built into aria_core (zero SDL/ImGui dependency, 100% unit-testable).
class HdFontAtlas {
public:
    HdFontAtlas() = default;

    // Load and bake a real .ttf / .otf file from disk with 2x2 oversampling
    // covering full ASCII (0x20..0x7E) + Latin-1 Extended (0xA0..0xFF).
    bool LoadFromTtfFile(const std::filesystem::path& path,
                         float bakePixelHeight = 36.0f,
                         std::string* errorOut = nullptr);

    // Load and bake a real .ttf / .otf from an in-memory buffer.
    bool LoadFromTtfMemory(const uint8_t* ttfData, size_t ttfSize,
                           float bakePixelHeight = 36.0f,
                           const std::string& label = "<memory>",
                           std::string* errorOut = nullptr);

    // Build an atlas directly from a P7 pack RGBA bitmap font grid.
    bool LoadFromBitmapAtlas(const uint8_t* rgba, int width, int height,
                             int glyphW, int glyphH, int firstChar = 32,
                             const std::string& label = "<bitmap>");

    void Clear();

    bool IsLoaded() const { return m_loaded; }
    bool IsBitmap() const { return m_isBitmap; }
    int GetAtlasWidth() const { return m_atlasWidth; }
    int GetAtlasHeight() const { return m_atlasHeight; }
    float GetBakedPixelHeight() const { return m_bakedPixelHeight; }
    float GetAscent(float renderPixelHeight) const;
    float GetLineHeight(float renderPixelHeight) const;
    const std::vector<uint8_t>& GetAtlasRgba() const { return m_atlasRgba; }
    const std::string& GetSourcePath() const { return m_sourcePath; }
    const std::string& GetFamilyName() const { return m_familyName; }
    size_t GetGlyphCount() const { return m_glyphs.size(); }
    HdFontMetricsSummary GetSummary() const;

    const HdGlyphMetrics* FindGlyph(uint32_t codepoint) const;
    float GetKernAdvance(uint32_t cp1, uint32_t cp2, float renderPixelHeight) const;

    // Measure UTF-8 string width/height at arbitrary renderPixelHeight.
    void MeasureTextUtf8(const std::string& utf8Text, float renderPixelHeight,
                         float& outWidth, float& outHeight) const;

    // Emit positioned texture quads for a UTF-8 string anchored at top-left (x, y).
    void EmitTextQuadsUtf8(const std::string& utf8Text,
                           float startX, float startY,
                           float renderPixelHeight,
                           std::vector<HdTextGlyphQuad>& outQuads,
                           float maxRightX = 0.0f) const;

    // Decode next UTF-8 codepoint from [ptr, end), advancing ptr safely.
    static uint32_t DecodeNextUtf8(const char*& ptr, const char* end);

    // Scan searchDirs/fonts/ for .ttf and .otf files (sorted, deduplicated).
    static std::vector<std::filesystem::path> DiscoverFontFiles(
        const std::vector<std::filesystem::path>& searchDirs);

private:
    bool m_loaded = false;
    bool m_isBitmap = false;
    std::string m_sourcePath;
    std::string m_familyName;
    float m_bakedPixelHeight = 36.0f;
    float m_ascentAtBake = 28.0f;
    float m_descentAtBake = -8.0f;
    float m_lineGapAtBake = 2.0f;
    int m_atlasWidth = 0;
    int m_atlasHeight = 0;
    std::vector<uint8_t> m_atlasRgba;
    std::unordered_map<uint32_t, HdGlyphMetrics> m_glyphs;

    // Retained TTF bytes + scale factor for live pair kerning queries
    std::vector<uint8_t> m_ttfBytes;
    int m_fontOffset = 0;
    float m_bakeScale = 1.0f;
};

} // namespace aria::graphics
