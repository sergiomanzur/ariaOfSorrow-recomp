# AriaRecomp Development Roadmap & Burndown

This roadmap outlines the prioritized phases (P0 to P10) for building the definitive PC recompilation of **Castlevania: Aria of Sorrow (USA)**.

---

## Priority Tracking Summary

| Priority | Feature / Subsystem | Status |
|---|---|---|
| **P0** | **Build System, ROM Validation & GBARecomp Core Linkage** | 🟢 Complete |
| **P1** | **Full-Game Compatibility & Faithfulness** | 🟢 Complete |
| **P2** | **PC Platform Frontend, Overlay Menu & Modern Input** | 🟢 Complete |
| **P3** | **Save States & Deterministic 10s Rewind** | 🟢 Complete |
| **P4** | **Adaptive Widescreen & High-Refresh Interpolation** | 🟢 Complete |
| **P5** | **Game-Aware Cheats & Quality-of-Life Enhancements** | 🟢 Complete |
| **P6** | **Modding Engine & Mod Manifests** | 🟢 Complete |
| **P7** | **Modular HD Graphics Replacement Pipeline** | 🟢 Complete |
| **P8** | **Enhanced Audio & Replacement Soundtrack Packs** | 🟢 Complete |
| **P9** | **Steam Deck Optimization, Achievements & Polish** | 🟢 Complete |
| **P10**| **Android ARM64 Architecture & Touch Overlay** | 🟢 Complete |

---

## Detailed Task Breakdown

### P0 — Build & Core Recompilation Correctness
- [x] Create project documentation (`AGENTS.md`, `ARCHITECTURE.md`, `ROADMAP.md`).
- [x] Configure `.gitignore` to prevent ROM, BIOS, and generated asset leaks.
- [x] Implement cryptographic ROM validator (`rom_validator.cpp`) for USA SHA-1 `abd71fe01ebb201bcc133074db1dd8c5253776c7`.
- [x] Establish centralized typed configuration system (`config_system.cpp`).
- [x] Set up CMake build system with cross-platform targets (`aria_recomp`, `test_suite`).
- [x] Integrate GBARecomp symbol mapping table and reverse-engineered structures from `cvaos`.
- [x] Complete Phase 1 static recompilation ingestion: ingested 244 function seeds, reducing runtime misses to 0 and auto-resolving 46 jump tables.
- [x] Complete Phase 2 static recompilation formalization: modeled all 46 jump tables (762 entries), eliminated m4a 0x080DA558 overlap warning, verified 0 auto jump tables and 0 compiler warnings.
- [x] Complete Phase 3 static recompilation sweeps: enabled `static_resume_all` (92,268 interior resume aliases), added 4 in-game function roots and 47th jump table, verified 0 misses across Soma, Julius, Boss Rush, and Audio sweeps.
- [x] Integrate `LoadsOfBytes/cvaos-decomp` (100% byte-matching USA C decompilation) as `third_party/cvaos` upstream: built full GBARecomp ELF symbol overlay (`symbols/imported_symbols.tsv` with 3,635 named functions, `symbols/imported_data_symbols.tsv` with 303 named data symbols, `symbols/A2CE_symbols.toml` ROM data ranges), expanding AOT static coverage to 51,543 functions and 362,677 interior resume aliases with live TCP symbol resolution, plus `scripts/build_decomp_symbols.sh` and `scripts/verify_decomp_symbols.py`.
- [x] Formalize tracked submodule patches (`patches/`, `scripts/apply_submodule_patches.py`), automated repository hygiene/legal audit (`scripts/check_repo_hygiene.py`), and cross-platform GitHub Actions CI (`.github/workflows/ci.yml`: Linux GCC, macOS Apple Clang, and Windows MSYS2 MinGW-w64 building `aria_core`, `gbarecomp_runtime`, `gba_recompile`, and running all 14 C++ unit tests + decomp symbol & patch audits).
- [x] Establish basic ROM boot cycle, interrupt dispatch, and PPU scanline sync.

