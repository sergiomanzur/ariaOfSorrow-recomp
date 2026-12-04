#!/usr/bin/env python3
"""
AriaRecomp P7 — Automated ROM Asset Extractor & Hash Database Generator

Reads a user-supplied Castlevania: Aria of Sorrow (USA, A2CE) ROM, verifies its
cryptographic SHA-1 checksum, walks verified LoadsOfBytes/cvaos-decomp ROM tables,
decompresses GBA LZ77 graphics resources, computes deterministic FNV-1a 64-bit
hashes matching src/graphics/hd_asset_pack.cpp bit-for-bit, and optionally dumps
reference PNGs and a modular HD pack.json skeleton.

Zero third-party dependencies (Python 3.9+ stdlib only).
NEVER commit extracted ROM PNGs or copyrighted assets to the repository!
"""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import struct
import sys
import zlib
from typing import Any

USA_ROM_SHA1 = "abd71fe01ebb201bcc133074db1dd8c5253776c7"
ROM_BASE = 0x08000000

# Verified ROM file offsets from symbols/cvaos_symbols.hpp & LoadsOfBytes/cvaos-decomp
OFF_AREA_ROOM_TABLES = 0x50EF08  # struct RoomDefinition** sAreaRoomTables[12]
AREA_COUNT = 12
OFF_DEBUG_PALETTE = 0x0E3464     # u8 sDebugPalette[0x200]
OFF_DEBUG_FONT_TILES = 0x0E3664  # u8 sDebugFontTiles[0x1C00] (224 4bpp 8x8 tiles)
DEBUG_FONT_SIZE = 0x1C00
OFF_AREA_NAME_GFX = 0x4F0FB8     # u32 sAreaNameGfx[13] (ROM ptrs to graphics resources)
AREA_NAME_COUNT = 13

AREA_NAMES = [
    "castle_corridor",
    "chapel",
    "study",
    "dance_hall",
    "inner_quarters",
    "floating_garden",
    "clock_tower",
    "underground_reservoir",
    "the_arena",
    "top_floor",
    "forbidden_area",
    "chaotic_realm",
]

FNV1A_64_OFFSET = 0xCBF29CE484222325
FNV1A_64_PRIME = 0x00000100000001B3
MASK64 = 0xFFFFFFFFFFFFFFFF


def fnv1a_64(data: bytes, seed: int = FNV1A_64_OFFSET) -> int:
    """Deterministic 64-bit FNV-1a matching aria::graphics::HdAssetPack::HashBytesFnv1a64."""
    h = seed & MASK64
    for b in data:
        h ^= b
        h = (h * FNV1A_64_PRIME) & MASK64
    return h


def is_rom_ptr(ptr: int, rom_len: int) -> bool:
    return ROM_BASE <= ptr < ROM_BASE + rom_len


def read_u16(rom: bytes, off: int) -> int:
    return struct.unpack_from("<H", rom, off)[0]


def read_u32(rom: bytes, off: int) -> int:
    return struct.unpack_from("<I", rom, off)[0]


def lz77_decompress(rom: bytes, off: int) -> bytes | None:
    """Decompress a GBA BIOS SWI 0x11 LZ77 stream (0x10 header)."""
    if off < 0 or off + 4 > len(rom):
        return None
    header = read_u32(rom, off)
    if (header & 0xFF) != 0x10:
        return None
    decomp_size = header >> 8
    if decomp_size == 0 or decomp_size > 256 * 1024:
        return None

    out = bytearray()
    pos = off + 4
    rom_len = len(rom)
    while len(out) < decomp_size and pos < rom_len:
        flags = rom[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) >= decomp_size:
                break
            if (flags & (1 << bit)) == 0:
                if pos >= rom_len:
                    return None
                out.append(rom[pos])
                pos += 1
            else:
                if pos + 1 >= rom_len:
                    return None
                b1 = rom[pos]
                b2 = rom[pos + 1]
                pos += 2
                length = (b1 >> 4) + 3
                disp = (((b1 & 0x0F) << 8) | b2) + 1
                if disp > len(out):
                    return None
                for _ in range(length):
                    if len(out) >= decomp_size:
                        break
                    out.append(out[-disp])
    return bytes(out) if len(out) == decomp_size else None


