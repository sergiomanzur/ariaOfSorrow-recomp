#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "config/config_system.hpp"
#include "graphics/hd_asset_pack.hpp"
#include "mods/mod_manager.hpp"
#include "symbols/cvaos_symbols.hpp"

namespace fs = std::filesystem;

namespace {

// Write a minimal valid uncompressed 32-bit RGBA TGA image (decoded by stb_image).
void WriteSolidTga(const fs::path& path, int w, int h,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    fs::create_directories(path.parent_path());
    std::vector<uint8_t> buf(18u + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
    buf[2] = 2; // Uncompressed true-color
    buf[12] = static_cast<uint8_t>(w & 0xFF);
    buf[13] = static_cast<uint8_t>((w >> 8) & 0xFF);
    buf[14] = static_cast<uint8_t>(h & 0xFF);
    buf[15] = static_cast<uint8_t>((h >> 8) & 0xFF);
    buf[16] = 32;   // 32 bpp
    buf[17] = 0x28; // Top-left origin + 8-bit alpha
    for (int i = 0; i < w * h; ++i) {
        buf[18 + i * 4 + 0] = b;
        buf[18 + i * 4 + 1] = g;
        buf[18 + i * 4 + 2] = r;
        buf[18 + i * 4 + 3] = a;
    }
    std::ofstream ofs(path, std::ios::binary);
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    assert(static_cast<bool>(ofs));
}

bool Near(float a, float b, float eps = 0.05f) {
    return std::fabs(a - b) <= eps;
}

} // namespace

int main() {
    using namespace aria::graphics;
    using namespace aria::symbols::cvaos_us;

    std::cout << "Running HdAssetPackTest (P7 Modular HD Asset Replacement Pipeline)...\n";

    const fs::path workRoot = fs::temp_directory_path() / "aria_p7_hd_pack_test";
    std::error_code ec;
    fs::remove_all(workRoot, ec);
    fs::create_directories(workRoot, ec);

    // =========================================================================
    // 1. Deterministic FNV-1a 64-bit Tile & OAM Sprite Hashing
    // =========================================================================
    {
        const uint8_t sample[] = {'A', 'r', 'i', 'a', 'R', 'e', 'c', 'o', 'm', 'p'};
        const uint64_t h1 = HdAssetPackManager::HashBytesFnv1a64(sample, sizeof(sample));
        const uint64_t h2 = HdAssetPackManager::HashBytesFnv1a64(sample, sizeof(sample));
        assert(h1 != 0 && h1 == h2);

        // Same 16x16 4bpp sprite placed at two DIFFERENT OBJ VRAM tile slots (4 vs 42)
        // must produce the EXACT same deterministic OAM hash!
        std::vector<uint8_t> vram(aria::symbols::VRAM_SIZE, 0);
        uint8_t spriteTiles[4 * 32];
        for (size_t i = 0; i < sizeof(spriteTiles); ++i) {
            spriteTiles[i] = static_cast<uint8_t>((i * 19u + 7u) & 0xFFu);
        }
        std::memcpy(vram.data() + 0x10000 + 4 * 32, spriteTiles, sizeof(spriteTiles));
        std::memcpy(vram.data() + 0x10000 + 42 * 32, spriteTiles, sizeof(spriteTiles));

        const uint16_t attr0_sq16 = 0x0000u;         // Shape 0 (Square), 4bpp
        const uint16_t attr1_sq16 = (1u << 14);      // Size 1 -> 16x16
        const uint16_t attr2_slot4 = 4u;
        const uint16_t attr2_slot42 = 42u;

        int w = 0, h = 0;
        HdAssetPackManager::DecodeOamDimensions(attr0_sq16, attr1_sq16, w, h);
        assert(w == 16 && h == 16);

        const uint64_t oamH1 = HdAssetPackManager::HashOamSprite(vram.data(), vram.size(),
                                                                 attr0_sq16, attr1_sq16, attr2_slot4, true);
        const uint64_t oamH2 = HdAssetPackManager::HashOamSprite(vram.data(), vram.size(),
                                                                 attr0_sq16, attr1_sq16, attr2_slot42, true);
        assert(oamH1 != 0 && oamH1 == oamH2);

        // Different dimensions (32x8 horizontal) with same raw tile bytes must NOT collide
        const uint16_t attr0_horiz = (1u << 14);
        const uint16_t attr1_32x8 = (1u << 14);
        const uint64_t oamH3 = HdAssetPackManager::HashOamSprite(vram.data(), vram.size(),
                                                                 attr0_horiz, attr1_32x8, attr2_slot4, true);
        assert(oamH3 != 0 && oamH3 != oamH1);
    }

    // =========================================================================
    // 2. Live Asset Dumper (PNG export + discovered_hashes.json + dedup)
    // =========================================================================
    uint64_t dumpedOamHash = 0;
    {
        auto& mgr = HdAssetPackManager::Get();
        mgr.Reset();
        const fs::path dumpDir = workRoot / "hd_dumps";
        mgr.SetDumpDirectory(dumpDir);

        std::vector<uint8_t> vram(aria::symbols::VRAM_SIZE, 0);
        std::vector<uint8_t> oam(aria::symbols::OAM_SIZE, 0);
        std::vector<uint8_t> pal(aria::symbols::PAL_SIZE, 0);
        // Disable all 128 OAM entries first (objMode = 2 -> bits 8..9 = 2)
        for (int i = 0; i < 128; ++i) {
            uint16_t a0 = 0x0200u;
            std::memcpy(oam.data() + i * 8, &a0, 2);
        }
        // Populate active OAM entry 0: 16x16 at (40, 60), tile 10, palette 1
        const uint16_t a0 = 60u;
        const uint16_t a1 = static_cast<uint16_t>((1u << 14) | 40u);
        const uint16_t a2 = static_cast<uint16_t>((1u << 12) | 10u);
        std::memcpy(oam.data() + 0, &a0, 2);
        std::memcpy(oam.data() + 2, &a1, 2);
        std::memcpy(oam.data() + 4, &a2, 2);
        for (size_t i = 0; i < 4 * 32; ++i) {
            vram[0x10000 + 10 * 32 + i] = static_cast<uint8_t>(0x35u ^ (i & 0x0Fu));
        }
        // Bright red/blue colors in OBJ palette bank 1
        const uint16_t cRed = 0x001Fu;
        std::memcpy(pal.data() + 0x200 + 1 * 32 + 5 * 2, &cRed, 2);
        const uint16_t cBlue = 0x7C00u;
        std::memcpy(pal.data() + 0x200 + 1 * 32 + 3 * 2, &cBlue, 2);

        dumpedOamHash = HdAssetPackManager::HashOamSprite(vram.data(), vram.size(), a0, a1, a2, true);
        assert(dumpedOamHash != 0);

        HdFrameInput in;
        in.vram = vram.data(); in.vramSize = vram.size();
        in.oam = oam.data();   in.oamSize = oam.size();
        in.pal = pal.data();   in.palSize = pal.size();
        in.dispCnt = 0x0040u;

        assert(mgr.DumpLiveAssets(in) == 1);
        assert(mgr.DumpLiveAssets(in) == 0); // Deduplicated on second call
        assert(fs::exists(dumpDir / "discovered_hashes.json"));

        char hexBuf[32];
        std::snprintf(hexBuf, sizeof(hexBuf), "%016llx", static_cast<unsigned long long>(dumpedOamHash));
        const fs::path pngFile = dumpDir / "sprites" / (std::string("oam_") + hexBuf + ".png");
        assert(fs::exists(pngFile));
        assert(fs::file_size(pngFile) > 32);
    }

    // =========================================================================
    // 3. Modular HD Pack: Manifest, Atlas Sub-Rects, Pivot Preservation,
    //    Flip/Affine Rotation, Path Traversal Guard, and Faithful Bypass
    // =========================================================================
    {
        auto& mgr = HdAssetPackManager::Get();
        mgr.Reset();
        aria::mods::ModManager::Get().Reset();

        const fs::path packsRoot = workRoot / "hd_packs";
        const fs::path packDir = packsRoot / "gothic_hd";
        WriteSolidTga(packDir / "sprites" / "soma_atlas.tga", 64, 64, 240, 200, 120, 255);
        WriteSolidTga(packDir / "backgrounds" / "corridor_hd.tga", 128, 64, 20, 30, 80, 255);
        WriteSolidTga(packDir / "ui" / "portrait_soma.tga", 32, 32, 180, 220, 255, 255);
        {
            fs::create_directories(packDir / "fonts");
            std::ofstream f(packDir / "fonts" / "gothic.ttf", std::ios::binary);
            f << "FAKE_TTF_HEADER";
        }
        // Copy real PNG dumped in Step 2 into pack to verify PNG decoding end-to-end!
        char hexBuf[32];
        std::snprintf(hexBuf, sizeof(hexBuf), "%016llx", static_cast<unsigned long long>(dumpedOamHash));
        fs::copy_file(workRoot / "hd_dumps" / "sprites" / (std::string("oam_") + hexBuf + ".png"),
                      packDir / "sprites" / "oam_match.png",
                      fs::copy_options::overwrite_existing);

        const std::string manifest = std::string(R"({
            "id": "gothic_hd",
            "name": "Gothic HD Remaster",
            "version": "1.2.0",
            "author": "AriaTest",
            "scale": 4,
            "filter": "linear",
            "sprites": [
                {
                    "id": "soma_idle",
                    "sheet_addr": "0x08001000",
                    "frame": 0,
                    "texture": "sprites/soma_atlas.tga",
                    "atlas_x": 16,
                    "atlas_y": 8,
                    "atlas_w": 32,
                    "atlas_h": 32,
                    "gba_w": 32,
                    "gba_h": 48,
                    "preserve_game_pivot": true,
                    "pivot_x": 0.25,
                    "pivot_y": 0.5,
                    "opacity": 0.95
                },
                {
                    "id": "oam_fx",
                    "hash": ")") + hexBuf + R"(",
                    "texture": "sprites/oam_match.png",
                    "preserve_game_pivot": false,
                    "pivot_x": 0.5,
                    "pivot_y": 0.5
                },
                {
                    "id": "evil_escape",
                    "hash": "0x1234",
                    "texture": "../../outside_secret.png"
                }
            ],
            "backgrounds": [
                {
                    "id": "castle_corridor",
                    "area": 0,
                    "room": 3,
                    "layer": 2,
                    "texture": "backgrounds/corridor_hd.tga",
                    "parallax_x": 0.2,
                    "parallax_y": 0.1
                }
            ],
            "ui": [
                {
                    "id": "soma_portrait",
                    "ui_key": "portrait_0",
                    "texture": "ui/portrait_soma.tga",
                    "gba_x": 8,
                    "gba_y": 92,
                    "gba_w": 48,
                    "gba_h": 48
                }
            ],
            "fonts": {
                "ttf_path": "fonts/gothic.ttf",
                "size_px": 24,
                "glyph_scale": 1.25
            }
        })";
        {
            std::ofstream ofs(packDir / "pack.json");
            ofs << manifest;
        }

