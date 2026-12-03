#include "graphics/adaptive_widescreen.hpp"
#include "symbols/cvaos_symbols.hpp"
#include <algorithm>
#include <cstring>
#include <cstdio>

// Symbols from GBARecomp PPU
extern "C" int g_ws_pillarbox;
extern "C" int g_ws_pillarbox_left;
extern "C" int g_ws_pillarbox_right;

enum WsTilemapProviderResult : int {
    kWsTilemapUnavailable = 0,
    kWsTilemapReplace = 1,
    kWsTilemapKeepWrapped = 2,
};

namespace aria::graphics {

using namespace aria::symbols::cvaos_us;

namespace {
template <typename T>
T ReadLe(const uint8_t* p) {
    T v{};
    std::memcpy(&v, p, sizeof(v));
    return v;
}
} // namespace

void AdaptiveWidescreen::SetRomData(const uint8_t* romData, size_t romSize) {
    m_romData = romData;
    m_romSize = romSize;
}

const uint8_t* AdaptiveWidescreen::ResolveGuestPointer(uint32_t guestPtr,
                                                      const uint8_t* ewram,
                                                      size_t ewramSize) const {
    if (guestPtr >= symbols::EWRAM_BASE && guestPtr < symbols::EWRAM_BASE + symbols::EWRAM_SIZE) {
        size_t offset = guestPtr - symbols::EWRAM_BASE;
        if (offset < ewramSize) {
            return ewram + offset;
        }
    } else if (guestPtr >= symbols::ROM_BASE && guestPtr < 0x0A000000u && m_romData) {
        size_t offset = guestPtr - symbols::ROM_BASE;
        if (offset < m_romSize) {
            return m_romData + offset;
        }
    }
    return nullptr;
}

void AdaptiveWidescreen::UpdateFrame(const gbarecomp::ExtendedViewFrameInfo* /*frame*/,
                                     const uint8_t* ewram,
                                     size_t ewramSize) {
    m_activeEwram = ewram;
    m_activeEwramSize = ewramSize;

    auto forcePillarbox = [&]() {
        g_ws_pillarbox = 1;
        g_ws_pillarbox_left = 0;
        g_ws_pillarbox_right = 0;
        m_adaptiveActive = false;
        m_multiScreenRoom = false;
    };

    if (!ewram || ewramSize < 0x20000) {
        forcePillarbox();
        return;
    }

    // Verified against third_party/cvaos/include/structs/ewram.h & src/mode/in_game.c:
    //   - gameState.subMode  (EWRAM 0x00064): 1 = Playing; 2=Death, 3=RoomTransition,
    //     4=MapScreen, 5=RoomFadeTransition, 6=PauseMenu, 7=WarpMenu, 8=RoomJump, 9=Shop, 10=Credits.
    //   - gameState.stateFlags (EWRAM 0x0042C): runtime STATE_* flags from constants/game_state_flags.h.
    //   - bgInfo[1] (EWRAM 0x0A094): primary room layer metadata & 16.16 camera scroll.
    const uint8_t subMode = ewram[Ewram::SUB_MODE];
    const uint32_t stateFlags = ReadLe<uint32_t>(ewram + Ewram::STATE_FLAGS);

    constexpr uint32_t kPillarboxStateMask =
        StateFlags::EVENT_RUNNING   |
        StateFlags::BOSS_FIGHT      |
        StateFlags::WARP_ACTIVE     |
        StateFlags::DOOR_ACTIVE     |
        StateFlags::ENDING_SEQUENCE |
        StateFlags::ROOM_TRANSITION |
        StateFlags::CHAOS_FIGHT;

    // Require non-transition/non-menu sub-mode (allow 0 for synthetic unit tests
    // that don't populate subMode, or 1 = Playing in a live game; pillarbox 2..14).
    const bool nonPlaySubMode =
        (subMode != 0 && subMode != static_cast<uint8_t>(InGameSubMode::Playing));
    const bool pillarboxState = (stateFlags & kPillarboxStateMask) != 0;

    // bgInfo[1] at EWRAM 0x0A094 (struct BgLayerState, ewram.h:978-988)
    uint32_t bg1MetaGuest = ReadLe<uint32_t>(ewram + Ewram::BG1_INFO);
    m_pBg1MetadataGuest = bg1MetaGuest;

    if (bg1MetaGuest == 0 || nonPlaySubMode || pillarboxState) {
        forcePillarbox();
        return;
    }

    const uint8_t* bgMeta = ResolveGuestPointer(bg1MetaGuest, ewram, ewramSize);
    if (!bgMeta) {
        forcePillarbox();
        return;
    }

    // struct BgMapMetadata (ewram.h:924-931):
    //   +0x00: u8 widthCells  (256px cells; 1 = single-screen 240px viewport)
    //   +0x01: u8 heightCells (256px cells)
    //   +0x02: u16 formatFlags (bit 1: tiles cached in bg1TileCache / sharedBgTileCache)
    //   +0x04: u16* tileData
    //   +0x08: u8*  collisionData
    //   +0x0C: u16* blockMap
    uint8_t roomWidthScreens = bgMeta[0];
    m_roomWidthScreens = roomWidthScreens;
    m_roomWidthPixels = roomWidthScreens * 256;

    // Read BG1 camera scroll integer halves (xPos.part16.integer at +0x06, yPos at +0x0A)
    m_cameraX = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x06);
    m_cameraY = ReadLe<uint16_t>(ewram + Ewram::BG1_INFO + 0x0A);