def decode_gfx_resource(rom: bytes, res_ptr: int) -> dict[str, Any] | None:
    """Decode an Aria of Sorrow Gfx resource (raw kind=0 or LZ77 kind=1)."""
    if not is_rom_ptr(res_ptr, len(rom)):
        return None
    off = res_ptr - ROM_BASE
    if off + 8 > len(rom):
        return None
    kind = rom[off]
    bpp_field = rom[off + 1]
    width_tiles = rom[off + 2]
    height_tiles = rom[off + 3]
    bpp = 8 if bpp_field == 8 else 4

    if kind == 0:
        # Raw tiles at +4; estimate byte size from header[3] or width*height
        tile_bytes_len = (
            width_tiles * height_tiles * bpp * 8
            if width_tiles > 0 and height_tiles > 0
            else (height_tiles << 9 if bpp == 4 else 0x4000)
        )
        if tile_bytes_len <= 0 or off + 4 + tile_bytes_len > len(rom):
            return None
        tiles = rom[off + 4 : off + 4 + tile_bytes_len]
    elif kind == 1:
        comp_ptr = read_u32(rom, off + 4)
        if not is_rom_ptr(comp_ptr, len(rom)):
            return None
        raw = lz77_decompress(rom, comp_ptr - ROM_BASE)
        if not raw or len(raw) <= 4:
            return None
        # ObjGfx_Decompress writes 4-byte header + tiles into gfxDecompBuffer
        tiles = raw[4:]
    else:
        return None

    return {
        "rom_addr": f"0x{res_ptr:08X}",
        "kind": kind,
        "bpp": bpp,
        "width_tiles": width_tiles,
        "height_tiles": height_tiles,
        "tiles": tiles,
    }


