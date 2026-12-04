#!/usr/bin/env python3
"""check_repo_hygiene.py — Enforces AriaRecomp's repository integrity rules:

  1. Legal & redistribution boundary: zero ROMs, BIOS dumps, saves, savestates,
     recomp_out/ shards, or compiled binaries tracked in git.
  2. Unit test coverage: every tests/test_*.cpp is registered in CMakeLists.txt.
  3. Submodule patch integrity: every patches/*.patch is registered in
     scripts/apply_submodule_patches.py and verified against third_party/.
  4. Decomp symbol verification: runs scripts/verify_decomp_symbols.py against
     third_party/cvaos (LoadsOfBytes/cvaos-decomp).

Exit 0 when all checks pass; non-zero on any violation.
"""

from __future__ import annotations

import argparse
import pathlib
import re
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent

PROHIBITED_EXTENSIONS = {
    ".gba",
    ".gbc",
    ".gb",
    ".sav",
    ".srm",
    ".ips",
    ".ups",
    ".bps",
    ".state",
    ".dmp",
    ".core",
    ".exe",
    ".dll",
    ".so",
    ".dylib",
    ".apk",
    ".aab",
}

PROHIBITED_TOP_DIRS = {
    "recomp_out",
    "bios",
    "rom",
    "extracted_assets",
    "hd_extracted",
    "hd_dumps",
    "recomp_cache",
    "build",
    "dist",
    "release-stage",
    "shards",
    "generated",
}

ALLOWED_BIN_PREFIXES = ("assets/backgrounds/",)
ALLOWED_PATCH_PREFIXES = ("patches/",)
STATE_FILE_RE = re.compile(r"\.state\d+(\..+)?$", re.IGNORECASE)
MAX_TRACKED_FILE_BYTES = 20 * 1024 * 1024  # 20 MiB


def list_tracked_files() -> list[str]:
    res = subprocess.run(
        ["git", "-C", str(REPO_ROOT), "ls-files", "-z"],
        capture_output=True,
        check=True,
    )
    raw = res.stdout.decode("utf-8", errors="replace")
    return [entry for entry in raw.split("\0") if entry]


def check_legal_and_tracked_files() -> list[str]:
    errors: list[str] = []
    tracked = list_tracked_files()

    for rel in tracked:
        norm = rel.replace("\\", "/")
        parts = norm.split("/")
        top = parts[0]

        if top in PROHIBITED_TOP_DIRS or top.startswith("recomp_cache") or top.startswith("build-"):
            errors.append(f"Prohibited directory tracked in git: {norm}")
            continue

        suffix = pathlib.PurePosixPath(norm).suffix.lower()
        if suffix in PROHIBITED_EXTENSIONS or STATE_FILE_RE.search(norm):
            errors.append(f"Prohibited binary/ROM/save artifact tracked in git: {norm}")
            continue

        if suffix == ".bin" and not norm.startswith(ALLOWED_BIN_PREFIXES):
            errors.append(
                f"Unexpected .bin file tracked outside {ALLOWED_BIN_PREFIXES}: {norm}"
            )
            continue

        if suffix == ".patch" and not norm.startswith(ALLOWED_PATCH_PREFIXES):
            errors.append(
                f"Unexpected .patch file tracked outside {ALLOWED_PATCH_PREFIXES}: {norm}"
            )
            continue

        full = REPO_ROOT / norm
        if full.is_file():
            size = full.stat().st_size
            if size > MAX_TRACKED_FILE_BYTES:
                errors.append(
                    f"Tracked file exceeds {MAX_TRACKED_FILE_BYTES // (1024 * 1024)} MiB limit: "
                    f"{norm} ({size} bytes)"
                )

    return errors


def check_unit_tests_registered() -> tuple[int, list[str]]:
    errors: list[str] = []
    cmake_path = REPO_ROOT / "CMakeLists.txt"
    cmake_text = cmake_path.read_text(encoding="utf-8")

    test_files = sorted((REPO_ROOT / "tests").glob("test_*.cpp"))
    for tf in test_files:
        rel = f"tests/{tf.name}"
        if rel not in cmake_text:
            errors.append(f"Unit test source not registered in CMakeLists.txt: {rel}")

    add_test_count = len(re.findall(r"\badd_test\s*\(", cmake_text))
    if add_test_count < len(test_files):
        errors.append(
            f"CMakeLists.txt registers {add_test_count} add_test() calls "
            f"for {len(test_files)} tests/test_*.cpp files"
        )
    return len(test_files), errors


def check_patch_manifest() -> tuple[int, list[str]]:
    errors: list[str] = []
    patches_dir = REPO_ROOT / "patches"
    script_text = (REPO_ROOT / "scripts" / "apply_submodule_patches.py").read_text(
        encoding="utf-8"
    )
    disk_patches = sorted(patches_dir.glob("*.patch")) if patches_dir.exists() else []
    for pf in disk_patches:
        rel = f"patches/{pf.name}"
        if rel not in script_text:
            errors.append(
                f"Patch file on disk is not listed in scripts/apply_submodule_patches.py: {rel}"
            )
    return len(disk_patches), errors


def run_subcheck(script_name: str, extra_args: list[str]) -> tuple[bool, str]:
    cmd = [sys.executable, str(REPO_ROOT / "scripts" / script_name), *extra_args]
    res = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    output = (res.stdout + res.stderr).strip()
    return (res.returncode == 0, output)


def main() -> int:
    parser = argparse.ArgumentParser(description="Run AriaRecomp repository hygiene checks.")
    parser.add_argument(
        "--require-applied",
        action="store_true",
        help="Require all tracked submodule patches to be currently applied.",
    )
    parser.add_argument(
        "--skip-submodules",
        action="store_true",
        help="Skip checks that require initialized third_party/ submodules.",
    )
    args = parser.parse_args()

    failures: list[str] = []

    # 1. Legal & tracked files check
    legal_errs = check_legal_and_tracked_files()
    if legal_errs:
        failures.extend(legal_errs)
    else:
        print("[PASS] Legal & git tracking audit: zero ROM/BIOS/save/shard artifacts tracked.")

    # 2. Unit tests registration check
    test_count, test_errs = check_unit_tests_registered()
    if test_errs:
        failures.extend(test_errs)
    else:
        print(f"[PASS] Unit test registration audit: all {test_count} tests/test_*.cpp registered in CMakeLists.txt.")

    # 3. Patch manifest check
    patch_count, manifest_errs = check_patch_manifest()
    if manifest_errs:
        failures.extend(manifest_errs)
    else:
        print(f"[PASS] Patch manifest audit: all {patch_count} patches/*.patch tracked in apply_submodule_patches.py.")

    if not args.skip_submodules:
        # 4. Submodule patch verification
        patch_args = ["--check"]
        if args.require_applied:
            patch_args.append("--require-applied")
        ok, out = run_subcheck("apply_submodule_patches.py", patch_args)
        if out:
            print(out)
        if not ok:
            failures.append("Submodule patch verification failed.")

        # 5. Decomp symbol verification
        ok, out = run_subcheck("verify_decomp_symbols.py", [])
        if out:
            print(out)
        if not ok:
            failures.append("Decomp symbol verification failed.")

    if failures:
        print(f"\n[FAIL] Repository hygiene check failed with {len(failures)} error(s):", file=sys.stderr)
        for err in failures:
            print(f"  - {err}", file=sys.stderr)
        return 1

    print("\n[PASS] All repository hygiene checks passed!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
