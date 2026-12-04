#include "graphics/hd_font_atlas.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_set>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/recomp-ui/src/third_party/stb_truetype.h"

namespace aria::graphics {
namespace {

std::string ExtractFontFamilyName(const stbtt_fontinfo& info) {
    // Try Windows Unicode BMP (platform 3, encoding 1, lang 0x0409) Name ID 1 (Family) or 4 (Full)
    for (int nameId : {4, 1}) {
        int len = 0;
        const char* raw = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MICROSOFT,
                                                  STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, nameId);
        if (raw && len >= 2) {
            std::string out;
            out.reserve(static_cast<size_t>(len / 2));
            for (int i = 0; i + 1 < len; i += 2) {
                const uint16_t ch = static_cast<uint16_t>(
                    (static_cast<uint8_t>(raw[i]) << 8) | static_cast<uint8_t>(raw[i + 1]));
                if (ch >= 0x20 && ch <= 0x7E) {
                    out.push_back(static_cast<char>(ch));
                }
            }
            if (!out.empty()) return out;
        }
        // Fallback: Mac Roman (platform 1, encoding 0, lang 0)
        raw = stbtt_GetFontNameString(&info, &len, STBTT_PLATFORM_ID_MAC,
                                      STBTT_MAC_EID_ROMAN, STBTT_MAC_LANG_ENGLISH, nameId);
        if (raw && len > 0) {
            std::string out;
            out.reserve(static_cast<size_t>(len));
            for (int i = 0; i < len; ++i) {
                const unsigned char ch = static_cast<unsigned char>(raw[i]);
                if (ch >= 0x20 && ch <= 0x7E) {
                    out.push_back(static_cast<char>(ch));
                }
            }
            if (!out.empty()) return out;
        }
    }
    return {};
}

bool HasFontExtension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return (ext == ".ttf" || ext == ".otf" || ext == ".ttc");
}

} // namespace

void HdFontAtlas::Clear() {
    m_loaded = false;
    m_isBitmap = false;
    m_sourcePath.clear();
    m_familyName.clear();
    m_bakedPixelHeight = 36.0f;
    m_ascentAtBake = 28.0f;
    m_descentAtBake = -8.0f;
    m_lineGapAtBake = 2.0f;
    m_atlasWidth = 0;
    m_atlasHeight = 0;
    m_atlasRgba.clear();
    m_glyphs.clear();
    m_ttfBytes.clear();
    m_fontOffset = 0;
    m_bakeScale = 1.0f;
}

uint32_t HdFontAtlas::DecodeNextUtf8(const char*& ptr, const char* end) {
    if (!ptr || ptr >= end) return 0;
    const uint8_t b0 = static_cast<uint8_t>(*ptr++);
    if (b0 < 0x80u) return b0;
    if ((b0 & 0xE0u) == 0xC0u && ptr < end) {
        const uint8_t b1 = static_cast<uint8_t>(*ptr++);
        return ((static_cast<uint32_t>(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu));
    }
    if ((b0 & 0xF0u) == 0xE0u && (end - ptr) >= 2) {
        const uint8_t b1 = static_cast<uint8_t>(*ptr++);
        const uint8_t b2 = static_cast<uint8_t>(*ptr++);
        return ((static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                (b2 & 0x3Fu));
    }
    if ((b0 & 0xF8u) == 0xF0u && (end - ptr) >= 3) {
        const uint8_t b1 = static_cast<uint8_t>(*ptr++);
        const uint8_t b2 = static_cast<uint8_t>(*ptr++);
        const uint8_t b3 = static_cast<uint8_t>(*ptr++);
        return ((static_cast<uint32_t>(b0 & 0x07u) << 18) |
                (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                (static_cast<uint32_t>(b2 & 0x3Fu) << 6) |
                (b3 & 0x3Fu));
    }
    return '?';
}

bool HdFontAtlas::LoadFromTtfFile(const std::filesystem::path& path,
                                  float bakePixelHeight,
                                  std::string* errorOut) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        if (errorOut) *errorOut = "Font file not found: " + path.string();
        return false;
    }

    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        if (errorOut) *errorOut = "Unable to open font file: " + path.string();
        return false;
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 64 || sz > 32 * 1024 * 1024) {
        if (errorOut) *errorOut = "Invalid font file size: " + std::to_string(sz);
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        if (errorOut) *errorOut = "Failed reading font file: " + path.string();
        return false;
    }

    return LoadFromTtfMemory(bytes.data(), bytes.size(), bakePixelHeight, path.string(), errorOut);
}

