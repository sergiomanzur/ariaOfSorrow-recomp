# AriaRecomp

[![CI](https://github.com/sergiomanzur/ariaOfSorrow-recomp/actions/workflows/ci.yml/badge.svg)](https://github.com/sergiomanzur/ariaOfSorrow-recomp/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/sergiomanzur/ariaOfSorrow-recomp)](https://github.com/sergiomanzur/ariaOfSorrow-recomp/releases/latest)
[![Support on Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20Development-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/sergiomanzur)

A native PC & Android port of **Castlevania: Aria of Sorrow (USA)** built by **static recompilation**: instead of emulating a Game Boy Advance at runtime, a tool translates the game's own ARM7TDMI machine code, function by function, into native C++ once, ahead of time. The result links into an ordinary executable that runs the game directly on your CPU — no BIOS to dump, no ROM bytes embedded anywhere in this repository.

> **Latest Release**: Download prebuilt packages for **Windows x64**, **Linux x86_64**, and **Android ARM64** on the [Releases page](https://github.com/sergiomanzur/ariaOfSorrow-recomp/releases/latest), or read the full history in [CHANGELOG.md](CHANGELOG.md).

**Recompilation Status**: Full static ahead-of-time (AOT) recompilation has been completed and verified across all gameplay modes (Soma Campaign, Julius Belmont Mode, Boss Rush Mode, and Endings/Staff Roll). Runtime misses and interpreted instructions have been driven to **zero** (0). See [Recompilation coverage](#recompilation-coverage) for the full measurements and phase breakdown.

**This project is almost entirely AI-driven.** The recompilation pipeline, the runtime engine, the in-game overlay, and every fix and feature described below were built and debugged by an AI coding agent working from the original ROM's reverse-engineered symbol map, with a human reviewing and directing the work.

---

## Legal — read this first

- **You must supply your own legally-dumped copy** of *Castlevania: Aria of Sorrow (USA)*. This repository contains no Nintendo or Konami copyrighted material: no ROM, no BIOS image, no save data, no screenshots of in-game content.
- The BIOS this project boots against is a **cleanroom stub** synthesized at first launch (`src/main.cpp`) — a handful of original ARM instructions implementing reset/SWI-return/IRQ vectors, nothing derived from Nintendo's firmware. Everything else (`Halt`, `IntrWait`, `VBlankIntrWait`, memory copy/decompression routines, sound engine helpers) is a clean-room HLE (high-level emulation) reimplementation in `third_party/gbarecomp`.
- **The core emulation engine (`third_party/gbarecomp`) is licensed [PolyForm Noncommercial 1.0.0](https://polyformproject.org/licenses/noncommercial/1.0.0)** by its author, Matthew Stan. Because AriaRecomp links directly against it, **this project can only be used and distributed noncommercially** — you cannot sell it, bundle it with a paid product, or otherwise use it for commercial advantage. `recomp-ui` (the settings overlay) is MIT-licensed; `cvaos` (the reverse-engineered symbol map) is MIT-licensed. See each submodule's own `LICENSE`.
- The game's own copyright remains with Konami. AriaRecomp is a fan-made engineering project, not affiliated with or endorsed by Konami.

---

## What makes this different from playing on an emulator

| | Emulator | AriaRecomp |
|---|---|---|
| **Execution model** | Interprets or JIT-translates GBA ARM7TDMI instructions every time they run | Game code is translated to native C++ once, ahead of time, and compiled directly into the executable — no per-instruction translation overhead at runtime |
| **Unrecognized code paths** | N/A — a general-purpose CPU core handles everything uniformly | **Pure Static Execution**: All 51,543 reachable functions (backed by 3,635 named functions and 303 data symbols from `LoadsOfBytes/cvaos-decomp`) are statically compiled with 362,677 interior resume points. Cartridge/RAM runtime misses: **0** |
| **Frame timing** | Usually paced to the GBA's real 59.7275 Hz | Paced to the GBA's real 59.7275 Hz against the actual VBlank hardware event rather than a fixed-duration tick — an early build of this project got this wrong (see the two fixes in the `third_party/gbarecomp` fork this project depends on) and ran ~27% fast with torn raster effects until it was found and corrected |
| **BIOS** | Most emulators require you to supply Nintendo's real BIOS dump (or ship a legally separate HLE BIOS) | Synthesizes its own minimal cleanroom BIOS automatically on first run — nothing to source separately |
| **Settings & assist tools** | A separate frontend/core split (RetroArch cores, standalone emulator UIs) | A single native executable with its own in-game overlay (Esc to open): display, audio, save states, adaptive widescreen, rewind, fast-forward |
| **Extending the game** | Cheats/mods usually go through Game Genie–style codes or Lua scripting bolted onto the core | Cheats and quality-of-life systems are ordinary C++ reading and writing the game's own memory layout directly (`src/gameplay/`) |
| **Distribution model** | One emulator binary + your ROM file, kept separate | One executable that becomes *your* copy of the game once you point it at your own ROM once |

Recompilation is a different engineering approach from emulation, not a strictly "better" one for every player — but it does mean the game runs as native, ahead-of-time-compiled code rather than as a runtime translation of GBA instructions.

---

## Current feature status

**Working today, verified during development:**
- **Full Static Recompilation (Decomp Symbol Overlay)**: 51,543 emitted C++ functions (seeded by 3,635 named functions and 303 named data symbols from the 100% byte-matching [`LoadsOfBytes/cvaos-decomp`](https://github.com/LoadsOfBytes/cvaos-decomp) ELF), 362,677 static interior resume points, **0 cartridge/RAM runtime misses**, and live TCP debugger symbol resolution.
- **Display, Widescreen & Optimal Cross-Device Defaults**: Defaults out of the box to **16:9 Adaptive Widescreen** (284×160 logical), **Fit Aspect** fullscreen, **Integer Scaling OFF** (full-height edge-to-edge on handhelds/phones/monitors), **Left Analog Stick movement ON** (25% deadzone), and **Auto (Gamepad) Touch Controls** on Android — with live switching anytime to authentic **3:2 (240×160)**, **Stretch Fill**, **Touch Margins**, and whole-integer scaling (`1×–5×`) via the settings overlay (`Esc` / `L3 + R3`).
- **True Adaptive Widescreen**: Dynamic horizontal camera expansion on multi-screen rooms (`+22px` each side) without pillarboxes or pixel stretching, backed by `cvaos` room boundary decoding and metatile lookups, with clean automatic fallback for single-screen rooms, boss fights, cutscenes, and door transitions.
- **Authentic Display Filters**: Whole-integer scaling (1×–5×), GBA LCD subpixel grid, AGS-001 Frontlit, AGS-101 Backlit, and CRT Aperture Grille scanline filters.
- **HD Atmospheric Background Pipeline**: High-definition painted Gothic Castlevania scenery (the iconic eclipsed moon with glowing celestial corona, Dracula's Castle spires, and dark storm clouds) with real-time parallax scrolling based on EWRAM camera position, seamless 16:9 widescreen border integration, and an instant on/off toggle via in-game settings (`Graphics -> HD Atmospheric Background`), `B` hotkey, or config (`hd_backgrounds = true/false`), strictly preserving faithful native GBA backgrounds by default (Prime Directive 1).
- **HD UI, True Story Dialogue & Real TrueType (`.ttf` / `.otf`) Typography**: Crisp anti-aliased vector fonts and sleek gothic dialogue panels driven directly from `cvaos-decomp`'s `TextWindow_*` / `conversationText` command stream (supporting speaker nameplates, color spans, nested entries, typewriter pacing, and EN/FR/DE Latin-1 accents while keeping character sprite portraits unobstructed), backed by a live GPU-cached **TrueType (`.ttf`/`.otf`) & P7 Bitmap Font Atlas** rasterizer (`src/graphics/hd_font_atlas.cpp`, `src/graphics/hd_font_renderer.cpp`) with 2×2 oversampling, kerning, `fonts/` auto-discovery, and live hot-reloading.
- **Live Enemy HP Bars, Elemental Weaknesses & Hitbox Viewer**: Opt-in floating enemy HP bars anchored via `gEntityBoxes`, verified elemental weakness (`+0x1A`) / resistance (`+0x1C`) badges (`SLH`, `FIR`, `ICE`, `LIT`, `DRK`, `HLY`, `PSN`, `CRS`, `STN`), and a real-time frame-exact hitbox/hurtbox viewer (`H` hotkey, reading IWRAM `gPlayerAttackRect`, `gPlayerHurtRect`, and `gEntityBoxes`).
- **P8 Replacement Soundtrack (FLAC / OGG / WAV) & Independent BGM/SFX Mixer**: Full 46-track `constants/songs.h` catalog (`music/<pack>/` auto-discovery + `pack.ini` overrides + P6 mod audio overlays), stereo **FLAC** (`dr_flac`), **Ogg Vorbis** (`stb_vorbis`), and **WAV** (8/16/24/32-bit PCM & 32-bit float) decoding with Vorbis comment `LOOPSTART`/`LOOPLENGTH`/`LOOPEND` and RIFF `smpl` loop points, Catmull-Rom cubic resampling, automatic `SONG_QUIET`/pause ducking via `gMPlayVolume`, and independent Master/BGM/SFX sliders controlling native GBA `gMPlayTrack_0..7` (muting only native BGM while preserving all GBA SFX).
- **P6 Modding Engine & Virtual Filesystem (`mods/`)**: `mod.json` manifests with SemVer versioning, dependency topological sort & cycle detection, priority-layered VFS asset & audio overrides, safe `cvaos-decomp` function/frame hook dispatch + declarative EWRAM patches, and CRC32-validated atomic mod state serialization with full rollback.
- **Practice / Speedrun Warper, Konami Developer Debug Menus & Seeded In-Process Randomizer**: 22 verified Boss/Area live warp presets (`RoomJump_SetDestination` + `sAreaRoomTables`), unlocked Konami developer debug menus (`1967`/`2229`/`2739`/`4531` + Master Debug + Stage Select), and a zero-ROM-patching deterministic Enemy / Soul Drop / Item Randomizer (`RoomEntity_Spawn`, `SoulPickup_Create`, `Pickup_CreateItem`) with safe progression logic.
- **120/144/240+ Hz Sub-Frame Interpolation**: Captures 16.16 fixed-point `entityData[0..0xCF]` and `bgInfo[0..3]` camera scroll between 59.73 Hz logic ticks with automatic room/mode/teleport discontinuity snapping.
- **Online Soul Trade over TCP/LAN**: Cross-platform non-blocking TCP Host/Client bridge synchronizing the decompiled GBA Multi-SIO link state machine (`sMultiSioSyncState`, `sLinkFrameState`, `REG_SIOCNT`) plus direct overlay soul trading with `sKeySouls` enforcement.
- **Dual UI Control Surface (Esc Settings + `F10` Quick Feature Overlay)**: Every new feature has synchronized on/off toggles and live controls in both the `Esc` Settings Menu and the tabbed `F10` Interactive Overlay Menu.
- **P7 Modular HD Asset Replacement Pipeline**: Zero-dependency ROM asset extractor & FNV-1a 64-bit hash database generator (`scripts/extract_rom_assets.py`, indexing all 12 castle areas / 343 rooms / 117 unique BG tilesets / 22,009 tiles / UI / fonts + starter `pack.json` scaffolding), GPU-cached native-resolution PNG/TGA/BMP replacement engine (`src/graphics/hd_asset_pack.cpp`, `src/graphics/hd_asset_renderer.cpp`) for sprites, backgrounds, UI/portraits, and real `.ttf`/`.otf` or bitmap fonts with custom atlas sub-rects, exact `SpriteFrame::originX/originY` pivot preservation, `gObjAffine` rotation/scale, frame-synchronous `Obj_TransferToOam` native GBA OAM sprite masking (`affineMode = 2`, leaving affine matrices and backgrounds intact), P6 Mod VFS texture overrides, live OAM asset dumping (`hd_dumps/`), and synchronized Esc Settings + `F10` Overlay controls.
- **P9 Accessibility & Steam Deck Optimization**: Opt-in **Reduce Flashing** (photosensitivity damping of `paletteInvert`, bright solid-color fades, and hardware whiteouts while preserving dark room transitions), **Reduce Screen Shake**, **High-Contrast Mode** (overlay + framebuffer LUT), **Hold-to-Turbo Attack**, live **UI & Text Scaling (`0.75×–2.0×`)**, automatic **Steam Deck** detection with 1280×800 handheld preset, and one-click **Steam Input `.vdf` profile export** (`profiles/steam_deck_aria.vdf`).
- **P9 In-Game Achievements & Toast Notifications**: 19 read-only decomp-backed milestones (story progression, bosses, exact 114-soul & 848-cell 100.0% completion, Lv 50, 100kG, Boss Rush, Hard/Julius clear) with automatic pause while gameplay cheats are active, JSON persistence (`aria_achievements.json`), and animated unlock toasts.
- **P9 Performance Profiler (`F11`) & Crash Diagnostics**: Live 240-sample frame-time sparkline HUD (FPS, 1% low FPS, avg/min/max/p99 ms, jank counter), lock-free guest breadcrumbs, fatal signal / Windows SEH crash logger (`aria_crash.log`), and one-click diagnostic report export (`aria_diagnostics.log`).
- **Quick Soul / Weapon Loadout Presets ("Dawn of Sorrow" Fix)**: Instant 3-slot loadout switching via `E`, `[` / `]`, `R3`, or `L + Select` without pausing, with persistent `aria_loadouts.ini` slots and explicit Save/Equip preset controls.
- **Luck Stat Bug Fix**: Mathematically corrected drop rate formula resolving retail GBA division-underflow bug where Luck penalized drops.
- **Soul Drop Pity Counter**: Deterministic dry-kill tracking guaranteeing a soul drop after a configurable number of kills per enemy.
- **Transparent Mini-Map & Soul Indicators**: Non-intrusive in-game mini-map HUD with adjustable opacity (`M` key toggle) and live enemy soul possession indicators (`1/9`).
- **Interactive Castle Completionist Map & Bestiary/Soul Tracker (`N` / `Shift+M` + `F10` Castle Map Tab)**: Read-only zoomable/pannable 64×35 Dracula's Castle + Chaotic Realm atlas indexed live from your verified USA ROM (`sMapCellRoomInfo`, `sMapCellEdges`, `sGameFlagMapCoordinates`, `sAreaRoomTables`, all 343 rooms, 848 cells, 113 enemies, 120 souls, and 121 static pickups including Hard Mode & 100%-Soul Chaos Ring). Features live room/area/soul/bestiary/item/boss progress bars, unbroken secret-wall highlights, Save/Warp/Boss/Missing-Soul/Uncollected-Pickup markers, click-to-inspect room panels with optional Practice Warper, and click-any-soul/enemy/item map spawn cross-highlighting.
- **Fast Room Transitions & Fast Text**: Bypasses 16-frame screen fade waits for instant room traversal, with instant typewriter text delivery.
- In-game settings overlay (`Esc`) — Display, Graphics, Audio, System, Gameplay, and Assist Tools sections.
- **Visual Save-State Browser (`F12` + `F10` Save States Tab)**: 10-slot thumbnail card grid automatically capturing live PNG screenshots and Aria metadata (Area/Room, Character, Difficulty, Level, HP/MP, Soul %, Map %, IGT, Boss Fight badge, editable slot notes) with one-click Save, Load, and Delete alongside F1–F9 / Shift+F1–F9 hotkeys and configurable rewind.
- **Death/Boss Quick Retry, Native SRAM Save Anywhere (`Ctrl+S`) & Auto-Save on Room Change**: Instant boss-arena and room-entrance retries on death (preserving the scripted Chaos event), retail-compatible native GBA SRAM saving anywhere outside boss fights/transitions (`SaveData_SaveSlotToSram`), plus **Skip Boot/Intro Logos** and persistent **Skip Seen Cutscenes**.
- Fast-forward, authentic pixel grid, and color-correction filters.
- **Gothic Startup Launcher, Original Theme Music & Cross-Platform ROM Picker**: Dedicated Gothic startup launcher (enabled by default on Android; opt-in on desktop via `--launcher` or `System -> Show launcher on startup`) featuring original dark-fantasy crest artwork (`assets/img/launcher_emblem.png`), custom Android Adaptive APK icons, verified ROM status card, **START GAME** CTA, **Quick Settings**, seamless-loop original cleanroom Baroque Gothic background music (*"Eclipse of the Crimson Spire"*, `assets/music/launcher_theme.ogg`, synthesized via `scripts/generate_launcher_music.py` with live mute toggle and clean fade-out), plus native OS file dialogs across **Windows** (`GetOpenFileNameW`), **macOS** (`osascript`), **Linux** (`kdialog`/`zenity`/`qarma`/`yad`), **Steam Deck Gaming Mode** (gamepad-navigable built-in file browser), and **Android** (Storage Access Framework `ACTION_OPEN_DOCUMENT` with safe scoped-storage import), drag-and-drop, `--pick-rom`, and in-game ROM switching.
- **Handheld & Android Controls, Title Screen Settings & Touch/Overlay UX**: Full **left analog stick movement** with configurable deadzone, **`L3 + R3`** controller combo (plus `Esc`, `Guide`, and Android long-press fallback) to open the settings overlay, scaled Android overlay typography with D-pad/left-stick auto-scrolling and smooth touch-drag scrolling, a native pixel-matched **`SETTINGS`** third option directly below **`SOUL TRADE`** on the Title Screen (`src/ui/title_settings_menu.cpp`), sticky immersive fullscreen with display-cutout support, and **3-way Virtual Touch Controls** (`Auto (Gamepad)` / `Always On` / `Always Off`) that automatically hide when a physical controller is connected on Android handhelds.
- Modern action-based input remapping (keyboard + gamepad) with automatic controller-glyph detection.
- Cheats: **Infinite HP**, **Infinite MP**, **Infinite Hearts**, **Invincibility**, **One-Hit Kill**, **Freeze Enemies (Time Stop)**, **Noclip (Free-Fly)**, **EXP Multiplier (1×–16×)**, and **Guaranteed Soul Drops**.
- One-shot grants: all bullet / guardian / enchant / ability souls, all weapons, all armor and accessories, all consumables, and a full map reveal (with automated timestamped backup saves).

**Roadmap status**: All phases **P0–P10** are complete (see [ROADMAP.md](ROADMAP.md) for the full breakdown).

---

## Recompilation coverage

Static recompilation has progressed from a hybrid interpreter-bridged state to **100% pure static execution**:

| Metric | Baseline | Phase 1 (Miss Ingestion) | Phase 2 (Jump Tables) | Phase 3 (Playthrough Sweeps) | Phase 4 (`cvaos-decomp` Overlay) |
|---|---|---|---|---|---|
| **Discovered Native Functions** | 12,289 | 12,643 | 12,655 | 12,736 | **51,543** |
| **Named ELF Functions / Data Symbols** | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | **3,635 / 303** |
| **Static Interior Resume Aliases** | 0 | 0 | 0 | 92,268 | **362,677** |
| **Formalized Jump Tables** | 0 | 0 | 46 (762 targets) | 47 (768 targets) | **47 + 222 decomp-seeded** |
| **Data Ranges Honored** | 0 | 0 | 46 | 47 | **47 + 2 full ROM data ranges (`0x570E5D` B)** |
| **Recompiler Warnings** | 1 | 1 | 0 | 0 | **0** |
| **Runtime Misses (All Modes)** | 238 | 0 (Boot/Title) | 0 (Boot/Title) | 0 (Full Playthrough) | **0 (Cartridge/RAM Pure Native)** |
| **Interpreted Instructions Executed** | 63,960,503 | 0 | 0 | 0 (Pure Native) | **0 (Cartridge/RAM Pure Native)** |

Detailed documentation of each phase:
- [docs/STATIC_RECOMPILATION_PHASE1.md](docs/STATIC_RECOMPILATION_PHASE1.md): Miss ingestion and native 3:2 aspect ratio restoration.
- [docs/STATIC_RECOMPILATION_PHASE2.md](docs/STATIC_RECOMPILATION_PHASE2.md): Jump table formalization and m4a control-flow warning elimination.
- [docs/STATIC_RECOMPILATION_PHASE3.md](docs/STATIC_RECOMPILATION_PHASE3.md): Multi-mode playthrough sweeps (Soma, Julius, Boss Rush, Endings) and AOT static resume.

---

## Building

### Prerequisites
- CMake ≥ 3.20
- A C++20 compiler (CI tests Linux GCC, macOS Apple Clang, and Windows MSYS2 MinGW-w64)
- [Ninja](https://ninja-build.org/) (recommended) or another CMake-supported generator
- SDL2 development libraries
- Git (for submodules) and Python 3 (for submodule patches, symbol/hygiene checks, and asset/test scripts)

### Clone and build

```sh
git clone --recurse-submodules <this-repo-url> ariaOfSorrow-recomp
cd ariaOfSorrow-recomp
python3 scripts/apply_submodule_patches.py
```

If you cloned without `--recurse-submodules`, run `git submodule update --init --recursive` before applying patches. See [patches/README.md](patches/README.md) for details on the tracked `third_party/gbarecomp` and `third_party/recomp-ui` patches (`--status`, `--check`, `--revert`).

**Recompile your own ROM.** `recomp_out/` — the native C++ translation of the game's code — is never committed to this repository: it would embed a translation of Konami's copyrighted machine code. You generate it yourself, once, from your own legally-dumped ROM:

```sh
cmake -B build -S . -G Ninja
cmake --build build --target gba_recompile

./build/third_party/gbarecomp/gba_recompile.exe \
    --rom "path\to\Castlevania - Aria of Sorrow (USA).gba" \
    --config game.toml \
    --config symbols/A2CE_symbols.toml \
    --symbols symbols/imported_symbols.tsv \
    --data-symbols symbols/imported_data_symbols.tsv \
    --entry 0x080000C0 --codegen-shards 16 --out recomp_out
```

This only accepts a ROM matching the USA v1.0 revision (SHA-1 `abd71fe0…`) — `game.toml` and `symbols/A2CE_symbols.toml` are gated to that build. The pre-generated symbol overlay files in `symbols/` come directly from the byte-matching [`LoadsOfBytes/cvaos-decomp`](https://github.com/LoadsOfBytes/cvaos-decomp) submodule (`third_party/cvaos`); when updating `third_party/cvaos`, regenerate them with `bash scripts/build_decomp_symbols.sh` (WSL/Linux) and verify all C++ struct/function offsets with `python scripts/verify_decomp_symbols.py`. Then configure again (CMake needs to see the newly-populated `recomp_out/`) and build the game:

```sh
cmake -B build -S .
cmake --build build --target aria_recomp
```

Without this step, CMake configure still succeeds and `aria_core` plus its unit tests build fine — only the `aria_recomp` game executable itself is skipped, with a clear message saying why.

The BIOS this links against is a placeholder dispatch table by default (the game still boots and runs correctly — it uses the clean-room HLE path). If you want the optional BIOS low-level-emulation path for closer hardware fidelity:

```sh
# 1. Run the game once so it writes bios/cleanroom_bios.bin next to the exe
#    (a canceled ROM prompt is fine — the BIOS is written before that check).
cp build/aria_recomp.exe .
./aria_recomp.exe --no-window --frames 1

# 2. Build the recompiler tool and point it at that BIOS. It writes its
#    output relative to the current directory, so run it from inside
#    third_party/gbarecomp.
cmake --build build --target gba_recompile
(cd third_party/gbarecomp && ../../build/third_party/gbarecomp/gba_recompile.exe --bios ../../bios/cleanroom_bios.bin)

# 3. Reconfigure (picks up the new generated_bios/ sources) and rebuild.
cmake -B build -S .
cmake --build build --target aria_recomp
```

### Running the test suite

GitHub Actions CI (`.github/workflows/ci.yml`) automatically verifies the hygiene/symbol audit and builds + runs all 16 C++ unit tests on **Linux (GCC)**, **macOS (Apple Clang)**, and **Windows (MSYS2 MinGW-w64)** on every push and pull request.

```sh
# 1. Repository hygiene, legal boundary, submodule patch integrity, and decomp symbol audit
python3 scripts/check_repo_hygiene.py --require-applied

# 2. C++ Host Unit Tests (16 suites — builds and runs without a ROM)
cmake --build build --parallel
ctest --test-dir build --output-on-failure -R "Test$"

# 3. Recompilation Coverage & Runtime Misses Oracle (asserts 0 misses, 0 interpreted insns)
python tests/test_misses.py

# 4. Full-Game Playability & Savestate Roundtrip Oracle
python tests/test_playability.py

# 5. Multi-Mode Playthrough Sweeps (Soma Campaign, Julius Mode, Boss Rush, Audio)
python tests/test_playthrough_sweeps.py

# 6. Integration and Synchronization Tests
python tests/test_vblank_sync.py
python tests/test_rom_picker_paths.py
```

(`tests/*.py` expect `aria_recomp.exe` in `build/` or the repo root, alongside `Castlevania - Aria of Sorrow (USA).gba`.)

---

## Launching

Copy the built `aria_recomp.exe` (and `SDL2.dll` on Windows) to wherever you want to keep the game.

1. **First launch:** double-click the executable (or tap the **Aria of Sorrow** app icon on Android). It creates a default `aria_config.ini` next to itself (or in app-private storage on Android). On Android, the **Gothic Startup Launcher** opens automatically with original Baroque theme music, ROM selection, Quick Settings, and **START GAME**. On desktop, if no verified ROM is configured yet (or if you pass `--launcher` / `--pick-rom`), the launcher/ROM picker opens so you can click **Select ROM / File...** (native OS dialog / Android Storage Access Framework), drag and drop a `.gba` file, or browse folders with the built-in gamepad/touch-friendly file browser.
2. The ROM is verified against the known USA v1.0 SHA-1 and MD5. On Android, the verified ROM is imported into app-private storage so saves work reliably under Scoped Storage; on desktop, the absolute path is saved to `aria_config.ini`.
3. **Every launch after that:** desktop boots straight into the game (or opens the launcher if you enable `System -> Show launcher on startup`), while Android opens the launcher ready for one-tap/one-button **START GAME** (or toggle `Launcher on Boot: OFF` to skip straight into the game). Re-open the picker anytime with `--pick-rom`, `--launcher`, or via **Settings -> System**.
4. Press **Esc**, **`L3 + R3`**, or select **`SETTINGS`** below `SOUL TRADE` on the Title Screen to open the settings overlay.

Command-line overrides remain available for scripted/headless use:

```sh
aria_recomp.exe --launcher                             # open the Gothic startup launcher on desktop
aria_recomp.exe --pick-rom                             # force ROM selection before booting
aria_recomp.exe --rom "path\to\your.gba" --bios "path\to\bios.bin"
aria_recomp.exe --no-window --frames 600               # headless, e.g. for CI
```

---

## Repository layout

```
.github/workflows/      Cross-platform GitHub Actions CI (Linux/macOS/Windows builds,
                        all 16 C++ unit tests, patch checks, and decomp symbol audits)
assets/                 Original cleanroom runtime assets (HD atmospheric moon backdrop,
                        Gothic launcher crest emblem, synthesized Baroque launcher music)
src/                    AriaRecomp's own code: ROM validation, config system,
                        input remapping, cheats/QoL, P6–P9 systems, launcher UI, main()
symbols/                Verified memory-layout header + GBARecomp ELF symbol overlays
                        generated from LoadsOfBytes/cvaos-decomp
patches/                Tracked unified diffs applied to pinned third_party/ submodules
                        via scripts/apply_submodule_patches.py
scripts/                Submodule patcher (apply_submodule_patches.py), repo hygiene
                        audit (check_repo_hygiene.py), decomp symbol sync & audit,
                        cleanroom launcher music generator (generate_launcher_music.py),
                        and P7 ROM asset extractor (extract_rom_assets.py)
recomp_out/             Generated at build time from your own ROM — never committed
third_party/gbarecomp/  The static-recompilation engine + runtime (submodule, fork
                        with two upstreamed-but-not-yet-merged fixes: VBlank sync
                        and wall-clock frame pacing)
third_party/recomp-ui/  The in-game settings overlay (submodule, upstream)
third_party/cvaos/      100% byte-matching Castlevania: Aria of Sorrow (USA) C
                        decompilation (LoadsOfBytes/cvaos-decomp, submodule)
tests/                  C++ unit tests + Python integration/regression tests
docs/                   Design specs written during development
```

## Support the project

If you enjoy **AriaRecomp** and would like to support ongoing development, you can buy me a coffee on Ko-fi:

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/sergiomanzur)

👉 **[https://ko-fi.com/sergiomanzur](https://ko-fi.com/sergiomanzur)**

*Donations are completely voluntary personal tips — AriaRecomp is and will always remain free and noncommercial (see [Legal](#legal--read-this-first)).*

## Acknowledgments

- [gbarecomp](https://github.com/mstan/gbarecomp) by Matthew Stan — the static-recompilation engine and runtime this project is built on.
- [recomp-ui](https://github.com/mstan/recomp-ui) by Matthew Stan(ley) — the in-game settings overlay.
- [cvaos-decomp](https://github.com/LoadsOfBytes/cvaos-decomp) by LoadsOfBytes (built on [cvaos](https://github.com/testyourmine/cvaos) by testyourmine) — 100% byte-matching USA C decompilation powering AriaRecomp's symbol overlay, struct layouts, and runtime hooks.
