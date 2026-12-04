#include "graphics/hd_asset_pack.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "graphics/frame_interpolation.hpp"
#include "mods/mod_manager.hpp"
#include "symbols/cvaos_symbols.hpp"

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/recomp-ui/src/third_party/stb_image.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/recomp-ui/src/third_party/stb_image_write.h"

namespace aria::graphics {
namespace {

using namespace aria::symbols::cvaos_us;

constexpr float kPi = 3.14159265358979323846f;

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

int32_t ReadS32(const uint8_t* p) {
    int32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint64_t ParseHexOrDec64(const std::string& s) {
    if (s.empty()) return 0;
    char* end = nullptr;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        return std::strtoull(s.c_str() + 2, &end, 16);
    }
    // Check if pure hex string (e.g. 16-char FNV-1a hex digest from extract_rom_assets.py)
    bool hasHexAlpha = false;
    bool allHex = true;
    for (unsigned char c : s) {
        if (!std::isxdigit(c)) {
            allHex = false;
            break;
        }
        if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
            hasHexAlpha = true;
        }
    }
    if (allHex && (hasHexAlpha || s.size() == 16)) {
        return std::strtoull(s.c_str(), &end, 16);
    }
    return std::strtoull(s.c_str(), &end, 10);
}

// =============================================================================
// Minimal, zero-dependency recursive-descent JSON parser for pack.json
// =============================================================================
struct JsonVal {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JsonVal> arr;
    std::unordered_map<std::string, JsonVal> obj;

    const JsonVal* Get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }
    std::string GetString(const std::string& key, const std::string& def = "") const {
        const JsonVal* v = Get(key);
        return (v && v->type == Type::String) ? v->s : def;
    }
    bool GetBool(const std::string& key, bool def = false) const {
        const JsonVal* v = Get(key);
        return (v && v->type == Type::Bool) ? v->b : def;
    }
    double GetNum(const std::string& key, double def = 0.0) const {
        const JsonVal* v = Get(key);
        if (!v) return def;
        if (v->type == Type::Number) return v->n;
        if (v->type == Type::String) return static_cast<double>(ParseHexOrDec64(v->s));
        return def;
    }
    uint64_t GetU64(const std::string& key, uint64_t def = 0) const {
        const JsonVal* v = Get(key);
        if (!v) return def;
        if (v->type == Type::String) return ParseHexOrDec64(v->s);
        if (v->type == Type::Number && v->n >= 0.0) return static_cast<uint64_t>(v->n);
        return def;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : m_s(src) {}

    bool Parse(JsonVal& out, std::string* err) {
        SkipWs();
        if (!ParseValue(out, err)) return false;
        SkipWs();
        if (m_i != m_s.size()) {
            if (err) *err = "Trailing characters after JSON root";
            return false;
        }
        return true;
    }

private:
    void SkipWs() {
        while (m_i < m_s.size()) {
            const char c = m_s[m_i];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++m_i;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonVal& out, std::string* err) {
        SkipWs();
        if (m_i >= m_s.size()) {
            if (err) *err = "Unexpected EOF in JSON";
            return false;
        }
        const char c = m_s[m_i];
        if (c == '{') return ParseObject(out, err);
        if (c == '[') return ParseArray(out, err);
        if (c == '"') {
            out.type = JsonVal::Type::String;
            return ParseString(out.s, err);
        }
        if (c == 't' && m_s.compare(m_i, 4, "true") == 0) {
            m_i += 4;
            out.type = JsonVal::Type::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && m_s.compare(m_i, 5, "false") == 0) {
            m_i += 5;
            out.type = JsonVal::Type::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && m_s.compare(m_i, 4, "null") == 0) {
            m_i += 4;
            out.type = JsonVal::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return ParseNumber(out, err);
        }
        if (err) *err = std::string("Unexpected JSON token '") + c + "'";
        return false;
    }

    bool ParseString(std::string& out, std::string* err) {
        if (m_i >= m_s.size() || m_s[m_i] != '"') return false;
        ++m_i;
        out.clear();
        while (m_i < m_s.size()) {
            const char c = m_s[m_i++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_i >= m_s.size()) break;
                const char e = m_s[m_i++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    default:   out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        if (err) *err = "Unterminated JSON string";
        return false;
    }

    bool ParseNumber(JsonVal& out, std::string* err) {
        const char* start = m_s.c_str() + m_i;
        char* end = nullptr;
        out.n = std::strtod(start, &end);
        if (end == start) {
            if (err) *err = "Invalid JSON number";
            return false;
        }
        m_i = static_cast<size_t>(end - m_s.c_str());
        out.type = JsonVal::Type::Number;
        return true;
    }

    bool ParseArray(JsonVal& out, std::string* err) {
        ++m_i; // '['
        out.type = JsonVal::Type::Array;
        out.arr.clear();
        SkipWs();
        if (m_i < m_s.size() && m_s[m_i] == ']') {
            ++m_i;
            return true;
        }
        while (m_i < m_s.size()) {
            JsonVal item;
            if (!ParseValue(item, err)) return false;
            out.arr.push_back(std::move(item));
            SkipWs();
            if (m_i < m_s.size() && m_s[m_i] == ',') {
                ++m_i;
                continue;
            }
            if (m_i < m_s.size() && m_s[m_i] == ']') {
                ++m_i;
                return true;
            }
            if (err) *err = "Expected ',' or ']' in JSON array";
            return false;
        }
        if (err) *err = "Unterminated JSON array";
        return false;
    }

    bool ParseObject(JsonVal& out, std::string* err) {
        ++m_i; // '{'
        out.type = JsonVal::Type::Object;
        out.obj.clear();
        SkipWs();
        if (m_i < m_s.size() && m_s[m_i] == '}') {
            ++m_i;
            return true;
        }
        while (m_i < m_s.size()) {
            SkipWs();
            std::string key;
            if (!ParseString(key, err)) return false;
            SkipWs();
            if (m_i >= m_s.size() || m_s[m_i] != ':') {
                if (err) *err = "Expected ':' in JSON object";
                return false;
            }
            ++m_i;
            JsonVal val;
            if (!ParseValue(val, err)) return false;
            out.obj[std::move(key)] = std::move(val);
            SkipWs();
            if (m_i < m_s.size() && m_s[m_i] == ',') {
                ++m_i;
                continue;
            }
            if (m_i < m_s.size() && m_s[m_i] == '}') {
                ++m_i;
                return true;
            }
            if (err) *err = "Expected ',' or '}' in JSON object";
            return false;
        }
        if (err) *err = "Unterminated JSON object";
        return false;
    }

    const std::string& m_s;
    size_t m_i = 0;
};

// Decode BGR555 GBA palette entry into RGBA32.
void DecodeBgr555(uint16_t bgr, bool transparent, uint8_t out[4]) {
    out[0] = static_cast<uint8_t>(((bgr & 0x1Fu) * 255u) / 31u);
    out[1] = static_cast<uint8_t>((((bgr >> 5) & 0x1Fu) * 255u) / 31u);
    out[2] = static_cast<uint8_t>((((bgr >> 10) & 0x1Fu) * 255u) / 31u);
    out[3] = transparent ? 0u : 255u;
}

// Compute tight bounding box and authored origin from ROM struct SpriteSheet -> SpriteFrame.
bool ReadSpriteFrameMetrics(const uint8_t* rom, size_t romSize,
                            uint32_t sheetAddr, uint8_t animFrame,
                            float& outOriginX, float& outOriginY,
                            float& outMinX, float& outMinY,
                            float& outMaxX, float& outMaxY) {
    if (!rom || sheetAddr < aria::symbols::ROM_BASE) return false;
    const uint32_t sheetOff = sheetAddr - aria::symbols::ROM_BASE;
    if (sheetOff + 16 > romSize) return false;

    const uint16_t frameCount = ReadU16(rom + sheetOff + 0x00);
    const uint32_t framesPtr = ReadU32(rom + sheetOff + 0x04);
    if (frameCount == 0 || framesPtr < aria::symbols::ROM_BASE) return false;

    const uint16_t clampedFrame = (animFrame < frameCount) ? animFrame : 0u;
    const uint32_t frameOff = (framesPtr - aria::symbols::ROM_BASE) + static_cast<uint32_t>(clampedFrame) * 16u;
    if (frameOff + 16 > romSize) return false;

    outOriginX = static_cast<float>(static_cast<int8_t>(rom[frameOff + 0x00]));
    outOriginY = static_cast<float>(static_cast<int8_t>(rom[frameOff + 0x01]));
    const uint8_t partCount = rom[frameOff + 0x05];
    const uint32_t partsPtr = ReadU32(rom + frameOff + 0x0C);

    if (partCount == 0 || partsPtr < aria::symbols::ROM_BASE) {
        outMinX = outOriginX - 16.0f;
        outMinY = outOriginY - 16.0f;
        outMaxX = outOriginX + 16.0f;
        outMaxY = outOriginY + 16.0f;
        return true;
    }

    const uint32_t partsOff = partsPtr - aria::symbols::ROM_BASE;
    if (partsOff + static_cast<uint32_t>(partCount) * 12u > romSize) return false;

    bool first = true;
    for (uint8_t p = 0; p < partCount; ++p) {
        const uint32_t po = partsOff + static_cast<uint32_t>(p) * 12u;
        const float px = static_cast<float>(static_cast<int8_t>(rom[po + 0x00]));
        const float py = static_cast<float>(static_cast<int8_t>(rom[po + 0x01]));
        const uint8_t ss = rom[po + 0x08];
        const uint16_t fakeAttr0 = static_cast<uint16_t>((ss & 0x0Fu) << 14);
        const uint16_t fakeAttr1 = static_cast<uint16_t>(((ss >> 4) & 0x0Fu) << 14);
        int pw = 8, ph = 8;
        HdAssetPackManager::DecodeOamDimensions(fakeAttr0, fakeAttr1, pw, ph);
        if (first) {
            outMinX = px;
            outMinY = py;
            outMaxX = px + static_cast<float>(pw);
            outMaxY = py + static_cast<float>(ph);
            first = false;
        } else {
            outMinX = std::min(outMinX, px);
            outMinY = std::min(outMinY, py);
            outMaxX = std::max(outMaxX, px + static_cast<float>(pw));
            outMaxY = std::max(outMaxY, py + static_cast<float>(ph));
        }
    }
    return true;
}

// Compute exact GBA OAM tile numbers emitted by Sprite_DrawParts (obj_gfx.c:280-322
// & palette.c:1399-1411) for an entity's current SpriteFrame so native OAM sub-parts
// can be masked cleanly without touching any unrelated sprite.
void CollectEntityOamTileNumbers(const uint8_t* ewram, size_t ewramSize,
                                 const uint8_t* rom, size_t romSize,
                                 int32_t tileSlot, uint8_t animMode,
                                 uint32_t sheetAddr, uint8_t animFrame,
                                 std::vector<uint16_t>& outTiles,
                                 uint16_t& outFallbackFirstTile,
                                 uint16_t& outFallbackEndTile) {
    outTiles.clear();
    outFallbackFirstTile = 0xFFFFu;
    outFallbackEndTile = 0u;

    if (!ewram || tileSlot < 0 ||
        static_cast<size_t>(tileSlot) >= Ewram::OBJ_TILE_SLOT_COUNT ||
        Ewram::OBJ_TILE_SLOTS + Ewram::OBJ_TILE_SLOT_COUNT * Ewram::OBJ_TILE_SLOT_SIZE > ewramSize) {
        return;
    }

    const uint16_t objTileFlags = ReadU16(ewram + Ewram::OBJ_TILE_FLAGS);
    const uint32_t color256 = (objTileFlags >> 1) & 1u;

    auto readSlotFirstTile = [&](int32_t s) -> int32_t {
        if (s < 0 || static_cast<size_t>(s) >= Ewram::OBJ_TILE_SLOT_COUNT) return -1;
        const size_t off = Ewram::OBJ_TILE_SLOTS + static_cast<size_t>(s) * Ewram::OBJ_TILE_SLOT_SIZE;
        return static_cast<int32_t>(ReadU16(ewram + off + Ewram::OBJ_TILE_SLOT_FIRST));
    };

    const size_t slotOff = Ewram::OBJ_TILE_SLOTS + static_cast<size_t>(tileSlot) * Ewram::OBJ_TILE_SLOT_SIZE;
    const uint8_t slotSize = ewram[slotOff + Ewram::OBJ_TILE_SLOT_SZ_OFF];
    const int32_t baseFirstTile = readSlotFirstTile(tileSlot);
    if (baseFirstTile < 0) return;

    const int32_t paletteOffset = (animMode == 2u) ? static_cast<int32_t>(slotSize) : 0;
    const int32_t altFirstTile = (paletteOffset > 0) ? readSlotFirstTile(tileSlot + paletteOffset) : baseFirstTile;

    outFallbackFirstTile = static_cast<uint16_t>(baseFirstTile & 0x3FF);
    const uint32_t spanSlots = std::max<uint32_t>(1u, static_cast<uint32_t>(slotSize) * (animMode == 2u ? 2u : 1u));
    outFallbackEndTile = static_cast<uint16_t>(std::min<uint32_t>(1024u, static_cast<uint32_t>(baseFirstTile) + spanSlots * 0x40u));

    if (!rom || sheetAddr < aria::symbols::ROM_BASE) return;
    const uint32_t sheetOff = sheetAddr - aria::symbols::ROM_BASE;
    if (sheetOff + 16u > romSize) return;
    const uint16_t frameCount = ReadU16(rom + sheetOff + 0x00);
    const uint32_t framesPtr = ReadU32(rom + sheetOff + 0x04);
    if (frameCount == 0 || framesPtr < aria::symbols::ROM_BASE) return;
    const uint32_t idx = (animFrame < frameCount) ? animFrame : 0u;
    const uint32_t frameOff = (framesPtr - aria::symbols::ROM_BASE) + idx * 16u;
    if (frameOff + 16u > romSize) return;

    const uint8_t partCount = rom[frameOff + 0x05];
    const uint32_t partsPtr = ReadU32(rom + frameOff + 0x0C);
    if (partCount == 0 || partsPtr < aria::symbols::ROM_BASE) return;
    const uint32_t partsOff = partsPtr - aria::symbols::ROM_BASE;
    if (partsOff + static_cast<uint32_t>(partCount) * 12u > romSize) return;

    outTiles.reserve(partCount);
    for (uint8_t p = 0; p < partCount; ++p) {
        const uint32_t po = partsOff + static_cast<uint32_t>(p) * 12u;
        const uint8_t tileX = rom[po + 0x04];
        const uint8_t tileY = rom[po + 0x05];
        const uint8_t gfxFrame = rom[po + 0x09];
        const int32_t firstTile = (gfxFrame != 0 && altFirstTile >= 0) ? altFirstTile : baseFirstTile;
        const uint32_t col = (static_cast<uint32_t>(tileX) >> 3) << color256;
        const uint32_t row = (static_cast<uint32_t>(tileY) >> 3) << 5;
        const uint16_t tileNum = static_cast<uint16_t>((static_cast<uint32_t>(firstTile) + col + row) & 0x3FFu);
        outTiles.push_back(tileNum);
    }
}

} // namespace

// =============================================================================
// HdAssetPackManager implementation
// =============================================================================

HdAssetPackManager& HdAssetPackManager::Get() {
    static HdAssetPackManager instance;
    return instance;
}

bool HdAssetPackManager::IsSafeRelativePath(const std::filesystem::path& p) {
    if (p.empty() || p.is_absolute() || p.has_root_name() || p.has_root_directory()) {
        return false;
    }
    for (const auto& part : p) {
        if (part == "..") return false;
    }
    return true;
}

uint64_t HdAssetPackManager::MakeSheetFrameKey(uint32_t sheetAddr, int32_t frame) {
    const uint64_t hi = static_cast<uint64_t>(sheetAddr) << 32;
    const uint64_t lo = static_cast<uint64_t>(static_cast<uint32_t>(frame));
    return hi | lo;
}

uint64_t HdAssetPackManager::MakeAreaRoomKey(int area, int room) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(area)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(room));
}

uint64_t HdAssetPackManager::HashBytesFnv1a64(const uint8_t* data, size_t len, uint64_t seed) {
    uint64_t h = seed;
    if (!data) return h;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 0x00000100000001B3ULL;
    }
    return h;
}

