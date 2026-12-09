#pragma once

#include <cstddef>
#include <cstdint>

namespace aria::symbols {

// GBA Memory Map Base Addresses
constexpr uint32_t EWRAM_BASE = 0x02000000;
constexpr uint32_t IWRAM_BASE = 0x03000000;
constexpr uint32_t IO_BASE    = 0x04000000;
constexpr uint32_t PAL_BASE   = 0x05000000;
constexpr uint32_t VRAM_BASE  = 0x06000000;
constexpr uint32_t OAM_BASE   = 0x07000000;
constexpr uint32_t ROM_BASE   = 0x08000000;
constexpr uint32_t SRAM_BASE  = 0x0E000000;

// Memory Sizes
constexpr size_t EWRAM_SIZE = 256 * 1024; // 256 KB
constexpr size_t IWRAM_SIZE = 32 * 1024;  // 32 KB
constexpr size_t VRAM_SIZE  = 96 * 1024;  // 96 KB
constexpr size_t OAM_SIZE   = 1024;       // 1 KB (128 OBJs)
constexpr size_t PAL_SIZE   = 1024;       // 1 KB (512 colors)
constexpr size_t SRAM_SIZE  = 64 * 1024;  // 64 KB (Flash/SRAM)

// Castlevania: Aria of Sorrow (USA, A2CE, SHA-1 abd71fe01ebb201bcc133074db1dd8c5253776c7)
// All addresses, struct layouts, bitmasks, and ROM table offsets below are verified
// directly against the byte-matching C decompilation in third_party/cvaos
// (https://github.com/LoadsOfBytes/cvaos-decomp).
namespace cvaos_us {

    // =========================================================================
    // EWRAM Layout (struct EwramData — third_party/cvaos/include/structs/ewram.h)
    // =========================================================================
    namespace Ewram {
        // Top-level runtime & RNG state (ewram.h:1620-1635)
        constexpr uint32_t FRAME_COUNTER       = 0x00000; // u32 frameCounter
        constexpr uint32_t GAME_MODE_TIMER     = 0x00004; // u16 gameModeTimer
        constexpr uint32_t GAME_MODE_COUNTER   = 0x00006; // u16 gameModeCounter
        constexpr uint32_t RANDOM_NUMBER       = 0x00008; // u32 randomNumber (RandomNumberGenerator)
        constexpr uint32_t RANDOM_NUMBER_2     = 0x0000C; // u32 randomNumber2
        constexpr uint32_t GAME_MODE           = 0x00010; // u8  gameMode (enum TopGameMode)
        constexpr uint32_t GAME_MODE_STAGE     = 0x00011; // u8  gameModeUpdateStage
        constexpr uint32_t GAME_MODE_SUBSTAGE  = 0x00012; // u8  gameModeSubStage
        constexpr uint32_t INPUT_HELD          = 0x00014; // u16 inputData.heldInput
        constexpr uint32_t INPUT_NEW           = 0x00016; // u16 inputData.newInput
        constexpr uint32_t INPUT_REPEATED      = 0x00018; // u16 inputData.repeatedInput

        // struct GameState (ewram.h:1099-1203, base 0x00060)
        constexpr uint32_t GAME_STATE          = 0x00060;
        constexpr uint32_t SYSTEM_FLAGS        = 0x00060; // u32 gameState.systemFlags
        constexpr uint32_t SUB_MODE            = 0x00064; // u8  gameState.subMode (enum InGameSubMode)
        constexpr uint32_t SUB_MODE_STEP       = 0x00065; // u8  gameState.subModeStep
        constexpr uint32_t SUB_MODE_COUNTER    = 0x00066; // u16 gameState.subModeCounter
        constexpr uint32_t CURRENT_ROOM_DEF    = 0x00088; // RoomDefinition* gameState.currentRoomDefinition
        constexpr uint32_t ROOM_MAP_POS        = 0x0008C; // u16 bitfield: bits 0..6 roomMapXPos, 7..13 roomMapYPos
        constexpr uint32_t CURRENT_SONG        = 0x00090; // u16 gameState.currentSong
        constexpr uint32_t PLAYER_NAME         = 0x00094; // u8  gameState.playerName[8] (SaveHeader start, 0x20 bytes)
        constexpr uint32_t CURRENT_AREA        = 0x0009E; // u8  gameState.currentArea
        constexpr uint32_t CURRENT_ROOM        = 0x0009F; // u8  gameState.currentRoom
        constexpr uint32_t SAVE_LEVEL          = 0x000A0; // u8  gameState.saveLevel
        constexpr uint32_t DIFFICULTY_BYTE     = 0x000A1; // low nibble gameCleared, high nibble difficultyMode
        constexpr uint32_t SAVE_CHARACTER      = 0x000A4; // u8  gameState.saveCharacter
        constexpr uint32_t SAVE_UNUSED         = 0x000A5; // u8  gameState.saveUnused
        constexpr uint32_t SAVE_MAP_TENTHS     = 0x000A6; // u16 gameState.saveMapCompletionTenths
        constexpr uint32_t SAVE_GOLD           = 0x000A8; // u32 gameState.saveGold
        constexpr uint32_t IN_GAME_TIMER       = 0x000AC; // u32 gameState.inGameTimer
        constexpr uint32_t BEST_BOSS_RUSH_TIME = 0x000B0; // u32 gameState.bestBossRushTimeFrames
        constexpr uint32_t MAP_CELLS           = 0x000B4; // struct MapCellBits mapCells[2][40] (size 8 each)
        constexpr uint32_t SAVED_CAMERA_X      = 0x00334; // u16 gameState.savedCameraX
        constexpr uint32_t SAVED_CAMERA_Y      = 0x00336; // u16 gameState.savedCameraY
        constexpr uint32_t SAVED_PLAYER_X      = 0x00338; // s16 gameState.savedPlayerX
        constexpr uint32_t SAVED_PLAYER_Y      = 0x0033A; // s16 gameState.savedPlayerY
        constexpr uint32_t GAME_FLAGS          = 0x0033C; // u32 gameFlags[8] (256 story/event flags)
        constexpr uint32_t COLLECTED_PICKUPS   = 0x00360; // u32 collectedPickupFlags[6] (192 static room pickup bits)
        constexpr uint32_t ACTIVATED_WARP_FLAGS= 0x00378; // u32 activatedWarpFlags[1]
        constexpr uint32_t BOSS_EVENT_FLAGS    = 0x0037E; // u16 bossEventFlags (BOSS_DEFEATED_*)
        constexpr uint32_t ROOM_DATA           = 0x003CC; // u32* gameState.roomData (RoomDefinition* persisted to SRAM)
        constexpr uint32_t ROOM_ENTITY_SPAWN   = 0x003D0; // struct RoomEntitySpawnState
        constexpr uint32_t ROOM_JUMP_DEST      = 0x003F8; // struct RoomDefinition* roomJumpDestination
        constexpr uint32_t ROOM_JUMP_CAM_X     = 0x003FC; // u16 roomJumpCameraX
        constexpr uint32_t ROOM_JUMP_CAM_Y     = 0x003FE; // u16 roomJumpCameraY
        constexpr uint32_t ROOM_JUMP_PLAYER_X  = 0x00400; // s16 roomJumpPlayerX
        constexpr uint32_t ROOM_JUMP_PLAYER_Y  = 0x00402; // s16 roomJumpPlayerY
        constexpr uint32_t CONVERSATION_TEXT   = 0x0040C; // u8* gameState.conversationText
        constexpr uint32_t INSERTED_TEXT_ADDR  = 0x00410; // u32 gameState.insertedTextAddress
        constexpr uint32_t TEXT_WINDOW_STATE   = 0x00414; // low nibble textWindowState, high nibble labelId
        constexpr uint32_t TEXT_CHAR_TIMER     = 0x00415; // u8  gameState.textCharacterTimer
        constexpr uint32_t TEXT_CHAR_DELAY     = 0x00416; // u8  gameState.textCharacterDelay (0 = instant text)
        constexpr uint32_t TEXT_WINDOW_PAUSE   = 0x00417; // u8  gameState.textWindowPause (255 = closed)
        constexpr uint32_t CONVERSATION_OFFSET = 0x00418; // u16 gameState.conversationTextOffset
        constexpr uint32_t INSERTED_TEXT_OFFSET= 0x0041A; // u8  gameState.insertedTextOffset
        constexpr uint32_t TEXT_WINDOW_OPENING = 0x0041B; // u8  gameState.textWindowOpening (0..36)
        constexpr uint32_t CURRENT_SAVE_SLOT   = 0x00428; // u8  gameState.currentSaveSlot (0..5)
        constexpr uint32_t STATE_FLAGS         = 0x0042C; // u32 gameState.stateFlags (STATE_*)
        constexpr uint32_t TIME_STOP_TIMER     = 0x004BE; // s16 gameState.timeStopTimer
        constexpr uint32_t SCREEN_SHAKE_PRIO   = 0x004C0; // u8  gameState.screenShakePriority
        constexpr uint32_t SCREEN_SHAKE_TIMER  = 0x004C1; // u8  gameState.screenShakeTimer
        constexpr uint32_t SCREEN_SHAKE_X      = 0x004C2; // s8  gameState.screenShakeComponentX
        constexpr uint32_t SCREEN_SHAKE_Y      = 0x004C3; // s8  gameState.screenShakeComponentY
        constexpr uint32_t BOSS_RUSH_FLAGS     = 0x004CC; // bits 0..1 bossRushMode
        constexpr uint32_t TEXT_WINDOW_PORTRAIT= 0x004CE; // u8  gameState.pad_4CE[0] (portrait idx from CMD 3)
        constexpr uint32_t LANGUAGE            = 0x004D0; // u32 gameState.language (1=EN, 2=FR, 3=DE)

