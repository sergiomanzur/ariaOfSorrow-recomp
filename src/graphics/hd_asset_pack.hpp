#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "config/config_system.hpp"

namespace aria::graphics {

enum class HdAssetCategory : uint8_t {
    Background = 0,
    Sprite     = 1,
    Ui         = 2,
    Font       = 3,
};

struct HdSpriteRule {
    std::string id;
    uint32_t sheetAddr = 0;         // Semantic ROM struct SpriteSheet* address (0 = unused)
    int32_t animFrame = -1;         // -1 = match any frame of sheetAddr, >= 0 = exact frame
    int32_t enemyId = -1;           // Optional sEnemyData enemyId match (-1 = unused)
    uint64_t hash = 0;              // Optional FNV-1a 64-bit pixel/tile hash (0 = unused)
    std::string texture;            // Relative path within pack / P6 VFS
    int atlasX = 0;                 // Sub-rect in atlas texture pixels (0,0,0,0 = full image)
    int atlasY = 0;
    int atlasW = 0;
    int atlasH = 0;
    float gbaW = 0.0f;              // Footprint in GBA logical pixels (0 = auto from sprite bounds)
    float gbaH = 0.0f;
    bool preserveGamePivot = true;  // Anchor on cvaos SpriteFrame::originX/originY
    float pivotX = 0.5f;            // Normalized pivot [0..1] when preserveGamePivot == false
    float pivotY = 0.5f;
    float offsetX = 0.0f;           // Fine alignment tweak in GBA pixels
    float offsetY = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float opacity = 1.0f;
    uint32_t textureId = 0;
};

struct HdBackgroundRule {
    std::string id;
    int area = -1;                  // -1 = wildcard / hash-only
    int room = -1;                  // -1 = all rooms in area
    int layer = 2;                  // GBA BG layer (0..3) used for parallax scroll
    uint64_t hash = 0;              // Optional tileset / tile FNV-1a 64-bit hash
    std::string texture;
    int atlasX = 0;
    int atlasY = 0;
    int atlasW = 0;
    int atlasH = 0;
    float parallaxX = 0.15f;
    float parallaxY = 0.08f;
    float opacity = 1.0f;
    uint32_t textureId = 0;
};

struct HdUiRule {
    std::string id;
    std::string uiKey;              // e.g. "portrait_0", "hud_bar", "dialogue_frame", "title_logo"
    uint64_t hash = 0;              // Optional OAM / tile FNV-1a 64-bit hash
    std::string texture;
    int atlasX = 0;
    int atlasY = 0;
    int atlasW = 0;
    int atlasH = 0;
    float gbaX = 0.0f;              // Screen position in GBA pixels (for semantic uiKey rules)
    float gbaY = 0.0f;
    float gbaW = 0.0f;
    float gbaH = 0.0f;
    float pivotX = 0.0f;
    float pivotY = 0.0f;
    float opacity = 1.0f;
    uint32_t textureId = 0;
};

struct HdFontRule {
    std::string ttfPath;            // Relative path in pack or P6 VFS
    std::filesystem::path resolvedTtfPath;
    float sizePx = 22.0f;
    float glyphScale = 1.0f;
    std::string bitmapAtlas;
    int glyphW = 0;
    int glyphH = 0;
    int firstChar = 32;
    uint32_t textureId = 0;
};

struct HdPackManifest {
    std::string id;
    std::string name;
    std::string version = "1.0.0";
    std::string author;
    std::string description;
    int scale = 4;
    bool linearFilter = true;
    std::filesystem::path rootDir;
    std::vector<HdSpriteRule> sprites;
    std::vector<HdBackgroundRule> backgrounds;
    std::vector<HdUiRule> ui;
    HdFontRule font;
};

struct HdTextureRgba {
    uint32_t id = 0;
    std::string key;
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;      // Tightly packed RGBA32 (width * height * 4)
};

// High-resolution draw quad expressed in logical GBA screen coordinates
// ([0..viewWidth] x [0..160]). Corners are ordered TL, TR, BR, BL and already
// incorporate exact pivot preservation, H/V flips, and GBA affine rotation/scale.
struct HdDrawQuad {
    uint32_t textureId = 0;
    HdAssetCategory category = HdAssetCategory::Sprite;
    int sortOrder = 0;              // Ascending draw order (BG -> Sprite layers -> UI)
    float x[4] = {};                // Logical GBA X for corners 0..3 (TL, TR, BR, BL)
    float y[4] = {};                // Logical GBA Y for corners 0..3 (TL, TR, BR, BL)
    float u[4] = {};                // Normalized atlas UV X for corners 0..3
    float v[4] = {};                // Normalized atlas UV Y for corners 0..3
    float opacity = 1.0f;
    bool flipX = false;
    bool flipY = false;
    float pivotGbaX = 0.0f;         // Diagnostic/test record of exact preserved GBA pivot
    float pivotGbaY = 0.0f;
};

struct HdFrameInput {
    const uint8_t* ewram = nullptr;
    size_t ewramSize = 0;
    const uint8_t* iwram = nullptr;
    size_t iwramSize = 0;
    const uint8_t* vram = nullptr;
    size_t vramSize = 0;
    const uint8_t* oam = nullptr;
    size_t oamSize = 0;
    const uint8_t* pal = nullptr;
    size_t palSize = 0;
    const uint8_t* rom = nullptr;
    size_t romSize = 0;
    uint16_t dispCnt = 0x0040;      // Default 1D OBJ mapping (Aria of Sorrow standard)
    int viewWidth = 240;
    int extraLeft = 0;
    uint64_t frameCount = 0;
};

// 128-bit mask identifying hardware OAM slots [0..127] replaced by P7 HD quads.
struct HdOamMask {
    uint64_t lo = 0; // OAM slots 0..63
    uint64_t hi = 0; // OAM slots 64..127