        aria::config::GraphicsConfig gCfg;
        gCfg.enableHdPack = false; // Faithful core first!
        gCfg.activeHdPackName = "gothic_hd";
        gCfg.hdPacksDirectory = "hd_packs";
        mgr.SetSearchDirs({workRoot});
        mgr.SetConfig(gCfg);
        assert(mgr.ScanAndLoad() == 1);

        const auto sum = mgr.GetSummary();
        assert(sum.activePackId == "gothic_hd");
        assert(sum.spriteRuleCount == 2); // evil_escape with "../" strictly rejected!
        assert(sum.backgroundRuleCount == 1);
        assert(sum.uiRuleCount == 1);
        assert(sum.loadedTextureCount == 4); // 3 TGAs + 1 real PNG!
        assert(sum.hasCustomFont == true);

        // Synthesize guest ROM with SpriteSheet @ 0x08001000, SpriteFrame with origin=(-4, +6)
        std::vector<uint8_t> rom(0x4000, 0);
        const uint16_t fCount = 1;
        const uint32_t framesPtr = aria::symbols::ROM_BASE + 0x1100;
        std::memcpy(rom.data() + 0x1000 + 0x00, &fCount, 2);
        std::memcpy(rom.data() + 0x1000 + 0x04, &framesPtr, 4);
        rom[0x1100 + 0x00] = static_cast<uint8_t>(static_cast<int8_t>(-4)); // originX = -4
        rom[0x1100 + 0x01] = static_cast<uint8_t>(static_cast<int8_t>(6));  // originY = +6

