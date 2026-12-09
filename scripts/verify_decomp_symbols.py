#!/usr/bin/env python3
"""verify_decomp_symbols.py — Cross-check AriaRecomp's C++ symbol header
against third_party/cvaos (LoadsOfBytes/cvaos-decomp) and the ELF-imported
symbol tables in symbols/.

Exits 0 if every checked EWRAM/IWRAM/ROM/function address matches the upstream
byte-matching decompilation, or non-zero on any drift.
"""

from __future__ import annotations

import pathlib
import re
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
HEADER = REPO_ROOT / "symbols" / "cvaos_symbols.hpp"
IMPORTED_FUNCS = REPO_ROOT / "symbols" / "imported_symbols.tsv"
IMPORTED_DATA = REPO_ROOT / "symbols" / "imported_data_symbols.tsv"
OVERLAY_TOML = REPO_ROOT / "symbols" / "A2CE_symbols.toml"
GAME_TOML = REPO_ROOT / "game.toml"
EWRAM_H = REPO_ROOT / "third_party" / "cvaos" / "include" / "structs" / "ewram.h"
LINKER_LD = REPO_ROOT / "third_party" / "cvaos" / "linker.ld"
ASM_DATA_DIR = REPO_ROOT / "third_party" / "cvaos" / "asm" / "data"


def parse_tsv_funcs(path: pathlib.Path) -> dict[str, int]:
    funcs: dict[str, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) >= 3 and parts[2]:
            funcs[parts[2]] = int(parts[0], 16)
    return funcs


def parse_tsv_data(path: pathlib.Path) -> dict[str, int]:
    data: dict[str, int] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) >= 4 and parts[3]:
            data[parts[3]] = int(parts[0], 16)
    return data


def parse_asm_data_labels(asm_dir: pathlib.Path) -> dict[str, int]:
    labels: dict[str, int] = {}
    for p in sorted(asm_dir.glob("*.s")):
        for line in p.read_text(encoding="utf-8", errors="ignore").splitlines():
            m = re.match(r"^\s*(\w+):\s*@\s*0x([0-9A-Fa-f]+)", line)
            if m:
                labels[m.group(1)] = int(m.group(2), 16)
    return labels


def parse_scoped_cpp_constants(path: pathlib.Path) -> dict[str, int]:
    """Parse namespace/struct-scoped constexpr hex constants from cvaos_symbols.hpp."""
    consts: dict[str, int] = {}
    scope_stack: list[str] = []
    pending_scope: str | None = None

    for raw_line in path.read_text(encoding="utf-8").splitlines():
        line = raw_line.split("//", 1)[0]
        m_scope = re.search(r"\b(?:namespace|struct|enum(?:\s+class)?)\s+([\w:]+)", line)
        if m_scope and "{" in line:
            scope_stack.append(m_scope.group(1).split("::")[-1])
        elif m_scope and ";" not in line:
            pending_scope = m_scope.group(1).split("::")[-1]
        elif pending_scope and "{" in line:
            scope_stack.append(pending_scope)
            pending_scope = None

        m_const = re.search(
            r"constexpr\s+(?:uint32_t|uint16_t|uint8_t|size_t)\s+(\w+)\s*=\s*(0x[0-9A-Fa-f]+)u?\s*;",
            line,
        )
        if m_const:
            key = "::".join(scope_stack[-1:] + [m_const.group(1)]) if scope_stack else m_const.group(1)
            consts[key] = int(m_const.group(2), 16)

        if "}" in line and scope_stack:
            scope_stack.pop()

    return consts


def parse_ewram_comments(path: pathlib.Path) -> dict[str, int]:
    """Parse /* 0xNNNNN */ fieldName annotations in third_party/cvaos/include/structs/ewram.h."""
    offsets: dict[str, int] = {}
    for line in path.read_text(encoding="utf-8", errors="ignore").splitlines():
        m = re.search(
            r"/\*\s*0x([0-9A-Fa-f]+)\s*\*/\s*(?:const\s+)?(?:struct\s+\w+|union\s+\w+|\w+)\s+\**(\w+)",
            line,
        )
        if m and len(m.group(1)) == 5:
            offsets[m.group(2)] = int(m.group(1), 16)
    return offsets