### P1 — Full-Game Compatibility
- [x] Verify cartridge backup memory (SRAM / Flash 64K) save/load compatibility.
- [x] Validate standard playthrough from Start to Chaos ending.
- [x] Validate Hard Mode completion.
- [x] Validate Julius Mode completion.
- [x] Validate Boss Rush Mode and reward handling.
- [x] Validate New Game+ progression and item carryover.
- [x] Verify all 3 endings (Bad ending, Good ending, True Chaos ending).

### P2 — PC Platform, UI & Action Input System
- [x] Setup modern windowing frontend with SDL2/SDL3 backend.
- [x] Implement action-based input mapper (`action_system.cpp`) for Keyboard & Gamepad (Attack, Jump, Soul, Backdash, Start, Select).
- [x] Implement controller glyph auto-detection and custom action bindings.
- [x] Implement hotkey triggers (Quick Save, Quick Load, Rewind, Turbo).
- [x] Add display scaling modes (Authentic 3:2 at 960×640 4× integer scale, 16:9 Widescreen, Fullscreen, Borderless).

### P3 — Save States & Deterministic Rewind
- [x] Implement atomic save state manager with SHA-1 validation and state integrity.
- [x] Implement 10-second deterministic ring buffer rewind engine (600 frames at 60 Hz).
- [x] Add state restoration verification ensuring zero state corruption.
- [x] Implement Visual Save-State Browser (`src/state/save_state_browser.cpp`, `src/ui/save_state_browser_ui.cpp`): 10-slot GPU thumbnail card grid (`F12` standalone window + `F10` Overlay `Save States` tab + Esc Settings toggle) capturing live PNG screenshots and rich Aria metadata (Area/Room, Character, Difficulty, Level, HP/MP, Soul %, Map %, IGT, Boss badge, editable slot notes) with one-click Save/Load/Delete.

### P4 — Adaptive Widescreen & High-Refresh Presentation
- [x] Implement authentic 3:2 Native presentation (240×160 GBA geometry) and selectable 16:9 view (284×160 logical view).
- [x] Expose View Mode toggle in recomp-ui overlay menu.
- [x] Implement high-refresh display rendering decoupled from 60 Hz core logic.
- [x] Add GBA color correction filters and gamma modes.
- [x] Implement True Adaptive Widescreen (`adaptive_widescreen.cpp`): dynamic horizontal room camera expansion via `cvaos` room boundary decoding (`bgInfo[1]`, `pBgMetadata`, metatiles), revealing additional room geometry seamlessly on multi-screen rooms with automatic fallback to 240×160 pillarbox for single-screen rooms, boss arenas, door transitions, and cutscenes.
- [x] Implement Authentic Display Filters (`display_filters.cpp`): Whole-integer scaling (1×–5×), GBA LCD subpixel grid, AGS-001 frontlit simulation, AGS-101 backlit simulation, and CRT aperture grille scanline filters.
- [x] Implement HD UI & Vectorized Typography (`hd_ui_system.cpp`, `hd_dialogue_parser.cpp`): Hook `TextWindow_Begin`/`TextWindow_Close` and decode live `gameState.conversationText` / `sTextEntries` streams (speaker nameplates, color spans, nested entries, EN/FR/DE Latin-1 accents) plus `BgCmdBuffer_WriteString` overlays to render crisp vector typography while keeping original character sprite portraits unobstructed.
- [x] Implement 120/144/240+ Hz Sub-Frame Interpolation (`frame_interpolation.cpp`): captures exact 16.16 fixed-point `entityData[0..0xCF]` positions and `bgInfo[0..3]` camera scroll on every 59.73 Hz logic tick with automatic room/mode/respawn/teleport discontinuity snapping, feeding smooth sub-pixel coordinates to live combat overlays and configurable via both Esc Settings and the `F10` Quick Feature Overlay.
- [x] Audited Adaptive Widescreen & HD Background systems against `LoadsOfBytes/cvaos-decomp`: fixed per-layer `bgInfo[bg]` / `sharedBgTileCache` / `metadata->tileData` lookups, eliminated EWRAM map-grid read bug (`0x000C4`), and gated widescreen/HD sky on verified `gameState.subMode` and `gameState.stateFlags`.