uint64_t HdAssetPackManager::HashTile4bpp(const uint8_t* tile32) {
    return HashBytesFnv1a64(tile32, 32);
}

void HdAssetPackManager::DecodeOamDimensions(uint16_t attr0, uint16_t attr1, int& outW, int& outH) {
    static constexpr int kDims[3][4][2] = {
        { {8, 8},  {16, 16}, {32, 32}, {64, 64} }, // Shape 0: Square
        { {16, 8}, {32, 8},  {32, 16}, {64, 32} }, // Shape 1: Horizontal
        { {8, 16}, {8, 32},  {16, 32}, {32, 64} }, // Shape 2: Vertical
    };
    const uint32_t shape = (attr0 >> 14) & 3u;
    const uint32_t size = (attr1 >> 14) & 3u;
    if (shape >= 3u) {
        outW = 8;
        outH = 8;
        return;
    }
    outW = kDims[shape][size][0];
    outH = kDims[shape][size][1];
}

uint64_t HdAssetPackManager::HashOamSprite(const uint8_t* vram, size_t vramSize,
                                           uint16_t attr0, uint16_t attr1, uint16_t attr2,
                                           bool oneDimMapping) {
    if (!vram || vramSize < 0x18000) return 0;
    int w = 0, h = 0;
    DecodeOamDimensions(attr0, attr1, w, h);
    const int tilesX = w / 8;
    const int tilesY = h / 8;
    const bool is8bpp = ((attr0 >> 13) & 1u) != 0;
    const uint32_t baseTile = attr2 & 0x3FFu;
    const uint32_t tileBytes = is8bpp ? 64u : 32u;
    const uint32_t tileStep = is8bpp ? 2u : 1u;

    uint64_t hash = 0xCBF29CE484222325ULL;
    // Mix sprite dimensions & bpp so an 8x16 and 16x8 with identical raw tiles never collide.
    const uint8_t meta[3] = {static_cast<uint8_t>(tilesX), static_cast<uint8_t>(tilesY),
                             static_cast<uint8_t>(is8bpp ? 8 : 4)};
    hash = HashBytesFnv1a64(meta, sizeof(meta), hash);

    bool anyNonZero = false;
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            uint32_t tileIdx = 0;
            if (oneDimMapping) {
                tileIdx = (baseTile + static_cast<uint32_t>(ty * tilesX + tx) * tileStep) & 0x3FFu;
            } else {
                tileIdx = ((baseTile & ~31u) + static_cast<uint32_t>(ty) * 32u +
                           ((baseTile + static_cast<uint32_t>(tx) * tileStep) & 31u)) & 0x3FFu;
            }
            const size_t off = 0x10000u + static_cast<size_t>(tileIdx) * 32u;
            if (off + tileBytes <= vramSize) {
                const uint8_t* ptr = vram + off;
                for (uint32_t k = 0; k < tileBytes; ++k) {
                    if (ptr[k] != 0) anyNonZero = true;
                }
                hash = HashBytesFnv1a64(ptr, tileBytes, hash);
            }
        }
    }
    return anyNonZero ? hash : 0;
}

