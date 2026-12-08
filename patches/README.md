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
| `gbarecomp-0001-windowed-framebuffer-post-process.patch` | `third_party/gbarecomp` | `19ecf46` | Invokes `opts.framebuffer_post_process` inside both windowed PPU present loops in `src/runtime/runtime.cpp` so AriaRecomp's display filters, P7 HD overlay/font pipeline, high-contrast accessibility filter, and save-state thumbnail capture receive the live RGB888 framebuffer on every rendered frame. |
| `gbarecomp-0002-handheld-l3r3-fullscreen-touch.patch` | `third_party/gbarecomp` | `19ecf46` | Adds left analog stick movement (`analog_to_dpad` + configurable `analog_deadzone`), `L3 + R3` controller combo + left-stick menu navigation, live fullscreen/screen-fit (`FitAspect`, `FillStretch`, `CompactTouch`) and integer scaling modes, 3-way virtual touch controls (`Auto (Gamepad)` / `Always On` / `Always Off`) with Android long-press menu fallback, and programmatic runtime UI / presentation-rect queries in `src/runtime/host_window.{h,cpp}`. |
| `recomp-ui-0001-android-launcher-files-guard.patch` | `third_party/recomp-ui` | `028fa5c` | Guards `#if defined(__linux__)` desktop `zenity`/`kdialog` file picker code in `src/common/launcher_files.c` with `!defined(__ANDROID__)` and stubs the picker entrypoints on Android so NDK ARM64 builds compile cleanly. |
| `recomp-ui-0002-android-font-scale-scrolling.patch` | `third_party/recomp-ui` | `028fa5c` | Fixes child-window font scaling in `src/common/backends/imgui/runtime_ui_imgui.cpp`, adds wrapped row descriptions, D-pad/stick auto-scrolling, and smooth touch-drag scrolling with click suppression on touch-friendly (Android) builds. |

## Dropping a Patch Upstream

When an upstream submodule incorporates one of these changes and its pinned commit
in AriaRecomp is bumped:

1. Remove the corresponding `.patch` file from `patches/`.
2. Remove its entry from `PATCHES` in `scripts/apply_submodule_patches.py`.
3. Update the table above and re-run `python3 scripts/check_repo_hygiene.py`.