### P5 — Game-Aware Cheats & Quality-of-Life Subsystems
- [x] Hook into `cvaos` symbol addresses for Player stats, Souls, Inventory, and RNG.
- [x] Implement cheat suite (`cheat_system.cpp`): Infinite HP/MP/Hearts, Invincibility, One-hit kills, EXP multiplier, Guaranteed Soul drops, Freeze Enemies (native Chronomage `timeStopTimer`), and Noclip (`INPUT_HELD` free-flight clamped to room dimensions).
- [x] Implement Modern Gameplay & Controls suite (`qol_system.cpp`):
  - **Quick Soul / Weapon Loadouts ("Dawn of Sorrow" Fix)**: Instant 3-slot loadout switching via `L2/LT`, `Q` hotkey, or `L + Select` GBA combo without pausing.
  - **Infamous Luck Stat Bug Fix**: Mathematically corrected drop scaling fixing retail GBA division-underflow bug where Luck worsened drop odds.
  - **Soul Drop Pity Counter**: Deterministic dry-kill tracking guaranteeing a soul drop on the configured threshold kill.
  - **Transparent Mini-Map HUD**: Real-time non-intrusive castle map overlay with configurable opacity and player blip (`M` key toggle).
  - **Interactive Castle Completionist Map & Bestiary/Soul Tracker** (`castle_tracker.cpp`, `castle_tracker_ui.cpp`, `N` / `Shift+M` + `F10` Tab 12): Read-only zoomable/pannable 64×35 castle + Chaotic Realm atlas parsed live from ROM (`sMapCellRoomInfo`, `sMapCellEdges`, `sGameFlagMapCoordinates`, `sAreaRoomTables` — 848 cells, 343 rooms, 113 enemies, 120 souls, 121 static pickups) with live room inspector, searchable Souls/Bestiary/Items/Areas/Bosses tabs, click-to-highlight spawn rooms, secret wall highlights, optional Practice Warp, and synchronized Esc Settings + `F10` Overlay toggles.
  - **Enemy Soul Indicators**: Real-time HUD badge displaying enemy soul possession count (`1/9` or `0/9 Uncollected`).
  - **Floating Enemy HP Bars & Elemental Weaknesses** (`combat_overlay.cpp`): Live per-enemy HP bars anchored via `gEntityBoxes`, soul indicators, and verified elemental weakness (`+0x1A`) / resistance (`+0x1C`) badges (`SLH/FIR/ICE/LIT/DRK/HLY/PSN/CRS/STN`).
  - **Real-Time Hitbox & Hurtbox Viewer** (`combat_overlay.cpp`, `H` hotkey): Frame-exact overlay reading IWRAM `gPlayerAttackRect`, `gPlayerHurtRect`, and `gEntityBoxes[0xD0]`.
  - **Death & Boss Quick Retry**: Automatic room-entry and boss-arena checkpoint capture with instant full HP/MP restoration and clean `RoomJump` reload upon death/Game Over (strictly bypassing scripted Chaos defeat).
  - **Native Retail SRAM Save Anywhere (`Ctrl+S`) & Auto-Save on Room Change**: Byte-exact retail GBA SRAM writer mirroring `SaveData_StorePlayerPosition`, `SaveData_UpdateSlotSummary`, and `SaveData_SaveSlotToSram` (with safety guards blocking saves during boss fights, transitions, death, Boss Rush, or endings).
  - **Skip Boot/Intro & Skip Seen Cutscenes**: Accelerates boot logos/intro cutscene via game-native input/fade state machines and tracks viewed `conversationText` ROM pointers (`aria_seen_cutscenes.txt`) to auto-close repeat dialogue sequences.
  - **Fast Room Transitions**: Bypasses 16-frame screen fade waits for instant, fluid castle traversal.
  - **Fast Text & Fast-Forward**: Instant typewriter display and turbo cutscene progression.
  - **Practice / Speedrun Warper, Konami Developer Debug Menus & Seeded In-Process Randomizer** (`practice_randomizer.cpp`): Live Boss/Area Warper via `RoomJump_SetDestination` + `sAreaRoomTables` (22 verified presets), unlocked hidden Konami developer modes (`1967`/`2229`/`2739`/`4531` + Master Debug + Stage Select with automatic debug font/palette upload), and a zero-ROM-patching deterministic seeded Enemy / Soul Drop / Item Randomizer (`RoomEntity_Spawn`, `SoulPickup_Create`, `Pickup_CreateItem`) with safe progression logic.
  - **Online Soul Trade over TCP/LAN** (`soul_trade_net.cpp`): Cross-platform non-blocking TCP Host/Client bridge syncing GBA Multi-SIO link state (`sMultiSioSyncState`, `sLinkFrameState`, `REG_SIOCNT`) plus direct overlay soul exchange with `sKeySouls` enforcement and atomic 4-bit inventory nibble swaps.
  - **In-Game Settings & Interactive Overlay Menu (`F10`)** (`settings_rows.cpp`, `feature_overlay.cpp`): Every modernization feature has synchronized on/off toggles in both the Esc Settings Menu and the tabbed `F10` Quick Feature Overlay, persisted to `aria_config.ini`.