        // Entity pool (ewram.h:854-922, 1639)
        constexpr uint32_t ENTITY_ARRAY        = 0x004E4; // struct EwramData_EntityData entityData[0xE0]
        constexpr size_t   ENTITY_SIZE         = 0x84;
        constexpr size_t   ENTITY_COUNT        = 0xE0;

        // Pause & BG layer state (ewram.h:1644-1666)
        constexpr uint32_t PAUSED_FLAGS        = 0x0A074; // bit 0 paused, bit 1 startPauseEnabled
        constexpr uint32_t BG_INFO_BASE        = 0x0A078; // struct BgLayerState bgInfo[4]
        constexpr size_t   BG_LAYER_SIZE       = 0x1C;
        constexpr uint32_t BG1_INFO            = 0x0A078 + 1 * 0x1C; // 0x0A094
        constexpr uint32_t BG2_INFO            = 0x0A078 + 2 * 0x1C; // 0x0A0B0
        constexpr uint32_t BG3_INFO            = 0x0A078 + 3 * 0x1C; // 0x0A0CC
        constexpr uint32_t BG1_TILE_CACHE      = 0x0A108; // u16 bg1TileCache[]
        constexpr uint32_t SHARED_BG_TILE_CACHE= 0x0C0EC; // u16 sharedBgTileCache[]
        constexpr uint32_t SCREEN_SHAKE_OFS_X  = 0x0FEC0; // s8 screenShakeOffsetX
        constexpr uint32_t SCREEN_SHAKE_OFS_Y  = 0x0FEC1; // s8 screenShakeOffsetY

        // Object graphics cache & sprite slots (ewram.h:1388-1467, 1667-1677)
        constexpr uint32_t OBJ_GFX             = 0x0FEC4; // struct ObjGfxEntry objGfx[0x10] (size 0x14 each)
        constexpr size_t   OBJ_GFX_COUNT       = 0x10;
        constexpr size_t   OBJ_GFX_SIZE        = 0x14;
        constexpr uint32_t OBJ_GFX_TILE_SLOT   = 0x04;    // s32 tileSlot
        constexpr uint32_t OBJ_GFX_SOURCE_PTR  = 0x10;    // void* source (ROM resource key)
        constexpr uint32_t SPRITE_SLOTS        = 0x10170; // struct SpriteSlot spriteSlots[0xF0] (size 0x10 each)
        constexpr size_t   SPRITE_SLOT_COUNT   = 0xF0;
        constexpr size_t   SPRITE_SLOT_SIZE    = 0x10;
        constexpr uint32_t SPRITE_SLOT_GFX     = 0x04;    // s32 gfxEntry
        constexpr uint32_t SPRITE_SLOT_TILE    = 0x08;    // s32 tileSlot
        constexpr uint32_t SPRITE_SLOT_SHEET   = 0x0C;    // struct SpriteSheet* sheet (ROM pointer)

