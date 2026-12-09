#!/usr/bin/env python3
"""apply_submodule_patches.py — Idempotently apply, check, or revert
AriaRecomp's tracked patches against third_party/ git submodules.

Uses only the Python 3 standard library and `git apply`. Works identically on
Windows (including core.autocrlf=true), Linux, and macOS.
"""

from __future__ import annotations

import argparse
import dataclasses
import pathlib
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent


@dataclasses.dataclass(frozen=True)
class SubmodulePatch:
    submodule: str
    patch_file: str
    base_commit: str
    summary: str


PATCHES: tuple[SubmodulePatch, ...] = (
    SubmodulePatch(
        submodule="third_party/gbarecomp",
        patch_file="patches/gbarecomp-0001-windowed-framebuffer-post-process.patch",
        base_commit="19ecf46aca5f306620e56f942e8e49a958320a14",
        summary="Invoke opts.framebuffer_post_process and drain full audio ring in both windowed present loops",
    ),
    SubmodulePatch(
        submodule="third_party/gbarecomp",
        patch_file="patches/gbarecomp-0002-handheld-l3r3-fullscreen-touch.patch",
        base_commit="19ecf46aca5f306620e56f942e8e49a958320a14",
        summary="Add left analog stick movement, L3+R3 settings toggle, live fullscreen/fit & auto touch-controls, presentation rect query, and audio DRC buffer cushion",
    ),
    SubmodulePatch(
        submodule="third_party/gbarecomp",
        patch_file="patches/gbarecomp-0003-ppu-obj-blend-sram-audio-fixes.patch",
        base_commit="19ecf46aca5f306620e56f942e8e49a958320a14",
        summary="Fix PPU BLDCNT bit 4 OBJ darken/brighten, add SRAM_F_V save signature, hold Direct Sound DAC on FIFO underrun, and add click-free RAB crossfades",
    ),
    SubmodulePatch(
        submodule="third_party/recomp-ui",
        patch_file="patches/recomp-ui-0001-android-launcher-files-guard.patch",
        base_commit="028fa5c238265090a6596d1256168bb0b69b0e60",
        summary="Guard Linux zenity/kdialog file pickers with !defined(__ANDROID__)",
    ),
    SubmodulePatch(
        submodule="third_party/recomp-ui",
        patch_file="patches/recomp-ui-0002-android-font-scale-scrolling.patch",
        base_commit="028fa5c238265090a6596d1256168bb0b69b0e60",
        summary="Scale child-panel fonts, wrap row labels and descriptions cleanly, and add D-pad auto-scroll & touch-drag scrolling on Android",
    ),
)