void HdAssetPackManager::ComputeAlignedQuad(const HdSpriteRule& rule,
                                            int texW, int texH,
                                            float anchorGbaX, float anchorGbaY,
                                            float gameOriginX, float gameOriginY,
                                            float baseGbaW, float baseGbaH,
                                            bool flipX, bool flipY,
                                            float rotRad, float affScaleX, float affScaleY,
                                            HdDrawQuad& outQuad) {
    const float w = (rule.gbaW > 0.0f ? rule.gbaW : baseGbaW) * rule.scaleX * affScaleX;
    const float h = (rule.gbaH > 0.0f ? rule.gbaH : baseGbaH) * rule.scaleY * affScaleY;

    // Atlas sub-rectangle -> normalized UVs
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (texW > 0 && texH > 0 && rule.atlasW > 0 && rule.atlasH > 0) {
        u0 = static_cast<float>(rule.atlasX) / static_cast<float>(texW);
        v0 = static_cast<float>(rule.atlasY) / static_cast<float>(texH);
        u1 = static_cast<float>(rule.atlasX + rule.atlasW) / static_cast<float>(texW);
        v1 = static_cast<float>(rule.atlasY + rule.atlasH) / static_cast<float>(texH);
    }
    if (flipX) std::swap(u0, u1);
    if (flipY) std::swap(v0, v1);

    // Exact pivot preservation:
    // In Aria of Sorrow (Sprite_DrawPartsArm), SpriteFrame::originX/originY gives
    // the sprite's authored pivot relative to entity (posX, posY). When mirroring,
    // Mirror() reflects every part across originX/originY! Preserving that exact
    // pivot guarantees zero foot-sliding or hitbox/visual drift on HD replacements.
    float pivWorldX = anchorGbaX + (flipX ? -rule.offsetX : rule.offsetX);
    float pivWorldY = anchorGbaY + (flipY ? -rule.offsetY : rule.offsetY);
    float localLeft = 0.0f;
    float localTop = 0.0f;

    if (rule.preserveGamePivot) {
        pivWorldX += gameOriginX;
        pivWorldY += gameOriginY;
        const float pxFrac = flipX ? (1.0f - rule.pivotX) : rule.pivotX;
        const float pyFrac = flipY ? (1.0f - rule.pivotY) : rule.pivotY;
        localLeft = -w * pxFrac;
        localTop = -h * pyFrac;
    } else {
        const float pxFrac = flipX ? (1.0f - rule.pivotX) : rule.pivotX;
        const float pyFrac = flipY ? (1.0f - rule.pivotY) : rule.pivotY;
        localLeft = -w * pxFrac;
        localTop = -h * pyFrac;
    }

    const float lx[4] = { localLeft, localLeft + w, localLeft + w, localLeft };
    const float ly[4] = { localTop,  localTop,      localTop + h,  localTop + h };

    const float c = std::cos(rotRad);
    const float s = std::sin(rotRad);
    for (int i = 0; i < 4; ++i) {
        outQuad.x[i] = pivWorldX + lx[i] * c - ly[i] * s;
        outQuad.y[i] = pivWorldY + lx[i] * s + ly[i] * c;
    }
    outQuad.u[0] = u0; outQuad.v[0] = v0;
    outQuad.u[1] = u1; outQuad.v[1] = v0;
    outQuad.u[2] = u1; outQuad.v[2] = v1;
    outQuad.u[3] = u0; outQuad.v[3] = v1;
    outQuad.opacity = std::clamp(rule.opacity, 0.0f, 1.0f);
    outQuad.flipX = flipX;
    outQuad.flipY = flipY;
    outQuad.pivotGbaX = pivWorldX;
    outQuad.pivotGbaY = pivWorldY;
}

bool HdAssetPackManager::ParsePackManifestJson(const std::string& jsonText,
                                               HdPackManifest& outManifest,
                                               std::string* errorOut) {
    JsonVal root;
    JsonParser parser(jsonText);
    if (!parser.Parse(root, errorOut)) {
        return false;
    }
    if (root.type != JsonVal::Type::Object) {
        if (errorOut) *errorOut = "pack.json root must be a JSON object";
        return false;
    }

    HdPackManifest m;
    m.id = root.GetString("id");
    m.name = root.GetString("name", m.id);
    if (m.id.empty()) {
        if (errorOut) *errorOut = "pack.json missing required non-empty 'id'";
        return false;
    }
    m.version = root.GetString("version", "1.0.0");
    m.author = root.GetString("author");
    m.description = root.GetString("description");
    m.scale = std::clamp(static_cast<int>(root.GetNum("scale", 4.0)), 1, 16);
    const std::string filterStr = root.GetString("filter", "linear");
    m.linearFilter = (filterStr != "nearest" && filterStr != "point");

    if (const JsonVal* sprites = root.Get("sprites"); sprites && sprites->type == JsonVal::Type::Array) {
        for (const auto& item : sprites->arr) {
            if (item.type != JsonVal::Type::Object) continue;
            HdSpriteRule r;
            r.id = item.GetString("id");
            r.sheetAddr = static_cast<uint32_t>(item.GetU64("sheet_addr", 0));
            r.animFrame = static_cast<int32_t>(item.GetNum("frame", -1.0));
            r.enemyId = static_cast<int32_t>(item.GetNum("enemy_id", -1.0));
            r.hash = item.GetU64("hash", 0);
            r.texture = item.GetString("texture");
            r.atlasX = static_cast<int>(item.GetNum("atlas_x", 0.0));
            r.atlasY = static_cast<int>(item.GetNum("atlas_y", 0.0));
            r.atlasW = static_cast<int>(item.GetNum("atlas_w", 0.0));
            r.atlasH = static_cast<int>(item.GetNum("atlas_h", 0.0));
            r.gbaW = static_cast<float>(item.GetNum("gba_w", 0.0));
            r.gbaH = static_cast<float>(item.GetNum("gba_h", 0.0));
            r.preserveGamePivot = item.GetBool("preserve_game_pivot", true);
            r.pivotX = static_cast<float>(item.GetNum("pivot_x", 0.5));
            r.pivotY = static_cast<float>(item.GetNum("pivot_y", 0.5));
            r.offsetX = static_cast<float>(item.GetNum("offset_x", 0.0));
            r.offsetY = static_cast<float>(item.GetNum("offset_y", 0.0));
            r.scaleX = static_cast<float>(item.GetNum("scale_x", 1.0));
            r.scaleY = static_cast<float>(item.GetNum("scale_y", 1.0));
            r.opacity = static_cast<float>(item.GetNum("opacity", 1.0));
            if (!r.texture.empty() && IsSafeRelativePath(r.texture)) {
                m.sprites.push_back(std::move(r));
            }
        }
    }

    if (const JsonVal* bgs = root.Get("backgrounds"); bgs && bgs->type == JsonVal::Type::Array) {
        for (const auto& item : bgs->arr) {
            if (item.type != JsonVal::Type::Object) continue;
            HdBackgroundRule r;
            r.id = item.GetString("id");
            r.area = static_cast<int>(item.GetNum("area", -1.0));
            r.room = static_cast<int>(item.GetNum("room", -1.0));
            r.layer = std::clamp(static_cast<int>(item.GetNum("layer", 2.0)), 0, 3);
            r.hash = item.GetU64("hash", 0);
            r.texture = item.GetString("texture");
            r.atlasX = static_cast<int>(item.GetNum("atlas_x", 0.0));
            r.atlasY = static_cast<int>(item.GetNum("atlas_y", 0.0));
            r.atlasW = static_cast<int>(item.GetNum("atlas_w", 0.0));
            r.atlasH = static_cast<int>(item.GetNum("atlas_h", 0.0));
            r.parallaxX = static_cast<float>(item.GetNum("parallax_x", 0.15));
            r.parallaxY = static_cast<float>(item.GetNum("parallax_y", 0.08));
            r.opacity = static_cast<float>(item.GetNum("opacity", 1.0));
            if (!r.texture.empty() && IsSafeRelativePath(r.texture)) {
                m.backgrounds.push_back(std::move(r));
            }
        }
    }

    if (const JsonVal* uis = root.Get("ui"); uis && uis->type == JsonVal::Type::Array) {
        for (const auto& item : uis->arr) {
            if (item.type != JsonVal::Type::Object) continue;
            HdUiRule r;
            r.id = item.GetString("id");
            r.uiKey = item.GetString("ui_key");
            r.hash = item.GetU64("hash", 0);
            r.texture = item.GetString("texture");
            r.atlasX = static_cast<int>(item.GetNum("atlas_x", 0.0));
            r.atlasY = static_cast<int>(item.GetNum("atlas_y", 0.0));
            r.atlasW = static_cast<int>(item.GetNum("atlas_w", 0.0));
            r.atlasH = static_cast<int>(item.GetNum("atlas_h", 0.0));
            r.gbaX = static_cast<float>(item.GetNum("gba_x", 0.0));
            r.gbaY = static_cast<float>(item.GetNum("gba_y", 0.0));
            r.gbaW = static_cast<float>(item.GetNum("gba_w", 0.0));
            r.gbaH = static_cast<float>(item.GetNum("gba_h", 0.0));
            r.pivotX = static_cast<float>(item.GetNum("pivot_x", 0.0));
            r.pivotY = static_cast<float>(item.GetNum("pivot_y", 0.0));
            r.opacity = static_cast<float>(item.GetNum("opacity", 1.0));
            if (!r.texture.empty() && IsSafeRelativePath(r.texture)) {
                m.ui.push_back(std::move(r));
            }
        }
    }

    if (const JsonVal* fonts = root.Get("fonts"); fonts && fonts->type == JsonVal::Type::Object) {
        const std::string ttf = fonts->GetString("ttf_path");
        if (!ttf.empty() && IsSafeRelativePath(ttf)) {
            m.font.ttfPath = ttf;
        }
        m.font.sizePx = std::clamp(static_cast<float>(fonts->GetNum("size_px", 22.0)), 8.0f, 96.0f);
        m.font.glyphScale = std::clamp(static_cast<float>(fonts->GetNum("glyph_scale", 1.0)), 0.5f, 3.0f);
        const std::string bmp = fonts->GetString("bitmap_atlas");
        if (!bmp.empty() && IsSafeRelativePath(bmp)) {
            m.font.bitmapAtlas = bmp;
        }
        m.font.glyphW = static_cast<int>(fonts->GetNum("glyph_w", 0.0));
        m.font.glyphH = static_cast<int>(fonts->GetNum("glyph_h", 0.0));
        m.font.firstChar = static_cast<int>(fonts->GetNum("first_char", 32.0));
    }

    outManifest = std::move(m);
    return true;
}