        // Palette buffers & invert effect (ewram.h:1561-1586, 1714-1725)
        constexpr uint32_t OBJ_PALETTE         = 0x11DDC; // struct PaletteBuffer objPalette (size 0x840)
        constexpr uint32_t BG_PALETTE          = 0x1261C; // struct PaletteBuffer bgPalette  (size 0x840)
        constexpr uint32_t PALETTE_FADE_OFF    = 0x00608; // offsetof(PaletteBuffer, fade)
        constexpr uint32_t PAL_FADE_COLOR_R    = 0x00040; // u8 colorR (0..31) inside PaletteFade
        constexpr uint32_t PAL_FADE_COLOR_G    = 0x00041; // u8 colorG (0..31)
        constexpr uint32_t PAL_FADE_COLOR_B    = 0x00042; // u8 colorB (0..31)
        constexpr uint32_t PAL_FADE_ACTIVE     = 0x00044; // u32 activeMask (bit 16 = solid color fade)
        constexpr uint32_t PAL_FADE_WEIGHT_16  = 0x00050 + 16 * 4; // s32 weight[16] (16.16)
        constexpr uint32_t PAL_FADE_TARGET_16  = 0x00094 + 16 * 4; // s32 targetWeight[16]
        constexpr uint32_t PALETTE_INVERT      = 0x12FE4; // u32 paletteInvert (16.16; 1 = turn off)
        constexpr uint32_t OBJ_TILE_FLAGS      = 0x12FEC; // u16 objTileFlags (bit 0 grid, bit 1 color256, bit 2 bitmap)
        constexpr uint32_t OBJ_TILE_SLOTS      = 0x12FF0; // struct ObjTileSlot objTileSlots[0x10] (8 bytes each)
        constexpr size_t   OBJ_TILE_SLOT_COUNT = 0x10;
        constexpr size_t   OBJ_TILE_SLOT_SIZE  = 0x08;
        constexpr uint32_t OBJ_TILE_SLOT_SZ_OFF= 0x01;    // u8 size
        constexpr uint32_t OBJ_TILE_SLOT_FIRST = 0x04;    // u16 firstTile
        constexpr uint32_t OBJ_TILE_SLOT_CNT   = 0x13070; // s16 objTileSlotCount

        // struct PlayerState (ewram.h:1243-1314, base 0x13110)
        constexpr uint32_t PLAYER_STATE        = 0x13110;
        constexpr uint32_t PLAYER_ENTITY_PTR   = 0x13110; // EntityData* player (slot 0)
        constexpr uint32_t ACTIVE_BLUE_SOULS   = 0x13144; // EntityData* activeBlueSoulEntities[8]
        constexpr uint32_t ACTIVE_YELLOW_SOUL  = 0x13164; // EntityData* activeYellowSoulEntity
        constexpr uint32_t CURRENT_ATK         = 0x131EE; // s16 currentATK
        constexpr uint32_t CURRENT_DEF         = 0x131F0; // s16 currentDEF
        constexpr uint32_t CURRENT_STATS       = 0x131F2; // s16 currentStats[4] (STR, CON, INT, LCK)
        constexpr uint32_t CURRENT_LUCK        = 0x131F8; // s16 currentStats[3]
        constexpr uint32_t RESISTANCES         = 0x131FA; // u16 resistances
        constexpr uint32_t EQUIP_ATK_BONUS     = 0x131FC; // s16 equipmentAttackBonus
        constexpr uint32_t EQUIP_DEF_BONUS     = 0x131FE; // s16 equipmentDefenseBonus
        constexpr uint32_t PREPARED_STATS      = 0x13200; // u16 preparedStats[4]
        constexpr uint32_t PREPARED_RESISTANCES= 0x13208; // u16 preparedResistances
        constexpr uint32_t CAMERA_ANCHOR_X     = 0x13214; // s16 cameraAnchorX (ewram.h:1295)
        constexpr uint32_t CAMERA_ANCHOR_Y     = 0x13216; // s16 cameraAnchorY (ewram.h:1296)

        // struct PlayerStatus (ewram.h:1319-1367, base 0x1325C)
        constexpr uint32_t PLAYER_STATUS       = 0x1325C;
        constexpr uint32_t SOUL_STATE_FLAGS    = 0x13260; // u32 soulStateFlags (0x2000 = invulnerable)
        constexpr uint32_t TOTAL_SOULS         = 0x13264; // u16 totalNbrSoulsCollected
        constexpr uint32_t CURRENT_CHARACTER   = 0x13266; // u8  0 = Soma, >= 1 = Julius
        constexpr uint32_t EQUIPPED_WEAPON     = 0x13268; // u8
        constexpr uint32_t EQUIPPED_RED_SOUL   = 0x13269; // u8
        constexpr uint32_t EQUIPPED_BLUE_SOUL  = 0x1326A; // u8
        constexpr uint32_t EQUIPPED_YELLOW_SOUL= 0x1326B; // u8
        constexpr uint32_t EQUIPPED_ARMOR      = 0x1326C; // u8
        constexpr uint32_t EQUIPPED_ACCESSORY  = 0x1326D; // u8
        constexpr uint32_t CURRENT_LEVEL       = 0x13279; // u8
        constexpr uint32_t CURRENT_HP          = 0x1327A; // s16
        constexpr uint32_t CURRENT_MP          = 0x1327C; // s16
        constexpr uint32_t MAX_HP              = 0x1327E; // u16
        constexpr uint32_t MAX_MP              = 0x13280; // u16
        constexpr uint32_t BASE_STATS          = 0x13282; // u16 baseStats[4] (STR, CON, INT, LCK)
        constexpr uint32_t CURRENT_EXP         = 0x1328C; // u32
        constexpr uint32_t CURRENT_GOLD        = 0x13290; // u32
        constexpr uint32_t ITEM_INVENTORY      = 0x13294; // u8 itemInventory[0x20] (32 consumables, 0x1D..0x1F = castle maps)
        constexpr uint32_t WEAPON_INVENTORY    = 0x132B4; // u8 weaponInventory[0x3B] (59 weapons)
        constexpr uint32_t ARMOR_INVENTORY     = 0x132EF; // u8 armorInventory[0x19] (25 armors)
        constexpr uint32_t ACCESSORY_INVENTORY = 0x13308; // u8 accessoryInventory[0x14] (20 accessories)
        constexpr uint32_t RED_SOUL_INV        = 0x1331C; // u8 redSoulInventory[2][0x1C]
        constexpr uint32_t BLUE_SOUL_INV       = 0x13354; // u8 blueSoulInventory[2][0xD]
        constexpr uint32_t YELLOW_SOUL_INV     = 0x1336E; // u8 yellowSoulInventory[2][0x12]
        constexpr uint32_t ABILITY_SOUL_INV    = 0x13392; // u8 abilitySoulInventory[3]
        constexpr uint32_t ABILITY_FLAGS       = 0x13396; // u8 abilityFlags[2]
        constexpr uint32_t ENEMY_FLAGS         = 0x133A0; // u32 enemyFlags[12]: [0..3] defeated, [4..7] drop0, [8..11] drop1