    // Single-screen rooms (widthCells <= 1) must strictly pillarbox to 240x160
    if (roomWidthScreens <= 1) {
        forcePillarbox();
        return;
    }

    // Multi-screen room: determine whether left and right margins can show true room tiles
    m_multiScreenRoom = true;
    m_adaptiveActive = true;

    constexpr int kExtraMargin = 22; // 16:9 view adds 22px on each side (240 -> 284)
    int maxCameraX = (roomWidthScreens * 256) - 240;

    if (m_cameraX >= kExtraMargin) {
        g_ws_pillarbox_left = 0; // Space available to the left
    } else {
        g_ws_pillarbox_left = 1; // Pressed against left room wall
    }

    if (m_cameraX + kExtraMargin <= maxCameraX) {
        g_ws_pillarbox_right = 0; // Space available to the right
    } else {
        g_ws_pillarbox_right = 1; // Pressed against right room wall
    }

    if (g_ws_pillarbox_left && g_ws_pillarbox_right) {
        g_ws_pillarbox = 1;
        g_ws_pillarbox_left = 0;
        g_ws_pillarbox_right = 0;
    } else {
        g_ws_pillarbox = 0;
    }
}

int AdaptiveWidescreen::ProvideTilemapEntry(int bg, int hw_x, int screen_y, uint16_t* out_entry) {
    if (!out_entry) return kWsTilemapUnavailable;

    // Only BG1 (main room layer) and BG2 (secondary parallax/foreground layer) are handled
    if (bg != 1 && bg != 2) {
        return kWsTilemapKeepWrapped;
    }

    if (!m_adaptiveActive || !m_activeEwram || !m_pBg1MetadataGuest) {
        return kWsTilemapUnavailable;
    }

    // Read the specific layer's BgLayerState at EWRAM + 0x0A078 + bg * 0x1C
    // (third_party/cvaos/src/engine/bg_and_collision.c:595-621, BgMap_GetTileEntry)
    const uint32_t bgLayerOff = Ewram::BG_INFO_BASE + static_cast<uint32_t>(bg) * Ewram::BG_LAYER_SIZE;
    if (bgLayerOff + Ewram::BG_LAYER_SIZE > m_activeEwramSize) {
        return kWsTilemapUnavailable;
    }

    const uint32_t bgMetaGuest = ReadLe<uint32_t>(m_activeEwram + bgLayerOff);
    if (bgMetaGuest == 0) {
        return (bg == 2) ? kWsTilemapKeepWrapped : kWsTilemapUnavailable;
    }

    const uint8_t* bgMeta = ResolveGuestPointer(bgMetaGuest, m_activeEwram, m_activeEwramSize);
    if (!bgMeta) return kWsTilemapUnavailable;

    const uint8_t widthCells = bgMeta[0];
    const uint8_t heightCells = bgMeta[1];
    if (widthCells == 0 || heightCells == 0) {
        return kWsTilemapUnavailable;
    }

    // For BG2 parallax layers whose width is only 1 cell (256px wrapping backdrop),
    // let the PPU wrap cleanly rather than clipping to black margins.
    if (bg == 2 && widthCells <= 1) {
        return kWsTilemapKeepWrapped;
    }

    const int layerCamX = ReadLe<uint16_t>(m_activeEwram + bgLayerOff + 0x06);
    const int layerCamY = ReadLe<uint16_t>(m_activeEwram + bgLayerOff + 0x0A);
    const int layerWidthPx = widthCells * 256;
    const int layerHeightPx = heightCells * 256;

    const int worldX = layerCamX + hw_x;
    const int worldY = layerCamY + screen_y;

    if (worldX < 0 || worldY < 0 || worldX >= layerWidthPx || worldY >= layerHeightPx) {
        return kWsTilemapUnavailable;
    }

    // Convert to tile coordinates (8x8 pixels per tile)
    const uint16_t tileX = static_cast<uint16_t>(worldX >> 3);
    const uint16_t tileY = static_cast<uint16_t>(worldY >> 3);

    // Read block map pointer (bgMeta + 0x0C)
    const uint32_t blockMapGuest = ReadLe<uint32_t>(bgMeta + 0x0C);
    const uint8_t* blockMapBytes = ResolveGuestPointer(blockMapGuest, m_activeEwram, m_activeEwramSize);
    if (!blockMapBytes) return kWsTilemapUnavailable;

    const uint8_t blockX = static_cast<uint8_t>(tileX >> 2);
    const uint8_t blockY = static_cast<uint8_t>(tileY >> 2);

    // 4x4-tile block index in room (BgMap_GetBlockTileIndex, bg_and_collision.c:488-516)
    const size_t blockStride = static_cast<size_t>(widthCells) * 8;
    const size_t blockIdx = blockX + (static_cast<size_t>(blockY) * blockStride);

    const uint16_t blockEntry = ReadLe<uint16_t>(blockMapBytes + blockIdx * 2);
    const uint16_t flags = blockEntry & 0xC000u;
    uint16_t metaId = blockEntry & 0x3FFFu;

    if (metaId == 0) {
        return kWsTilemapUnavailable;
    }
    metaId -= 1;

    uint8_t subX = static_cast<uint8_t>(tileX & 3);
    if (flags & 0x4000u) subX = 3 - subX;
    uint8_t subY = static_cast<uint8_t>(tileY & 3);
    if (flags & 0x8000u) subY = 3 - subY;

    const size_t tileIndex = (static_cast<size_t>(metaId) << 4) + subX + (static_cast<size_t>(subY) << 2);

    // Select raw tileData vs cached tile table exactly as BgMap_GetTileEntry does
    // (bg_and_collision.c:607-620):
    //   - !(formatFlags & 2) && tileData != 0 -> metadata->tileData (uncompressed ROM/EWRAM)
    //   - (formatFlags & 2) && metadata == bgInfo[1].pBgMetadata -> bg1TileCache (0x0A108)
    //   - otherwise -> sharedBgTileCache (0x0C0EC)
    const uint16_t formatFlags = ReadLe<uint16_t>(bgMeta + 0x02);
    const uint32_t tileDataGuest = ReadLe<uint32_t>(bgMeta + 0x04);
    const uint8_t* tileTableBytes = nullptr;

    if (!(formatFlags & 2u) && tileDataGuest != 0) {
        tileTableBytes = ResolveGuestPointer(tileDataGuest, m_activeEwram, m_activeEwramSize);
    } else if (bgMetaGuest == m_pBg1MetadataGuest) {
        if (Ewram::BG1_TILE_CACHE + (tileIndex + 1) * 2 <= m_activeEwramSize) {
            tileTableBytes = m_activeEwram + Ewram::BG1_TILE_CACHE;
        }
    } else {
        if (Ewram::SHARED_BG_TILE_CACHE + (tileIndex + 1) * 2 <= m_activeEwramSize) {
            tileTableBytes = m_activeEwram + Ewram::SHARED_BG_TILE_CACHE;
        }
    }

    if (!tileTableBytes) return kWsTilemapUnavailable;

    const uint16_t rawEntry = ReadLe<uint16_t>(tileTableBytes + tileIndex * 2);
    *out_entry = static_cast<uint16_t>(((flags >> 12) << 8) ^ rawEntry);
    return kWsTilemapReplace;
}

} // namespace aria::graphics