void HdAssetPackManager::SetConfig(const config::GraphicsConfig& cfg) {
    bool packChanged = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        packChanged = (cfg.activeHdPackName != m_config.activeHdPackName) ||
                      (cfg.hdPacksDirectory != m_config.hdPacksDirectory);
        m_config = cfg;
    }
    if (packChanged && !cfg.activeHdPackName.empty()) {
        SelectPack(cfg.activeHdPackName);
    }
}

void HdAssetPackManager::SetSearchDirs(const std::vector<std::filesystem::path>& dirs) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_searchDirs = dirs;
}

void HdAssetPackManager::SetDumpDirectory(const std::filesystem::path& dir) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_dumpDir = dir;
}

std::filesystem::path HdAssetPackManager::ResolvePackAssetPathLocked(
    const std::filesystem::path& packRoot,
    const std::string& relPath) const {
    if (relPath.empty() || !IsSafeRelativePath(relPath)) return {};

    // P6 Modding VFS precedence: active mods can override any texture/font inside an HD pack!
    const auto& modMgr = aria::mods::ModManager::Get();
    if (modMgr.IsEnabled()) {
        const std::string vfsRel = "hd_packs/" + m_activePack.id + "/" + relPath;
        if (auto modOverride = modMgr.ResolveAssetPath(vfsRel)) {
            return *modOverride;
        }
        if (auto directOverride = modMgr.ResolveAssetPath(relPath)) {
            return *directOverride;
        }
    }

    const std::filesystem::path local = packRoot / relPath;
    std::error_code ec;
    if (std::filesystem::exists(local, ec) && std::filesystem::is_regular_file(local, ec)) {
        return local;
    }
    return {};
}

uint32_t HdAssetPackManager::LoadOrGetTextureLocked(const std::filesystem::path& packRoot,
                                                    const std::string& relPath) {
    const std::filesystem::path resolved = ResolvePackAssetPathLocked(packRoot, relPath);
    if (resolved.empty()) return 0;

    const std::string key = resolved.string();
    auto it = m_pathToTexId.find(key);
    if (it != m_pathToTexId.end()) {
        return it->second;
    }

    int w = 0, h = 0, ch = 0;
    unsigned char* pixels = stbi_load(key.c_str(), &w, &h, &ch, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return 0;
    }

    HdTextureRgba tex;
    tex.id = m_nextTextureId++;
    tex.key = key;
    tex.width = w;
    tex.height = h;
    tex.rgba.assign(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    stbi_image_free(pixels);

    const uint32_t id = tex.id;
    m_pathToTexId[key] = id;
    m_textures[id] = std::move(tex);
    return id;
}

void HdAssetPackManager::RebuildLookupsLocked() {
    m_spriteByHash.clear();
    m_spriteBySheetFrame.clear();
    m_spriteByEnemyId.clear();
    m_bgByAreaRoom.clear();
    m_bgByHash.clear();
    m_uiByKey.clear();
    m_uiByHash.clear();

    if (!m_hasActivePack) return;

    for (size_t i = 0; i < m_activePack.sprites.size(); ++i) {
        auto& r = m_activePack.sprites[i];
        r.textureId = LoadOrGetTextureLocked(m_activePack.rootDir, r.texture);
        if (r.textureId == 0) continue;
        if (r.hash != 0) m_spriteByHash[r.hash] = i;
        if (r.sheetAddr != 0) {
            m_spriteBySheetFrame[MakeSheetFrameKey(r.sheetAddr, r.animFrame)] = i;
        }
        if (r.enemyId >= 0) {
            m_spriteByEnemyId[r.enemyId] = i;
        }
    }

    for (size_t i = 0; i < m_activePack.backgrounds.size(); ++i) {
        auto& r = m_activePack.backgrounds[i];
        r.textureId = LoadOrGetTextureLocked(m_activePack.rootDir, r.texture);
        if (r.textureId == 0) continue;
        if (r.area >= 0) {
            m_bgByAreaRoom[MakeAreaRoomKey(r.area, r.room)] = i;
        }
        if (r.hash != 0) {
            m_bgByHash[r.hash] = i;
        }
    }

    for (size_t i = 0; i < m_activePack.ui.size(); ++i) {
        auto& r = m_activePack.ui[i];
        r.textureId = LoadOrGetTextureLocked(m_activePack.rootDir, r.texture);
        if (r.textureId == 0) continue;
        if (!r.uiKey.empty()) m_uiByKey[r.uiKey] = i;
        if (r.hash != 0) m_uiByHash[r.hash] = i;
    }

    if (!m_activePack.font.ttfPath.empty()) {
        m_activePack.font.resolvedTtfPath =
            ResolvePackAssetPathLocked(m_activePack.rootDir, m_activePack.font.ttfPath);
    } else {
        m_activePack.font.resolvedTtfPath.clear();
    }
    if (!m_activePack.font.bitmapAtlas.empty()) {
        m_activePack.font.textureId =
            LoadOrGetTextureLocked(m_activePack.rootDir, m_activePack.font.bitmapAtlas);
    }
}

size_t HdAssetPackManager::ScanAndLoad() {
    std::filesystem::path selectedDir;
    size_t count = 0;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_discoveredPackIds.clear();
        m_discoveredPackDirs.clear();

        auto scanRoot = [&](const std::filesystem::path& packsRoot) {
            std::error_code ec;
            if (!std::filesystem::exists(packsRoot, ec) || !std::filesystem::is_directory(packsRoot, ec)) {
                return;
            }
            std::vector<std::filesystem::path> subdirs;
            for (const auto& entry : std::filesystem::directory_iterator(packsRoot, ec)) {
                if (entry.is_directory(ec)) {
                    subdirs.push_back(entry.path());
                }
            }
            std::sort(subdirs.begin(), subdirs.end());
            for (const auto& dir : subdirs) {
                const auto manifestPath = dir / "pack.json";
                if (!std::filesystem::exists(manifestPath, ec)) continue;
                std::ifstream ifs(manifestPath);
                if (!ifs.is_open()) continue;
                std::stringstream ss;
                ss << ifs.rdbuf();
                HdPackManifest tmp;
                if (!ParsePackManifestJson(ss.str(), tmp, nullptr)) continue;
                if (m_discoveredPackDirs.find(tmp.id) == m_discoveredPackDirs.end()) {
                    m_discoveredPackIds.push_back(tmp.id);
                }
                m_discoveredPackDirs[tmp.id] = dir;
            }
        };

        // 1. Scan configured search directories (<base>/<hdPacksDirectory>)
        const std::filesystem::path relDir(m_config.hdPacksDirectory.empty()
                                               ? "hd_packs"
                                               : m_config.hdPacksDirectory);
        if (relDir.is_absolute()) {
            scanRoot(relDir);
        } else {
            for (const auto& base : m_searchDirs) {
                scanRoot(base / relDir);
            }
            scanRoot(relDir);
        }

        // 2. Scan active P6 mod overlays (highest-priority mod can supply/override packs)
        const auto& modMgr = aria::mods::ModManager::Get();
        if (modMgr.IsEnabled()) {
            auto activeMods = modMgr.GetActiveModsInPriorityOrder();
            // Apply lowest-to-highest so highest-priority mod wins on identical pack ID
            for (auto it = activeMods.rbegin(); it != activeMods.rend(); ++it) {
                const auto* mod = *it;
                if (!mod) continue;
                const auto modPacks = mod->rootPath / mod->manifest.assetsDir / "hd_packs";
                scanRoot(modPacks);
            }
        }

        count = m_discoveredPackIds.size();
        if (!m_config.activeHdPackName.empty()) {
            auto it = m_discoveredPackDirs.find(m_config.activeHdPackName);
            if (it != m_discoveredPackDirs.end()) {
                selectedDir = it->second;
            }
        }
        if (selectedDir.empty() && !m_discoveredPackIds.empty()) {
            selectedDir = m_discoveredPackDirs[m_discoveredPackIds.front()];
        }
    }

    if (!selectedDir.empty()) {
        LoadPackFromDirectory(selectedDir, nullptr);
    }
    return count;
}

