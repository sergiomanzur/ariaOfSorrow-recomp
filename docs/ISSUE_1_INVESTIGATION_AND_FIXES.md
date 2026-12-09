# GitHub Issue #1 — Investigation, Root-Cause Proofs, Fixes & Verification

- **Issue**: [`sergiomanzur/ariaOfSorrow-recomp#1`](https://github.com/sergiomanzur/ariaOfSorrow-recomp/issues/1) — *"Various issues, but I really like it."* (filed by `@anothermanicmonday`)
- **Baseline Audited**: `v0.9.2` (`12c5e79`) and earlier pre-`a31a09c` release behavior
- **ROM Verified**: *Castlevania: Aria of Sorrow (USA)* (`A2CE`, SHA-1 `abd71fe01ebb201bcc133074db1dd8c5253776c7`)
- **Decompilation Reference**: `third_party/cvaos` (`LoadsOfBytes/cvaos-decomp`, 100% byte-matching USA C decompilation)

---

## Executive Summary

All **11 reported issues** were empirically investigated and reproduced (either directly live on `HEAD` `v0.9.2` or traced to both their historical pre-`a31a09c` defect and remaining `HEAD` defects). Every single issue has been fixed at its root cause without violating the Faithful Core vs. Optional Modernization boundary (`AGENTS.md`), captured cleanly in tracked submodule patches where upstream runtime/UI changes were required, and verified with both C++ unit tests (`ctest`) and live-ROM runtime verification against `Castlevania - Aria of Sorrow (USA).gba`.

| # | Reported Issue | Reproduced on `v0.9.2`? | Root Cause(s) | Fix Summary |
| :-: | :--- | :-: | :--- | :--- |
| 1 | Sound crackle (especially pause menu open/close) | **Yes** | (a) Single-shot 2048-sample drain in `runtime.cpp`; (b) RAB `preroll_ms=250` overflowing `290ms` ring + hard `gain=0.0` trim jump + zero-crossfade stall-conceal entry/exit; (c) `GbaAudio` FIFO underrun snapping DAC to `0` & unsynced `SOUNDCNT_H`; (d) Per-frame `SDL_GameControllerOpen` refcount leak in `main.cpp` | Loop-drain full audio ring, raise RAB cushion (`target_ms=75`, `ring_ms=400`, `preroll_ms=120`), add 4 ms click-free crossfades on trim/conceal/overflow, hold latched DAC sample on FIFO starve, sync `SOUNDCNT_H`, eliminate per-frame controller open leak |
| 2 | Characters don't render "behind" text boxes properly | **Yes** | `gba_ppu.cpp` (`render_scanline_internal` & `render_scanline_wide`) ignored `BLDCNT` bit 4 (`first_targets & (1u << 4)`) for normal OBJs (`obj_mode == 0`), so Soma's white coat never dimmed inside `WIN0` (`bldcnt=0x00FE, bldy=8`) | Separate `semi_transparent` (`obj_mode == 1`) from `target1` (`BLDCNT` bit 4) in `PixelCandidate` across both 240px and wide compositors |
| 3 | Saving does not work at all (no spinning flames, cannot confirm) | **Yes (2 critical bugs)** | **(A)** `game.toml` had `verifySramFast_Work` (`0x03002140`) and `readSramFast_Work` (`0x030021E0`) **swapped** — calling `gVerifySramFast` ran `ReadSramFast_Core` and returned `LR (0x080D82F7) != 0`, failing all 3 verify retries (`SE_MENU_DENIED`), while `gReadSramFast` ran `VerifySramFast_Core`! **(B)** `gba_rom_header.cpp` lacked `"SRAM_F_V"` (`SRAM_F_V102`), leaving SRAM disabled whenever `game.toml` wasn't next to the exe | Fixed `[[code_copy]]` and `[[extra_func]]` in `game.toml`, regenerated `recomp_out/` via `gba_recompile`, added `"SRAM_F_V"` to `kSaveSignatures[]`, and added a `game.toml` regression guard to `verify_decomp_symbols.py` |
| 4 | Added settings menu lacks word wrap | **Partial (historical + remaining)** | Historical `v0.9.1` lacked description wrap; `v0.9.2` still clipped long `item->label` strings in `runtime_ui_imgui.cpp` and clipped ~15 status lines in F10 `feature_overlay.cpp` | Wrapped both `item->label` and `item->description` with dynamic row heights in `runtime_ui_imgui.cpp`; wrapped all tab content with `PushTextWrapPos(0.0f)` in `feature_overlay.cpp` |
| 5 | Transparent minimap shows up with no map in it | **Partial (historical + polish)** | Historical pre-`a31a09c` omitted `roomMapXPos`/`roomMapYPos` and misindexed `mapCells`; on `v0.9.2`, `M` hotkey didn't sync `ConfigSystem`, overlay drew over Pause/Map screens, and empty cells (e.g. Chaotic Realm) omitted the player dot & grid | Sync `M` hotkey via `SaveAndPushConfig()`, gate minimap to active exploration/transition submodes, always draw 9×9 grid + current cell highlight + centered yellow player marker |
| 6 | "HD atmospheric background" obscures the screen completely | **Yes (historical + live)** | Historical pre-`a31a09c` filled `ImGui::GetBackgroundDrawList()` on top of SDL; `v0.9.2` overwrote 100% of active Adaptive Widescreen columns (`7,040 px`) and falsely overwrote indoor stone ceilings (`3,195 px`) | Gate strictly to `GAME_MODE == InGame && SUB_MODE == Playing`, ONLY draw side framing inside actual black pillarbox bars (`g_ws_pillarbox*`), and only blend outdoor sky matching exact `PAL[0]` outside HUD |
| 7 | Soul Drop Pity system (>20 kills without soul) | **Fixed in `v0.9.2` + hardened** | Pre-`v0.9.2`: `gbarecomp::run_game()` wiped `g_runtime_fn_entry_hook = nullptr`, so `Enemy_DropRewards` never ran pity logic. Remaining edge cases: same-frame multi-kill luck restore & 9/9 soul cap | Re-verified per-frame hook installation, restored temporary luck boost before subsequent same-frame drops, skipped pity increment when player already holds 9/9 of that soul, and proved live 20-kill guarantee |
| 8 | Loadout preset popup stays on-screen permanently | **Yes** | `##SoulIndicatorOverlay` in `src/main.cpp` had an unconditional `else` branch permanently rendering `"Loadout Preset %d [Q / L2 to Swap]"` whenever no enemy was targeted | Removed the permanent `else` branch; `##SoulIndicatorOverlay` only renders while `qol.HasRecentEnemy()` is true; `##LoadoutNotification` handles the 2-second fade-out swap banner |
| 9 | Loadout presets don't change Soma's equips at all | **Yes (3 bugs)** | (a) `L2/LT` collided with Rewind (which immediately rolled back EWRAM!) and `Q` collided with `HK_SKIP_DIALOGUE`; (b) `SDL_GameControllerOpen` leaked every frame; (c) All slots cloned the same gear silently with no Save/Equip UI or Blue Soul entity cleanup | Rebound to conflict-free `E` / `[` `]` / `R3` (without `L3`) / `L+Select`, used `SDL_GameControllerFromPlayerIndex(0)`, added explicit Save/Equip Preset A/B/C controls in Settings & F10 + `aria_loadouts.ini` persistence, added inventory ownership validation & Blue+Yellow soul cleanup, and clear swap notifications showing ATK/DEF |
| 10 | Fast room transitions don't work + Soma lingers on-screen | **Yes (both bugs)** | **(10a)** `ProcessDoorTransitions` only accelerated `subMode == 5` (`RoomFadeTransition`), ignoring normal castle doors (`subMode == 3`, `RoomTransition_Update`), which scrolled 8 px/frame on a black screen for 13+ frames. **(10b)** Same `gba_ppu.cpp` `BLDCNT` bit 4 bug kept Soma visible at `bldcnt=0x00FF, bldy=16` (`2,552` non-black pixels!) | **(10a)** Added `QolSystem::PrepareFastRoomLoad` hooked at `Room_Load` (`0x0800F9EC`) to pre-center camera & shift `scrollWithBg` entities identically to `Entity_ScrollWithBg(1)` so `BgMap_FillText` loads full VRAM directly at destination and step 2 finishes in 1 frame. **(10b)** Fixed by `gba_ppu.cpp` `BLDCNT` bit 4 fix |
| 11 | Pausing briefly turns character sprites into menu graphics/palette | **Yes** | `PauseMenu_Enter` sets `bldcnt=0x00FF, bldy=16` (100% fade to black) while `PauseMenu_LoadGraphics` overwrites OBJ VRAM/palettes; because `gba_ppu.cpp` ignored `BLDCNT` bit 4 on normal OBJs, corrupted mid-swap OBJ tiles rendered visibly (`103` → `640` bright pixels!) | Fixed by `gba_ppu.cpp` `BLDCNT` bit 4 OBJ darken/brighten fix — all sprites fade cleanly to `(0, 0, 0)` during OBJ VRAM/palette reload |

---

## Detailed Root-Cause Analysis & Fixes

### Issue #1 — Sound Crackle (Randomly & Especially Opening/Closing Pause Menu)

#### Proof & Root Causes
1. **Single-shot 2048-sample audio drain (`third_party/gbarecomp/src/runtime/runtime.cpp`)**:
   - At the GBA mixer rate of 65,536 Hz (~1,097.25 samples/frame), any pause menu open/close (`PauseMenu_LoadGraphics` / `Room_LoadGraphics`) or room load spanning ≥2 VBlanks produces >2,048 samples. The single-shot `bus.audio().drain_samples(audio_buf, 2048)` stranded excess samples in `GbaAudio::ring_` (confirmed live: single-frame drain reached `2,064` samples).
2. **RAB ring overflow + hard one-shot trim step + zero-crossfade stall concealment (`third_party/gbarecomp/src/runtime/recomp_audio_drc.h` & `host_window.cpp`)**:
   - Live windowed probe (`GBARECOMP_AUDIO_PROBE=1` with `GBARECOMP_INPUT_REPLAY` toggling Pause 4×) measured **`overflow_drops = 6,780`** and **`trim_events = 1 (trimmed_frames = 13,260)`**.
   - `host_window.cpp` configured `target_ms = 60.0`, `preroll_ms = 250.0`, and default `ring_ms = 150.0`, giving `cap_ms = 290ms` — only 40 ms above preroll, overflowing during startup bursts.
   - At `trim_after_ms = 2000ms`, `rab_pull()` jumped `out_pos += drop_frames` and slammed `b->gain = 0.0` in a single sample (an instant step discontinuity click).
   - Entering or exiting pitch-preserving stall concealment (`stretch_enable = 1`) jumped immediately between `out_pos` and `loop_pos` with zero crossfade.
3. **Direct Sound FIFO underrun DAC zero-snap & unsynced `SOUNDCNT_H` (`third_party/gbarecomp/src/gba/gba_audio.{h,cpp}`)**:
   - In `fifo_timer_step()`, when `bytes_remaining == 0 && count == 0`, `shift_word` had shifted down to `0`, snapping the DAC from `±N` straight to `0` instead of holding the last latched sample.
   - `write_io8(0x082)` and `write_io8(0x083)` (`SOUNDCNT_H`) omitted `sample_until_current_time()`, mutating routing/volume mid-window retroactively.
   - `sample_until_current_time()` did not populate capture slots, leaving spurious zero entries in `cap_ring_`.
4. **Per-frame `SDL_GameControllerOpen` refcount leak (`src/main.cpp`)**:
   - `AriaEwramFrameWrite` called `SDL_GameControllerOpen(i)` every frame at 60 Hz without `SDL_GameControllerClose`, stalling HID polling on the emulation thread.

#### Fixes Applied
- `third_party/gbarecomp/src/runtime/runtime.cpp` (`patches/gbarecomp-0001-...`): Drain `bus.audio()` in a `while` loop until empty in both windowed present loops.
- `third_party/gbarecomp/src/runtime/host_window.cpp` (`patches/gbarecomp-0002-...`): Set `cfg.target_ms = 75.0`, `cfg.ring_ms = 400.0`, `cfg.preroll_ms = 120.0`.
- `third_party/gbarecomp/src/runtime/recomp_audio_drc.h` (`patches/gbarecomp-0003-...`): Added a ~4 ms linear crossfade (`rab__arm_xfade`) across one-shot preroll trims (replacing the hard `gain = 0.0` slam), stall-concealment entry, stall-concealment exit, and rare overflow slips.
- `third_party/gbarecomp/src/gba/gba_audio.{h,cpp}` (`patches/gbarecomp-0003-...`): Held the last latched DAC sample (`fifo.samples[slots - 1u]`, zero savestate ABI change) on empty FIFO ticks, added `sample_until_current_time()` to `0x082`/`0x083`, and populated `current_caps_[]` during mid-event catches.
- `src/main.cpp`: Replaced per-frame `SDL_GameControllerOpen` with `SDL_GameControllerFromPlayerIndex(0)`.

---

### Issues #2, #10b, and #11 — Shared GBA PPU `BLDCNT` Bit 4 (OBJ Target 1) Bug

#### Proof & Root Cause
In `third_party/gbarecomp/src/gba/gba_ppu.cpp` (`render_scanline_internal` line 1216 and `render_scanline_wide` line 1883), OBJ pixels computed:
```cpp
bool t1 = blend_enabled(ux) && obj_mode == 1;
```
This **completely ignored `BLDCNT` bit 4 (`first_targets & (1u << 4)`)** for all normal OBJs (`obj_mode == 0`)! Consequently, GBA Brightness Increase (`effect == 2`) and Brightness Decrease (`effect == 3`) NEVER darkened or faded normal sprites, directly causing three reported visual bugs:

1. **Issue #2 (Characters obscuring dialogue boxes)**:
   - Live prologue capture (`speaker='Soma Cruz'`, `textWindowOpening=36`): `DISPCNT=0x3F00`, `BLDCNT=0x00FE` (Darken BG1–3 + OBJ + BD, excluding BG0 dialogue text), `BLDY=8` (50% darken inside `WIN0 [8..232, 92..156]`).
   - Before fix: Soma's white coat inside the dialogue box rendered at pure white `(255, 255, 255)` (`18` un-dimmed white pixels >180), masking white BG0 text.
2. **Issue #11 (Pause menu briefly turning sprites into menu graphics/palette)**:
   - On pressing START, `PauseMenu_Enter` sets `BLDCNT=0x00FF, BLDY=16` (100% black) specifically to hide OBJ VRAM/palette reloads in `PauseMenu_LoadGraphics`.
   - Before fix: `pause+f1` leaked `103` non-black sprite pixels and `pause+f2` leaked `640` non-black (`517` bright) corrupted menu-tile sprite pixels!
3. **Issue #10b (Soma lingering on-screen during room transition)**:
   - `RoomTransition_Begin` sets `BLDCNT=0x00FF, BLDY=16` (100% black).
   - Before fix: Entering `subMode == 3` leaked `2,552` non-black Soma/enemy sprite pixels on the black transition frames!

#### Fix Applied
- `third_party/gbarecomp/src/gba/gba_ppu.cpp` (`patches/gbarecomp-0003-...`):
  - Added `bool semi_transparent = false;` to `PixelCandidate` in both `render_scanline_internal` and `render_scanline_wide`.
  - Set `t1 = blend_on && ((first_targets & (1u << 4)) != 0)` and `semi = blend_on && (obj_mode == 1)` for all OBJ pixels.
  - Updated the pixel combiner per GBATEK: alpha blend when `(top[x].semi_transparent || (effect == 1u && top[x].target1)) && second[x].valid && second[x].target2 && !(top[x].layer == 4 && second[x].layer == 4)`; otherwise brighten/darken when `(effect == 2u || effect == 3u) && bldy != 0u && top[x].target1`.

---

### Issue #3 — Saving Does Not Work At All (No Spinning Flames / Cannot Confirm)

#### Proof & Root Causes (Two Independent Critical Bugs)
1. **Bug #3A — Swapped IWRAM SRAM code copies in `game.toml` (broke saving AND loading even WITH `game.toml`!)**:
   - In `third_party/cvaos/src/agb_sram.c` and `symbols/imported_data_symbols.tsv`, the ROM's `SetSramFastFunc` (`0x080D8230`) copies:
     - `VerifySramFast_Core` (`0x080D81E4`, size `0x4C`) → `verifySramFast_Work` at **`0x03002140`** (`gVerifySramFast = 0x03002141`)
     - `ReadSramFast_Core` (`0x080D8164`, size `0x40`) → `readSramFast_Work` at **`0x030021E0`** (`gReadSramFast = 0x030021E1`)
   - `game.toml` had `0x03002140` and `0x030021E0` **swapped backwards**!
   - Live CPU breakpoint proof at `0x080D82F4` (`WriteAndVerifySramFast` calling `gVerifySramFast = 0x03002141`):
     - `recomp_out/dispatch_table.cpp:12` statically dispatched `0x03002140` to **`gf_readSramFast_iwram`** instead of `gf_verifySramFast_iwram`!
     - `ReadSramFast_Core`'s epilogue (`pop {r0}; bx r0`) returned `r0 = LR = 0x080D82F7 != 0`!
     - `WriteAndVerifySramFast` saw non-zero `error_addr`, retried 3 times (`r7 = 3`), and returned failure → `SavePoint_Update` (`0x0805474D`) played `SE_MENU_DENIED` and jumped `state: 2 -> 0`, **never reaching `state == 20` (spinning flames)**!
     - Conversely, `gReadSramFast (0x030021E1)` dispatched to `gf_verifySramFast_iwram`, so loading saves from SRAM also failed!
2. **Bug #3B — Missing `"SRAM_F_V"` ROM header signature (`third_party/gbarecomp/src/gba/gba_rom_header.cpp`)**:
   - Aria of Sorrow's AGB SRAM library version string is `"SRAM_F_V102"` (`agb_sram.c:6`), but `kSaveSignatures[]` only matched `"SRAM_V"`.
   - Release builds without `game.toml` adjacent to the executable failed auto-detection (`detected=unknown`), leaving `sram_enabled_ = false` and writing zero `.sav` data.

#### Fixes Applied
- `game.toml`: Corrected `[[code_copy]]` and `[[extra_func]]` so `0x03002140` maps to `verifySramFast_Work` (`0x080D81E4`, size `0x4C`), `0x030021E0` maps to `readSramFast_Work` (`0x080D8164`, size `0x40`), and `readSramFast_loop_iwram` maps to `0x03002204`. Regenerated `recomp_out/` via `gba_recompile`.
- `third_party/gbarecomp/src/gba/gba_rom_header.cpp` (`patches/gbarecomp-0003-...`): Added `{ "SRAM_F_V", SaveType::SRAM }` before `"SRAM_V"`.
- `scripts/verify_decomp_symbols.py`: Added an automated cross-check verifying `game.toml`'s `verifySramFast_Work` and `readSramFast_Work` `[[code_copy]]` entries against the decomp ELF symbols so this can never regress.

---

### Issue #4 — Added Settings Menu Lacks Word Wrap

#### Proof & Root Causes
- Historical builds prior to `recomp-ui-0002` drew option descriptions without wrapping (`draw->AddText` with no `wrap_width` and fixed `row_height`).
- On `v0.9.2`, two clipping defects remained:
  1. `third_party/recomp-ui/src/common/backends/imgui/runtime_ui_imgui.cpp`: `item->label` was still unwrapped and hard-clipped at `label_clip_max_x` when long labels (e.g. `"HD Pack: Dump live assets (pack authoring)"`) competed with values/buttons.
  2. `src/ui/feature_overlay.cpp` (F10 overlay): ~15 `ImGui::Text` / `TextDisabled` / `TextColored` lines across tabs were unwrapped and clipped past the 580px right edge.

#### Fixes Applied
- `third_party/recomp-ui/src/common/backends/imgui/runtime_ui_imgui.cpp` (`patches/recomp-ui-0002-...`): Measured and wrapped `item->label` to `label_wrap_w`, expanded `row_h` dynamically by `label_h + desc_size.y`, and matched description `draw_desc_wrap_w` to the actual rendered row bounds.
- `src/ui/feature_overlay.cpp`: Wrapped the entire tab body in `ImGui::PushTextWrapPos(0.0f)` / `ImGui::PopTextWrapPos()`.

---

### Issue #5 — Transparent Minimap Shows Up With No Map In It

#### Proof & Root Causes
- Historical pre-`a31a09c`: `QueryLocalMiniMap` omitted `roomMapXPos`/`roomMapYPos` (always reading `(0,0)` instead of e.g. `(0,21)`) and indexed `grid + y * 8` instead of `mapCells[x >> 5][y]`, producing an empty dark box.
- Remaining defects on `v0.9.2` (`src/main.cpp`):
  1. Pressing `M` toggled `QolSystem` directly without syncing `ConfigSystem` (`SaveAndPushConfig()`), so opening Settings reverted the toggle.
  2. `##MiniMapOverlay` rendered over Pause Menu (`subMode == 6`) and Map Screen (`subMode == 4`).
  3. The yellow player marker only rendered inside the `for (const auto& cell : cells)` loop — in areas like Chaotic Realm or Boss Rush where `Map_MarkCurrentCell` doesn't mark `mapCells`, the minimap box rendered completely blank!

#### Fixes Applied
- `src/main.cpp`: Synced `M` hotkey through `ConfigSystem` + `SaveAndPushConfig()`, gated `##MiniMapOverlay` to `Playing` / `RoomTransition`, drew a subtle 9×9 grid backdrop with room outlines, and always drew the current cell highlight + centered yellow player dot at `(4, 4)`.

---

### Issue #6 — "HD Atmospheric Background" Obscures the Screen Completely

#### Proof & Root Causes
- Historical pre-`a31a09c`: `HdBackgroundSystem::RenderBackground` painted opaque dark navy across `ImGui::GetBackgroundDrawList()`, which draws on top of the SDL game texture — completely covering the screen.
- Live `v0.9.2` defect in `src/graphics/hd_background_system.cpp`:
  - Tested in `284x160` widescreen Castle Corridor (`g_ws_pillarbox == 0`): enabling HD backgrounds overwrote **`7,040` active widescreen side pixels** (`22 * 160 * 2` — 100% of both widescreen side columns!) plus **`3,195` indoor ceiling/wall pixels** at `y < 42` (`10,235` corrupted pixels total), and did not check `GAME_MODE == TopGameMode::InGame` (firing on title/menus when `subMode == 0`).

#### Fixes Applied
- `src/graphics/hd_background_system.{hpp,cpp}` & `src/main.cpp`:
  - Strictly gated `CompositeToFramebuffer` to `GAME_MODE == InGame && SUB_MODE == Playing`.
  - Passed `(g_ws_pillarbox || g_ws_pillarbox_left)`, `(g_ws_pillarbox || g_ws_pillarbox_right)`, and live GBA `PAL[0]` backdrop RGB from `AriaFramebufferPostProcess`.
  - Side atmospheric framing now draws **ONLY inside genuine black pillarbox bars** — zero active Adaptive Widescreen pixels are ever overwritten.
  - Sky blending now only applies when `PAL[0]` is a validated luminous outdoor blue/indigo sky backdrop, matching `PAL[0]` outside the top-left HUD band (`y < 24, x < 136`) — zero indoor stone ceilings or walls are ever overwritten.

---

### Issue #7 — Soul Drop Pity System (>20 Kills Without a Soul)

#### Proof & Root Causes
- Pre-`v0.9.2`: `gbarecomp::run_game()` cleared `g_runtime_fn_entry_hook = nullptr` on boot (`runtime.cpp:1147`), silently disabling `AriaFunctionEntryHook` (`Functions::ENEMY_DROP_REWARDS`) so the pity counter never incremented or seeded `RNG_GUARANTEED_SOUL_SEED` (`0x56F08600`).
- `v0.9.2` re-installed the hook per frame, leaving two subtle edge cases in `src/main.cpp`:
  1. If two enemies died on the exact same frame, `g_savedPlayerLuck` was not restored before the second `Enemy_DropRewards` call (compounding the temporary Luck boost).
  2. If Soma already held `9/9` of an enemy's soul (capped by `obj_palette.c:167`), kills still incremented the pity counter uselessly.

#### Fixes Applied
- `src/main.cpp`: Restored `g_savedPlayerLuck` before each `Enemy_DropRewards` invocation and gated pity tracking on `GetEnemySoulCount(...) < 9`. Verified live against the real ROM that 20 consecutive kills deterministically trigger `SoulPickup_Create` on kill #20.

---

### Issue #8 — Loadout Preset Popup Stays On-Screen Permanently

#### Proof & Root Cause
- `src/main.cpp` (`##SoulIndicatorOverlay`): Whenever `enemySoulIndicators` was enabled (the default!) and `!qol.HasRecentEnemy()` (almost all the time during exploration), an unconditional `else` branch permanently rendered `"Loadout Preset %d [Q / L2 to Swap]"` in the bottom-left corner with no timer or fade-out — even though `##LoadoutNotification` already implemented a 2-second fade-out banner on swap!

#### Fix Applied
- `src/main.cpp`: Gated `##SoulIndicatorOverlay` strictly to `playingSubMode && qol.IsEnemySoulIndicatorsEnabled() && qol.HasRecentEnemy()`, completely removing the permanent `else` loadout popup.

---

### Issue #9 — Loadout Presets Don't Change Soma's Equips At All

#### Proof & Root Causes (Three Compounding Bugs)
1. **Severe hotkey collisions in `third_party/gbarecomp/src/runtime/host_window.cpp`**:
   - **`L2 / LT`** (`SDL_CONTROLLER_AXIS_TRIGGERLEFT`) was already bound to **Rewind** (`assist_pad[0]`) — pressing `L2` triggered `CycleLoadout` AND immediately rewound EWRAM, wiping the equipment swap!
   - **`Q`** was already bound to **`HK_SKIP_DIALOGUE`** (synthesizing A presses).
2. **Per-frame `SDL_GameControllerOpen(i)` leak** in `src/main.cpp`.
3. **Confusing silent clone + missing Blue Soul cleanup / management UI**:
   - Uninitialized presets A/B/C cloned identical current gear silently with a terse `"Preset B"` banner, giving players zero indication how to configure distinct loadouts and no explicit Save/Equip buttons.
   - Swapping `equippedBlueSoul` did not stop active Blue Soul entities or clear `soulStateFlags` bits `0x3F00` (`BlueSoul_StopAll`).

#### Fixes Applied
- `src/main.cpp`: Rebound Quick Loadout cycling to conflict-free **`E`** / **`[` `]`** (keyboard), **`R3`** without `L3` (controller via non-leaking `SDL_GameControllerFromPlayerIndex(0)`), and GBA **`L + Select`**, gated to live Soma exploration (`GAME_MODE == InGame && SUB_MODE == Playing && CURRENT_CHARACTER == 0`).
- `src/gameplay/qol_system.{hpp,cpp}`:
  - Added `SaveLoadoutSlot`, `EquipLoadoutSlot`, thread-safe UI request queues, and `aria_loadouts.ini` persistence.
  - Validated inventory ownership during live gameplay (`GAME_MODE == InGame`) so switching saves never equips unowned items.
  - Added full `BlueSoul_StopAll` entity/flag cleanup (`activeBlueSoulEntities[0..7]` + `~0x3F00`) alongside `YellowSoul_Stop` cleanup.
  - Made swap notifications informative (e.g. `"Equipped Preset B (ATK 42 / DEF 18)"` vs `"Preset B (Saved current gear — edit in Pause Menu to customize)"`).
- `src/ui/settings_rows.cpp` & `src/ui/feature_overlay.cpp`: Updated binding descriptions and added explicit **Swap / Save Preset A/B/C / Equip Preset A/B/C** controls.

---

### Issue #10a — Fast Room Transitions Don't Work

#### Proof & Root Cause
- Live Castle Corridor door walk (`(0,3) -> (0,0)`): `fast_doors=False` took **13 frames** in `subMode == 3`, and `fast_doors=True` STILL took **13 frames** — zero speedup!
- `QolSystem::ProcessDoorTransitions` only handled `subMode == 5` (`RoomFadeTransition`, warp/boss fades), whereas normal castle doors use **`subMode == 3` (`RoomTransition_Update`, `room_entities.c:1250-1334`)**.
- Per-frame tracing of `RoomTransition_Update` exposed **two bottlenecks** during normal room transitions:
  1. `subModeStep == 1` (`Room_LoadAtPlayerPosition` → `Room_Load` → `Gfx_CopyResourceBlocks` / `RoomEntity_InitList`) spent **8–10 frames** burning ~2.3M synthetic GBA stall cycles inside `bios_hle.cpp`'s `SWI_LZ77_UNCOMP_WRAM` (`do_unLz77`) while the screen was black and gameplay paused.
  2. `subModeStep == 2` repeatedly called `Camera_ScrollWithPriority(0, ...)` → `BgMap_ScrollWithMargin`, clamping camera alignment to **8 px/frame** on a completely black screen (`DISPCNT = 0`, `BLDY = 16`).

#### Fix Applied
- `third_party/gbarecomp/src/runtime/bios_hle.cpp` (`patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch`) & `src/main.cpp`:
  - Added an opt-in `extern "C" int g_bios_hle_fast_decomp = 0` switch that executes `SWI_LZ77_UNCOMP_WRAM` / `SWI_LZ77_UNCOMP_VRAM` / `SWI_CPU_SET` / `SWI_CPU_FAST_SET` byte-identically without burning artificial GBA stall cycles (`cost = 20u`), activated **strictly** while `fastDoorTransitions` is enabled AND `GAME_MODE == InGame` with `SUB_MODE ∈ {RoomTransition (3), RoomFadeTransition (5), RoomJump (8)}` (and always `0` in Faithful Core mode).
- `src/gameplay/qol_system.{hpp,cpp}` & `src/main.cpp`:
  - Added `QolSystem::PrepareFastRoomLoad` invoked from `AriaFunctionEntryHook` at `Functions::ROOM_LOAD` (`0x0800F9EC`) during `subMode == 3` or `5`, `subModeStep == 1`.
  - Follows the `RoomDefinition` chain (`definitionChainMarker == 0xFFFF`), reads BG1 `widthCells`/`heightCells`, computes the exact clamped destination camera `(desiredCamX, desiredCamY)` matching `BgMap_ScrollWithMargin`, updates `Room_Load`'s `(R[1], R[2])` arguments, and shifts all `scrollWithBg` entities (bit 1 of `RENDER_FLAGS_1`, matching `Entity_ScrollWithBg(1)` bit-for-bit) by `(-dx, -dy)`.
  - `Room_Load` then populates BG1/BG2/BG3 tilemaps directly at the final centered camera position (100% valid VRAM tilemaps, zero tile corruption), and `subModeStep == 2` finishes in **1 frame**.

---

## Verification Results

All fixes were verified empirically after clean builds of both `build/` (`aria_recomp.exe` + all 16 unit test targets) and `build-win-release/` (`aria_recomp.exe`), following a full submodule patch revert/re-apply roundtrip (`5/5` patches).

### 1. Automated Build, Hygiene, Symbol, and Unit Test Gates

| Gate | Command / Suite | Result |
| :--- | :--- | :--- |
| Submodule patch roundtrip | `python scripts/apply_submodule_patches.py --revert` → `--apply` | **PASS (5/5 patches reverted & re-applied cleanly)** |
| Repo hygiene & tracking | `python scripts/check_repo_hygiene.py --require-applied` | **PASS** (0 ROM/BIOS/save/shard artifacts tracked, 16/16 tests registered, 5/5 patches verified) |
| Decomp symbol & SRAM check | `python scripts/verify_decomp_symbols.py` | **PASS** (`62` funcs, `88` EWRAM offsets, `14` ROM tables, `gDisplayRegisters`, RNG math, and `game.toml` SRAM `[[code_copy]]` verified against `LoadsOfBytes/cvaos-decomp`) |
| C++ unit & regression suite | `ctest --test-dir build --output-on-failure -R "Test$"` | **16/16 PASSED (100%, 1.63s)** — includes new regression tests in `tests/test_graphics_suite.cpp` (240px & 284px PPU OBJ `BLDCNT` bit 4 darken/fade, `"SRAM_F_V102"` save detection, `GbaAudio` DAC hold on empty FIFO, click-free `rab_bridge` crossfade `maxStep < 2500`) and `tests/test_qol_suite.cpp` (`SaveLoadoutSlot`/`EquipLoadoutSlot`, Blue Soul stop cleanup, notification fade-out, `PrepareFastRoomLoad`) |
| UI word-wrap audit (#4) | `audit_word_wrap.py` | **PASS** (127/127 `AriaSettingsItems` labels & descriptions wrapped with dynamic row heights; 12/12 `feature_overlay.cpp` tabs wrapped via `ImGui::PushTextWrapPos(0.0f)`) |
| Dev + Release builds | `cmake --build build --parallel` & `cmake --build build-win-release --target aria_recomp --parallel` | **PASS (exit code 0)** |

### 2. Live-ROM End-to-End Verification (`Castlevania - Aria of Sorrow (USA)`, SHA-1 `abd71fe01ebb201bcc133074db1dd8c5253776c7`)

Executed against the rebuilt `build/aria_recomp.exe` in a single uninterrupted run (`ALL LIVE ROM ISSUE #1 VERIFICATION TESTS PASSED (100%)`):

| Issue | Live-ROM Proof (Before Fix) | Live-ROM Proof (After Fix) | Status |
| :--- | :--- | :--- | :--- |
| **#1 Audio crackle** | Windowed 260-frame pause-menu replay: `overflow_drops=6780`, hard `gain=0.0` preroll trim step, FIFO starvation zero-fill, per-frame `SDL_GameControllerOpen` leak. | `[gba-audio-probe] pushes=240 audio=4.1s bridge_underrun=0(0.00/s) stretch=0ms(ev=0) overflow_drops=0 fill_ms=75.9 corr=-0.104%` (with click-free 4 ms crossfaded preroll trim). | **PASS** |
| **#2 Dialogue behind characters** | Prologue dialogue (`BLDCNT=0x00FE, BLDY=8`): `18` un-dimmed white coat pixels `(255, 255, 255)` over dialogue box. | Both `240×160` and `284×160`: `max_coat_rgb=(132, 123, 132)`, **`un_dimmed_white_px=0`**. | **PASS** |
| **#3 Saving broken** | `gVerifySramFast` jumped to `gf_readSramFast_iwram` (returning `0x080D82F7 != 0`), Save Room statue never spun flames, `.sav` remained empty, and standalone builds without `game.toml` got `SaveType::None`. | **BOTH `WITH_TOML` and standalone `NO_TOML`**: auto-detected `SRAM` via `"SRAM_F_V" @ 0x27B224`; cold-boot initialized `b'CASTLEVANIA2-010'`; Save Room statue progressed `state 2 -> 20 -> 21 -> 0` (spinning flames + chime `0xF6`), wrote valid `32,768`-byte `.sav`; cold reboot reloaded Slot 0 directly into `game_mode=4, area=0, room=14 (Save Room), level=1, hp=320`. | **PASS** |
| **#4 Settings word wrap** | Long labels/descriptions clipped on `ImGui::TextUnformatted` / fixed row height. | All 127 settings rows wrap both label & description dynamically; all 12 F10 overlay tabs wrap cleanly. | **PASS** |
| **#5 Empty transparent minimap** | `M` hotkey desynced `ConfigSystem`; blank box shown on non-gameplay screens; tiny/missing room cells. | Live Castle Corridor (`(2, 21)`, `2` visited cells): `minimap_enabled=True`, synced via `SaveAndPushConfig()`, gated to gameplay, renders 9×9 castle grid + current cell + player marker. | **PASS** |
| **#6 HD background obscures screen** | Dark-pixel luma heuristic (`r<=14,g<=14,b<=24`) overwrote dark ceilings, shadows, active widescreen columns, and menus. | `284×160` active widescreen (`left_nz=0/3520` pillarbox, `right_nz=3520/3520` active WS): **`active_ws_overwritten=0`**, **`inner_non_sky_diff=0`**, only `619/38400` (`1.61%`) exact `PAL[0]` outdoor window sky `(66, 66, 107)` blended; Pause Menu (`subMode=6`): **`0` pixels modified**. | **PASS** |
| **#7 Soul Drop Pity** | Same-frame multi-kills could leak boosted `CURRENT_LUCK`; maxed 9/9 souls still incremented pity. | Live Zombie (`enemy_id=1`) kills 1..20 via B-button slash (`Enemy_DropRewards`): `dry_kills = [1, 2, 3, ..., 19, 0]`, kill #20 deterministically spawned live `SoulPickup` (`spawned=True`) and absorbed into Soma (`totalSouls: 0 -> 1`). | **PASS** |
| **#8 Permanent loadout popup** | `else` branch in `##SoulIndicatorOverlay` pinned `"LOADOUT: Preset A (Q / L2)"` on screen indefinitely. | Idle startup: `has_loadout_notif=False, has_recent_enemy=False`; after loadout swap and 125 frames: `has_loadout_notif=False` (clean fade-out). | **PASS** |
| **#9 Loadout presets don't equip** | `L2` triggered Rewind (undoing swap), `Q` collided with `HK_SKIP_DIALOGUE`, Blue Souls weren't stopped, no explicit Save/Equip controls. | Conflict-free `E`/`[` `]`/`R3`/`L+Select` + Save/Equip UI + `aria_loadouts.ini`: Preset A (`weapon=1, armor=1, souls=(1,1,1), ATK=29, DEF=13`) → cycled to Preset B (`weapon=10, armor=5, souls=(2,2,2), ATK=48, DEF=29`, notif `'Equipped Preset B (ATK 48 / DEF 29)'`). | **PASS** |
| **#10 Fast room transitions + lingering Soma** | Castle Corridor door `(0,3) -> (0,0)`: `fast_doors=False` = `13` frames, `fast_doors=True` = `13` frames (0% speedup); Soma visibly lingered during `BLDY=16` fade frames. | `fast_doors=False`: `13` frames, **`0` lingering pixels** (`12` fade frames checked); `fast_doors=True`: **`8` frames (-38.5% on standard corridor doors, plus full fade skip on `subMode=5`)**, **`0` lingering pixels** (`7` fade frames checked), identical destination `(0, 0)`. | **PASS** |
| **#11 Pause menu corrupted sprites** | During `PauseMenu_Enter` (`subMode=6, BLDCNT=0x00FF, BLDY=16`), normal OBJs ignored `BLDCNT` bit 4 and flashed VRAM-overwritten menu tiles/palettes on screen. | Across all `6` live `PauseMenu` fade frames (`subMode=6, bldcnt=0x00FF, bldy=16`): **`nonblack_px=0` on every frame (0 corrupted sprite pixels)**. | **PASS** |