        // Synthesize EWRAM: InGame Playing, Area 0 Room 3, Dialogue open with Portrait 0,
        // Entity 0 (Soma) at (100, 80) using spriteSlot 1 -> sheet 0x08001000, frame 0!
        std::vector<uint8_t> ewram(aria::symbols::EWRAM_SIZE, 0);
        std::vector<uint8_t> iwram(aria::symbols::IWRAM_SIZE, 0);
        std::vector<uint8_t> vram(aria::symbols::VRAM_SIZE, 0);
        std::vector<uint8_t> oam(aria::symbols::OAM_SIZE, 0);
        for (int i = 0; i < 128; ++i) {
            uint16_t dis = 0x0200u;
            std::memcpy(oam.data() + i * 8, &dis, 2);
        }
        // OAM 0 matching dumpedOamHash
        const uint16_t a0 = 20u, a1 = static_cast<uint16_t>((1u << 14) | 30u), a2 = 10u;
        std::memcpy(oam.data() + 0, &a0, 2);
        std::memcpy(oam.data() + 2, &a1, 2);
        std::memcpy(oam.data() + 4, &a2, 2);
        for (size_t i = 0; i < 4 * 32; ++i) {
            vram[0x10000 + 10 * 32 + i] = static_cast<uint8_t>(0x35u ^ (i & 0x0Fu));
        }