bool HdFontAtlas::LoadFromTtfMemory(const uint8_t* ttfData, size_t ttfSize,
                                    float bakePixelHeight,
                                    const std::string& label,
                                    std::string* errorOut) {
    Clear();
    if (!ttfData || ttfSize < 64) {
        if (errorOut) *errorOut = "TTF buffer too small";
        return false;
    }

    const int fontOffset = stbtt_GetFontOffsetForIndex(ttfData, 0);
    if (fontOffset < 0) {
        if (errorOut) *errorOut = "Invalid TrueType/OpenType header";
        return false;
    }

    stbtt_fontinfo info{};
    if (!stbtt_InitFont(&info, ttfData, fontOffset)) {
        if (errorOut) *errorOut = "stbtt_InitFont failed";
        return false;
    }

    const float bakePx = std::clamp(bakePixelHeight, 12.0f, 96.0f);
    const float scale = stbtt_ScaleForPixelHeight(&info, bakePx);
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &lineGap);

    // Pack ASCII (0x20..0x7E = 95 glyphs) + Latin-1 Extended (0xA0..0xFF = 96 glyphs)
    // Try progressively larger square power-of-2 atlases up to 2048x2048.
    constexpr int kAsciiFirst = 0x20;
    constexpr int kAsciiCount = 95;
    constexpr int kLatinFirst = 0xA0;
    constexpr int kLatinCount = 96;

    std::vector<stbtt_packedchar> asciiPacked(kAsciiCount);
    std::vector<stbtt_packedchar> latinPacked(kLatinCount);
    std::vector<uint8_t> alphaBitmap;
    int chosenDim = 0;

    for (int dim : {512, 1024, 2048}) {
        alphaBitmap.assign(static_cast<size_t>(dim) * static_cast<size_t>(dim), 0u);
        stbtt_pack_context pc{};
        if (!stbtt_PackBegin(&pc, alphaBitmap.data(), dim, dim, dim, 2, nullptr)) {
            continue;
        }
        const unsigned int oversample = (dim >= 1024 || bakePx <= 32.0f) ? 2u : 1u;
        stbtt_PackSetOversampling(&pc, oversample, oversample);

        stbtt_pack_range ranges[2]{};
        ranges[0].font_size = bakePx;
        ranges[0].first_unicode_codepoint_in_range = kAsciiFirst;
        ranges[0].num_chars = kAsciiCount;
        ranges[0].chardata_for_range = asciiPacked.data();

        ranges[1].font_size = bakePx;
        ranges[1].first_unicode_codepoint_in_range = kLatinFirst;
        ranges[1].num_chars = kLatinCount;
        ranges[1].chardata_for_range = latinPacked.data();

        const int ok = stbtt_PackFontRanges(&pc, ttfData, 0, ranges, 2);
        stbtt_PackEnd(&pc);
        if (ok) {
            chosenDim = dim;
            break;
        }
    }

    if (chosenDim == 0) {
        if (errorOut) *errorOut = "Failed to pack TTF glyph ranges into 2048x2048 atlas";
        return false;
    }

    // Convert alpha coverage bitmap to RGBA32 (white RGB + smooth AA alpha)
    const size_t pixelCount = static_cast<size_t>(chosenDim) * static_cast<size_t>(chosenDim);
    m_atlasRgba.resize(pixelCount * 4u);
    for (size_t i = 0; i < pixelCount; ++i) {
        m_atlasRgba[i * 4u + 0u] = 255u;
        m_atlasRgba[i * 4u + 1u] = 255u;
        m_atlasRgba[i * 4u + 2u] = 255u;
        m_atlasRgba[i * 4u + 3u] = alphaBitmap[i];
    }

    const float invDim = 1.0f / static_cast<float>(chosenDim);
    auto insertRange = [&](int firstCp, const std::vector<stbtt_packedchar>& packed) {
        for (size_t i = 0; i < packed.size(); ++i) {
            const auto& pc = packed[i];
            HdGlyphMetrics g;
            g.codepoint = static_cast<uint32_t>(firstCp + static_cast<int>(i));
            g.u0 = static_cast<float>(pc.x0) * invDim;
            g.v0 = static_cast<float>(pc.y0) * invDim;
            g.u1 = static_cast<float>(pc.x1) * invDim;
            g.v1 = static_cast<float>(pc.y1) * invDim;
            g.xOff = pc.xoff;
            g.yOff = pc.yoff;
            g.width = pc.xoff2 - pc.xoff;
            g.height = pc.yoff2 - pc.yoff;
            g.xAdvance = pc.xadvance;
            g.valid = true;
            m_glyphs[g.codepoint] = g;
        }
    };
    insertRange(kAsciiFirst, asciiPacked);
    insertRange(kLatinFirst, latinPacked);

    m_ttfBytes.assign(ttfData, ttfData + ttfSize);
    m_fontOffset = fontOffset;
    m_bakeScale = scale;
    m_bakedPixelHeight = bakePx;
    m_ascentAtBake = static_cast<float>(ascent) * scale;
    m_descentAtBake = static_cast<float>(descent) * scale;
    m_lineGapAtBake = static_cast<float>(lineGap) * scale;
    m_atlasWidth = chosenDim;
    m_atlasHeight = chosenDim;
    m_sourcePath = label;
    m_familyName = ExtractFontFamilyName(info);
    if (m_familyName.empty()) {
        m_familyName = std::filesystem::path(label).stem().string();
    }
    m_isBitmap = false;
    m_loaded = true;
    return true;
}