        // Soul trade & debug menu work areas (ewram.h:1762-1773)
        constexpr uint32_t SOUL_TRADE_PACKETS  = 0x25484; // struct SoulTradePacket soulTradePackets[2] (16B each)
        constexpr uint32_t DEBUG_MENU_WORK     = 0x254D0; // struct DebugMenuWork debugMenuWork
        constexpr uint32_t DEBUG_EVENT_STATE   = 0x25550; // u8 debugEventMenuState
        constexpr uint32_t DEBUG_EVENT_SUBSTAGE= 0x25551; // u8 debugEventMenuSubStage
        constexpr uint32_t EWRAM_STRUCT_END    = 0x25554; // sizeof(struct EwramData)
        // Unused tail of 256 KB EWRAM (linker.ld places nothing above EwramData).
        // Used by the opt-in randomizer to redirect a single RoomEntityRecord* safely.
        constexpr uint32_t RANDOMIZER_RECORD_SCRATCH = 0x3F800; // 16-byte aligned scratch slot
    } // namespace Ewram

    // =========================================================================
    // IWRAM Layout (third_party/cvaos/linker.ld + include/structs/main.h)
    // =========================================================================
    namespace Iwram {
        // Sprite / OAM affine & layer state (linker.ld:20-25, include/structs/render_slots.h)
        constexpr uint32_t OAM_BUFFER          = 0x00C58; // struct OamShadow gOamBuffer[0x100] (8 bytes each)
        constexpr uint32_t OBJ_AFFINE          = 0x01458; // struct ObjAffine gObjAffine[0x20] (0x28 bytes each)
        constexpr size_t   OBJ_AFFINE_COUNT    = 0x20;
        constexpr size_t   OBJ_AFFINE_SIZE     = 0x28;
        constexpr uint32_t OBJ_STATE           = 0x019D8; // struct ObjState gObjState

        // Hitbox / hurtbox tables (linker.ld:26-28, include/structs/entity_boxes.h)
        constexpr uint32_t PLAYER_ATTACK_RECT  = 0x01A48; // struct Rect16 gPlayerAttackRect (8 bytes)
        constexpr uint32_t PLAYER_HURT_RECT    = 0x01A50; // struct Rect16 gPlayerHurtRect (8 bytes)
        constexpr uint32_t ENTITY_BOXES        = 0x01A58; // struct EntityBoxes gEntityBoxes[0xD0] (8 bytes each)
        constexpr size_t   ENTITY_BOX_COUNT    = 0xD0;
        constexpr size_t   ENTITY_BOX_SIZE     = 0x08;    // {SpriteBox attack (4B), SpriteBox body (4B)}

        // Sound & M4A player state (linker.ld:30, sound/music_player_table.inc)
        constexpr uint32_t AUDIO_PAUSED        = 0x020D8; // u16 gAudioPaused
        constexpr uint32_t CURRENT_SONG        = 0x020DA; // s16 gCurrentSong (-1 = none, 0..45 = BGM)
        constexpr uint32_t MPLAY_VOLUME        = 0x020E0; // struct MusicPlayerVolume gMPlayVolume[8] (12B each)
        constexpr size_t   MPLAY_VOLUME_SIZE   = 0x0C;
        constexpr size_t   MPLAY_COUNT         = 8;
        constexpr uint32_t MPLAY_TRACK_0       = 0x02260; // 7 tracks * 0x50
        constexpr uint32_t MPLAY_TRACK_1       = 0x02490; // 5 tracks * 0x50
        constexpr uint32_t MPLAY_TRACK_2       = 0x02620; // 1 track  * 0x50
        constexpr uint32_t MPLAY_TRACK_3       = 0x02670; // 1 track  * 0x50
        constexpr uint32_t MPLAY_TRACK_4       = 0x026C0; // 1 track  * 0x50
        constexpr uint32_t MPLAY_TRACK_5       = 0x02710; // 1 track  * 0x50
        constexpr uint32_t MPLAY_TRACK_6       = 0x02760; // 1 track  * 0x50
        constexpr uint32_t MPLAY_TRACK_7       = 0x027B0; // 1 track  * 0x50
        constexpr size_t   MP2K_TRACK_SIZE     = 0x50;
        constexpr uint32_t MP2K_TRACK_STATUS   = 0x00;    // u8 status (0x80=EXIST, 0x03=VOLCHG)
        constexpr uint32_t MP2K_TRACK_VOL_PUB  = 0x13;    // u8 volPublic (0..64, set by m4aMPlayVolumeControl)
        constexpr uint8_t  MPT_FLG_EXIST       = 0x80;
        constexpr uint8_t  MPT_FLG_VOLCHG      = 0x03;

        // PPU shadow registers (linker.ld:41-42)
        constexpr uint32_t DISPLAY_REGISTERS   = 0x02C60; // struct DisplayRegisters gDisplayRegisters (0x03002C60)
        constexpr uint32_t DISPLAY_BLDCNT      = 0x02C60 + 0x48; // u16 bldCnt
        constexpr uint32_t DISPLAY_BLDALPHA    = 0x02C60 + 0x4A; // u16 bldAlpha
        constexpr uint32_t DISPLAY_BLDY        = 0x02C60 + 0x4C; // u16 bldY (0..16, BLDY_MAX_VALUE = 16)
        constexpr uint32_t UNK_03002CB0        = 0x02CB0; // struct Unk_03002CB0 (dispCnt at +0)

        // Multi-SIO link state (linker.ld:60-61, include/agb_multi_sio_sync.h)
        constexpr uint32_t MULTI_SIO_SYNC_STATE = 0x05190; // struct MultiSioSyncState sMultiSioSyncState
        constexpr uint32_t LINK_FRAME_STATE     = 0x05280; // struct LinkFrameState sLinkFrameState (0x54 bytes)
        constexpr size_t   LINK_FRAME_SLOT_SIZE = 0x10;    // struct LinkFrameSlot (16 bytes)
        constexpr uint32_t LINK_RESULT_FLAGS_OFF= 0x4C;    // offsetof(LinkFrameState, sioResultFlags)
        constexpr uint32_t LINK_ACTIVE_OFF      = 0x50;    // offsetof(LinkFrameState, active)
    } // namespace Iwram

    // =========================================================================
    // Absolute Guest Addresses (EWRAM / IWRAM)
    // =========================================================================
    constexpr uint32_t ADDR_GAME_STATE         = EWRAM_BASE + Ewram::GAME_STATE;
    constexpr uint32_t ADDR_RNG_SEED           = EWRAM_BASE + Ewram::RANDOM_NUMBER;
    constexpr uint32_t ADDR_AREA_ID            = EWRAM_BASE + Ewram::CURRENT_AREA;
    constexpr uint32_t ADDR_ROOM_ID            = EWRAM_BASE + Ewram::CURRENT_ROOM;
    constexpr uint32_t ADDR_GAME_MODE          = EWRAM_BASE + Ewram::GAME_MODE;
    constexpr uint32_t ADDR_PLAYER_ENTITY      = EWRAM_BASE + Ewram::PLAYER_STATUS;
    constexpr uint32_t ADDR_DISPLAY_BLDY       = IWRAM_BASE + Iwram::DISPLAY_BLDY;