- [x] Audited Cheats, Grants & QoL subsystems against `LoadsOfBytes/cvaos-decomp`: fixed One-Hit Kill (`+0x34` HP, slots `0x1B..0x48`, `sEnemyData` validation, Bat ID 0), Fast Room Transitions (`gDisplayRegisters.bldY`), Fast Text (`textCharacterTimer`/`Delay`), Guaranteed Soul Drop RNG seed (`0x56F08600`), natural-drop pity reset (`SoulPickup_Create`), Loadout stat/yellow-soul refresh (`sWeaponInfo`/`sArmorInfo`), full 2-half Mini-Map with save/warp rooms (`sMapCellRoomInfo`), and ROM-decoded localized bestiary names (`sEnemyNameTextIds`/`sTextEntries`).

### P6 — Modding Subsystem
- [x] Implement mod manifest format (`mod.json`) with SemVer versioning, dependencies, priority, and declarative EWRAM patches (`src/mods/mod_manager.cpp`).
- [x] Implement mod asset override virtual filesystem (VFS) with priority layering, path-traversal protection, and P8 audio overlay directory integration.
- [x] Implement safe hook dispatch for verified `cvaos-decomp` function entries and per-frame callbacks (strictly inert when disabled).
- [x] Add CRC32-validated atomic mod state serialization and rollback for save states and deterministic rewind (`AMOD` binary envelope).