        ewram[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::InGame);
        ewram[Ewram::SUB_MODE] = static_cast<uint8_t>(InGameSubMode::Playing);
        ewram[Ewram::CURRENT_AREA] = 0;
        ewram[Ewram::CURRENT_ROOM] = 3;
        ewram[Ewram::TEXT_WINDOW_PAUSE] = 0;
        ewram[Ewram::TEXT_WINDOW_OPENING] = 36;
        ewram[Ewram::TEXT_WINDOW_PORTRAIT] = 0;

        // Entity 0
        uint8_t* e0 = ewram.data() + Ewram::ENTITY_ARRAY;
        const uint32_t dummyUpdate = 0x08012345u;
        std::memcpy(e0 + EntityOffsets::UPDATE_FUNC, &dummyUpdate, 4);
        const int32_t posX = 100 << 16;
        const int32_t posY = 80 << 16;
        std::memcpy(e0 + EntityOffsets::POS_X, &posX, 4);
        std::memcpy(e0 + EntityOffsets::POS_Y, &posY, 4);
        e0[EntityOffsets::SPRITE_SLOT] = 1;
        e0[EntityOffsets::ANIM_FRAME] = 0;
        e0[EntityOffsets::SPRITE_LAYER] = 8;
        const uint32_t sheetAddr = aria::symbols::ROM_BASE + 0x1000;
        std::memcpy(ewram.data() + Ewram::SPRITE_SLOTS + 1 * Ewram::SPRITE_SLOT_SIZE + Ewram::SPRITE_SLOT_SHEET,
                    &sheetAddr, 4);

        HdFrameInput in;
        in.ewram = ewram.data(); in.ewramSize = ewram.size();
        in.iwram = iwram.data(); in.iwramSize = iwram.size();
        in.vram = vram.data();   in.vramSize = vram.size();
        in.oam = oam.data();     in.oamSize = oam.size();
        in.rom = rom.data();     in.romSize = rom.size();
        in.dispCnt = 0x0040u;
        in.viewWidth = 240;
        in.extraLeft = 0;

        // Faithful core check: enableHdPack == false -> MUST produce 0 quads!
        std::vector<HdDrawQuad> quads;
        mgr.BuildFrameDrawCommands(in, quads);
        assert(quads.empty());