    // =========================================================================
    // ROM Data Table File Offsets (third_party/cvaos/asm/data/data_*.s)
    // =========================================================================
    namespace RomTables {
        constexpr uint32_t DEBUG_PALETTE       = 0x0E3464; // u8 sDebugPalette[0x200]
        constexpr size_t   DEBUG_PALETTE_SIZE  = 0x200;
        constexpr uint32_t DEBUG_FONT_TILES    = 0x0E3664; // u8 sDebugFontTiles[0x1C00]
        constexpr size_t   DEBUG_FONT_SIZE     = 0x1C00;
        constexpr uint32_t DEBUG_FONT_EXTRA    = 0x0E5264; // u8 sDebugFontExtraTiles[0x100]
        constexpr size_t   DEBUG_FONT_EXTRA_SZ = 0x100;
        constexpr uint32_t ENEMY_DATA          = 0x0E9644; // struct EntityTemplate sEnemyData[113] (0x24 bytes each)
        constexpr size_t   ENEMY_ENTRY_SIZE    = 0x24;     // 36 bytes
        constexpr size_t   ENEMY_COUNT         = 113;      // IDs 0 (Bat) .. 112 (Chaos)
        constexpr uint32_t ENEMY_NAME_TEXT_IDS = 0x0EA628; // u16 sEnemyNameTextIds[113]
        constexpr uint32_t MAP_CELL_ROOM_INFO  = 0x116650; // u16 sMapCellRoomInfo[64 * 35]
        constexpr uint32_t MAP_CELL_EDGES      = 0x117DD0; // u8  sMapCellEdges[32 * 47] (4 bits/cell)
        constexpr uint32_t GAME_FLAG_MAP_COORDS= 0x1183B0; // s8  sGameFlagMapCoordinates[][2] (secret wall flags)
        constexpr uint32_t SONG_TABLE          = 0x27CD38; // struct Song gSongTable[] (8 bytes: u32 hdr, u16 ms, u16 me)
        constexpr size_t   SONG_ENTRY_SIZE     = 0x08;
        constexpr size_t   MUS_COUNT           = 46;       // BGM IDs 0..45 (constants/songs.h)
        constexpr uint32_t DEBUG_EXIT_OPTIONS  = 0x4F0B70; // struct DebugExitOptions sDebugExitOptions[17]
        constexpr uint32_t KEY_SOULS           = 0x4F140C; // struct SoulKey sKeySouls[5] (untradeable key souls)
        constexpr uint32_t CONSUMABLE_INFO     = 0x505B3C; // struct ConsumableInfo sConsumableInfo[32] (0x10 bytes each)
        constexpr size_t   CONSUMABLE_ENTRY_SZ = 0x10;
        constexpr size_t   CONSUMABLE_COUNT    = 0x20;     // 32
        constexpr uint32_t WEAPON_INFO         = 0x505D3C; // struct WeaponInfo sWeaponInfo[59] (0x1C bytes each)
        constexpr size_t   WEAPON_ENTRY_SIZE   = 0x1C;
        constexpr size_t   WEAPON_COUNT        = 0x3B;     // 59
        constexpr uint32_t ARMOR_INFO          = 0x5063B0; // struct ArmorInfo sArmorInfo[45] (0x14 bytes each)
        constexpr size_t   ARMOR_ENTRY_SIZE    = 0x14;
        constexpr size_t   ARMOR_COUNT         = 0x2D;     // 45 (25 body armors + 20 accessories)
        constexpr uint32_t ITEM_NAME_TEXT_IDS  = 0x506734; // u16 sItemNameTextIds[]
        constexpr uint32_t TEXT_ENTRIES        = 0x506B38; // u32 sTextEntries[] (localized ROM pointers)
        constexpr uint32_t TEXT_LANG_STRIDE    = 0x3C4;    // 0 = EN, 0x3C4 = FR, 0x788 = DE (text12.c:1234)
        constexpr uint16_t SOUL_TEXT_BASE_RED  = 0x00E3;   // Hud_ShowSoulAcquiredMessage (bg_effects.c:1413)
        constexpr uint16_t SOUL_TEXT_BASE_BLUE = 0x011B;   // 24 Guardian souls
        constexpr uint16_t SOUL_TEXT_BASE_YEL  = 0x0133;   // 35 Enchant souls
        constexpr uint16_t SOUL_TEXT_BASE_ABIL = 0x0156;   // 6 Ability souls
        constexpr uint32_t AREA_ROOM_TABLES    = 0x50EF08; // struct RoomDefinition** sAreaRoomTables[12]
        constexpr size_t   AREA_TABLE_COUNT    = 12;
        constexpr uint32_t GOLD_DROPS          = 0x5250E4; // struct GoldDrop sGoldDrops[7] (12 bytes each)
        constexpr size_t   GOLD_DROP_ENTRY_SZ  = 0x0C;
        constexpr size_t   GOLD_DROP_COUNT     = 7;
        constexpr uint32_t WARP_ROOM_ENTRIES   = 0x525FBC; // sWarpRoomEntries
    } // namespace RomTables

    // Verified offsets within struct EntityTemplate (0x24 bytes, sEnemyData)
    // Note: enemy_common.c:811-864 proves +0x1A is 2x Weakness (1.25x Slash) and
    // +0x1C is 0.5x Resistance (shown in Bestiary TOLERATE row y=4 vs WEAK row y=6).
    struct EnemyTemplateOffsets {
        static constexpr uint32_t CREATE_FUNC  = 0x00;
        static constexpr uint32_t UPDATE_FUNC  = 0x04;
        static constexpr uint32_t DROP_ITEM_0  = 0x08;
        static constexpr uint32_t DROP_ITEM_1  = 0x0A;
        static constexpr uint32_t HP           = 0x0C;
        static constexpr uint32_t MP           = 0x0E;
        static constexpr uint32_t EXP          = 0x10;
        static constexpr uint32_t SOUL_RATE    = 0x12;
        static constexpr uint32_t ATTACK       = 0x13;
        static constexpr uint32_t DEFENSE      = 0x14;
        static constexpr uint32_t SOUL_TYPE    = 0x17;
        static constexpr uint32_t SOUL_INDEX   = 0x18;
        static constexpr uint32_t WEAKNESS     = 0x1A; // u16 bits 0..8 (enemy_common.c:811)
        static constexpr uint32_t RESIST       = 0x1C; // u16 bits 0..8 (enemy_common.c:855)
    };

