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
        constexpr uint32_t CURRENT_AREA        = 0x0009E; // u8  gameState.currentArea
        constexpr uint32_t CURRENT_ROOM        = 0x0009F; // u8  gameState.currentRoom
        constexpr uint32_t DIFFICULTY_BYTE     = 0x000A1; // low nibble gameCleared, high nibble difficultyMode
        constexpr uint32_t IN_GAME_TIMER       = 0x000AC; // u32 gameState.inGameTimer
        constexpr uint32_t MAP_CELLS           = 0x000B4; // struct MapCellBits mapCells[2][40] (size 8 each)
        constexpr uint32_t GAME_FLAGS          = 0x0033C; // u32 gameFlags[8] (256 story/event flags)
        constexpr uint32_t ACTIVATED_WARP_FLAGS= 0x00378; // u32 activatedWarpFlags[1]
        constexpr uint32_t BOSS_EVENT_FLAGS    = 0x0037E; // u16 bossEventFlags (BOSS_DEFEATED_*)
        constexpr uint32_t CONVERSATION_TEXT   = 0x0040C; // u8* gameState.conversationText
        constexpr uint32_t TEXT_WINDOW_STATE   = 0x00414; // low nibble textWindowState, high nibble labelId
        constexpr uint32_t TEXT_CHAR_TIMER     = 0x00415; // u8  gameState.textCharacterTimer
        constexpr uint32_t TEXT_CHAR_DELAY     = 0x00416; // u8  gameState.textCharacterDelay (0 = instant text)
        constexpr uint32_t TEXT_WINDOW_PAUSE   = 0x00417; // u8  gameState.textWindowPause
        constexpr uint32_t CONVERSATION_OFFSET = 0x00418; // u16 gameState.conversationTextOffset
        constexpr uint32_t STATE_FLAGS         = 0x0042C; // u32 gameState.stateFlags (STATE_*)
        constexpr uint32_t TIME_STOP_TIMER     = 0x004BE; // s16 gameState.timeStopTimer
        constexpr uint32_t SCREEN_SHAKE_PRIO   = 0x004C0; // u8  gameState.screenShakePriority
        constexpr uint32_t SCREEN_SHAKE_TIMER  = 0x004C1; // u8  gameState.screenShakeTimer
        constexpr uint32_t SCREEN_SHAKE_X      = 0x004C2; // s8  gameState.screenShakeComponentX
        constexpr uint32_t SCREEN_SHAKE_Y      = 0x004C3; // s8  gameState.screenShakeComponentY
        constexpr uint32_t BOSS_RUSH_FLAGS     = 0x004CC; // bits 0..1 bossRushMode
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

        // struct PlayerState (ewram.h:1243-1314, base 0x13110)
        constexpr uint32_t PLAYER_STATE        = 0x13110;
        constexpr uint32_t PLAYER_ENTITY_PTR   = 0x13110; // EntityData* player (slot 0)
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
    } // namespace Ewram

    // =========================================================================
    // IWRAM Layout (third_party/cvaos/linker.ld + include/structs/main.h)
    // =========================================================================
    namespace Iwram {
        constexpr uint32_t DISPLAY_REGISTERS   = 0x02C60; // struct DisplayRegisters gDisplayRegisters (0x03002C60)
        constexpr uint32_t DISPLAY_BLDCNT      = 0x02C60 + 0x48; // u16 bldCnt
        constexpr uint32_t DISPLAY_BLDALPHA    = 0x02C60 + 0x4A; // u16 bldAlpha
        constexpr uint32_t DISPLAY_BLDY        = 0x02C60 + 0x4C; // u16 bldY (0..16, BLDY_MAX_VALUE = 16)
        constexpr uint32_t UNK_03002CB0        = 0x02CB0; // struct Unk_03002CB0 (dispCnt at +0)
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
        constexpr uint32_t ENEMY_DATA          = 0x0E9644; // struct EntityTemplate sEnemyData[113] (0x24 bytes each)
        constexpr size_t   ENEMY_ENTRY_SIZE    = 0x24;     // 36 bytes
        constexpr size_t   ENEMY_COUNT         = 113;      // IDs 0 (Bat) .. 112 (Chaos)
        constexpr uint32_t ENEMY_NAME_TEXT_IDS = 0x0EA628; // u16 sEnemyNameTextIds[113]
        constexpr uint32_t MAP_CELL_ROOM_INFO  = 0x116650; // u16 sMapCellRoomInfo[64 * 35]
        constexpr uint32_t WEAPON_INFO         = 0x505D3C; // struct WeaponInfo sWeaponInfo[59] (0x1C bytes each)
        constexpr size_t   WEAPON_ENTRY_SIZE   = 0x1C;
        constexpr size_t   WEAPON_COUNT        = 0x3B;     // 59
        constexpr uint32_t ARMOR_INFO          = 0x5063B0; // struct ArmorInfo sArmorInfo[45] (0x14 bytes each)
        constexpr size_t   ARMOR_ENTRY_SIZE    = 0x14;
        constexpr size_t   ARMOR_COUNT         = 0x2D;     // 45 (25 body armors + 20 accessories)
        constexpr uint32_t ITEM_NAME_TEXT_IDS  = 0x506734; // u16 sItemNameTextIds[]
        constexpr uint32_t TEXT_ENTRIES        = 0x506B38; // u32 sTextEntries[] (localized ROM pointers)
        constexpr uint32_t TEXT_LANG_STRIDE    = 0x3C4;    // 0 = EN, 0x3C4 = FR, 0x788 = DE (text12.c:1234)
    } // namespace RomTables

    // =========================================================================
    // Entity Slot Ranges (third_party/cvaos/include/constants/entity_slots.h)
    // =========================================================================
    namespace EntitySlots {
        constexpr size_t PLAYER         = 0x00;
        constexpr size_t LINK_PARTNER   = 0x01;
        constexpr size_t WEAPON_FIRST   = 0x02;
        constexpr size_t WEAPON_LAST    = 0x10;
        constexpr size_t PLAYER_ICON    = 0x11;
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
        static constexpr uint32_t RENDER_FLAGS_1 = 0x59; // 0x53D: bit 3 = deleteRequested
        static constexpr uint32_t HIT_FLAGS      = 0x72; // 0x556: bit 0 active, bit 2 cannot be hit
        static constexpr uint32_t HIT_ON_HURT    = 0x80; // 0x564: void* onHurt callback
    };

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
        constexpr uint32_t ENDING_SEQUENCE   = 0x00010000u;
        constexpr uint32_t ROOM_TRANSITION   = 0x00100000u;
        constexpr uint32_t CHAOS_FIGHT       = 0x00200000u;
    } // namespace StateFlags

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
        SoulTradeMenu      = 10,
        SoundTestMenu      = 11,
        LicensedByNintendo = 12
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
        constexpr uint32_t EXP_BONUS_1_2X   = 0x02000000u; // Enemy_DropRewards -> exp * 0x133 >> 8
        constexpr uint32_t YELLOW_KEEP_MASK = 0xF8003FFFu; // StopYellowSoul mask (blue_souls.c:2847)
    } // namespace SoulStateFlags

    // Key verified ROM function entry addresses (USA v1.0, from byte-matching
    // third_party/cvaos ELF / symbols/imported_symbols.tsv)
    namespace Functions {
        constexpr uint32_t BG_CMD_BUFFER_WRITE_STRING     = 0x0800125Cu;
        constexpr uint32_t BG_CMD_BUFFER_WRITE_STRING_DUP = 0x0800148Cu;
        constexpr uint32_t ROOM_TRANSITION_BEGIN          = 0x08010244u;
        constexpr uint32_t ROOM_TRANSITION_UPDATE         = 0x080104ECu;
        constexpr uint32_t ROOM_FADE_TRANSITION_UPDATE    = 0x080106DCu;
        constexpr uint32_t MAP_MARK_CURRENT_CELL          = 0x08011430u;
        constexpr uint32_t SCREEN_SHAKE_UPDATE            = 0x08011CD0u;
        constexpr uint32_t MUSIC_UPDATE_ROOM              = 0x08013960u;
        constexpr uint32_t PLAYER_APPLY_CONTACT_DAMAGE    = 0x08021654u;
        constexpr uint32_t BLUE_SOUL_STOP_ALL             = 0x0802DFF0u;
        constexpr uint32_t YELLOW_SOUL_RESTART            = 0x08031FC4u;
        constexpr uint32_t YELLOW_SOUL_STOP               = 0x080321C4u;
        constexpr uint32_t PLAYER_APPLY_EARNED_LEVELS     = 0x08033CACu;
        constexpr uint32_t TEXT12_PRINT                   = 0x08041318u;
        constexpr uint32_t TEXT8_PRINT                    = 0x08041338u;
        constexpr uint32_t SOUL_PICKUP_CREATE             = 0x0804459Cu;
        constexpr uint32_t PLAYER_REFRESH_EQUIPMENT_STATS = 0x0804AD9Cu;
        constexpr uint32_t TEXT_WINDOW_CLOSE              = 0x08067898u;
        constexpr uint32_t TEXT_WINDOW_BEGIN              = 0x08067934u;
        constexpr uint32_t TEXT_WINDOW_UPDATE             = 0x08067A04u;
        constexpr uint32_t ENEMY_DROP_REWARDS             = 0x080683BCu;
        constexpr uint32_t HIT_RESOLVE_DAMAGE             = 0x0806B7D8u;
        constexpr uint32_t PLAY_SONG                      = 0x080D7910u;
    } // namespace Functions

} // namespace cvaos_us

} // namespace aria::symbols