bool HdAssetPackManager::LoadPackFromDirectory(const std::filesystem::path& packDir,
                                               std::string* errorOut) {
    const auto manifestPath = packDir / "pack.json";
    std::ifstream ifs(manifestPath);
    if (!ifs.is_open()) {
        if (errorOut) *errorOut = "Could not open " + manifestPath.string();
        return false;
    }
    std::stringstream ss;
    ss << ifs.rdbuf();

    HdPackManifest parsed;
    if (!ParsePackManifestJson(ss.str(), parsed, errorOut)) {
        return false;
    }
    parsed.rootDir = packDir;

    std::lock_guard<std::mutex> lock(m_mutex);
    m_textures.clear();
    m_pathToTexId.clear();
    m_nextTextureId = 1;
    ++m_textureGeneration;

    m_activePack = std::move(parsed);
    m_hasActivePack = true;
    if (m_discoveredPackDirs.find(m_activePack.id) == m_discoveredPackDirs.end()) {
        m_discoveredPackIds.push_back(m_activePack.id);
    }
    m_discoveredPackDirs[m_activePack.id] = packDir;
    RebuildLookupsLocked();
    return true;
}

bool HdAssetPackManager::SelectPack(const std::string& packId) {
    std::filesystem::path dir;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_discoveredPackDirs.find(packId);
        if (it == m_discoveredPackDirs.end()) return false;
        dir = it->second;
        m_config.activeHdPackName = packId;
    }
    return LoadPackFromDirectory(dir, nullptr);
}

bool HdAssetPackManager::CycleActivePack(int delta) {
    std::string nextId;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_discoveredPackIds.empty()) return false;
        size_t idx = 0;
        for (size_t i = 0; i < m_discoveredPackIds.size(); ++i) {
            if (m_hasActivePack && m_discoveredPackIds[i] == m_activePack.id) {
                idx = i;
                break;
            }
        }
        const int n = static_cast<int>(m_discoveredPackIds.size());
        const int next = ((static_cast<int>(idx) + delta) % n + n) % n;
        nextId = m_discoveredPackIds[static_cast<size_t>(next)];
    }
    return SelectPack(nextId);
}