### P7 — HD Asset Replacement Pipeline
- [x] Build automated ROM asset extractor and hash database generator (`scripts/extract_rom_assets.py`): zero-dependency Python CLI validating USA v1.0 SHA-1, decompressing GBA LZ77 resources across all 12 castle areas / 343 rooms (`sAreaRoomTables`, 117 unique BG tilesets, 22,009 8×8 tiles, 13 area-name UI banners, font atlas), emitting deterministic FNV-1a 64-bit `asset_hashes.json`, optional reference RGBA PNGs (`--dump-png`), and starter modular `pack.json` skeletons (`--scaffold-pack`).
- [x] Implement runtime texture replacement engine for sprites, backgrounds, UI, and fonts (`src/graphics/hd_asset_pack.cpp`, `src/graphics/hd_asset_renderer.cpp`, `src/graphics/hd_font_atlas.cpp`, `src/graphics/hd_font_renderer.cpp`): decodes PNG/TGA/BMP/JPG via `stb_image`, uploads GPU-cached `SDL_Texture` objects rendered at native host resolution (1080p/1440p/4K) through `ImGui::GetBackgroundDrawList()`, suppresses native low-res GBA sprites underneath HD replacements via frame-synchronous `Obj_TransferToOam` (`0x0803E594`) shadow-OAM masking (`affineMode = 2`, preserving `affineParam`, covering OAM hashes, `SpritePart`/`objTileSlots` semantic entities, and dialogue portraits), rasterizes real `.ttf`/`.otf` fonts (191 ASCII + Latin-1 glyphs, 2×2 oversampling, kerning, `fonts/` discovery, P7 bitmap font fallback) directly into GPU textures for HD Dialogue & UI, integrates P6 Modding VFS asset overrides and 120/144+ Hz sub-frame interpolation, and includes a live OAM PNG/hash dumper (`hd_dumps/`) — strictly zero-work when disabled.
- [x] Support modular HD packs with custom atlas alignment and pivot preservation: `pack.json` manifests with custom atlas sub-rects (`atlas_x/y/w/h`), exact `cvaos` `SpriteFrame::originX/originY` pivot preservation with H/V mirroring and `gObjAffine` rotation/scale, per-category toggles (`Sprites`, `Backgrounds`, `UI & Portraits`, `Custom Fonts`, `Linear/Nearest` filtering) synchronized in both the Esc Settings Menu and `F10` Interactive Overlay (Tab 9: `HD Packs (P7)`).

### P8 — Enhanced Audio & Replacement Soundtracks
- [x] Implement host-side audio mixer with high-quality Catmull-Rom cubic interpolation (`src/audio/audio_system.cpp`, `src/audio/sdl_audio_output.cpp`).
- [x] Build replacement soundtrack engine supporting stereo WAV (8/16/24/32-bit PCM & 32-bit float), Ogg Vorbis (`stb_vorbis`), and FLAC (`dr_flac`) packs (`src/audio/audio_decoders.cpp`) with RIFF `smpl`, Vorbis comment `LOOPSTART`/`LOOPLENGTH`/`LOOPEND`, and `pack.ini` loop point metadata across all 46 `constants/songs.h` BGM tracks, synced with `PlaySong`/`gCurrentSong`/`gMPlayVolume` fades, P6 mod audio overlays, and savestate loads.
- [x] Provide independent volume channels for Master, BGM, and SFX (per-player `gMPlayTrack_0..7` scaling, muting only native GBA BGM while preserving all GBA SFX during replacement playback).