    void Clear() { lo = 0; hi = 0; }
    void Set(int index) {
        if (index < 0 || index >= 128) return;
        if (index < 64) lo |= (1ull << index);
        else hi |= (1ull << (index - 64));
    }
    bool Test(int index) const {
        if (index < 0 || index >= 128) return false;
        return (index < 64) ? ((lo & (1ull << index)) != 0)
                            : ((hi & (1ull << (index - 64))) != 0);
    }
    bool Any() const { return (lo | hi) != 0; }
    size_t Count() const {
        auto pop64 = [](uint64_t v) {
            size_t c = 0;
            while (v) { v &= (v - 1ull); ++c; }
            return c;
        };
        return pop64(lo) + pop64(hi);
    }
};

struct HdPackSummary {
    bool enabled = false;
    bool maskNativeOam = true;
    std::string activePackId;
    std::string activePackName;
    std::string activePackVersion;
    std::string activePackAuthor;
    std::vector<std::string> availablePacks;
    size_t spriteRuleCount = 0;
    size_t backgroundRuleCount = 0;
    size_t uiRuleCount = 0;
    bool hasCustomFont = false;
    bool hasBitmapFont = false;
    std::string resolvedFontPath;
    size_t loadedTextureCount = 0;
    uint64_t textureGeneration = 0;
    size_t lastFrameBgQuads = 0;
    size_t lastFrameSpriteQuads = 0;
    size_t lastFrameUiQuads = 0;
    size_t lastFrameMaskedOam = 0;
    uint64_t totalQuadsRendered = 0;
    uint64_t totalOamMasked = 0;
    size_t dumpedAssetCount = 0;
    bool dumpLiveAssets = false;
};

class HdAssetPackManager {
public:
    static HdAssetPackManager& Get();

    void SetConfig(const config::GraphicsConfig& cfg);
    const config::GraphicsConfig& GetConfig() const { return m_config; }

    // Set candidate search directories (e.g. exeDir, cwd) where hd_packs/ may live.
    void SetSearchDirs(const std::vector<std::filesystem::path>& dirs);

    // Discover packs under searchDirs/hd_packs/ and active P6 mod overlays, then
    // load the configured activeHdPackName (or first discovered pack if absent).
    size_t ScanAndLoad();
    bool LoadPackFromDirectory(const std::filesystem::path& packDir, std::string* errorOut = nullptr);
    bool SelectPack(const std::string& packId);
    bool CycleActivePack(int delta = 1);

    // Pure manifest parser (also callable directly from unit tests).
    static bool ParsePackManifestJson(const std::string& jsonText,
                                      HdPackManifest& outManifest,
                                      std::string* errorOut = nullptr);

    // Deterministic FNV-1a 64-bit hashing matching scripts/extract_rom_assets.py bit-for-bit.
    static uint64_t HashBytesFnv1a64(const uint8_t* data, size_t len,
                                     uint64_t seed = 0xCBF29CE484222325ULL);
    static uint64_t HashTile4bpp(const uint8_t* tile32);
    static uint64_t HashOamSprite(const uint8_t* vram, size_t vramSize,
                                  uint16_t attr0, uint16_t attr1, uint16_t attr2,
                                  bool oneDimMapping = true);
    static void DecodeOamDimensions(uint16_t attr0, uint16_t attr1, int& outW, int& outH);

