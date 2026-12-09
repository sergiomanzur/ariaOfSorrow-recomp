# Submodule Patches

AriaRecomp tracks local patches against pinned upstream commits in `third_party/`
as explicit unified diffs instead of uncommitted dirty submodule working trees.

## Usage

After cloning or updating submodules (`git submodule update --init --recursive`):

```bash
# Apply all patches (idempotent — safe to run repeatedly)
python3 scripts/apply_submodule_patches.py

# Check status of each patch
python3 scripts/apply_submodule_patches.py --status

# Verify patches are either applied or cleanly applicable (used in CI)
python3 scripts/apply_submodule_patches.py --check

# Verify every patch is currently applied in the working tree
python3 scripts/apply_submodule_patches.py --check --require-applied

# Revert all applied patches cleanly
python3 scripts/apply_submodule_patches.py --revert
```

## Patch Inventory

| Patch | Submodule | Pinned Base | Purpose |
| :--- | :--- | :--- | :--- |
| `gbarecomp-0001-windowed-framebuffer-post-process.patch` | `third_party/gbarecomp` | `19ecf46` | Invokes `opts.framebuffer_post_process` and drains `bus.audio()` completely in a loop (avoiding stranded samples on multi-VBlank menu/room loads) inside both windowed PPU present loops in `src/runtime/runtime.cpp`. |
| `gbarecomp-0002-handheld-l3r3-fullscreen-touch.patch` | `third_party/gbarecomp` | `19ecf46` | Adds left analog stick movement (`analog_to_dpad` + configurable `analog_deadzone`), `L3 + R3` controller combo + left-stick menu navigation, live fullscreen/screen-fit (`FitAspect`, `FillStretch`, `CompactTouch`) and integer scaling modes, 3-way virtual touch controls (`Auto (Gamepad)` / `Always On` / `Always Off`) with Android long-press menu fallback, programmatic runtime UI / presentation-rect queries, and tuned RAB audio buffer cushion (`target_ms=75`, `ring_ms=400`, `preroll_ms=120`) in `src/runtime/host_window.{h,cpp}`. |
| `gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch` | `third_party/gbarecomp` | `19ecf46` | Fixes normal OBJ `BLDCNT` bit 4 darken/brighten/alpha handling in both 240px and wide PPU scanline compositors (`src/gba/gba_ppu.cpp`), adds `"SRAM_F_V"` AGB fast SRAM ROM header auto-detection (`src/gba/gba_rom_header.cpp`), holds the last latched Direct Sound DAC sample on brief FIFO starvation + syncs `SOUNDCNT_H` / capture slots (`src/gba/gba_audio.{h,cpp}`), adds 4 ms click-free crossfades on RAB stall-concealment entry/exit, preroll trim, and overflow (`src/runtime/recomp_audio_drc.h`), and adds an opt-in `g_bios_hle_fast_decomp` toggle for Fast Room Transitions (`src/runtime/bios_hle.cpp`). |
| `recomp-ui-0001-android-launcher-files-guard.patch` | `third_party/recomp-ui` | `028fa5c` | Guards Linux desktop `zenity`/`kdialog` file picker code in `src/common/launcher_files.c` with `!defined(__ANDROID__)` and stubs the picker entrypoints on Android so NDK ARM64 builds compile cleanly. |
| `recomp-ui-0002-android-font-scale-scrolling.patch` | `third_party/recomp-ui` | `028fa5c` | Fixes child-window font scaling in `src/common/backends/imgui/runtime_ui_imgui.cpp`, adds full word wrapping for both row labels and descriptions, D-pad/stick auto-scrolling, and smooth touch-drag scrolling with click suppression on touch-friendly (Android) builds. |

## Dropping a Patch Upstream

When an upstream submodule incorporates one of these changes and its pinned commit
in AriaRecomp is bumped:

1. Remove the corresponding `.patch` file from `patches/`.
2. Remove its entry from `PATCHES` in `scripts/apply_submodule_patches.py`.
3. Update the table above and re-run `python3 scripts/check_repo_hygiene.py`.