def run_git(cwd: pathlib.Path, args: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        ["git", "-C", str(cwd), *args],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def submodule_head(submod_dir: pathlib.Path) -> str:
    res = run_git(submod_dir, ["rev-parse", "HEAD"])
    return res.stdout.strip() if res.returncode == 0 else ""


def patch_state(submod_dir: pathlib.Path, patch_path: pathlib.Path) -> tuple[str, str]:
    """Return (state, detail) where state is one of:
    MISSING_SUBMODULE, MISSING_PATCH, APPLIED, PENDING, CONFLICT.
    """
    if not submod_dir.exists() or not (submod_dir / ".git").exists():
        return (
            "MISSING_SUBMODULE",
            "Submodule is not initialized. Run: git submodule update --init --recursive",
        )
    if not patch_path.exists():
        return ("MISSING_PATCH", f"Patch file missing: {patch_path}")

    # Check if already applied (reverse check succeeds)
    rev = run_git(submod_dir, ["apply", "--reverse", "--check", str(patch_path)])
    if rev.returncode == 0:
        return ("APPLIED", "already applied cleanly")

    # Check if cleanly applicable
    fwd = run_git(submod_dir, ["apply", "--check", str(patch_path)])
    if fwd.returncode == 0:
        return ("PENDING", "cleanly applicable")

    detail = (fwd.stderr or rev.stderr or "git apply failed").strip()
    return ("CONFLICT", detail)


def cmd_status() -> int:
    had_error = False
    for p in PATCHES:
        submod_dir = REPO_ROOT / p.submodule
        patch_path = REPO_ROOT / p.patch_file
        state, detail = patch_state(submod_dir, patch_path)
        head = submodule_head(submod_dir)[:10] if submod_dir.exists() else "n/a"
        base = p.base_commit[:10]
        base_note = "" if (not head or head == base) else f" (HEAD={head}, expected={base})"
        print(f"[{state:17s}] {p.patch_file} -> {p.submodule}{base_note}")
        if state in ("CONFLICT", "MISSING_SUBMODULE", "MISSING_PATCH"):
            print(f"                    {detail}")
            had_error = True
    return 1 if had_error else 0


def cmd_check(require_applied: bool) -> int:
    errors: list[str] = []
    for p in PATCHES:
        submod_dir = REPO_ROOT / p.submodule
        patch_path = REPO_ROOT / p.patch_file
        state, detail = patch_state(submod_dir, patch_path)
        if state == "APPLIED":
            print(f"[OK]      {p.patch_file} (applied in {p.submodule})")
        elif state == "PENDING" and not require_applied:
            print(f"[OK]      {p.patch_file} (cleanly applicable to {p.submodule})")
        elif state == "PENDING" and require_applied:
            msg = f"{p.patch_file} is NOT applied to {p.submodule}. Run: python3 scripts/apply_submodule_patches.py"
            print(f"[FAIL]    {msg}", file=sys.stderr)
            errors.append(msg)
        else:
            msg = f"{p.patch_file} -> {p.submodule}: {state}: {detail}"
            print(f"[FAIL]    {msg}", file=sys.stderr)
            errors.append(msg)

    if errors:
        return 1
    print(f"[PASS] All {len(PATCHES)} submodule patch(es) verified.")
    return 0


def cmd_apply() -> int:
    errors: list[str] = []
    for p in PATCHES:
        submod_dir = REPO_ROOT / p.submodule
        patch_path = REPO_ROOT / p.patch_file
        state, detail = patch_state(submod_dir, patch_path)
        if state == "APPLIED":
            print(f"[OK]      Already applied: {p.patch_file} ({p.submodule})")
            continue
        if state != "PENDING":
            msg = f"Cannot apply {p.patch_file} to {p.submodule}: {state}: {detail}"
            print(f"[ERROR]   {msg}", file=sys.stderr)
            errors.append(msg)
            continue

        res = run_git(submod_dir, ["apply", "--whitespace=nowarn", str(patch_path)])
        if res.returncode != 0:
            msg = f"Failed to apply {p.patch_file}: {res.stderr.strip()}"
            print(f"[ERROR]   {msg}", file=sys.stderr)
            errors.append(msg)
            continue
        print(f"[APPLIED] {p.patch_file} -> {p.submodule}")

    if errors:
        return 1
    print(f"[PASS] Submodule patches up to date ({len(PATCHES)}/{len(PATCHES)}).")
    return 0


def cmd_revert() -> int:
    errors: list[str] = []
    for p in PATCHES:
        submod_dir = REPO_ROOT / p.submodule
        patch_path = REPO_ROOT / p.patch_file
        state, detail = patch_state(submod_dir, patch_path)
        if state == "PENDING":
            print(f"[OK]      Already clean: {p.patch_file} ({p.submodule})")
            continue
        if state != "APPLIED":
            msg = f"Cannot revert {p.patch_file} in {p.submodule}: {state}: {detail}"
            print(f"[ERROR]   {msg}", file=sys.stderr)
            errors.append(msg)
            continue

        res = run_git(submod_dir, ["apply", "--reverse", "--whitespace=nowarn", str(patch_path)])
        if res.returncode != 0:
            msg = f"Failed to revert {p.patch_file}: {res.stderr.strip()}"
            print(f"[ERROR]   {msg}", file=sys.stderr)
            errors.append(msg)
            continue
        print(f"[REVERTED] {p.patch_file} <- {p.submodule}")

    if errors:
        return 1
    print(f"[PASS] All {len(PATCHES)} submodule patch(es) reverted cleanly.")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Apply, check, or revert AriaRecomp's tracked submodule patches."
    )
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument(
        "--apply",
        action="store_true",
        help="Apply all submodule patches idempotently (default).",
    )
    mode.add_argument(
        "--check",
        action="store_true",
        help="Verify all patches are applied or cleanly applicable without modifying files.",
    )
    mode.add_argument(
        "--revert",
        action="store_true",
        help="Revert all applied submodule patches.",
    )
    mode.add_argument(
        "--status",
        action="store_true",
        help="Print the status of each tracked submodule patch.",
    )
    parser.add_argument(
        "--require-applied",
        action="store_true",
        help="With --check, fail if any patch is not currently applied.",
    )

    args = parser.parse_args()
    if args.status:
        return cmd_status()
    if args.check:
        return cmd_check(require_applied=args.require_applied)
    if args.revert:
        return cmd_revert()
    return cmd_apply()


if __name__ == "__main__":
    sys.exit(main())