def decode_bgr555_palette(raw_bytes: bytes, max_colors: int = 16) -> list[tuple[int, int, int, int]]:
    colors: list[tuple[int, int, int, int]] = []
    count = min(max_colors, len(raw_bytes) // 2)
    for i in range(count):
        c = struct.unpack_from("<H", raw_bytes, i * 2)[0]
        r = ((c & 0x1F) * 255) // 31
        g = (((c >> 5) & 0x1F) * 255) // 31
        b = (((c >> 10) & 0x1F) * 255) // 31
        a = 0 if i == 0 else 255
        colors.append((r, g, b, a))
    while len(colors) < max_colors:
        colors.append((0, 0, 0, 255 if len(colors) > 0 else 0))
    return colors


def grayscale_palette(count: int = 16) -> list[tuple[int, int, int, int]]:
    out = [(0, 0, 0, 0)]
    for i in range(1, count):
        v = (i * 255) // max(1, count - 1)
        out.append((v, v, v, 255))
    return out


def render_4bpp_tiles_rgba(
    tiles: bytes,
    palette: list[tuple[int, int, int, int]],
    cols: int = 16,
) -> tuple[int, int, bytes]:
    """Render 4bpp 8x8 GBA tiles into a packed RGBA32 sheet."""
    num_tiles = len(tiles) // 32
    if num_tiles == 0:
        return (8, 8, bytes(8 * 8 * 4))
    cols = max(1, min(cols, num_tiles))
    rows = (num_tiles + cols - 1) // cols
    width = cols * 8
    height = rows * 8
    rgba = bytearray(width * height * 4)

    for t in range(num_tiles):
        tx = (t % cols) * 8
        ty = (t // cols) * 8
        tbase = t * 32
        for py in range(8):
            row_off = tbase + py * 4
            dst_row = ((ty + py) * width + tx) * 4
            for px_pair in range(4):
                byte = tiles[row_off + px_pair]
                c0 = palette[byte & 0x0F]
                c1 = palette[(byte >> 4) & 0x0F]
                d0 = dst_row + (px_pair * 2) * 4
                rgba[d0 : d0 + 4] = bytes(c0)
                rgba[d0 + 4 : d0 + 8] = bytes(c1)
    return (width, height, bytes(rgba))


def write_png_rgba(path: pathlib.Path, width: int, height: int, rgba: bytes) -> None:
    """Minimal stdlib-only RGBA PNG encoder."""
    path.parent.mkdir(parents=True, exist_ok=True)

    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    raw_rows = bytearray()
    stride = width * 4
    for y in range(height):
        raw_rows.append(0)  # Filter type 0 (None)
        raw_rows.extend(rgba[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw_rows), level=6)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")
    path.write_bytes(png)


def extract_assets(
    rom_path: pathlib.Path,
    out_dir: pathlib.Path,
    dump_png: bool,
    scaffold_pack: str | None,
    include_tile_hashes: bool,
) -> dict[str, Any]:
    rom = rom_path.read_bytes()
    sha1 = hashlib.sha1(rom).hexdigest().lower()
    if sha1 != USA_ROM_SHA1:
        raise ValueError(
            f"ROM SHA-1 mismatch: got {sha1}, expected USA v1.0 {USA_ROM_SHA1}"
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    ref_dir = out_dir / "reference"

    seen_tilesets: dict[int, dict[str, Any]] = {}
    rooms_db: list[dict[str, Any]] = []
    tile_hashes: dict[str, dict[str, Any]] = {}

    # 1. Walk all 12 areas via verified sAreaRoomTables (0x50EF08).
    # Each area's room pointer array sits contiguously before 0x0850EF08.
    area_ptrs = [read_u32(rom, OFF_AREA_ROOM_TABLES + a * 4) for a in range(AREA_COUNT)]
    table_end_addr = ROM_BASE + OFF_AREA_ROOM_TABLES
    for area_id, area_tbl_ptr in enumerate(area_ptrs):
        if not is_rom_ptr(area_tbl_ptr, len(rom)):
            continue
        next_ptr = min([p for p in area_ptrs if p > area_tbl_ptr] + [table_end_addr])
        max_rooms = max(0, (next_ptr - area_tbl_ptr) // 4)
        area_off = area_tbl_ptr - ROM_BASE
        area_name = AREA_NAMES[area_id] if area_id < len(AREA_NAMES) else f"area_{area_id}"

        for room_id in range(max_rooms):
            if area_off + room_id * 4 + 4 > len(rom):
                break
            room_ptr = read_u32(rom, area_off + room_id * 4)
            if room_ptr == 0 or not is_rom_ptr(room_ptr, len(rom)):
                continue
            r_off = room_ptr - ROM_BASE
            if r_off + 0x24 > len(rom):
                continue

            # struct RoomDefinition (ewram.h:1049-1056):
            # +0x0C = graphicsLoads, +0x10 = paletteLoads
            gfx_loads_ptr = read_u32(rom, r_off + 0x0C)
            pal_loads_ptr = read_u32(rom, r_off + 0x10)

            # Decode first room palette for PNG preview
            room_pal = grayscale_palette(16)
            if is_rom_ptr(pal_loads_ptr, len(rom)):
                p_off = pal_loads_ptr - ROM_BASE
                pal_res_ptr = read_u32(rom, p_off)
                if is_rom_ptr(pal_res_ptr, len(rom)):
                    pal_src_idx = rom[p_off + 5]
                    pr_off = pal_res_ptr - ROM_BASE + 4 + pal_src_idx * 0x20
                    if pr_off + 0x20 <= len(rom):
                        room_pal = decode_bgr555_palette(rom[pr_off : pr_off + 0x20], 16)

            room_tileset_addrs: list[str] = []
            if is_rom_ptr(gfx_loads_ptr, len(rom)):
                g_off = gfx_loads_ptr - ROM_BASE
                idx = 0
                while g_off + idx * 8 + 8 <= len(rom) and idx < 32:
                    res_ptr = read_u32(rom, g_off + idx * 8)
                    if res_ptr == 0:
                        break
                    room_tileset_addrs.append(f"0x{res_ptr:08X}")
                    if res_ptr not in seen_tilesets:
                        decoded = decode_gfx_resource(rom, res_ptr)
                        if decoded is not None:
                            tiles = decoded["tiles"]
                            ts_hash = f"{fnv1a_64(tiles):016x}"
                            tile_count = len(tiles) // (32 if decoded["bpp"] == 4 else 64)
                            rel_png = f"backgrounds/{area_name}_{res_ptr:08X}_{ts_hash}.png"
                            entry = {
                                "id": f"bg_{res_ptr:08X}",
                                "category": "background",
                                "rom_addr": decoded["rom_addr"],
                                "hash_fnv1a64": ts_hash,
                                "bpp": decoded["bpp"],
                                "tile_count": tile_count,
                                "bytes": len(tiles),
                                "first_area": area_id,
                                "first_area_name": area_name,
                                "first_room": room_id,
                                "suggested_path": rel_png,
                            }
                            seen_tilesets[res_ptr] = entry

                            if decoded["bpp"] == 4:
                                if include_tile_hashes:
                                    for ti in range(tile_count):
                                        tbytes = tiles[ti * 32 : (ti + 1) * 32]
                                        if any(tbytes):
                                            th = f"{fnv1a_64(tbytes):016x}"
                                            if th not in tile_hashes:
                                                tile_hashes[th] = {
                                                    "tileset": f"0x{res_ptr:08X}",
                                                    "tile_index": ti,
                                                    "area": area_id,
                                                }
                                if dump_png:
                                    w, h, rgba = render_4bpp_tiles_rgba(tiles, room_pal, cols=16)
                                    write_png_rgba(ref_dir / rel_png, w, h, rgba)
                    idx += 1

            rooms_db.append(
                {
                    "area": area_id,
                    "area_name": area_name,
                    "room": room_id,
                    "room_def_addr": f"0x{room_ptr:08X}",
                    "tilesets": room_tileset_addrs,
                }
            )

    # 2. Extract verified UI & Font assets
    ui_db: list[dict[str, Any]] = []
    fonts_db: list[dict[str, Any]] = []

    # 2a. Debug/UI 4bpp Font Atlas (sDebugFontTiles @ 0x080E3664)
    debug_font_bytes = rom[OFF_DEBUG_FONT_TILES : OFF_DEBUG_FONT_TILES + DEBUG_FONT_SIZE]
    debug_font_hash = f"{fnv1a_64(debug_font_bytes):016x}"
    debug_pal = decode_bgr555_palette(rom[OFF_DEBUG_PALETTE : OFF_DEBUG_PALETTE + 0x20], 16)
    font_rel_png = f"fonts/debug_font_080E3664_{debug_font_hash}.png"
    fonts_db.append(
        {
            "id": "debug_font_8x8",
            "category": "font",
            "rom_addr": f"0x{ROM_BASE + OFF_DEBUG_FONT_TILES:08X}",
            "hash_fnv1a64": debug_font_hash,
            "bpp": 4,
            "tile_count": DEBUG_FONT_SIZE // 32,
            "bytes": DEBUG_FONT_SIZE,
            "suggested_path": font_rel_png,
        }
    )
    if dump_png:
        w, h, rgba = render_4bpp_tiles_rgba(debug_font_bytes, debug_pal, cols=16)
        write_png_rgba(ref_dir / font_rel_png, w, h, rgba)

    # 2b. Area Name Banner Graphics (sAreaNameGfx[13] @ 0x084F0FB8)
    for i in range(AREA_NAME_COUNT):
        ptr = read_u32(rom, OFF_AREA_NAME_GFX + i * 4)
        decoded = decode_gfx_resource(rom, ptr)
        if decoded is None:
            continue
        tiles = decoded["tiles"]
        h64 = f"{fnv1a_64(tiles):016x}"
        name = AREA_NAMES[i] if i < len(AREA_NAMES) else f"area_{i}"
        rel_png = f"ui/area_name_{i:02d}_{name}_{h64}.png"
        ui_db.append(
            {
                "id": f"area_name_{i:02d}_{name}",
                "category": "ui",
                "rom_addr": decoded["rom_addr"],
                "hash_fnv1a64": h64,
                "bpp": decoded["bpp"],
                "tile_count": len(tiles) // 32,
                "bytes": len(tiles),
                "suggested_path": rel_png,
            }
        )
        if dump_png and decoded["bpp"] == 4:
            w, h, rgba = render_4bpp_tiles_rgba(tiles, grayscale_palette(16), cols=16)
            write_png_rgba(ref_dir / rel_png, w, h, rgba)

    db = {
        "version": 1,
        "game": "Castlevania: Aria of Sorrow (USA, A2CE)",
        "rom_sha1": sha1,
        "hash_algorithm": "fnv1a-64",
        "summary": {
            "areas_scanned": AREA_COUNT,
            "rooms_indexed": len(rooms_db),
            "unique_bg_tilesets": len(seen_tilesets),
            "unique_nonempty_bg_tiles": len(tile_hashes),
            "ui_assets": len(ui_db),
            "font_assets": len(fonts_db),
        },
        "backgrounds": list(seen_tilesets.values()),
        "rooms": rooms_db,
        "ui": ui_db,
        "fonts": fonts_db,
    }
    if include_tile_hashes:
        db["tile_hashes"] = tile_hashes

    db_path = out_dir / "asset_hashes.json"
    db_path.write_text(json.dumps(db, indent=2), encoding="utf-8")

    # 3. Optional modular HD pack skeleton generator
    if scaffold_pack:
        pack_dir = out_dir / "hd_packs" / scaffold_pack
        for sub in ("sprites", "backgrounds", "ui", "fonts"):
            (pack_dir / sub).mkdir(parents=True, exist_ok=True)
        manifest = {
            "id": scaffold_pack,
            "name": f"{scaffold_pack} HD Pack",
            "version": "1.0.0",
            "author": "Pack Author",
            "description": "Modular HD Asset Pack for AriaRecomp (P7). Drop PNG/TGA/BMP textures into sprites/, backgrounds/, ui/, fonts/ and map entries below.",
            "scale": 4,
            "filter": "linear",
            "sprites": [
                {
                    "id": "example_soma_idle",
                    "sheet_addr": "0x00000000",
                    "frame": 0,
                    "hash": "",
                    "texture": "sprites/soma_atlas.png",
                    "atlas_x": 0,
                    "atlas_y": 0,
                    "atlas_w": 128,
                    "atlas_h": 192,
                    "gba_w": 32,
                    "gba_h": 48,
                    "preserve_game_pivot": True,
                    "pivot_x": 0.5,
                    "pivot_y": 0.5,
                    "offset_x": 0.0,
                    "offset_y": 0.0,
                    "opacity": 1.0,
                }
            ],
            "backgrounds": [
                {
                    "id": "example_castle_corridor_entrance",
                    "area": 0,
                    "room": 3,
                    "layer": 2,
                    "hash": "",
                    "texture": "backgrounds/castle_corridor_hd.png",
                    "atlas_x": 0,
                    "atlas_y": 0,
                    "atlas_w": 0,
                    "atlas_h": 0,
                    "parallax_x": 0.25,
                    "parallax_y": 0.15,
                    "opacity": 1.0,
                }
            ],
            "ui": [
                {
                    "id": "example_soma_portrait",
                    "ui_key": "portrait_0",
                    "hash": "",
                    "texture": "ui/portrait_soma.png",
                    "atlas_x": 0,
                    "atlas_y": 0,
                    "atlas_w": 0,
                    "atlas_h": 0,
                    "gba_x": 8,
                    "gba_y": 92,
                    "gba_w": 48,
                    "gba_h": 48,
                    "opacity": 1.0,
                }
            ],
            "fonts": {
                "ttf_path": "",
                "size_px": 22.0,
                "glyph_scale": 1.0,
            },
        }
        (pack_dir / "pack.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    return db


def main() -> int:
    parser = argparse.ArgumentParser(
        description="AriaRecomp P7 ROM Asset Extractor & Hash Database Generator"
    )
    parser.add_argument("--rom", required=True, type=pathlib.Path, help="Path to Castlevania - Aria of Sorrow (USA).gba")
    parser.add_argument("--out", required=True, type=pathlib.Path, help="Output directory (never commit ROM-derived outputs)")
    parser.add_argument("--dump-png", action="store_true", help="Also export reference RGBA PNG sheets")
    parser.add_argument("--scaffold-pack", type=str, default=None, help="Generate a starter modular HD pack.json under <out>/hd_packs/<name>")
    parser.add_argument("--no-tile-hashes", action="store_true", help="Skip per-8x8-tile hash table for a smaller asset_hashes.json")
    args = parser.parse_args()

    try:
        db = extract_assets(
            args.rom,
            args.out,
            dump_png=args.dump_png,
            scaffold_pack=args.scaffold_pack,
            include_tile_hashes=not args.no_tile_hashes,
        )
    except Exception as exc:
        print(f"[ERROR] {exc}", file=sys.stderr)
        return 1

    s = db["summary"]
    print(
        f"[OK] Extracted Aria of Sorrow (USA) asset hash database -> {args.out / 'asset_hashes.json'}\n"
        f"     Areas: {s['areas_scanned']}, Rooms: {s['rooms_indexed']}, "
        f"Unique BG Tilesets: {s['unique_bg_tilesets']}, Unique 8x8 Tiles: {s['unique_nonempty_bg_tiles']}, "
        f"UI: {s['ui_assets']}, Fonts: {s['font_assets']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