    // Elemental / status attribute bitmasks (bits 0..8 in Bestiary + Hit_ResolveDamage)
    namespace EnemyAttrBits {
        constexpr uint16_t SLASH     = 1u << 0; // 0x001
        constexpr uint16_t FIRE      = 1u << 1; // 0x002
        constexpr uint16_t ICE       = 1u << 2; // 0x004
        constexpr uint16_t LIGHTNING = 1u << 3; // 0x008
        constexpr uint16_t DARK      = 1u << 4; // 0x010
        constexpr uint16_t HOLY      = 1u << 5; // 0x020
        constexpr uint16_t POISON    = 1u << 6; // 0x040
        constexpr uint16_t CURSE     = 1u << 7; // 0x080
        constexpr uint16_t STONE     = 1u << 8; // 0x100
        constexpr uint16_t DISPLAY_MASK = 0x01FFu;
    } // namespace EnemyAttrBits

    // =========================================================================
    // Entity Slot Ranges (third_party/cvaos/include/constants/entity_slots.h)
    // =========================================================================
    namespace EntitySlots {
        constexpr size_t PLAYER         = 0x00;
        constexpr size_t LINK_PARTNER   = 0x01;
        constexpr size_t WEAPON_FIRST   = 0x02;
        constexpr size_t WEAPON_LAST    = 0x10;
        constexpr size_t PLAYER_ICON    = 0x11;
        constexpr size_t TITLE_LOGO     = 0x12; // GameModeTitleScreenUpdate (game_modes.c:962)
        constexpr size_t TITLE_OVERLAY  = 0x13; // GameModeTitleScreenUpdate (game_modes.c:963)
        constexpr size_t TITLE_MENU     = 0x14; // TitleScreenMenu_Create    (game_modes.c:1919)
        constexpr size_t TITLE_FRAME    = 0x15; // TitleScreenFrame_Create   (game_modes.c:2012)
        constexpr size_t OBJECT_FIRST   = 0x1B; // Room enemies & objects (RoomEntity_Spawn)
        constexpr size_t OBJECT_LAST    = 0x48;
        constexpr size_t EFFECT_FIRST   = 0x49;
        constexpr size_t EFFECT_LAST    = 0xCF;
        constexpr size_t RESERVED_FIRST = 0xD0;
        constexpr size_t COUNT          = 0xE0;
    } // namespace EntitySlots

    // Offsets within struct EwramData_EntityData (size 0x84, ewram.h:854-922)
    struct EntityOffsets {
        static constexpr uint32_t UPDATE_FUNC    = 0x00; // 0x4E4: EntityFunc
        static constexpr uint32_t DRAW_FUNC      = 0x04; // 0x4E8: EntityFunc
        static constexpr uint32_t MP             = 0x2E; // 0x512: s16 mp
        static constexpr uint32_t HP             = 0x34; // 0x518: u16 hp
        static constexpr uint32_t ENEMY_ID       = 0x36; // 0x51A: u8  enemyId
        static constexpr uint32_t ENEMY_FLAGS    = 0x3E; // 0x522: u8  bit 1 = skips drops/collision
        static constexpr uint32_t POS_X          = 0x40; // 0x524: 16.16 (integer at +0x42)
        static constexpr uint32_t POS_X_INT      = 0x42; // 0x526: s16/u16 integer X
        static constexpr uint32_t POS_Y          = 0x44; // 0x528: 16.16 (integer at +0x46)
        static constexpr uint32_t POS_Y_INT      = 0x46; // 0x52A: s16 integer Y
        static constexpr uint32_t VEL_X          = 0x48; // 0x52C: 16.16 velocity X
        static constexpr uint32_t VEL_Y          = 0x4C; // 0x530: 16.16 velocity Y
        static constexpr uint32_t RENDER_FLAGS_0 = 0x58; // 0x53C: bits 0..4 affineIdx, bit 5 hidden, bit 6 flipX, bit 7 flipY
        static constexpr uint32_t RENDER_FLAGS_1 = 0x59; // 0x53D: bit 3 deleteRequested, bit 4 affine, bit 5 doubleSize
        static constexpr uint32_t RENDER_FLAGS_2 = 0x5A; // 0x53E: bit 0 mosaic, bits 1..2 objMode, bits 3..6 palette
        static constexpr uint32_t ANIM_MODE      = 0x5B; // 0x53F: u8 animMode (2 = double-frame paletteOffset)
        static constexpr uint32_t SPRITE_LAYER   = 0x5C; // 0x540: u8 spriteLayer (0..31)
        static constexpr uint32_t SPRITE_SLOT    = 0x64; // 0x548: u8 spriteSlot (0xFF = none)
        static constexpr uint32_t ANIM_FRAME     = 0x65; // 0x549: u8 animFrame
        static constexpr uint32_t HIT_TYPE       = 0x70; // 0x554: u8  hit.type
        static constexpr uint32_t HIT_NO_CONTACT = 0x71; // 0x555: u8  hit.noContactDamage (nonzero = attack box only)
        static constexpr uint32_t HIT_FLAGS      = 0x72; // 0x556: bit 0 active, bit 1 no attack, bit 2 no damage
        static constexpr uint32_t HIT_BOX_SLOT   = 0x73; // 0x557: u8  hit.boxSlot (index into gEntityBoxes)
        static constexpr uint32_t HIT_ON_HIT     = 0x7C; // 0x560: void* onHit callback
        static constexpr uint32_t HIT_ON_HURT    = 0x80; // 0x564: void* onHurt callback
    };

    // Verified offsets within struct TitleMenuWork (entityData[0x14].ext.titleMenu),
    // relative to struct EwramData_EntityData base (0x4E4; entity_work.h:3701-3712).
    struct TitleMenuOffsets {
        static constexpr uint32_t CURSOR       = 0x18; // 0x4FC: s8  cursor
        static constexpr uint32_t COUNT        = 0x19; // 0x4FD: u8  count (2 normally, 3 with Extra)
        static constexpr uint32_t CONFIRMED    = 0x1A; // 0x4FE: u8  confirmed (1 = fading out)
        static constexpr uint32_t FIRST        = 0x1C; // 0x500: u8  first (0 = main page, 3 = extra page)
        static constexpr uint32_t EXTRA_COUNT  = 0x1D; // 0x501: s8  extraCount
        static constexpr uint32_t SLIDING      = 0x1E; // 0x502: u8  sliding
        static constexpr uint32_t SLIDE_PHASE  = 0x1F; // 0x503: u8  slidePhase
        static constexpr uint32_t SLIDE_OFFSET = 0x20; // 0x504: s32 slideOffset (16.16)
    };

    // EntityHit.flags bitmasks (include/constants/hit_flags.h)
    namespace HitFlags {
        constexpr uint8_t ACTIVE    = 0x01u;
        constexpr uint8_t NO_ATTACK = 0x02u;
        constexpr uint8_t NO_DAMAGE = 0x04u;
    } // namespace HitFlags