void HdAssetPackManager::BuildFrameDrawCommands(const HdFrameInput& in,
                                                std::vector<HdDrawQuad>& outQuads,
                                                HdOamMask* outOamMask) {
    outQuads.clear();
    if (outOamMask) outOamMask->Clear();

    bool wantDump = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        wantDump = m_config.hdPackDumpLiveAssets;
        if (!m_config.enableHdPack || !m_hasActivePack) {
            m_lastBgQuads = 0;
            m_lastSpriteQuads = 0;
            m_lastUiQuads = 0;
            m_lastMaskedOam = 0;
            if (!wantDump) return;
        }
    }

    if (wantDump) {
        DumpLiveAssets(in);
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_config.enableHdPack || !m_hasActivePack) {
        return;
    }

    size_t bgCount = 0;
    size_t spriteCount = 0;
    size_t uiCount = 0;

    const float viewW = static_cast<float>(std::max(240, in.viewWidth));
    constexpr float viewH = 160.0f;
    const float marginX = static_cast<float>(in.extraLeft);
    const bool hasEwram = (in.ewram != nullptr && in.ewramSize >= Ewram::EWRAM_STRUCT_END);
    const uint8_t gameMode = hasEwram ? in.ewram[Ewram::GAME_MODE] : 0;
    const uint8_t subMode = hasEwram ? in.ewram[Ewram::SUB_MODE] : 0;
    const uint8_t areaId = hasEwram ? in.ewram[Ewram::CURRENT_AREA] : 0;
    const uint8_t roomId = hasEwram ? in.ewram[Ewram::CURRENT_ROOM] : 0;

    const auto& interp = FrameInterpolation::Get();
    const bool useInterp = interp.IsEnabled() && !interp.IsDiscontinuityFrame();
    const float interpAlpha = useInterp ? interp.ComputeAlpha() : 1.0f;

    // -------------------------------------------------------------------------
    // 1. HD Backgrounds (Area/Room semantic match or BG tileset hash match)
    // -------------------------------------------------------------------------
    if (m_config.hdPackBackgrounds && hasEwram &&
        gameMode == static_cast<uint8_t>(TopGameMode::InGame) &&
        subMode == static_cast<uint8_t>(InGameSubMode::Playing)) {
        const HdBackgroundRule* bgRule = nullptr;
        auto itExact = m_bgByAreaRoom.find(MakeAreaRoomKey(areaId, roomId));
        if (itExact != m_bgByAreaRoom.end()) {
            bgRule = &m_activePack.backgrounds[itExact->second];
        } else {
            auto itArea = m_bgByAreaRoom.find(MakeAreaRoomKey(areaId, -1));
            if (itArea != m_bgByAreaRoom.end()) {
                bgRule = &m_activePack.backgrounds[itArea->second];
            }
        }
        if (!bgRule && !m_bgByHash.empty() && in.vram && in.vramSize >= 0x4000) {
            const uint64_t bgBlockHash = HashBytesFnv1a64(in.vram, 0x2000);
            auto itH = m_bgByHash.find(bgBlockHash);
            if (itH != m_bgByHash.end()) {
                bgRule = &m_activePack.backgrounds[itH->second];
            }
        }

        if (bgRule && bgRule->textureId != 0) {
            auto texIt = m_textures.find(bgRule->textureId);
            if (texIt != m_textures.end() && texIt->second.width > 0 && texIt->second.height > 0) {
                const auto& tex = texIt->second;
                const uint32_t bgInfoOff = Ewram::BG_INFO_BASE +
                    static_cast<uint32_t>(bgRule->layer) * static_cast<uint32_t>(Ewram::BG_LAYER_SIZE);
                float camX = 0.0f, camY = 0.0f;
                if (bgInfoOff + 0x0C <= in.ewramSize) {
                    camX = static_cast<float>(ReadS32(in.ewram + bgInfoOff + 0x04)) / 65536.0f;
                    camY = static_cast<float>(ReadS32(in.ewram + bgInfoOff + 0x08)) / 65536.0f;
                }
                if (useInterp) {
                    const Vec2f delta = interp.GetCameraSubframeDelta(static_cast<size_t>(bgRule->layer), interpAlpha);
                    camX += delta.x;
                    camY += delta.y;
                }

                float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
                if (bgRule->atlasW > 0 && bgRule->atlasH > 0) {
                    u0 = static_cast<float>(bgRule->atlasX) / static_cast<float>(tex.width);
                    v0 = static_cast<float>(bgRule->atlasY) / static_cast<float>(tex.height);
                    u1 = static_cast<float>(bgRule->atlasX + bgRule->atlasW) / static_cast<float>(tex.width);
                    v1 = static_cast<float>(bgRule->atlasY + bgRule->atlasH) / static_cast<float>(tex.height);
                }
                // Apply subtle parallax UV shift inside full-frame backdrop
                const float spanU = u1 - u0;
                const float spanV = v1 - v0;
                const float shiftU = std::fmod(camX * bgRule->parallaxX / 1024.0f, 1.0f) * 0.25f * spanU;
                const float shiftV = std::fmod(camY * bgRule->parallaxY / 1024.0f, 1.0f) * 0.25f * spanV;

                HdDrawQuad q;
                q.textureId = bgRule->textureId;
                q.category = HdAssetCategory::Background;
                q.sortOrder = -1000 + bgRule->layer;
                q.x[0] = 0.0f;  q.y[0] = 0.0f;
                q.x[1] = viewW; q.y[1] = 0.0f;
                q.x[2] = viewW; q.y[2] = viewH;
                q.x[3] = 0.0f;  q.y[3] = viewH;
                q.u[0] = std::clamp(u0 + shiftU, 0.0f, 1.0f); q.v[0] = std::clamp(v0 + shiftV, 0.0f, 1.0f);
                q.u[1] = std::clamp(u1 + shiftU, 0.0f, 1.0f); q.v[1] = q.v[0];
                q.u[2] = q.u[1];                              q.v[2] = std::clamp(v1 + shiftV, 0.0f, 1.0f);
                q.u[3] = q.u[0];                              q.v[3] = q.v[2];
                q.opacity = std::clamp(bgRule->opacity, 0.0f, 1.0f);
                outQuads.push_back(q);
                ++bgCount;
            }
        }
    }

    // -------------------------------------------------------------------------
    // 2. Decomp-Semantic Entity Sprites (SpriteSheet* + animFrame / enemyId)
    //    Preserves exact SpriteFrame::originX/originY pivot & gObjAffine transform!
    // -------------------------------------------------------------------------
    struct MaskedEntityRegion {
        float minX = 0.0f;
        float minY = 0.0f;
        float maxX = 0.0f;
        float maxY = 0.0f;
        std::vector<uint16_t> partTiles;
        uint16_t fallbackFirstTile = 0xFFFFu;
        uint16_t fallbackEndTile = 0u;
    };
    std::vector<MaskedEntityRegion> semanticMaskRegions;

    const int shakeX = hasEwram ? static_cast<int>(static_cast<int8_t>(in.ewram[Ewram::SCREEN_SHAKE_OFS_X])) : 0;
    const int shakeY = hasEwram ? static_cast<int>(static_cast<int8_t>(in.ewram[Ewram::SCREEN_SHAKE_OFS_Y])) : 0;

    if (m_config.hdPackSprites && hasEwram &&
        (!m_spriteBySheetFrame.empty() || !m_spriteByEnemyId.empty())) {
        for (size_t slot = 0; slot < EntitySlots::RESERVED_FIRST; ++slot) {
            const uint32_t entOff = Ewram::ENTITY_ARRAY +
                static_cast<uint32_t>(slot * Ewram::ENTITY_SIZE);
            if (entOff + Ewram::ENTITY_SIZE > in.ewramSize) break;
            const uint8_t* ent = in.ewram + entOff;

            const uint32_t updateFunc = ReadU32(ent + EntityOffsets::UPDATE_FUNC);
            if (updateFunc == 0) continue;
            const uint8_t flags0 = ent[EntityOffsets::RENDER_FLAGS_0];
            const uint8_t flags1 = ent[EntityOffsets::RENDER_FLAGS_1];
            const bool hidden = (flags0 & 0x20u) != 0;
            const bool deleteReq = (flags1 & 0x08u) != 0;
            if (hidden || deleteReq) continue;

            const uint8_t spriteSlot = ent[EntityOffsets::SPRITE_SLOT];
            const uint8_t animFrame = ent[EntityOffsets::ANIM_FRAME];
            const uint8_t animMode = ent[EntityOffsets::ANIM_MODE];
            const uint8_t enemyId = ent[EntityOffsets::ENEMY_ID];
            uint32_t sheetAddr = 0;
            int32_t tileSlot = -1;
            if (spriteSlot < Ewram::SPRITE_SLOT_COUNT) {
                const uint32_t ssOff = Ewram::SPRITE_SLOTS +
                    static_cast<uint32_t>(spriteSlot * Ewram::SPRITE_SLOT_SIZE);
                if (ssOff + Ewram::SPRITE_SLOT_SIZE <= in.ewramSize) {
                    tileSlot = ReadS32(in.ewram + ssOff + Ewram::SPRITE_SLOT_TILE);
                    sheetAddr = ReadU32(in.ewram + ssOff + Ewram::SPRITE_SLOT_SHEET);
                }
            }

            const HdSpriteRule* rule = nullptr;
            if (sheetAddr != 0) {
                auto itExact = m_spriteBySheetFrame.find(MakeSheetFrameKey(sheetAddr, animFrame));
                if (itExact != m_spriteBySheetFrame.end()) {
                    rule = &m_activePack.sprites[itExact->second];
                } else {
                    auto itWild = m_spriteBySheetFrame.find(MakeSheetFrameKey(sheetAddr, -1));
                    if (itWild != m_spriteBySheetFrame.end()) {
                        rule = &m_activePack.sprites[itWild->second];
                    }
                }
            }
            if (!rule && slot >= EntitySlots::OBJECT_FIRST && slot <= EntitySlots::OBJECT_LAST) {
                auto itE = m_spriteByEnemyId.find(static_cast<int32_t>(enemyId));
                if (itE != m_spriteByEnemyId.end()) {
                    rule = &m_activePack.sprites[itE->second];
                }
            }
            if (!rule || rule->textureId == 0) continue;

            auto texIt = m_textures.find(rule->textureId);
            if (texIt == m_textures.end()) continue;

            const float rawPosX = static_cast<float>(ReadS32(ent + EntityOffsets::POS_X)) / 65536.0f;
            const float rawPosY = static_cast<float>(ReadS32(ent + EntityOffsets::POS_Y)) / 65536.0f;
            float posX = rawPosX;
            float posY = rawPosY;
            if (useInterp) {
                Vec2f interpPos;
                if (interp.GetInterpolatedEntityPos(slot, interpAlpha, interpPos)) {
                    posX = interpPos.x;
                    posY = interpPos.y;
                }
            }
            // Shift into extended widescreen logical coordinates
            posX += marginX;

            const bool flipX = (flags0 & 0x40u) != 0;
            const bool flipY = (flags0 & 0x80u) != 0;
            const bool isAffine = (flags1 & 0x10u) != 0;
            const uint8_t affineIdx = flags0 & 0x1Fu;

            float originX = 0.0f, originY = 0.0f;
            float minX = -16.0f, minY = -16.0f, maxX = 16.0f, maxY = 16.0f;
            if (sheetAddr != 0 && in.rom && in.romSize > 0) {
                ReadSpriteFrameMetrics(in.rom, in.romSize, sheetAddr, animFrame,
                                       originX, originY, minX, minY, maxX, maxY);
            }
            const float baseW = std::max(8.0f, maxX - minX);
            const float baseH = std::max(8.0f, maxY - minY);

            float rotRad = 0.0f;
            float affScaleX = 1.0f;
            float affScaleY = 1.0f;
            if (isAffine && in.iwram &&
                Iwram::OBJ_AFFINE + (static_cast<size_t>(affineIdx) + 1) * Iwram::OBJ_AFFINE_SIZE <= in.iwramSize) {
                const uint8_t* aff = in.iwram + Iwram::OBJ_AFFINE +
                    static_cast<size_t>(affineIdx) * Iwram::OBJ_AFFINE_SIZE;
                const int32_t angleRaw = ReadS32(aff + 0x00);  // 0x10000 = full turn
                const int32_t sxRaw = ReadS32(aff + 0x04);     // 16.16 scale
                const int32_t syRaw = ReadS32(aff + 0x08);
                rotRad = (static_cast<float>(angleRaw) / 65536.0f) * (2.0f * kPi);
                if (sxRaw > 0) affScaleX = static_cast<float>(sxRaw) / 65536.0f;
                if (syRaw > 0) affScaleY = static_cast<float>(syRaw) / 65536.0f;
            }

            HdDrawQuad q;
            q.textureId = rule->textureId;
            q.category = HdAssetCategory::Sprite;
            q.sortOrder = 100 + (32 - static_cast<int>(ent[EntityOffsets::SPRITE_LAYER]));
            ComputeAlignedQuad(*rule, texIt->second.width, texIt->second.height,
                               posX, posY, originX, originY, baseW, baseH,
                               flipX, flipY, rotRad, affScaleX, affScaleY, q);
            outQuads.push_back(q);
            ++spriteCount;

            if (outOamMask && m_config.hdPackMaskNativeOam) {
                MaskedEntityRegion reg;
                const float screenX = rawPosX - static_cast<float>(ent[EntityOffsets::SPRITE_LAYER] > 0 ? shakeX : 0);
                const float screenY = rawPosY - static_cast<float>(ent[EntityOffsets::SPRITE_LAYER] > 0 ? shakeY : 0);
                // Expand bounds symmetrically for flips/affine rotation so every sub-OAM fits inside
                const float radiusX = std::max(std::fabs(minX), std::fabs(maxX)) * std::max(1.0f, affScaleX) + 12.0f;
                const float radiusY = std::max(std::fabs(minY), std::fabs(maxY)) * std::max(1.0f, affScaleY) + 12.0f;
                reg.minX = screenX - radiusX;
                reg.maxX = screenX + radiusX;
                reg.minY = screenY - radiusY;
                reg.maxY = screenY + radiusY;
                CollectEntityOamTileNumbers(in.ewram, in.ewramSize, in.rom, in.romSize,
                                            tileSlot, animMode, sheetAddr, animFrame,
                                            reg.partTiles, reg.fallbackFirstTile, reg.fallbackEndTile);
                semanticMaskRegions.push_back(std::move(reg));
            }
        }
    }

    // -------------------------------------------------------------------------
    // 3. Universal Hardware OAM Hash Matching + Semantic Entity OAM Masking
    // -------------------------------------------------------------------------
    const bool wantHashMatch =
        (m_config.hdPackSprites && !m_spriteByHash.empty()) ||
        (m_config.hdPackUi && !m_uiByHash.empty());
    const bool wantSemanticMask = (outOamMask != nullptr && m_config.hdPackMaskNativeOam &&
                                   !semanticMaskRegions.empty());

    if ((wantHashMatch || wantSemanticMask) && in.oam && in.oamSize >= 1024) {
        const bool oneDim = (in.dispCnt & 0x0040u) != 0;
        const bool hasVram = (in.vram != nullptr && in.vramSize >= 0x18000);
        for (int o = 0; o < 128; ++o) {
            const uint8_t* entry = in.oam + o * 8;
            const uint16_t attr0 = ReadU16(entry + 0);
            const uint16_t attr1 = ReadU16(entry + 2);
            const uint16_t attr2 = ReadU16(entry + 4);
            const uint32_t objMode = (attr0 >> 8) & 3u;
            if (objMode == 2u) continue; // Disabled OAM entry

            int objW = 8, objH = 8;
            DecodeOamDimensions(attr0, attr1, objW, objH);
            int ox = static_cast<int>(attr1 & 0x1FFu);
            if (ox >= 256) ox -= 512;
            int oy = static_cast<int>(attr0 & 0xFFu);
            if (oy >= 160) oy -= 256;

            // Check semantic entity OAM ownership first (masks all sub-OAM pieces of replaced entities)
            if (wantSemanticMask) {
                const uint16_t tileNum = static_cast<uint16_t>(attr2 & 0x3FFu);
                const float ocx = static_cast<float>(ox) + static_cast<float>(objW) * 0.5f;
                const float ocy = static_cast<float>(oy) + static_cast<float>(objH) * 0.5f;
                for (const auto& reg : semanticMaskRegions) {
                    if (ocx < reg.minX || ocx > reg.maxX || ocy < reg.minY || ocy > reg.maxY) {
                        continue;
                    }
                    bool tileMatches = false;
                    if (!reg.partTiles.empty()) {
                        tileMatches = std::find(reg.partTiles.begin(), reg.partTiles.end(), tileNum) != reg.partTiles.end();
                    } else if (reg.fallbackFirstTile != 0xFFFFu) {
                        tileMatches = (tileNum >= reg.fallbackFirstTile && tileNum < reg.fallbackEndTile);
                    } else {
                        tileMatches = true;
                    }
                    if (tileMatches) {
                        outOamMask->Set(o);
                        break;
                    }
                }
            }

            if (!wantHashMatch || !hasVram) continue;

            const uint64_t h = HashOamSprite(in.vram, in.vramSize, attr0, attr1, attr2, oneDim);
            if (h == 0) continue;

            const bool isAffine = (objMode == 1u || objMode == 3u);
            const bool flipX = !isAffine && ((attr1 >> 12) & 1u) != 0;
            const bool flipY = !isAffine && ((attr1 >> 13) & 1u) != 0;
            const int priority = static_cast<int>((attr2 >> 10) & 3u);

            if (m_config.hdPackSprites) {
                auto itS = m_spriteByHash.find(h);
                if (itS != m_spriteByHash.end()) {
                    const auto& rule = m_activePack.sprites[itS->second];
                    auto texIt = m_textures.find(rule.textureId);
                    if (texIt != m_textures.end()) {
                        HdDrawQuad q;
                        q.textureId = rule.textureId;
                        q.category = HdAssetCategory::Sprite;
                        q.sortOrder = 200 + (3 - priority) * 128 + (128 - o);
                        const float cx = static_cast<float>(ox) + marginX + static_cast<float>(objW) * rule.pivotX;
                        const float cy = static_cast<float>(oy) + static_cast<float>(objH) * rule.pivotY;
                        ComputeAlignedQuad(rule, texIt->second.width, texIt->second.height,
                                           cx, cy, 0.0f, 0.0f,
                                           static_cast<float>(objW), static_cast<float>(objH),
                                           flipX, flipY, 0.0f, 1.0f, 1.0f, q);
                        outQuads.push_back(q);
                        ++spriteCount;
                        if (outOamMask && m_config.hdPackMaskNativeOam) {
                            outOamMask->Set(o);
                        }
                        continue;
                    }
                }
            }

            if (m_config.hdPackUi) {
                auto itU = m_uiByHash.find(h);
                if (itU != m_uiByHash.end()) {
                    const auto& rule = m_activePack.ui[itU->second];
                    auto texIt = m_textures.find(rule.textureId);
                    if (texIt != m_textures.end()) {
                        HdSpriteRule adapter;
                        adapter.atlasX = rule.atlasX;
                        adapter.atlasY = rule.atlasY;
                        adapter.atlasW = rule.atlasW;
                        adapter.atlasH = rule.atlasH;
                        adapter.gbaW = rule.gbaW;
                        adapter.gbaH = rule.gbaH;
                        adapter.preserveGamePivot = false;
                        adapter.pivotX = rule.pivotX;
                        adapter.pivotY = rule.pivotY;
                        adapter.opacity = rule.opacity;

                        HdDrawQuad q;
                        q.textureId = rule.textureId;
                        q.category = HdAssetCategory::Ui;
                        q.sortOrder = 1000 + (128 - o);
                        ComputeAlignedQuad(adapter, texIt->second.width, texIt->second.height,
                                           static_cast<float>(ox) + marginX, static_cast<float>(oy),
                                           0.0f, 0.0f,
                                           static_cast<float>(objW), static_cast<float>(objH),
                                           flipX, flipY, 0.0f, 1.0f, 1.0f, q);
                        outQuads.push_back(q);
                        ++uiCount;
                        if (outOamMask && m_config.hdPackMaskNativeOam) {
                            outOamMask->Set(o);
                        }
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // 4. Semantic UI & Portrait Replacements (portrait_<id>, hud_bar, title_logo)
    // -------------------------------------------------------------------------
    bool portraitReplaced = false;
    if (m_config.hdPackUi && !m_uiByKey.empty() && hasEwram) {
        auto emitSemanticUi = [&](const std::string& key, int sortOrder) -> bool {
            auto it = m_uiByKey.find(key);
            if (it == m_uiByKey.end()) return false;
            const auto& rule = m_activePack.ui[it->second];
            auto texIt = m_textures.find(rule.textureId);
            if (texIt == m_textures.end()) return false;

            HdSpriteRule adapter;
            adapter.atlasX = rule.atlasX;
            adapter.atlasY = rule.atlasY;
            adapter.atlasW = rule.atlasW;
            adapter.atlasH = rule.atlasH;
            adapter.gbaW = (rule.gbaW > 0.0f) ? rule.gbaW : 48.0f;
            adapter.gbaH = (rule.gbaH > 0.0f) ? rule.gbaH : 48.0f;
            adapter.preserveGamePivot = false;
            adapter.pivotX = rule.pivotX;
            adapter.pivotY = rule.pivotY;
            adapter.opacity = rule.opacity;

            HdDrawQuad q;
            q.textureId = rule.textureId;
            q.category = HdAssetCategory::Ui;
            q.sortOrder = sortOrder;
            ComputeAlignedQuad(adapter, texIt->second.width, texIt->second.height,
                               rule.gbaX + marginX, rule.gbaY, 0.0f, 0.0f,
                               adapter.gbaW, adapter.gbaH, false, false, 0.0f, 1.0f, 1.0f, q);
            outQuads.push_back(q);
            ++uiCount;
            return true;
        };

        if (gameMode == static_cast<uint8_t>(TopGameMode::TitleScreen)) {
            emitSemanticUi("title_logo", 1100);
        } else if (gameMode == static_cast<uint8_t>(TopGameMode::InGame)) {
            const uint32_t stateFlags = ReadU32(in.ewram + Ewram::STATE_FLAGS);
            if (subMode == static_cast<uint8_t>(InGameSubMode::Playing) &&
                (stateFlags & StateFlags::HUD_HIDDEN) == 0) {
                emitSemanticUi("hud_bar", 1050);
            }
            const uint8_t textPause = in.ewram[Ewram::TEXT_WINDOW_PAUSE];
            const uint8_t textOpen = in.ewram[Ewram::TEXT_WINDOW_OPENING];
            if (textPause != 255u && textOpen > 0u) {
                emitSemanticUi("dialogue_frame", 1120);
                const uint8_t portraitId = in.ewram[Ewram::TEXT_WINDOW_PORTRAIT];
                portraitReplaced = emitSemanticUi("portrait_" + std::to_string(static_cast<int>(portraitId)), 1130);
            }
        }
    }

    // If a semantic dialogue portrait was replaced, suppress native portrait OAM sprites
    // inside the verified GBA portrait box (x = 4..48, y = 88..160).
    if (portraitReplaced && outOamMask && m_config.hdPackMaskNativeOam && in.oam && in.oamSize >= 1024) {
        for (int o = 0; o < 128; ++o) {
            const uint8_t* entry = in.oam + o * 8;
            const uint16_t attr0 = ReadU16(entry + 0);
            const uint16_t attr1 = ReadU16(entry + 2);
            if (((attr0 >> 8) & 3u) == 2u) continue;
            int objW = 8, objH = 8;
            DecodeOamDimensions(attr0, attr1, objW, objH);
            int ox = static_cast<int>(attr1 & 0x1FFu);
            if (ox >= 256) ox -= 512;
            int oy = static_cast<int>(attr0 & 0xFFu);
            if (oy >= 160) oy -= 256;
            const int cx = ox + objW / 2;
            const int cy = oy + objH / 2;
            if (cx >= 4 && cx <= 48 && cy >= 88 && cy <= 160) {
                outOamMask->Set(o);
            }
        }
    }

    std::stable_sort(outQuads.begin(), outQuads.end(),
                     [](const HdDrawQuad& a, const HdDrawQuad& b) {
                         return a.sortOrder < b.sortOrder;
                     });

    m_lastBgQuads = bgCount;
    m_lastSpriteQuads = spriteCount;
    m_lastUiQuads = uiCount;
    m_lastMaskedOam = outOamMask ? outOamMask->Count() : 0;
    m_totalQuadsRendered += outQuads.size();
    m_totalOamMasked += m_lastMaskedOam;
}

size_t HdAssetPackManager::ApplyOamMaskToShadowBuffer(uint8_t* oam1024, size_t oamSize,
                                                      const HdOamMask& mask) {
    if (!oam1024 || oamSize < 1024 || !mask.Any()) return 0;
    size_t masked = 0;
    for (int o = 0; o < 128; ++o) {
        if (!mask.Test(o)) continue;
        uint8_t* entry = oam1024 + static_cast<size_t>(o) * 8u;
        uint16_t attr0 = ReadU16(entry + 0);
        // Set GBA hardware affineMode = 2 (bits 8..9 = 0b10 -> OBJ hidden/disabled).
        // Leaves attr3 (+0x06, affineParam PA/PB/PC/PD) completely intact!
        if (((attr0 >> 8) & 3u) != 2u) {
            attr0 = static_cast<uint16_t>((attr0 & ~0x0300u) | 0x0200u);
            std::memcpy(entry + 0, &attr0, sizeof(attr0));
            ++masked;
        }
    }
    return masked;
}

size_t HdAssetPackManager::DumpLiveAssets(const HdFrameInput& in) {
    if (!in.oam || in.oamSize < 1024 || !in.vram || in.vramSize < 0x18000 ||
        !in.pal || in.palSize < 1024) {
        return 0;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    std::error_code ec;
    const auto spriteOutDir = m_dumpDir / "sprites";
    std::filesystem::create_directories(spriteOutDir, ec);

    const bool oneDim = (in.dispCnt & 0x0040u) != 0;
    size_t newlyDumped = 0;

    for (int o = 0; o < 128; ++o) {
        const uint8_t* entry = in.oam + o * 8;
        const uint16_t attr0 = ReadU16(entry + 0);
        const uint16_t attr1 = ReadU16(entry + 2);
        const uint16_t attr2 = ReadU16(entry + 4);
        if (((attr0 >> 8) & 3u) == 2u) continue; // Disabled

        const uint64_t h = HashOamSprite(in.vram, in.vramSize, attr0, attr1, attr2, oneDim);
        if (h == 0 || m_dumpedHashes.count(h) != 0) continue;

        int w = 8, hPx = 8;
        DecodeOamDimensions(attr0, attr1, w, hPx);
        const int tilesX = w / 8;
        const int tilesY = hPx / 8;
        const bool is8bpp = ((attr0 >> 13) & 1u) != 0;
        const uint32_t baseTile = attr2 & 0x3FFu;
        const uint32_t palBank = (attr2 >> 12) & 0x0Fu;
        const uint32_t tileStep = is8bpp ? 2u : 1u;

        std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(hPx) * 4u, 0);
        for (int ty = 0; ty < tilesY; ++ty) {
            for (int tx = 0; tx < tilesX; ++tx) {
                uint32_t tileIdx = oneDim
                    ? ((baseTile + static_cast<uint32_t>(ty * tilesX + tx) * tileStep) & 0x3FFu)
                    : (((baseTile & ~31u) + static_cast<uint32_t>(ty) * 32u +
                        ((baseTile + static_cast<uint32_t>(tx) * tileStep) & 31u)) & 0x3FFu);
                const size_t tileOff = 0x10000u + static_cast<size_t>(tileIdx) * 32u;
                for (int py = 0; py < 8; ++py) {
                    for (int px = 0; px < 8; ++px) {
                        uint8_t colorIdx = 0;
                        if (is8bpp) {
                            const size_t pOff = tileOff + static_cast<size_t>(py * 8 + px);
                            if (pOff < in.vramSize) colorIdx = in.vram[pOff];
                        } else {
                            const size_t pOff = tileOff + static_cast<size_t>(py * 4 + (px >> 1));
                            if (pOff < in.vramSize) {
                                const uint8_t b = in.vram[pOff];
                                colorIdx = (px & 1) ? ((b >> 4) & 0x0Fu) : (b & 0x0Fu);
                            }
                        }
                        uint8_t pxRgba[4] = {0, 0, 0, 0};
                        if (colorIdx != 0) {
                            const size_t palOff = 0x200u + (is8bpp
                                ? static_cast<size_t>(colorIdx) * 2u
                                : static_cast<size_t>(palBank * 16u + colorIdx) * 2u);
                            if (palOff + 2 <= in.palSize) {
                                DecodeBgr555(ReadU16(in.pal + palOff), false, pxRgba);
                            }
                        }
                        const size_t dst = (static_cast<size_t>(ty * 8 + py) * static_cast<size_t>(w) +
                                            static_cast<size_t>(tx * 8 + px)) * 4u;
                        std::memcpy(rgba.data() + dst, pxRgba, 4);
                    }
                }
            }
        }

        char hexBuf[32];
        std::snprintf(hexBuf, sizeof(hexBuf), "%016llx", static_cast<unsigned long long>(h));
        const auto pngPath = spriteOutDir / (std::string("oam_") + hexBuf + ".png");
        if (stbi_write_png(pngPath.string().c_str(), w, hPx, 4, rgba.data(), w * 4) != 0) {
            m_dumpedHashes.insert(h);
            char entryBuf[256];
            std::snprintf(entryBuf, sizeof(entryBuf),
                          "    {\"hash\": \"%s\", \"w\": %d, \"h\": %d, \"texture\": \"sprites/oam_%s.png\"}",
                          hexBuf, w, hPx, hexBuf);
            m_dumpedJsonEntries.emplace_back(entryBuf);
            ++newlyDumped;
        }
    }

    if (newlyDumped > 0) {
        std::ofstream ofs(m_dumpDir / "discovered_hashes.json");
        if (ofs.is_open()) {
            ofs << "{\n  \"version\": 1,\n  \"sprites\": [\n";
            for (size_t i = 0; i < m_dumpedJsonEntries.size(); ++i) {
                ofs << m_dumpedJsonEntries[i];
                if (i + 1 < m_dumpedJsonEntries.size()) ofs << ",";
                ofs << "\n";
            }
            ofs << "  ]\n}\n";
        }
    }
    return newlyDumped;
}

bool HdAssetPackManager::GetTextureData(uint32_t textureId, HdTextureRgba& outTex) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_textures.find(textureId);
    if (it == m_textures.end()) return false;
    outTex = it->second;
    return true;
}

uint64_t HdAssetPackManager::GetTextureGeneration() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_textureGeneration;
}

bool HdAssetPackManager::GetActiveCustomFont(std::filesystem::path& outTtfPath,
                                             float& outSizePx,
                                             float& outGlyphScale) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_config.enableHdPack || !m_config.hdPackFonts || !m_hasActivePack) return false;
    if (m_activePack.font.resolvedTtfPath.empty()) return false;
    outTtfPath = m_activePack.font.resolvedTtfPath;
    outSizePx = m_activePack.font.sizePx;
    outGlyphScale = m_activePack.font.glyphScale;
    return true;
}