bool HdFontAtlas::LoadFromBitmapAtlas(const uint8_t* rgba, int width, int height,
                                      int glyphW, int glyphH, int firstChar,
                                      const std::string& label) {
    Clear();
    if (!rgba || width <= 0 || height <= 0 || glyphW <= 0 || glyphH <= 0) {
        return false;
    }
    const int cols = width / glyphW;
    const int rows = height / glyphH;
    if (cols <= 0 || rows <= 0) return false;

    m_atlasRgba.assign(rgba, rgba + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
    m_atlasWidth = width;
    m_atlasHeight = height;
    m_bakedPixelHeight = static_cast<float>(glyphH);
    m_ascentAtBake = static_cast<float>(glyphH);
    m_descentAtBake = 0.0f;
    m_lineGapAtBake = 2.0f;
    m_sourcePath = label;
    m_familyName = "Bitmap Atlas";
    m_isBitmap = true;

    const float invW = 1.0f / static_cast<float>(width);
    const float invH = 1.0f / static_cast<float>(height);
    const int totalCells = std::min(cols * rows, 224);
    for (int i = 0; i < totalCells; ++i) {
        const int col = i % cols;
        const int row = i / cols;
        HdGlyphMetrics g;
        g.codepoint = static_cast<uint32_t>(firstChar + i);
        g.u0 = static_cast<float>(col * glyphW) * invW;
        g.v0 = static_cast<float>(row * glyphH) * invH;
        g.u1 = static_cast<float>((col + 1) * glyphW) * invW;
        g.v1 = static_cast<float>((row + 1) * glyphH) * invH;
        g.xOff = 0.0f;
        g.yOff = -static_cast<float>(glyphH);
        g.width = static_cast<float>(glyphW);
        g.height = static_cast<float>(glyphH);
        g.xAdvance = static_cast<float>(glyphW);
        g.valid = true;
        m_glyphs[g.codepoint] = g;
    }

    m_loaded = !m_glyphs.empty();
    return m_loaded;
}

float HdFontAtlas::GetAscent(float renderPixelHeight) const {
    if (!m_loaded || m_bakedPixelHeight <= 0.0f) return renderPixelHeight * 0.8f;
    return m_ascentAtBake * (renderPixelHeight / m_bakedPixelHeight);
}

float HdFontAtlas::GetLineHeight(float renderPixelHeight) const {
    if (!m_loaded || m_bakedPixelHeight <= 0.0f) return renderPixelHeight;
    const float ratio = renderPixelHeight / m_bakedPixelHeight;
    return (m_ascentAtBake - m_descentAtBake + m_lineGapAtBake) * ratio;
}

HdFontMetricsSummary HdFontAtlas::GetSummary() const {
    HdFontMetricsSummary s;
    s.loaded = m_loaded;
    s.isBitmap = m_isBitmap;
    s.sourcePath = m_sourcePath;
    s.familyName = m_familyName;
    s.bakedPixelHeight = m_bakedPixelHeight;
    s.atlasWidth = m_atlasWidth;
    s.atlasHeight = m_atlasHeight;
    s.glyphCount = m_glyphs.size();
    return s;
}

const HdGlyphMetrics* HdFontAtlas::FindGlyph(uint32_t codepoint) const {
    auto it = m_glyphs.find(codepoint);
    if (it != m_glyphs.end()) return &it->second;
    if (codepoint != '?') {
        auto fb = m_glyphs.find('?');
        if (fb != m_glyphs.end()) return &fb->second;
    }
    return nullptr;
}

float HdFontAtlas::GetKernAdvance(uint32_t cp1, uint32_t cp2, float renderPixelHeight) const {
    if (!m_loaded || m_isBitmap || m_ttfBytes.empty() || m_bakedPixelHeight <= 0.0f) return 0.0f;
    stbtt_fontinfo info{};
    if (!stbtt_InitFont(&info, m_ttfBytes.data(), m_fontOffset)) return 0.0f;
    const int kern = stbtt_GetCodepointKernAdvance(&info, static_cast<int>(cp1), static_cast<int>(cp2));
    if (kern == 0) return 0.0f;
    return static_cast<float>(kern) * m_bakeScale * (renderPixelHeight / m_bakedPixelHeight);
}

void HdFontAtlas::MeasureTextUtf8(const std::string& utf8Text, float renderPixelHeight,
                                  float& outWidth, float& outHeight) const {
    outWidth = 0.0f;
    outHeight = renderPixelHeight;
    if (!m_loaded || utf8Text.empty() || m_bakedPixelHeight <= 0.0f) return;

    const float scale = renderPixelHeight / m_bakedPixelHeight;
    const char* ptr = utf8Text.data();
    const char* end = ptr + utf8Text.size();
    float curX = 0.0f;
    float maxW = 0.0f;
    int lines = 1;
    uint32_t prevCp = 0;

    while (ptr < end) {
        const uint32_t cp = DecodeNextUtf8(ptr, end);
        if (cp == 0) break;
        if (cp == '\n') {
            maxW = std::max(maxW, curX);
            curX = 0.0f;
            prevCp = 0;
            ++lines;
            continue;
        }
        if (prevCp != 0) {
            curX += GetKernAdvance(prevCp, cp, renderPixelHeight);
        }
        if (const HdGlyphMetrics* g = FindGlyph(cp)) {
            curX += g->xAdvance * scale;
        }
        prevCp = cp;
    }
    outWidth = std::max(maxW, curX);
    outHeight = static_cast<float>(lines) * GetLineHeight(renderPixelHeight);
}

void HdFontAtlas::EmitTextQuadsUtf8(const std::string& utf8Text,
                                    float startX, float startY,
                                    float renderPixelHeight,
                                    std::vector<HdTextGlyphQuad>& outQuads,
                                    float maxRightX) const {
    outQuads.clear();
    if (!m_loaded || utf8Text.empty() || m_bakedPixelHeight <= 0.0f) return;

    const float scale = renderPixelHeight / m_bakedPixelHeight;
    const float baselineY = startY + GetAscent(renderPixelHeight);
    const float lineStep = GetLineHeight(renderPixelHeight);

    const char* ptr = utf8Text.data();
    const char* end = ptr + utf8Text.size();
    float penX = startX;
    float penY = baselineY;
    uint32_t prevCp = 0;

    outQuads.reserve(utf8Text.size());
    while (ptr < end) {
        const uint32_t cp = DecodeNextUtf8(ptr, end);
        if (cp == 0) break;
        if (cp == '\n') {
            penX = startX;
            penY += lineStep;
            prevCp = 0;
            continue;
        }
        if (prevCp != 0) {
            penX += GetKernAdvance(prevCp, cp, renderPixelHeight);
        }
        if (const HdGlyphMetrics* g = FindGlyph(cp)) {
            const float x0 = penX + g->xOff * scale;
            const float y0 = penY + g->yOff * scale;
            const float x1 = x0 + g->width * scale;
            const float y1 = y0 + g->height * scale;
            if (maxRightX > 0.0f && x0 >= maxRightX) {
                break;
            }
            if (g->width > 0.0f && g->height > 0.0f && g->u1 > g->u0 && g->v1 > g->v0) {
                HdTextGlyphQuad q;
                q.x0 = x0; q.y0 = y0;
                q.x1 = x1; q.y1 = y1;
                q.u0 = g->u0; q.v0 = g->v0;
                q.u1 = g->u1; q.v1 = g->v1;
                outQuads.push_back(q);
            }
            penX += g->xAdvance * scale;
        }
        prevCp = cp;
    }
}

std::vector<std::filesystem::path> HdFontAtlas::DiscoverFontFiles(
    const std::vector<std::filesystem::path>& searchDirs) {
    std::vector<std::filesystem::path> out;
    std::unordered_set<std::string> seen;

    auto scanDir = [&](const std::filesystem::path& dir) {
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) return;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            if (!HasFontExtension(entry.path())) continue;
            const auto canon = std::filesystem::weakly_canonical(entry.path(), ec);
            const std::string key = (ec ? entry.path() : canon).string();
            if (seen.insert(key).second) {
                out.push_back(entry.path());
            }
        }
    };

    for (const auto& base : searchDirs) {
        scanDir(base / "fonts");
    }
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace aria::graphics