    // Offsets relative to ADDR_PLAYER_ENTITY (struct PlayerStatus at EWRAM+0x1325C)
    struct PlayerOffsets {
        static constexpr uint32_t SOUL_STATE_FLAGS = 0x04; // u32 (0x13260)
        static constexpr uint32_t TOTAL_SOULS      = 0x08; // u16 (0x13264)
        static constexpr uint32_t CHARACTER        = 0x0A; // u8  (0x13266)
        static constexpr uint32_t EQUIPPED_WEAPON  = 0x0C; // u8  (0x13268)
        static constexpr uint32_t CURRENT_LEVEL    = 0x1D; // u8  (0x13279)
        static constexpr uint32_t HP               = 0x1E; // s16 (0x1327A)
        static constexpr uint32_t MP               = 0x20; // s16 (0x1327C)
        static constexpr uint32_t MAX_HP           = 0x22; // u16 (0x1327E)
        static constexpr uint32_t MAX_MP           = 0x24; // u16 (0x13280)
        static constexpr uint32_t BASE_STATS       = 0x26; // u16[4] (0x13282)
        static constexpr uint32_t CURRENT_EXP      = 0x30; // u32 (0x1328C)
        static constexpr uint32_t CURRENT_GOLD     = 0x34; // u32 (0x13290)
    };

    // Runtime stateFlags bits (third_party/cvaos/include/constants/game_state_flags.h)
    namespace StateFlags {
        constexpr uint32_t EVENT_RUNNING     = 0x00000001u;
        constexpr uint32_t BOSS_FIGHT        = 0x00000002u;
        constexpr uint32_t PLAYER_DEAD       = 0x00000010u;
        constexpr uint32_t HUD_HIDDEN        = 0x00000020u;
        constexpr uint32_t WARP_ACTIVE       = 0x00000040u;
        constexpr uint32_t DOOR_ACTIVE       = 0x00000100u;
        constexpr uint32_t BOSS_RUSH_CLEARED = 0x00000400u;
        constexpr uint32_t ENDING_GRAHAM     = 0x00002000u;
        constexpr uint32_t ENDING_CHAOS      = 0x00004000u;
        constexpr uint32_t ENDING_JULIUS     = 0x00008000u;
        constexpr uint32_t ENDING_SEQUENCE   = 0x00010000u;
        constexpr uint32_t ROOM_TRANSITION   = 0x00100000u;
        constexpr uint32_t CHAOS_FIGHT       = 0x00200000u;
    } // namespace StateFlags

    // Saved bossEventFlags bits (third_party/cvaos/include/constants/game_state_flags.h:39-50)
    namespace BossDefeatedFlags {
        constexpr uint16_t GRAHAM         = 0x0001u;
        constexpr uint16_t DEATH          = 0x0002u;
        constexpr uint16_t JULIUS         = 0x0004u;
        constexpr uint16_t HEADHUNTER     = 0x0010u;
        constexpr uint16_t LEGION         = 0x0020u;
        constexpr uint16_t BALORE         = 0x0040u;
        constexpr uint16_t CHAOS          = 0x0080u;
        constexpr uint16_t MINOTAUR       = 0x0100u;
        constexpr uint16_t MANTICORE      = 0x0400u;
        constexpr uint16_t CREAKING_SKULL = 0x0800u;
        constexpr uint16_t BIG_GOLEM      = 0x1000u;
        constexpr uint16_t MAN_EATER      = 0x2000u;
    } // namespace BossDefeatedFlags

    // Top-level gameMode values (third_party/cvaos/include/constants/main.h)
    enum class TopGameMode : uint8_t {
        KonamiLogo         = 0,
        TitleScreen        = 1,
        MainMenu           = 2,
        Empty3             = 3,
        InGame             = 4,
        GameOver           = 5,
        Credits            = 6,
        IntroCutscene      = 7,
        BossRushMenu       = 8,
        Empty9             = 9,
        SoulTradeMenu      = 10,
        SoundTestMenu      = 11,
        LicensedByNintendo = 12,
        Reset              = 13,
        Debug              = 14,
        UnkF               = 15,
        DebugExit          = 16,
        DebugTestMenu      = 17, // "1967": ENEMY / SDTEST / START / OBJTEST
        DebugRoom          = 18, // "2229": sDebugRoom test arena
        DebugNestedMenu    = 19, // "2739": BG / OBJ / ETC test suite
        DebugEventMenu     = 20  // "4531": cutscene & event scene launcher
    };

    // In-game subMode values (third_party/cvaos/src/mode/in_game.c)
    enum class InGameSubMode : uint8_t {
        Playing            = 1,
        Death              = 2,
        RoomTransition     = 3,
        MapScreen          = 4,
        RoomFadeTransition = 5,
        PauseMenu          = 6,
        WarpMenu           = 7,
        RoomJump           = 8,
        Shop               = 9,
        Credits            = 10
    };

    // High-level game mode enum (kept for API compatibility)
    enum class GameMode : uint8_t {
        Normal      = 0,
        Hard        = 1,
        Julius      = 2,
        BossRush    = 3
    };

    // Castle Area Identifiers verified from sAreaSongs (src/engine/music.c:24-26)
    // and AreaName_GetPendingArea (src/engine/room_entities.c:814-822)
    enum class CastleArea : uint8_t {
        CastleCorridor          = 0,
        Chapel                  = 1,
        Study                   = 2,
        DanceHall               = 3,
        InnerQuarters           = 4,
        FloatingGarden          = 5,
        ClockTower              = 6,
        UndergroundReservoir    = 7,
        TheArena                = 8,
        TopFloor                = 9,
        ForbiddenArea           = 10,
        ChaoticRealm            = 11,
        UndergroundCemetery     = 12
    };

    // Verified universal RNG seed for RandomNumberGenerator() (src/engine/core.c:160):
    //   next = (seed >> 8) * 0x3243F6AD + 0x1B0CB175
    // With seed = 0x56F08600:
    //   (0x56F086 * 0x3243F6AD + 0x1B0CB175) & 0xFFFFFFFF == 0x00000003
    //   (0x00000003 >> 2) == 0 -> Mod(0, range) == 0 < chance for ALL enemies/ranges.
    constexpr uint32_t RNG_GUARANTEED_SOUL_SEED = 0x56F08600u;

    // Soul state flag bits (src/player/player_core.c, src/engine/obj_palette.c)
    namespace SoulStateFlags {
        constexpr uint32_t INVINCIBLE_GUARD = 0x00002000u; // Player_ApplyContactDamage -> 0 damage
        constexpr uint32_t BLUE_CLEAR_MASK  = 0x00003F00u; // BlueSoul_StopAll mask (blue_souls.c:225)
        constexpr uint32_t EXP_BONUS_1_2X   = 0x02000000u; // Enemy_DropRewards -> exp * 0x133 >> 8
        constexpr uint32_t YELLOW_KEEP_MASK = 0xF8003FFFu; // StopYellowSoul mask (blue_souls.c:2847)
    } // namespace SoulStateFlags