    // Compute exact normalized atlas UVs + 4 corner positions preserving GBA pivot,
    // flips, and optional affine rotation/scale.
    static void ComputeAlignedQuad(const HdSpriteRule& rule,
                                   int texW, int texH,
                                   float anchorGbaX, float anchorGbaY,
                                   float gameOriginX, float gameOriginY,
                                   float baseGbaW, float baseGbaH,
                                   bool flipX, bool flipY,
                                   float rotRad, float affScaleX, float affScaleY,
                                   HdDrawQuad& outQuad);

    // Build replacement draw quads for the current frame. Strictly a no-op when
    // enableHdPack == false (and dumpLiveAssets == false).
    // If outOamMask is non-null, sets bits for all hardware OAM slots [0..127]
    // superseded by an HD Sprite or UI quad so native GBA pixels can be masked cleanly.
    void BuildFrameDrawCommands(const HdFrameInput& in,
                                std::vector<HdDrawQuad>& outQuads,
                                HdOamMask* outOamMask = nullptr);

    // Suppresses masked OAM slots in a 1024-byte OAM / shadow-OAM buffer by setting
    // attr0 affineMode = 2 (0x0200, hardware OBJ disable) while preserving attr3
    // affine parameters (PA/PB/PC/PD) untouched. Returns number of slots masked.
    static size_t ApplyOamMaskToShadowBuffer(uint8_t* oam1024, size_t oamSize,
                                             const HdOamMask& mask);

    // Dump newly encountered live OAM sprites & active room hashes to disk (PNG + JSON).
    void SetDumpDirectory(const std::filesystem::path& dir);
    size_t DumpLiveAssets(const HdFrameInput& in);

    // Thread-safe access to decoded RGBA textures for GPU upload by HdAssetRenderer.
    bool GetTextureData(uint32_t textureId, HdTextureRgba& outTex) const;
    uint64_t GetTextureGeneration() const;

    // Active custom font info (for HdUiSystem & HdFontRenderer integration).
    bool GetActiveCustomFont(std::filesystem::path& outTtfPath, float& outSizePx, float& outGlyphScale) const;
    bool GetActiveBitmapFont(uint32_t& outTextureId, int& outGlyphW, int& outGlyphH,
                             int& outFirstChar, float& outGlyphScale) const;

    HdPackSummary GetSummary() const;
    void Reset();

private:
    HdAssetPackManager() = default;

    static bool IsSafeRelativePath(const std::filesystem::path& p);
    static uint64_t MakeSheetFrameKey(uint32_t sheetAddr, int32_t frame);
    static uint64_t MakeAreaRoomKey(int area, int room);

    uint32_t LoadOrGetTextureLocked(const std::filesystem::path& packRoot,
                                    const std::string& relPath);
    std::filesystem::path ResolvePackAssetPathLocked(const std::filesystem::path& packRoot,
                                                     const std::string& relPath) const;
    void RebuildLookupsLocked();

    mutable std::mutex m_mutex;
    config::GraphicsConfig m_config;
    std::vector<std::filesystem::path> m_searchDirs;
    std::filesystem::path m_dumpDir = "hd_dumps";

    // Discovered pack directories keyed by pack ID
    std::vector<std::string> m_discoveredPackIds;
    std::unordered_map<std::string, std::filesystem::path> m_discoveredPackDirs;

    bool m_hasActivePack = false;
    HdPackManifest m_activePack;

    // Fast runtime lookup indices into m_activePack.*
    std::unordered_map<uint64_t, size_t> m_spriteByHash;
    std::unordered_map<uint64_t, size_t> m_spriteBySheetFrame;
    std::unordered_map<int32_t, size_t> m_spriteByEnemyId;
    std::unordered_map<uint64_t, size_t> m_bgByAreaRoom;
    std::unordered_map<uint64_t, size_t> m_bgByHash;
    std::unordered_map<std::string, size_t> m_uiByKey;
    std::unordered_map<uint64_t, size_t> m_uiByHash;

    // Decoded RGBA texture store
    std::unordered_map<std::string, uint32_t> m_pathToTexId;
    std::unordered_map<uint32_t, HdTextureRgba> m_textures;
    uint32_t m_nextTextureId = 1;
    uint64_t m_textureGeneration = 1;

    // Live dump deduplication & telemetry
    std::unordered_set<uint64_t> m_dumpedHashes;
    std::vector<std::string> m_dumpedJsonEntries;
    size_t m_lastBgQuads = 0;
    size_t m_lastSpriteQuads = 0;
    size_t m_lastUiQuads = 0;
    size_t m_lastMaskedOam = 0;
    uint64_t m_totalQuadsRendered = 0;
    uint64_t m_totalOamMasked = 0;
};

} // namespace aria::graphics