bool HdAssetPackManager::GetActiveBitmapFont(uint32_t& outTextureId, int& outGlyphW, int& outGlyphH,
                                             int& outFirstChar, float& outGlyphScale) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_config.enableHdPack || !m_config.hdPackFonts || !m_hasActivePack) return false;
    if (m_activePack.font.textureId == 0 || m_activePack.font.glyphW <= 0 || m_activePack.font.glyphH <= 0) {
        return false;
    }
    outTextureId = m_activePack.font.textureId;
    outGlyphW = m_activePack.font.glyphW;
    outGlyphH = m_activePack.font.glyphH;
    outFirstChar = m_activePack.font.firstChar;
    outGlyphScale = m_activePack.font.glyphScale;
    return true;
}

HdPackSummary HdAssetPackManager::GetSummary() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    HdPackSummary s;
    s.enabled = m_config.enableHdPack;
    s.maskNativeOam = m_config.hdPackMaskNativeOam;
    s.availablePacks = m_discoveredPackIds;
    if (m_hasActivePack) {
        s.activePackId = m_activePack.id;
        s.activePackName = m_activePack.name;
        s.activePackVersion = m_activePack.version;
        s.activePackAuthor = m_activePack.author;
        s.spriteRuleCount = m_activePack.sprites.size();
        s.backgroundRuleCount = m_activePack.backgrounds.size();
        s.uiRuleCount = m_activePack.ui.size();
        s.hasCustomFont = !m_activePack.font.resolvedTtfPath.empty();
        s.hasBitmapFont = (m_activePack.font.textureId != 0 &&
                           m_activePack.font.glyphW > 0 &&
                           m_activePack.font.glyphH > 0);
        s.resolvedFontPath = m_activePack.font.resolvedTtfPath.string();
    }
    s.loadedTextureCount = m_textures.size();
    s.textureGeneration = m_textureGeneration;
    s.lastFrameBgQuads = m_lastBgQuads;
    s.lastFrameSpriteQuads = m_lastSpriteQuads;
    s.lastFrameUiQuads = m_lastUiQuads;
    s.lastFrameMaskedOam = m_lastMaskedOam;
    s.totalQuadsRendered = m_totalQuadsRendered;
    s.totalOamMasked = m_totalOamMasked;
    s.dumpedAssetCount = m_dumpedHashes.size();
    s.dumpLiveAssets = m_config.hdPackDumpLiveAssets;
    return s;
}

void HdAssetPackManager::Reset() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config::GraphicsConfig{};
    m_searchDirs.clear();
    m_dumpDir = "hd_dumps";
    m_discoveredPackIds.clear();
    m_discoveredPackDirs.clear();
    m_hasActivePack = false;
    m_activePack = HdPackManifest{};
    m_spriteByHash.clear();
    m_spriteBySheetFrame.clear();
    m_spriteByEnemyId.clear();
    m_bgByAreaRoom.clear();
    m_bgByHash.clear();
    m_uiByKey.clear();
    m_uiByHash.clear();
    m_pathToTexId.clear();
    m_textures.clear();
    m_nextTextureId = 1;
    ++m_textureGeneration;
    m_dumpedHashes.clear();
    m_dumpedJsonEntries.clear();
    m_lastBgQuads = 0;
    m_lastSpriteQuads = 0;
    m_lastUiQuads = 0;
    m_lastMaskedOam = 0;
    m_totalQuadsRendered = 0;
    m_totalOamMasked = 0;
}

} // namespace aria::graphics