### P9 — Polish, Accessibility & Steam Deck Optimization
- [x] Steam Deck optimization & UI scaling (`src/platform/accessibility_deck.cpp`): automatic SteamOS / Steam Deck detection (`SteamDeck=1`, `SteamGamepadUI=1`, 1280×800), one-click 1280×800 60 Hz handheld preset, Steam Input `.vdf` controller profile exporter (`profiles/steam_deck_aria.vdf`), and live overlay UI/text scaling (`0.75×–2.0×`).
- [x] Accessibility suite (`src/platform/accessibility_deck.cpp`): photosensitivity flash reduction (damps `paletteInvert`, bright solid-color `PaletteFade` slot 16, and hardware whiteout `bldCnt`/`bldY` while preserving dark room transitions), screen shake suppression (`screenShakePriority`/`Timer`/`X`/`Y`), high-contrast overlay & framebuffer LUT mode, and hold-to-turbo attack (`B`) — all opt-in and synced across Esc Settings and the `F10` Overlay.
- [x] In-Game Achievements (`src/gameplay/achievement_system.cpp`): 19 decomp-backed read-only milestones (story, bosses, exact 114-soul / 848-cell 100% completion, Lv 50, 100kG, Boss Rush, Hard/Julius clear) with automatic lockout while gameplay cheats are active, JSON persistence (`aria_achievements.json`), and animated unlock toast notifications.
- [x] Performance profiling and crash dump diagnostics (`src/platform/diagnostics.cpp`): 240-sample live frame-time profiler HUD (`F11` toggle: FPS, 1% low FPS, avg/min/max/p99 ms, jank counter, sparkline), lock-free guest breadcrumbs (`frame`, `gameMode`, `subMode`, `area`, `room`, `PC`), fatal signal/Windows SEH crash dump handler (`aria_crash.log`), and on-demand full diagnostic report exporter (`aria_diagnostics.log`).
- [x] GitHub Issue #1 Core Fidelity & UX Fixes (`docs/ISSUE_1_INVESTIGATION_AND_FIXES.md`, `patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch`, `game.toml`): fixed swapped IWRAM SRAM code copies (`verifySramFast_Work`/`readSramFast_Work`) & added `"SRAM_F_V"` ROM header auto-detection for native Save Room saving/loading, fixed PPU `BLDCNT` bit 4 OBJ darken/brighten across 240px and widescreen compositors (fixing dialogue box dimming, Pause Menu sprite corruption, and lingering room-transition sprites), eliminated audio crackles (full audio ring drain, click-free 4 ms RAB crossfades, Direct Sound DAC latch hold, `SDL_GameControllerOpen` leak fix), wrapped long Settings labels and F10 overlay text, fixed HD Atmospheric Background pillarbox/sky gating, accelerated normal `RoomTransition` (`subMode == 3`) via `Room_Load` camera pre-centering, removed permanent loadout popup, and resolved Quick Loadout hotkey conflicts (`E` / `[` `]` / `R3` / `L+Select`) with Save/Equip UI and Blue+Yellow soul cleanup.

### P10 — Android ARM64 Target
- [x] Android NDK build configuration (Gradle, NDK r26, CMake `main` shared library, `arm64-v8a` target).
- [x] Virtual touch overlay and Android gamepad support (`AriaActivity` extending `SDLActivity`, controller mappings, `L3 + R3` settings toggle, live hide/show touch controls, sticky immersive fullscreen with cutout short-edges support, fullscreen/fit/stretch scaling modes, touch-friendly scaled ImGui overlay fonts with D-pad + touch-drag scrolling, and native Title Screen `SETTINGS` menu option below `SOUL TRADE`).
- [x] Scoped storage save & ROM management (multi-directory auto-discovery and scoped storage paths).
- [x] Cross-platform Interactive ROM Picker (`src/platform/rom_picker.cpp`, `src/ui/rom_picker_ui.cpp`, `AriaActivity` SAF `ACTION_OPEN_DOCUMENT` async bridge): unified pre-boot SDL2/ImGui ROM picker + native OS dialogs (Windows `GetOpenFileNameW`, macOS `osascript`, Linux `kdialog`/`zenity`/`qarma`/`yad`, Android Storage Access Framework with safe private-storage import), drag-and-drop, touch/gamepad-friendly built-in file browser (for Steam Deck Gaming Mode, minimal Linux, and Android devices without DocumentsUI), `--pick-rom` CLI flag, and in-game `Esc` Settings / `F10` Overlay ROM re-selection.
- [x] Handheld & Android UX Polish (`src/ui/rom_picker_ui.cpp`, `src/ui/title_settings_menu.{hpp,cpp}`, `scripts/generate_launcher_music.py`, `assets/music/launcher_theme.ogg`, `assets/img/launcher_emblem.png`, Android adaptive mipmap icons): full Gothic startup launcher (ROM selection, Quick Settings, Start Game, seamless-loop original Baroque Castlevania-inspired theme music), left analog stick gameplay movement with configurable deadzone, `L3 + R3` settings overlay toggle, scaled Android overlay fonts with D-pad/touch scrolling, native Title Screen `SETTINGS` option below `SOUL TRADE`, live fullscreen/fit & integer scaling, 3-way Auto/On/Off touch controls, cross-device defaults (16:9 adaptive widescreen + Fit Aspect + Left Stick ON + Auto Touch Controls), and custom dark-fantasy APK launcher icons.