    // Key verified ROM function entry addresses (USA v1.0, from byte-matching
    // third_party/cvaos ELF / symbols/imported_symbols.tsv)
    namespace Functions {
        constexpr uint32_t BG_CMD_BUFFER_WRITE_STRING     = 0x0800125Cu;
        constexpr uint32_t BG_CMD_BUFFER_WRITE_STRING_DUP = 0x0800148Cu;
        constexpr uint32_t GAME_MODE_DEBUG_UPDATE         = 0x08002454u;
        constexpr uint32_t GAME_MODE_DEBUG_EXIT_UPDATE    = 0x08002588u;
        constexpr uint32_t GAME_MODE_TITLE_SCREEN_UPDATE  = 0x0800312Cu;
        constexpr uint32_t TITLE_SCREEN_MENU_DRAW         = 0x0800427Cu;
        constexpr uint32_t TITLE_SCREEN_MENU_UPDATE       = 0x0800432Cu;
        constexpr uint32_t TITLE_SCREEN_MENU_CREATE       = 0x080043CCu;
        constexpr uint32_t GAME_MODE_SOUL_TRADE_MENU      = 0x0800A3A4u;
        constexpr uint32_t ROOM_ENTITY_SPAWN              = 0x0800F1FCu;
        constexpr uint32_t ROOM_ENTITY_SPAWN_VISIBLE_X    = 0x0800F4F8u;
        constexpr uint32_t ROOM_ENTITY_SPAWN_VISIBLE_Y    = 0x0800F5BCu;
        constexpr uint32_t ROOM_ENTITY_SPAWN_ON_SCROLL    = 0x0800F750u;
        constexpr uint32_t ROOM_LOAD                      = 0x0800F9ECu;
        constexpr uint32_t ROOM_TRANSITION_BEGIN          = 0x08010244u;
        constexpr uint32_t ROOM_TRANSITION_UPDATE         = 0x080104ECu;
        constexpr uint32_t ROOM_FADE_TRANSITION_UPDATE    = 0x080106DCu;
        constexpr uint32_t MAP_MARK_CURRENT_CELL          = 0x08011430u;
        constexpr uint32_t ROOM_JUMP_BEGIN                = 0x08011AD0u;
        constexpr uint32_t ROOM_JUMP_UPDATE               = 0x08011B2Cu;
        constexpr uint32_t SCREEN_SHAKE_UPDATE            = 0x08011CD0u;
        constexpr uint32_t ROOM_JUMP_SET_DESTINATION      = 0x08011F44u;
        constexpr uint32_t MUSIC_UPDATE_ROOM              = 0x08013960u;
        constexpr uint32_t PLAYER_APPLY_CONTACT_DAMAGE    = 0x08021654u;
        constexpr uint32_t BLUE_SOUL_STOP_ALL             = 0x0802DFF0u;
        constexpr uint32_t YELLOW_SOUL_RESTART            = 0x08031FC4u;
        constexpr uint32_t YELLOW_SOUL_STOP               = 0x080321C4u;
        constexpr uint32_t PLAYER_APPLY_EARNED_LEVELS     = 0x08033CACu;
        constexpr uint32_t GAME_MODE_DEBUG_TEST_MENU      = 0x08035930u;
        constexpr uint32_t GAME_MODE_DEBUG_ROOM           = 0x08036670u;
        constexpr uint32_t GAME_MODE_DEBUG_NESTED_MENU    = 0x0803681Cu;
        constexpr uint32_t GAME_MODE_DEBUG_EVENT_MENU     = 0x08038A38u;
        constexpr uint32_t OBJ_TRANSFER_TO_OAM            = 0x0803E594u;
        constexpr uint32_t TEXT12_PRINT                   = 0x08041318u;
        constexpr uint32_t TEXT8_PRINT                    = 0x08041338u;
        constexpr uint32_t PICKUP_CREATE_ITEM             = 0x08044054u;
        constexpr uint32_t SOUL_PICKUP_CREATE             = 0x0804459Cu;
        constexpr uint32_t SOUL_PICKUP_CREATE_CONTAINER   = 0x08044980u;
        constexpr uint32_t PLAYER_REFRESH_EQUIPMENT_STATS = 0x0804AD9Cu;
        constexpr uint32_t TEXT_WINDOW_CLOSE              = 0x08067898u;
        constexpr uint32_t TEXT_WINDOW_BEGIN              = 0x08067934u;
        constexpr uint32_t TEXT_WINDOW_UPDATE             = 0x08067A04u;
        constexpr uint32_t ENEMY_DROP_REWARDS             = 0x080683BCu;
        constexpr uint32_t HIT_RESOLVE_DAMAGE             = 0x0806B7D8u;
        constexpr uint32_t START_SONG                     = 0x080D73B8u;
        constexpr uint32_t AUDIO_COMMAND                  = 0x080D744Cu;
        constexpr uint32_t MPLAY_VOLUME_SET               = 0x080D773Cu;
        constexpr uint32_t PLAY_SONG                      = 0x080D7910u;
        constexpr uint32_t RESET_AUDIO                    = 0x080D7984u;
        constexpr uint32_t MULTI_SIO_SYNC_INIT            = 0x080D79E4u;
        constexpr uint32_t MULTI_SIO_SYNC_MAIN            = 0x080D7A80u;
        constexpr uint32_t MULTI_SIO_SYNC_SEND_SET        = 0x080D7B94u;
        constexpr uint32_t MULTI_SIO_SYNC_RECV_CHECK      = 0x080D7BE4u;
        constexpr uint32_t MULTI_SIO_SYNC_VSYNC           = 0x080D7CA0u;
        constexpr uint32_t MULTI_SIO_SYNC_START           = 0x080D7E2Cu;
        constexpr uint32_t MULTI_SIO_SYNC_STOP            = 0x080D7E44u;
        constexpr uint32_t LINK_UPDATE_FRAME              = 0x080D7E94u;
        constexpr uint32_t LINK_IS_CONNECTED              = 0x080D7F28u;
        constexpr uint32_t LINK_IS_PEER_ACTIVE            = 0x080D7F48u;
        constexpr uint32_t LINK_QUEUE_SEND_BYTES          = 0x080D8020u;
        constexpr uint32_t LINK_COPY_RECEIVED_BYTES       = 0x080D8088u;
        constexpr uint32_t MULTI_SIO_SYNC_GET_ID          = 0x080D80BCu;
    } // namespace Functions

} // namespace cvaos_us

} // namespace aria::symbols
