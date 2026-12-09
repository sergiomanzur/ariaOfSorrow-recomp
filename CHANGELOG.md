# Changelog

All notable changes to **AriaRecomp** are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

---

## [Unreleased]

- Nothing yet.

---

## [0.9.3] - 2026-12-08

Major gameplay accuracy, saving, audio, rendering, and QoL bugfix release resolving all 11 issues reported in [GitHub Issue #1](https://github.com/sergiomanzur/ariaOfSorrow-recomp/issues/1) (full root-cause analysis and live-ROM verification report in `docs/ISSUE_1_INVESTIGATION_AND_FIXES.md`).

### Fixed
- **Native GBA SRAM Saving & Reloading (`game.toml`, `patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch`, `scripts/verify_decomp_symbols.py`)**:
  - Fixed swapped IWRAM `[[code_copy]]` mappings in `game.toml` where `verifySramFast_Work` (`0x03002140`) and `readSramFast_Work` (`0x030021E0`) were reversed, causing `gVerifySramFast` to execute `readSramFast` and fail every save verification at Save Room statues.
  - Added `"SRAM_F_V"` AGB fast-SRAM ROM header signature detection in `third_party/gbarecomp/src/gba/gba_rom_header.cpp` so standalone releases without `game.toml` (Windows ZIP, Linux tarball, Android APK) automatically mount 32 KB SRAM.
  - Added automated `game.toml` SRAM IWRAM region validation to `scripts/verify_decomp_symbols.py`.
- **PPU Normal-OBJ `BLDCNT` Blending — Dialogue Boxes, Room Transitions & Pause Menu (`patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch`)**:
  - Added `semi_transparent` candidate tracking in both the 240px and widescreen scanline compositors (`third_party/gbarecomp/src/gba/gba_ppu.cpp`) so normal OBJs properly honor `BLDCNT` bit 4 (`OBJ` 1st target) for brightness decrease/increase and alpha blending.
  - Eliminates Soma's bright white coat obscuring dialogue text boxes (`BLDCNT = 0x00FE, BLDY = 8`), Soma lingering on-screen during black room transitions (`BLDY = 16`), and corrupted menu-tile/palette sprite flashes when opening the Pause Menu (`subMode == 6`).
- **Audio Crackle / Stutter Elimination (`patches/gbarecomp-0001-*.patch`, `patches/gbarecomp-0002-*.patch`, `patches/gbarecomp-0003-*.patch`, `src/main.cpp`)**:
  - Drained `bus.audio()` completely in a loop inside both windowed present loops (`runtime.cpp`) instead of capping at 2048 samples per frame (eliminating 6,780+ sample overflow drops across Pause Menu transitions).
  - Held the last latched Direct Sound DAC sample on brief FIFO starvation and synced `SOUNDCNT_H` / capture slots (`gba_audio.{h,cpp}`).
  - Added 4 ms click-free linear crossfades across RAB preroll trim, stall-concealment entry/exit, and overflow slips (`recomp_audio_drc.h`), raised the RAB buffer cushion (`target_ms = 75`, `ring_ms = 400`, `preroll_ms = 120`), and eliminated a per-frame `SDL_GameControllerOpen()` handle leak in `src/main.cpp`.
- **Settings Menu & Feature Overlay Word Wrap (`patches/recomp-ui-0002-android-font-scale-scrolling.patch`, `src/ui/feature_overlay.cpp`)**:
  - Enabled dynamic multi-line word wrapping for both row labels and descriptions across all 127 settings rows in `runtime_ui_imgui.cpp` and wrapped all 12 tabs of `src/ui/feature_overlay.cpp` with `ImGui::PushTextWrapPos(0.0f)`.
- **Transparent Mini-Map HUD (`src/main.cpp`)**:
  - Synchronized the `M` hotkey through `SaveAndPushConfig()`, gated `##MiniMapOverlay` strictly to live gameplay, and rendered a clear 9×9 visited-room castle grid with an always-visible current room cell and player marker.
- **HD Atmospheric Background Framing (`src/graphics/hd_background_system.{hpp,cpp}`, `src/main.cpp`)**:
  - Replaced the aggressive dark-pixel luma heuristic (`r <= 14 && g <= 14 && b <= 24`) with strict `GAME_MODE == InGame && SUB_MODE == Playing` gating, pillarbox-bar-only framing (zero active widescreen pixels overwritten), and exact `PAL[0]` outdoor sky matching outside the HUD.
- **Soul Drop Pity System Hardening (`src/main.cpp`)**:
  - Restored `g_savedPlayerLuck` cleanly before same-frame multi-kills and stopped incrementing pity counters when Soma already owns 9/9 copies of that enemy's soul.
- **Permanent Loadout Popup & Functional Quick Loadout Presets (`src/gameplay/qol_system.{hpp,cpp}`, `src/main.cpp`, `src/ui/settings_rows.cpp`, `src/ui/feature_overlay.cpp`)**:
  - Removed the permanent `else` loadout overlay branch in `##SoulIndicatorOverlay` so loadout swap banners fade out cleanly after ~2 seconds.
  - Resolved hotkey collisions (`L2` triggered Rewind; `Q` triggered `HK_SKIP_DIALOGUE`) by rebinding Quick Loadouts to `E`, `[` / `]`, `R3` (without `L3`), and `L + Select`, gated to live Soma gameplay.
  - Added full `BlueSoul_StopAll` entity/flag cleanup (`activeBlueSoulEntities[0..7]` + `~0x3F00`), inventory ownership validation, persistent `aria_loadouts.ini` storage, informative ATK/DEF swap notifications, and explicit **Swap / Save / Equip Preset A/B/C** UI controls.
- **Fast Room Transitions (`src/gameplay/qol_system.{hpp,cpp}`, `src/main.cpp`, `patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch`)**:
  - Added opt-in `g_bios_hle_fast_decomp` (strictly active during `fastDoorTransitions` room loads in `subMode == 3/5/8`, zero effect in Faithful Core mode) and `QolSystem::PrepareFastRoomLoad` camera pre-centering at `Room_Load` (`0x0800F9EC`), measurably accelerating both standard corridor transitions (`13 -> 8` frames) and doorway fade transitions.

### Added
- **Regression Unit Tests (`tests/test_graphics_suite.cpp`, `tests/test_qol_suite.cpp`)**: Added automated tests for 240px/284px PPU OBJ `BLDCNT` bit 4 blending, `"SRAM_F_V102"` save detection, `GbaAudio` DAC hold on FIFO starvation, click-free `rab_bridge` crossfades, loadout Save/Equip/Blue-Soul cleanup, notification fade-out, and `PrepareFastRoomLoad`.

---

## [0.9.2] - 2026-12-08

Major handheld & Android polish release adding **Left Analog Stick movement**, a **Gothic Startup Launcher** with **original Castlevania-inspired Baroque music**, **custom Adaptive APK icons**, **Title Screen `SETTINGS`**, **`L3 + R3`** overlay access, **scaled/scrollable Android menus**, **live fullscreen/fit & auto touch controls**, and **optimized out-of-the-box defaults** across all platforms.

### Added
- **Left Analog Stick Gameplay Movement (`patches/gbarecomp-0002-handheld-l3r3-fullscreen-touch.patch`)**:
  - Mapped controller left analog stick (`SDL_CONTROLLER_AXIS_LEFTX` / `LEFTY`) directly to GBA directional input with live **Left analog movement** (`controls.analog_to_dpad`, default **ON**) and **Analog deadzone (%)** (`controls.analog_deadzone`, default **25%**, adjustable 10%–60%) settings, plus analog stick navigation inside menus.
- **Gothic Startup Launcher & Quick Settings (`src/ui/rom_picker_ui.{hpp,cpp}`, `src/main.cpp`)**:
  - Dedicated two-column Gothic Castlevania-styled startup launcher (enabled by default on **Android**; opt-in on desktop via `--launcher` or `System -> Show launcher on startup`) featuring the custom crest emblem (`assets/img/launcher_emblem.png`), verified ROM status card, **START GAME** button (touch, `A`, or `Start`), **Select / Change ROM / File...** (Android Storage Access Framework / native desktop dialog), **File Browser**, **Scan Folders**, and live **Quick Settings** (`View`, `Fit`, `Touch`, `Left Stick`, `Integer Scale`, `Launcher on Boot`, and `Launcher Music`) saved directly to `aria_config.ini`.
- **Original Cleanroom Castlevania-Inspired Launcher Music (`scripts/generate_launcher_music.py`, `assets/music/launcher_theme.ogg`)**:
  - Composed and synthesized *"Eclipse of the Crimson Spire"* (D Harmonic Minor, 114 BPM: harpsichord, cathedral pipe organ, bowed dark strings, Gothic choir formants, tubular bells, timpani, and cathedral reverb) with embedded seamless Vorbis `LOOPSTART`/`LOOPLENGTH` tags.
  - Plays automatically in the launcher via `AudioSystem::DecodeOggBytes` + SDL audio, pauses cleanly when backgrounded, includes a live `Launcher Music: ON/OFF` toggle (`aria_audio.launcher_music`), and smoothly fades out and closes the audio device before launching GBA audio.
- **Custom Dark-Fantasy APK Icon & Adaptive Icon Set (`android/app/src/main/res/`)**:
  - Created original eclipsed-moon / Gothic castle / soul-wisp crest artwork packaged across all Android densities (`mipmap-mdpi` through `mipmap-xxxhdpi`: `ic_launcher.png`, `ic_launcher_round.png`, `ic_launcher_foreground.png`) and API 26+ Adaptive Icons (`mipmap-anydpi-v26/ic_launcher*.xml`, `values/colors.xml`), plus a feathered-alpha in-launcher crest (`assets/img/launcher_emblem.png`).
- **Native Title Screen `SETTINGS` Option (`src/ui/title_settings_menu.{hpp,cpp}`, `src/ui/title_settings_menu_ui.{hpp,cpp}`)**:
  - Added a pixel-matched third option **`SETTINGS`** directly below **`SOUL TRADE`** on the Title Screen (`GameModeTitleScreenUpdate` `0x0800312C` verified in `symbols/cvaos_symbols.hpp` + `scripts/verify_decomp_symbols.py`), selectable with D-pad/stick + `A`/`Start` or direct touch tap, plus unit tests in `tests/test_title_menu.cpp` (`TitleMenuTest`, bringing C++ host unit tests to **16 suites**).
- **Handheld & Android Settings Overlay UX (`patches/recomp-ui-0002-android-font-scale-scrolling.patch`, `AriaActivity.java`)**:
  - Added **`L3 + R3`** controller combo (alongside `Esc`, `Guide`, and Android long-press screen fallback) to open/close the in-game settings overlay, plus Android `AC_BACK` menu dismissal.
  - Scaled Android overlay typography legibly for high-DPI handheld screens, added wrapped row descriptions, D-pad/left-stick auto-scrolling, and smooth touch-drag scrolling with click suppression.
  - Added live **Screen Fit** modes (`Fit Aspect`, `Stretch Fill`, `Touch Margins`), live **Integer Scaling** toggle, **3-way Touch Controls** (`Auto (Gamepad)` / `Always On` / `Always Off` — automatically hiding virtual touch buttons on Android handhelds/controllers while showing them on touch-only phones), and sticky immersive fullscreen with display-cutout support (`LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES`).

### Changed
- **Optimized Cross-Device Defaults (`src/config/config_system.{hpp,cpp}`)**:
  - Defaulted new installs to **16:9 Adaptive Widescreen**, **Fit Aspect** fullscreen, **Integer Scaling OFF**, **Left Analog Movement ON** (`25%` deadzone), **Touch Controls = Auto (Gamepad)** on Android (`Always Off` on desktop), **Show Launcher on Startup = ON** on Android (`OFF` on desktop), and **Launcher Background Music = ON** (`70%` volume), while keeping legacy `showTouchControls` INI migration intact.
  - Persisted live in-game `View mode` (`240` ↔ `284`) toggles automatically to `aria_config.ini`.

### Fixed
- Re-installed `g_runtime_fn_entry_hook` and `g_ws_tilemap_provider` inside `AriaEwramFrameWrite` after `gbarecomp::run_game()` resets process-wide hook pointers on boot, ensuring Title Screen `SETTINGS` and function-entry hooks always fire.
- Guarded Dear ImGui 1.91+ child-window `SetWindowFontScale` to prevent double-scaled fonts inside Android overlay panels.
- Prevented in-game HUD overlays (`MiniMapOverlay`, `SoulIndicatorOverlay`) from rendering on non-gameplay screens and prevented Title Screen `SETTINGS` from bleeding over an open Settings Overlay or triggering accidental touch-up clicks on menu open.
- Registered `SetConfigSavePath(configPath)` before launching the pre-boot Launcher UI so Quick Settings and ROM changes always save to the user's actual config file path.

---

## [0.9.1] - 2026-12-07

Cross-platform ROM Picker update bringing first-class interactive ROM selection to **Android**, **Windows**, **Linux**, **Steam Deck**, and **macOS**.

### Added
- **Cross-Platform Interactive ROM Picker (`src/platform/rom_picker.cpp`, `src/ui/rom_picker_ui.cpp`)**:
  - Dedicated pre-boot SDL2 / Dear ImGui ROM setup window with live cryptographic SHA-1/MD5 & GBA header validation feedback (detecting compressed `.zip`/`.7z` archives, European `A2CP` / Japanese `A2CJ` revisions, size mismatches, and checksum errors with immediate retry instead of exiting).
  - **Built-in File Browser**: Touch-, keyboard-, mouse-, and gamepad-navigable directory browser with quick-access roots (App Storage, Downloads, ROMs, Drives/Volumes/SD cards), folder auto-scanning, and manual path input — enabled by default on Steam Deck Gaming Mode (`SteamGamepadUI` / `GAMESCOPE_WAYLAND_DISPLAY`) and Linux systems without a native dialog service.
  - **Desktop Drag & Drop**: Drag a `.gba` ROM directly onto the ROM picker window on Windows, Linux, and macOS.
- **Native OS File Picker Backends**:
  - **Android (Storage Access Framework)**: Added `ACTION_OPEN_DOCUMENT` (with `ACTION_GET_CONTENT` fallback) to `AriaActivity.java` via an async JNI bridge so SDL2 pauses/restores its EGL surface cleanly across Activity transitions; streams picked `content://` URIs into a size-guarded (32 MiB ceiling) staging file on a background thread and atomically moves verified ROMs into app-private internal storage without broad storage permissions.
  - **Windows**: Upgraded from ANSI `GetOpenFileNameA` (`MAX_PATH`) to Unicode `GetOpenFileNameW` (4096-wchar path buffer, `OFN_NOCHANGEDIR`, with 8.3 short-path fallback for non-ACP paths) and `MessageBoxW`.
  - **macOS**: Multithread-safe `posix_spawnp` `osascript` native file/alert dialogs plus `_NSGetExecutablePath` support in `GetExecutableDir`.
  - **Linux**: Multithread-safe `posix_spawnp` supporting `kdialog`, `zenity`, `qarma`, and `yad` with case-insensitive `*.gba *.GBA` filters.
- **CLI & In-Game ROM Switching**:
  - Added `--pick-rom` CLI flag to force the interactive ROM picker before launching, and a headless `--no-window` guard so automated runs fail fast instead of blocking on a dialog.
  - Added **"Select / change GBA ROM..."** and **"Open ROM picker on next launch"** (`[Paths] promptRomPickerOnLaunch`) to both the `Esc` Settings Menu (`System`) and the `F10` Interactive Feature Overlay (`Accessibility & Deck`).
- **Unit Tests**: Added `tests/test_rom_picker.cpp` (`RomPickerTest`, bringing total C++ test suites to 15) and expanded `tests/test_config.cpp` for `promptRomPickerOnLaunch` roundtrip persistence.

---

## [0.9.0] - 2026-12-04

First public pre-1.0 multi-platform milestone release for **Windows (x64)**, **Linux (x86_64)**, and **Android (ARM64)**, completing all roadmap phases **P0–P10**.

### Added

#### Core Recompilation & Decompilation Integration (P0–P1)
- **100% Pure Static Execution**: Completed Phases 1–4 of static recompilation (`51,543` statically compiled functions, `362,677` interior resume points, `47` formalized jump tables + `222` decomp-seeded tables, `0` cartridge/RAM runtime misses, `0` interpreted instructions across Soma Campaign, Hard Mode, Julius Mode, Boss Rush, and all 3 endings).
- **`LoadsOfBytes/cvaos-decomp` Upstream Integration**: Switched `third_party/cvaos` to the 100% byte-matching USA C decompilation with full ELF symbol overlays (`3,635` named functions, `303` named data symbols, ROM data ranges), live TCP debugger symbol resolution, `scripts/build_decomp_symbols.sh`, and `scripts/verify_decomp_symbols.py`.
- **Cleanroom BIOS & ROM Validation**: Cryptographic USA v1.0 SHA-1/MD5 validator (`rom_validator.cpp`) and automatic cleanroom BIOS stub synthesis with zero Nintendo/Konami copyrighted assets in the repository.

#### Display, Widescreen & P7 HD Asset Replacement Pipeline (P2, P4, P7)
- **Authentic 3:2 & True Adaptive Widescreen**: Restored authentic 240×160 (3:2) presentation at 4× integer scale (960×640) alongside dynamic horizontal camera expansion (16:9 / 16:10) backed by `cvaos` room metadata and metatile decoding, with clean automatic fallback for single-screen rooms, boss arenas, transitions, and cutscenes.
- **Authentic Display Filters**: Whole-integer scaling (1×–5×), GBA LCD subpixel grid, AGS-001 Frontlit, AGS-101 Backlit, and CRT Aperture Grille scanlines.
- **120/144/240+ Hz Sub-Frame Interpolation**: Captures 16.16 fixed-point `entityData` and `bgInfo` camera scroll between 59.7275 Hz logic ticks with automatic room/mode/teleport discontinuity snapping.
- **HD Atmospheric Background & Story Dialogue**: Toggleable parallax eclipsed-moon background (`B`) and crisp HD story dialogue decoded live from `conversationText` / `sTextEntries` (speaker nameplates, color spans, nested entries, EN/FR/DE Latin-1 accents) while keeping portraits unobstructed.
- **P7 Modular HD Asset Replacement Pipeline**:
  - Zero-dependency ROM asset extractor & FNV-1a 64-bit hash generator (`scripts/extract_rom_assets.py`) covering all 12 castle areas, 343 rooms, 117 unique BG tilesets, 22,009 tiles, UI banners, and fonts, with `--dump-png` and `--scaffold-pack`.
  - GPU-cached native-resolution PNG/TGA/BMP texture engine (`hd_asset_pack.cpp`, `hd_asset_renderer.cpp`) with custom atlas sub-rects, `SpriteFrame::originX/Y` pivot preservation, `gObjAffine` rotation/scale, P6 Mod VFS integration, and live OAM dumper (`hd_dumps/`).
  - **Native GBA OAM Sprite Masking**: Frame-synchronous `Obj_TransferToOam` (`0x0803E594`) shadow-OAM masking (`affineMode = 2`, preserving `affineParam`) suppressing low-res native GBA sprites underneath HD replacements.
  - **Real TrueType (`.ttf`/`.otf`) & Bitmap Font Engine**: `stb_truetype` GPU-cached font atlas (`hd_font_atlas.cpp`, `hd_font_renderer.cpp`) supporting 191 ASCII + Latin-1 glyphs, 2×2 oversampling, kerning, `fonts/` auto-discovery, and live hot-reloading.

#### Save States, Quality of Life, Completionist Tools & Cheats (P3, P5)
- **Visual Save-State Browser (`F12` + `F10` Tab 10)**: 10-slot GPU thumbnail card grid capturing live PNG screenshots and rich Aria metadata (Area/Room, Character, Difficulty, Level, HP/MP, Soul %, Map %, IGT, Boss Fight badge, editable slot notes) alongside 10-second deterministic rewind.
- **Interactive Castle Completionist Map & Bestiary/Soul Tracker (`N` / `Shift+M` + `F10` Tab 12)**: Zoomable/pannable 64×35 Dracula's Castle + Chaotic Realm atlas parsed live from ROM (`343` rooms, `848` cells, `113` enemies, `120` souls, `121` static pickups) with live progress bars, secret-wall highlights, room inspector, click-to-highlight spawn rooms, and optional Practice Warp.
- **Modern QoL Suite**:
  - 3-slot Quick Soul/Weapon Loadouts (`Q` / `L2` / `L+Select`)
  - Infamous Luck stat bug fix & deterministic Soul Drop Pity Counter
  - Transparent Mini-Map HUD (`M`) & live Enemy Soul Possession Indicators (`1/9`)
  - Floating Enemy HP Bars, elemental weakness/resistance badges, and frame-exact Hitbox/Hurtbox Viewer (`H`)
  - Death & Boss Quick Retry (preserving scripted Chaos event)
  - Native Retail SRAM Save Anywhere (`Ctrl+S`) & Auto-Save on Room Change
  - Fast Room Transitions, Fast Text, Skip Boot/Intro Logos, and persistent Skip Seen Cutscenes
- **Practice / Speedrun Warper, Konami Debug Menus & Seeded In-Process Randomizer**: 22 verified Boss/Area warp presets, unlocked hidden Konami developer debug menus (`1967`/`2229`/`2739`/`4531` + Master Debug + Stage Select), and deterministic Enemy/Soul/Item randomizer with progression safety.
- **Cheats & Safe One-Shot Grants**: Infinite HP/MP/Hearts, Invincibility, One-Hit Kill, Freeze Enemies (Chronomage), Noclip, EXP Multiplier (1×–16×), Guaranteed Soul Drops, and timestamped-backup inventory/level/map grants.
- **Online Soul Trade over TCP/LAN**: Cross-platform non-blocking TCP Host/Client bridge synchronizing native GBA Multi-SIO link state and direct overlay soul trades with `sKeySouls` enforcement.

#### Modding, Audio, Polish & Platforms (P6, P8, P9, P10)
- **P6 Modding Engine (`mods/`)**: `mod.json` manifests, SemVer dependency topological sort & cycle detection, priority VFS asset/audio overrides, safe `cvaos-decomp` function/frame hooks, declarative EWRAM patches, and CRC32-validated atomic mod state serialization.
- **P8 Replacement Soundtrack & Mixer**: Stereo **FLAC** (`dr_flac`), **Ogg Vorbis** (`stb_vorbis`), and **WAV** (PCM/float) decoding across all 46 tracks with `LOOPSTART`/`LOOPLENGTH`/`LOOPEND` and RIFF `smpl` loop points, Catmull-Rom cubic resampling, and independent Master/BGM/SFX sliders preserving native GBA SFX.
- **P9 Accessibility, Steam Deck, Achievements & Profiler**: Reduce Flashing, Reduce Screen Shake, High-Contrast Mode, Hold-to-Turbo Attack, live UI/Text Scaling (`0.75×–2.0×`), Steam Deck auto-detection & `.vdf` controller profile exporter, 19 decomp-backed Achievements (`aria_achievements.json`), `F11` live Performance Profiler HUD, and crash/diagnostic reports.
- **P10 Android ARM64 Port**: Native `arm64-v8a` Gradle/NDK r26 build (`AriaActivity` + SDL2), virtual touch overlay, gamepad support, and multi-directory scoped storage ROM auto-discovery.
- **Dual UI Control Surface**: Synchronized settings across both the `Esc` Settings Menu and the 12-tab `F10` Interactive Feature Overlay.
- **CLI & Launcher Polish**: `--version`/`-v` and `--help`/`-h` flags, Linux `/proc/self/exe` directory anchoring, and native Linux/macOS ROM picker via `recomp-ui` (`zenity`/`kdialog`/`osascript`).

### Engineering & CI
- Formalized local submodule diffs into tracked LF unified patches under `patches/` with idempotent `scripts/apply_submodule_patches.py` (`--apply`, `--check`, `--require-applied`, `--revert`, `--status`) and `.gitattributes`.
- Added `scripts/check_repo_hygiene.py` enforcing legal boundary checks (`git ls-files`), CMake unit test registration, patch manifest completeness, and `verify_decomp_symbols.py`.
- Added cross-platform GitHub Actions CI (`.github/workflows/ci.yml`) building and running all 14 C++ unit test suites plus `gbarecomp_runtime` and `gba_recompile` on **Linux (GCC)**, **macOS (Apple Clang)**, and **Windows (MSYS2 MinGW-w64)**.

### Fixed
- Fixed a latent `ActionSystem::Update()` edge-detection bug (uncovered after enabling `#undef NDEBUG` across all C++ unit tests) where `SetActionState()` mutated `m_currentActionMask` directly before `Update()` copied it to `m_previousActionMask`, preventing `IsActionJustPressed()`, `IsActionJustReleased()`, and hotkey callbacks from firing.
- Fixed cross-platform build issues for Linux/macOS/MSVC (`Threads::Threads`, Clang `-Wmaybe-uninitialized` pragma guard, `SIGPIPE` socket protection, `NOMINMAX`/`/utf-8`, and cross-platform system font test paths).
- Audited and fixed EWRAM/IWRAM/ROM offset handling across Adaptive Widescreen, HD Backgrounds, Cheats, QoL, Loadouts, and Mini-Map against `LoadsOfBytes/cvaos-decomp`.

---

[Unreleased]: https://github.com/sergiomanzur/ariaOfSorrow-recomp/compare/v0.9.2...HEAD
[0.9.2]: https://github.com/sergiomanzur/ariaOfSorrow-recomp/compare/v0.9.1...v0.9.2
[0.9.1]: https://github.com/sergiomanzur/ariaOfSorrow-recomp/compare/v0.9.0...v0.9.1
[0.9.0]: https://github.com/sergiomanzur/ariaOfSorrow-recomp/releases/tag/v0.9.0