        // Enable HD Pack -> emits 1 BG + 2 Sprites (1 semantic + 1 OAM hash) + 1 UI portrait = 4 quads!
        gCfg.enableHdPack = true;
        mgr.SetConfig(gCfg);
        mgr.BuildFrameDrawCommands(in, quads);
        assert(quads.size() == 4);
        assert(quads[0].category == HdAssetCategory::Background);
        assert(quads[1].category == HdAssetCategory::Sprite);
        assert(quads[2].category == HdAssetCategory::Sprite);
        assert(quads[3].category == HdAssetCategory::Ui);

        // Verify custom atlas UVs (16..48 / 64 = 0.25..0.75, 8..40 / 64 = 0.125..0.625)
        const HdDrawQuad& somaQ = quads[1];
        assert(Near(somaQ.u[0], 0.25f) && Near(somaQ.u[1], 0.75f));
        assert(Near(somaQ.v[0], 0.125f) && Near(somaQ.v[2], 0.625f));
        // Verify exact preserved game pivot: pos(100,80) + origin(-4,+6) = (96, 86)
        assert(Near(somaQ.pivotGbaX, 96.0f) && Near(somaQ.pivotGbaY, 86.0f));
        // Unflipped: pivot_x=0.25 -> left = 96 - 32*0.25 = 88, right = 88 + 32 = 120
        assert(Near(somaQ.x[0], 88.0f) && Near(somaQ.x[1], 120.0f));

        // Now flip Soma horizontally (flipX bit 6 in RENDER_FLAGS_0):
        // Pivot MUST stay fixed at 96.0, UVs mirror (0.75..0.25), and rect mirrors across 96 (72..104)!
        e0[EntityOffsets::RENDER_FLAGS_0] = 0x40u;
        mgr.BuildFrameDrawCommands(in, quads);
        const HdDrawQuad& flippedQ = quads[1];
        assert(flippedQ.flipX == true);
        assert(Near(flippedQ.pivotGbaX, 96.0f));
        assert(Near(flippedQ.u[0], 0.75f) && Near(flippedQ.u[1], 0.25f));
        assert(Near(flippedQ.x[0], 72.0f) && Near(flippedQ.x[1], 104.0f));

        // Verify custom font query
        fs::path ttfPath;
        float fontSize = 0.0f, glyphScale = 0.0f;
        assert(mgr.GetActiveCustomFont(ttfPath, fontSize, glyphScale));
        assert(ttfPath.filename() == "gothic.ttf");
        assert(Near(fontSize, 24.0f) && Near(glyphScale, 1.25f));

        // =====================================================================
        // 4. P6 Modding VFS Asset Override Precedence
        // =====================================================================
        const fs::path modsDir = workRoot / "mods";
        const fs::path modDir = modsDir / "custom_soma_mod";
        fs::create_directories(modDir / "assets" / "hd_packs" / "gothic_hd" / "sprites");
        {
            std::ofstream mf(modDir / "mod.json");
            mf << R"({"id":"custom_soma_mod","name":"Custom Soma","version":"1.0.0","priority":10})";
        }
        // Override soma_atlas.tga with distinct green color (10, 250, 40, 255)
        WriteSolidTga(modDir / "assets" / "hd_packs" / "gothic_hd" / "sprites" / "soma_atlas.tga",
                      64, 64, 10, 250, 40, 255);

        aria::config::ModsConfig mCfg;
        mCfg.enableMods = true;
        mCfg.modsDirectory = modsDir.string();
        aria::mods::ModManager::Get().SetConfig(mCfg);
        assert(aria::mods::ModManager::Get().ScanAndLoad(modsDir) == 1);

        // Reload HD pack -> must resolve soma_atlas.tga from P6 mod VFS!
        assert(mgr.ScanAndLoad() == 1);
        mgr.BuildFrameDrawCommands(in, quads);
        HdTextureRgba loadedTex;
        assert(mgr.GetTextureData(quads[1].textureId, loadedTex));
        assert(loadedTex.rgba.size() == 64u * 64u * 4u);
        assert(loadedTex.rgba[0] == 10 && loadedTex.rgba[1] == 250 && loadedTex.rgba[2] == 40);

        mgr.Reset();
        aria::mods::ModManager::Get().Reset();
    }

    fs::remove_all(workRoot, ec);
    std::cout << "All HdAssetPackTest assertions PASSED!\n";
    return 0;
}