def main() -> int:
    errors: list[str] = []

    for required in (HEADER, IMPORTED_FUNCS, IMPORTED_DATA, OVERLAY_TOML, EWRAM_H, LINKER_LD):
        if not required.exists():
            print(f"[ERROR] Missing required file: {required}", file=sys.stderr)
            return 1

    cpp_consts = parse_scoped_cpp_constants(HEADER)
    funcs = parse_tsv_funcs(IMPORTED_FUNCS)
    data_tsv = parse_tsv_data(IMPORTED_DATA)
    asm_labels = parse_asm_data_labels(ASM_DATA_DIR)
    ewram = parse_ewram_comments(EWRAM_H)

    # 1. Verify function addresses in Functions:: against imported_symbols.tsv
    func_checks = {
        "Functions::BG_CMD_BUFFER_WRITE_STRING": "BgCmdBuffer_WriteString",
        "Functions::BG_CMD_BUFFER_WRITE_STRING_DUP": "BgCmdBuffer_WriteString_Duplicate",
        "Functions::GAME_MODE_DEBUG_UPDATE": "GameModeDebugUpdate",
        "Functions::GAME_MODE_DEBUG_EXIT_UPDATE": "GameModeDebugExitUpdate",
        "Functions::GAME_MODE_TITLE_SCREEN_UPDATE": "GameModeTitleScreenUpdate",
        "Functions::TITLE_SCREEN_MENU_DRAW": "TitleScreenMenu_Draw",
        "Functions::TITLE_SCREEN_MENU_UPDATE": "TitleScreenMenu_Update",
        "Functions::TITLE_SCREEN_MENU_CREATE": "TitleScreenMenu_Create",
        "Functions::GAME_MODE_SOUL_TRADE_MENU": "GameModeSoulTradeMenu",
        "Functions::ROOM_ENTITY_SPAWN": "RoomEntity_Spawn",
        "Functions::ROOM_ENTITY_SPAWN_VISIBLE_X": "RoomEntity_SpawnVisibleByX",
        "Functions::ROOM_ENTITY_SPAWN_VISIBLE_Y": "RoomEntity_SpawnVisibleByY",
        "Functions::ROOM_ENTITY_SPAWN_ON_SCROLL": "RoomEntity_SpawnOnScroll",
        "Functions::ROOM_LOAD": "Room_Load",
        "Functions::ROOM_TRANSITION_BEGIN": "RoomTransition_Begin",
        "Functions::ROOM_TRANSITION_UPDATE": "RoomTransition_Update",
        "Functions::ROOM_FADE_TRANSITION_UPDATE": "RoomFadeTransition_Update",
        "Functions::MAP_MARK_CURRENT_CELL": "Map_MarkCurrentCell",
        "Functions::ROOM_JUMP_BEGIN": "RoomJump_Begin",
        "Functions::ROOM_JUMP_UPDATE": "RoomJump_Update",
        "Functions::SCREEN_SHAKE_UPDATE": "ScreenShake_Update",
        "Functions::ROOM_JUMP_SET_DESTINATION": "RoomJump_SetDestination",
        "Functions::MUSIC_UPDATE_ROOM": "Music_UpdateRoom",
        "Functions::PLAYER_APPLY_CONTACT_DAMAGE": "Player_ApplyContactDamage",
        "Functions::BLUE_SOUL_STOP_ALL": "BlueSoul_StopAll",
        "Functions::YELLOW_SOUL_RESTART": "YellowSoul_Restart",
        "Functions::YELLOW_SOUL_STOP": "YellowSoul_Stop",
        "Functions::PLAYER_APPLY_EARNED_LEVELS": "Player_ApplyEarnedLevels",
        "Functions::GAME_MODE_DEBUG_TEST_MENU": "GameModeDebugTestMenuUpdate",
        "Functions::GAME_MODE_DEBUG_ROOM": "GameModeDebugRoomUpdate",
        "Functions::GAME_MODE_DEBUG_NESTED_MENU": "GameModeDebugNestedMenuUpdate",
        "Functions::GAME_MODE_DEBUG_EVENT_MENU": "GameModeDebugEventMenuUpdate",
        "Functions::OBJ_TRANSFER_TO_OAM": "Obj_TransferToOam",
        "Functions::TEXT12_PRINT": "Text12_Print",
        "Functions::TEXT8_PRINT": "Text8_Print",
        "Functions::PICKUP_CREATE_ITEM": "Pickup_CreateItem",
        "Functions::SOUL_PICKUP_CREATE": "SoulPickup_Create",
        "Functions::SOUL_PICKUP_CREATE_CONTAINER": "SoulPickup_CreateContainer",
        "Functions::PLAYER_REFRESH_EQUIPMENT_STATS": "Player_RefreshEquipmentStats",
        "Functions::TEXT_WINDOW_CLOSE": "TextWindow_Close",
        "Functions::TEXT_WINDOW_BEGIN": "TextWindow_Begin",
        "Functions::TEXT_WINDOW_UPDATE": "TextWindow_Update",
        "Functions::ENEMY_DROP_REWARDS": "Enemy_DropRewards",
        "Functions::HIT_RESOLVE_DAMAGE": "Hit_ResolveDamage",
        "Functions::START_SONG": "StartSong",
        "Functions::AUDIO_COMMAND": "AudioCommand",
        "Functions::MPLAY_VOLUME_SET": "MPlayVolumeSet",
        "Functions::PLAY_SONG": "PlaySong",
        "Functions::RESET_AUDIO": "ResetAudio",
        "Functions::MULTI_SIO_SYNC_INIT": "MultiSioSyncInitialize",
        "Functions::MULTI_SIO_SYNC_MAIN": "MultiSioSyncMain",
        "Functions::MULTI_SIO_SYNC_SEND_SET": "MultiSioSyncSendDataSet",
        "Functions::MULTI_SIO_SYNC_RECV_CHECK": "MultiSioSyncRecvDataCheck",
        "Functions::MULTI_SIO_SYNC_VSYNC": "MultiSioSyncVSync",
        "Functions::MULTI_SIO_SYNC_START": "MultiSioSyncStart",
        "Functions::MULTI_SIO_SYNC_STOP": "MultiSioSyncStop",
        "Functions::LINK_UPDATE_FRAME": "Link_UpdateFrame",
        "Functions::LINK_IS_CONNECTED": "Link_IsConnected",
        "Functions::LINK_IS_PEER_ACTIVE": "Link_IsPeerActive",
        "Functions::LINK_QUEUE_SEND_BYTES": "Link_QueueSendBytes",
        "Functions::LINK_COPY_RECEIVED_BYTES": "Link_CopyReceivedBytes",
        "Functions::MULTI_SIO_SYNC_GET_ID": "MultiSioSyncGetId",
    }

    for cpp_name, elf_name in func_checks.items():
        if cpp_name not in cpp_consts:
            errors.append(f"Missing C++ constant {cpp_name}")
        elif elf_name not in funcs:
            errors.append(f"Missing ELF function {elf_name} in {IMPORTED_FUNCS.name}")
        elif cpp_consts[cpp_name] != funcs[elf_name]:
            errors.append(
                f"Function mismatch {cpp_name}: header=0x{cpp_consts[cpp_name]:08X} != elf({elf_name})=0x{funcs[elf_name]:08X}"
            )

    # 2. Verify EWRAM struct offsets in Ewram:: against third_party/cvaos/include/structs/ewram.h
    ewram_checks = {
        "Ewram::FRAME_COUNTER": "frameCounter",
        "Ewram::RANDOM_NUMBER": "randomNumber",
        "Ewram::GAME_MODE": "gameMode",
        "Ewram::GAME_MODE_STAGE": "gameModeUpdateStage",
        "Ewram::GAME_MODE_SUBSTAGE": "gameModeSubStage",
        "Ewram::SUB_MODE": "subMode",
        "Ewram::SUB_MODE_STEP": "subModeStep",
        "Ewram::CURRENT_SONG": "currentSong",
        "Ewram::PLAYER_NAME": "playerName",
        "Ewram::CURRENT_AREA": "currentArea",
        "Ewram::CURRENT_ROOM": "currentRoom",
        "Ewram::SAVE_LEVEL": "saveLevel",
        "Ewram::SAVE_CHARACTER": "saveCharacter",
        "Ewram::SAVE_UNUSED": "saveUnused",
        "Ewram::SAVE_MAP_TENTHS": "saveMapCompletionTenths",
        "Ewram::SAVE_GOLD": "saveGold",
        "Ewram::BEST_BOSS_RUSH_TIME": "bestBossRushTimeFrames",
        "Ewram::MAP_CELLS": "mapCells",
        "Ewram::SAVED_CAMERA_X": "savedCameraX",
        "Ewram::SAVED_CAMERA_Y": "savedCameraY",
        "Ewram::SAVED_PLAYER_X": "savedPlayerX",
        "Ewram::SAVED_PLAYER_Y": "savedPlayerY",
        "Ewram::COLLECTED_PICKUPS": "collectedPickupFlags",
        "Ewram::ROOM_DATA": "roomData",
        "Ewram::ROOM_ENTITY_SPAWN": "roomEntitySpawn",
        "Ewram::ROOM_JUMP_DEST": "roomJumpDestination",
        "Ewram::ROOM_JUMP_CAM_X": "roomJumpCameraX",
        "Ewram::ROOM_JUMP_CAM_Y": "roomJumpCameraY",
        "Ewram::ROOM_JUMP_PLAYER_X": "roomJumpPlayerX",
        "Ewram::ROOM_JUMP_PLAYER_Y": "roomJumpPlayerY",
        "Ewram::CONVERSATION_TEXT": "conversationText",
        "Ewram::INSERTED_TEXT_ADDR": "insertedTextAddress",
        "Ewram::TEXT_CHAR_TIMER": "textCharacterTimer",
        "Ewram::TEXT_CHAR_DELAY": "textCharacterDelay",
        "Ewram::TEXT_WINDOW_PAUSE": "textWindowPause",
        "Ewram::CONVERSATION_OFFSET": "conversationTextOffset",
        "Ewram::INSERTED_TEXT_OFFSET": "insertedTextOffset",
        "Ewram::TEXT_WINDOW_OPENING": "textWindowOpening",
        "Ewram::CURRENT_SAVE_SLOT": "currentSaveSlot",
        "Ewram::STATE_FLAGS": "stateFlags",
        "Ewram::LANGUAGE": "language",
        "Ewram::ENTITY_ARRAY": "entityData",
        "Ewram::BG_INFO_BASE": "bgInfo",
        "Ewram::BG1_TILE_CACHE": "bg1TileCache",
        "Ewram::SHARED_BG_TILE_CACHE": "sharedBgTileCache",
        "Ewram::OBJ_GFX": "objGfx",
        "Ewram::SPRITE_SLOTS": "spriteSlots",
        "Ewram::OBJ_PALETTE": "objPalette",
        "Ewram::BG_PALETTE": "bgPalette",
        "Ewram::PALETTE_INVERT": "paletteInvert",
        "Ewram::OBJ_TILE_FLAGS": "objTileFlags",
        "Ewram::OBJ_TILE_SLOTS": "objTileSlots",
        "Ewram::OBJ_TILE_SLOT_CNT": "objTileSlotCount",
        "Ewram::PLAYER_STATE": "playerState",
        "Ewram::ACTIVE_BLUE_SOULS": "activeBlueSoulEntities",
        "Ewram::ACTIVE_YELLOW_SOUL": "activeYellowSoulEntity",
        "Ewram::CAMERA_ANCHOR_X": "cameraAnchorX",
        "Ewram::CAMERA_ANCHOR_Y": "cameraAnchorY",
        "Ewram::CURRENT_ATK": "currentATK",
        "Ewram::CURRENT_DEF": "currentDEF",
        "Ewram::EQUIP_ATK_BONUS": "equipmentAttackBonus",
        "Ewram::EQUIP_DEF_BONUS": "equipmentDefenseBonus",
        "Ewram::PREPARED_STATS": "preparedStats",
        "Ewram::PLAYER_STATUS": "playerStatus",
        "Ewram::SOUL_STATE_FLAGS": "soulStateFlags",
        "Ewram::EQUIPPED_WEAPON": "equippedWeapon",
        "Ewram::CURRENT_LEVEL": "currentLevel",
        "Ewram::CURRENT_HP": "currentHP",
        "Ewram::CURRENT_MP": "currentMP",
        "Ewram::MAX_HP": "maxHP",
        "Ewram::MAX_MP": "maxMP",
        "Ewram::BASE_STATS": "baseStats",
        "Ewram::CURRENT_EXP": "currentExperience",
        "Ewram::CURRENT_GOLD": "currentGold",
        "Ewram::ITEM_INVENTORY": "itemInventory",
        "Ewram::WEAPON_INVENTORY": "weaponInventory",
        "Ewram::ARMOR_INVENTORY": "armorInventory",
        "Ewram::ACCESSORY_INVENTORY": "accessoryInventory",
        "Ewram::RED_SOUL_INV": "redSoulInventory",
        "Ewram::BLUE_SOUL_INV": "blueSoulInventory",
        "Ewram::YELLOW_SOUL_INV": "yellowSoulInventory",
        "Ewram::ABILITY_SOUL_INV": "abilitySoulInventory",
        "Ewram::ABILITY_FLAGS": "abilityFlags",
        "Ewram::ENEMY_FLAGS": "enemyFlags",
        "Ewram::SOUL_TRADE_PACKETS": "soulTradePackets",
        "Ewram::DEBUG_MENU_WORK": "debugMenuWork",
        "Ewram::DEBUG_EVENT_STATE": "debugEventMenuState",
        "Ewram::DEBUG_EVENT_SUBSTAGE": "debugEventMenuSubStage",
    }

    for cpp_name, field_name in ewram_checks.items():
        if cpp_name not in cpp_consts:
            errors.append(f"Missing C++ constant {cpp_name}")
        elif field_name not in ewram:
            errors.append(f"Missing field {field_name} in ewram.h")
        elif cpp_consts[cpp_name] != ewram[field_name]:
            errors.append(
                f"EWRAM mismatch {cpp_name}: header=0x{cpp_consts[cpp_name]:05X} != ewram.h({field_name})=0x{ewram[field_name]:05X}"
            )

    # 3. Verify ROM data tables in RomTables:: against third_party/cvaos/asm/data/*.s
    rom_table_checks = {
        "RomTables::ENEMY_DATA": "sEnemyData",
        "RomTables::ENEMY_NAME_TEXT_IDS": "sEnemyNameTextIds",
        "RomTables::MAP_CELL_ROOM_INFO": "sMapCellRoomInfo",
        "RomTables::MAP_CELL_EDGES": "sMapCellEdges",
        "RomTables::GAME_FLAG_MAP_COORDS": "sGameFlagMapCoordinates",
        "RomTables::KEY_SOULS": "sKeySouls",
        "RomTables::CONSUMABLE_INFO": "sConsumableInfo",
        "RomTables::WEAPON_INFO": "sWeaponInfo",
        "RomTables::ARMOR_INFO": "sArmorInfo",
        "RomTables::ITEM_NAME_TEXT_IDS": "sItemNameTextIds",
        "RomTables::TEXT_ENTRIES": "sTextEntries",
        "RomTables::AREA_ROOM_TABLES": "sAreaRoomTables",
        "RomTables::GOLD_DROPS": "sGoldDrops",
        "RomTables::WARP_ROOM_ENTRIES": "sWarpRoomEntries",
    }
    for cpp_name, sym_name in rom_table_checks.items():
        if cpp_name not in cpp_consts:
            errors.append(f"Missing C++ constant {cpp_name}")
        elif sym_name not in asm_labels:
            errors.append(f"Missing asm/data label {sym_name}")
        else:
            expected_file_off = asm_labels[sym_name] - 0x08000000
            if cpp_consts[cpp_name] != expected_file_off:
                errors.append(
                    f"ROM table mismatch {cpp_name}: header=0x{cpp_consts[cpp_name]:06X} != asm({sym_name})=0x{expected_file_off:06X}"
                )

    # 4. Verify IWRAM symbols against linker.ld and imported_data_symbols.tsv
    ld_text = LINKER_LD.read_text(encoding="utf-8")
    iwram_ld_checks = {
        "Iwram::OAM_BUFFER": "gOamBuffer",
        "Iwram::OBJ_AFFINE": "gObjAffine",
        "Iwram::OBJ_STATE": "gObjState",
        "Iwram::PLAYER_ATTACK_RECT": "gPlayerAttackRect",
        "Iwram::PLAYER_HURT_RECT": "gPlayerHurtRect",
        "Iwram::ENTITY_BOXES": "gEntityBoxes",
        "Iwram::DISPLAY_REGISTERS": "gDisplayRegisters",
        "Iwram::MULTI_SIO_SYNC_STATE": "sMultiSioSyncState",
        "Iwram::LINK_FRAME_STATE": "sLinkFrameState",
    }
    for cpp_name, sym_name in iwram_ld_checks.items():
        m = re.search(rf"\.\s*=\s*0x([0-9A-Fa-f]+);\s*{sym_name}\s*=", ld_text)
        if not m:
            errors.append(f"Could not find {sym_name} in linker.ld")
        else:
            ld_off = int(m.group(1), 16)
            if cpp_consts.get(cpp_name) != ld_off:
                errors.append(
                    f"IWRAM mismatch {cpp_name}: header=0x{cpp_consts.get(cpp_name, 0):X} != linker.ld({sym_name})=0x{ld_off:X}"
                )

    iwram_tsv_checks = {
        "Iwram::AUDIO_PAUSED": "gAudioPaused",
        "Iwram::CURRENT_SONG": "gCurrentSong",
        "Iwram::MPLAY_VOLUME": "gMPlayVolume",
    }
    for cpp_name, sym_name in iwram_tsv_checks.items():
        if sym_name not in data_tsv:
            errors.append(f"Missing IWRAM data symbol {sym_name} in {IMPORTED_DATA.name}")
        else:
            expected_off = data_tsv[sym_name] - 0x03000000
            if cpp_consts.get(cpp_name) != expected_off:
                errors.append(
                    f"IWRAM mismatch {cpp_name}: header=0x{cpp_consts.get(cpp_name, 0):X} != elf({sym_name})=0x{expected_off:X}"
                )

    # 5. Verify RNG guaranteed soul seed math (src/engine/core.c:160)
    seed = cpp_consts.get("cvaos_us::RNG_GUARANTEED_SOUL_SEED", 0)
    next_rng = (((seed >> 8) * 0x3243F6AD) + 0x1B0CB175) & 0xFFFFFFFF
    if (next_rng >> 2) != 0:
        errors.append(
            f"RNG_GUARANTEED_SOUL_SEED=0x{seed:08X} failed: next=0x{next_rng:08X}, >>2={next_rng >> 2}"
        )

    # 6. Verify game.toml [[code_copy]] SRAM IWRAM regions against cvaos-decomp
    # Prevents regression of Issue #3 where readSramFast_Work and verifySramFast_Work
    # were swapped in game.toml (0x03002140 vs 0x030021E0).
    if GAME_TOML.exists():
        toml_text = GAME_TOML.read_text(encoding="utf-8")
        code_copies: dict[str, tuple[int, int]] = {}
        blocks = toml_text.split("[[code_copy]]")[1:]
        for blk in blocks:
            blk = blk.split("\n[", 1)[0]
            m_name = re.search(r'name\s*=\s*"([^"]+)"', blk)
            m_rt = re.search(r"runtime_start\s*=\s*0x([0-9A-Fa-f]+)", blk)
            m_src = re.search(r"source_start\s*=\s*0x([0-9A-Fa-f]+)", blk)
            if m_name and m_rt and m_src:
                code_copies[m_name.group(1)] = (int(m_rt.group(1), 16), int(m_src.group(1), 16))
        expected_copies = [
            ("verifySramFast_Work", "verifySramFast_Work", "VerifySramFast_Core"),
            ("readSramFast_Work", "readSramFast_Work", "ReadSramFast_Core"),
        ]
        for cc_name, data_sym, func_sym in expected_copies:
            if cc_name not in code_copies:
                errors.append(f"Missing [[code_copy]] '{cc_name}' in game.toml")
            else:
                rt, src = code_copies[cc_name]
                exp_rt = data_tsv.get(data_sym)
                exp_src = funcs.get(func_sym)
                if exp_rt is not None and rt != exp_rt:
                    errors.append(
                        f"game.toml [[code_copy]] {cc_name} runtime_start=0x{rt:08X} != elf({data_sym})=0x{exp_rt:08X}"
                    )
                if exp_src is not None and src != exp_src:
                    errors.append(
                        f"game.toml [[code_copy]] {cc_name} source_start=0x{src:08X} != elf({func_sym})=0x{exp_src:08X}"
                    )

    if errors:
        print(f"[FAIL] {len(errors)} symbol verification error(s):", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1

    print(
        f"[PASS] Verified {len(func_checks)} function addresses, {len(ewram_checks)} EWRAM offsets, "
        f"{len(rom_table_checks)} ROM tables, IWRAM gDisplayRegisters, and RNG math against "
        f"LoadsOfBytes/cvaos-decomp ({len(funcs)} ELF funcs, {len(data_tsv)} data symbols)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
