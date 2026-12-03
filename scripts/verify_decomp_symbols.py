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
        if m:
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
        "Functions::ROOM_TRANSITION_BEGIN": "RoomTransition_Begin",
        "Functions::ROOM_TRANSITION_UPDATE": "RoomTransition_Update",
        "Functions::ROOM_FADE_TRANSITION_UPDATE": "RoomFadeTransition_Update",
        "Functions::MAP_MARK_CURRENT_CELL": "Map_MarkCurrentCell",
        "Functions::SCREEN_SHAKE_UPDATE": "ScreenShake_Update",
        "Functions::MUSIC_UPDATE_ROOM": "Music_UpdateRoom",
        "Functions::PLAYER_APPLY_CONTACT_DAMAGE": "Player_ApplyContactDamage",
        "Functions::BLUE_SOUL_STOP_ALL": "BlueSoul_StopAll",
        "Functions::YELLOW_SOUL_RESTART": "YellowSoul_Restart",
        "Functions::YELLOW_SOUL_STOP": "YellowSoul_Stop",
        "Functions::PLAYER_APPLY_EARNED_LEVELS": "Player_ApplyEarnedLevels",
        "Functions::TEXT12_PRINT": "Text12_Print",
        "Functions::TEXT8_PRINT": "Text8_Print",
        "Functions::SOUL_PICKUP_CREATE": "SoulPickup_Create",
        "Functions::PLAYER_REFRESH_EQUIPMENT_STATS": "Player_RefreshEquipmentStats",
        "Functions::TEXT_WINDOW_CLOSE": "TextWindow_Close",
        "Functions::TEXT_WINDOW_BEGIN": "TextWindow_Begin",
        "Functions::TEXT_WINDOW_UPDATE": "TextWindow_Update",
        "Functions::ENEMY_DROP_REWARDS": "Enemy_DropRewards",
        "Functions::HIT_RESOLVE_DAMAGE": "Hit_ResolveDamage",
        "Functions::PLAY_SONG": "PlaySong",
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
        "Ewram::SUB_MODE": "subMode",
        "Ewram::SUB_MODE_STEP": "subModeStep",
        "Ewram::CURRENT_SONG": "currentSong",
        "Ewram::CURRENT_AREA": "currentArea",
        "Ewram::CURRENT_ROOM": "currentRoom",
        "Ewram::MAP_CELLS": "mapCells",
        "Ewram::TEXT_CHAR_TIMER": "textCharacterTimer",
        "Ewram::TEXT_CHAR_DELAY": "textCharacterDelay",
        "Ewram::STATE_FLAGS": "stateFlags",
        "Ewram::LANGUAGE": "language",
        "Ewram::ENTITY_ARRAY": "entityData",
        "Ewram::BG_INFO_BASE": "bgInfo",
        "Ewram::BG1_TILE_CACHE": "bg1TileCache",
        "Ewram::SHARED_BG_TILE_CACHE": "sharedBgTileCache",
        "Ewram::PLAYER_STATE": "playerState",
        "Ewram::ACTIVE_YELLOW_SOUL": "activeYellowSoulEntity",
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
        "RomTables::WEAPON_INFO": "sWeaponInfo",
        "RomTables::ARMOR_INFO": "sArmorInfo",
        "RomTables::ITEM_NAME_TEXT_IDS": "sItemNameTextIds",
        "RomTables::TEXT_ENTRIES": "sTextEntries",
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

    # 4. Verify IWRAM gDisplayRegisters against linker.ld
    ld_text = LINKER_LD.read_text(encoding="utf-8")
    m = re.search(r"\.\s*=\s*0x([0-9A-Fa-f]+);\s*gDisplayRegisters\s*=", ld_text)
    if not m:
        errors.append("Could not find gDisplayRegisters in linker.ld")
    else:
        ld_disp = int(m.group(1), 16)
        if cpp_consts.get("Iwram::DISPLAY_REGISTERS") != ld_disp:
            errors.append(
                f"IWRAM mismatch Iwram::DISPLAY_REGISTERS: header=0x{cpp_consts.get('Iwram::DISPLAY_REGISTERS', 0):X} != linker.ld=0x{ld_disp:X}"
            )

    # 5. Verify RNG guaranteed soul seed math (src/engine/core.c:160)
    seed = cpp_consts.get("cvaos_us::RNG_GUARANTEED_SOUL_SEED", 0)
    next_rng = (((seed >> 8) * 0x3243F6AD) + 0x1B0CB175) & 0xFFFFFFFF
    if (next_rng >> 2) != 0:
        errors.append(
            f"RNG_GUARANTEED_SOUL_SEED=0x{seed:08X} failed: next=0x{next_rng:08X}, >>2={next_rng >> 2}"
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
