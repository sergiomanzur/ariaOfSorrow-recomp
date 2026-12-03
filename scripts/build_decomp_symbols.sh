#!/usr/bin/env bash
# Root-free builder for third_party/cvaos (LoadsOfBytes/cvaos-decomp).
# Copies third_party/cvaos out-of-tree into /tmp/cvaos-build, verifies the
# byte-for-byte SHA-1 match against the user's legally-dumped USA ROM, and
# runs gbarecomp's import_decomp_symbols.py to emit AriaRecomp's symbol overlay
# into symbols/.
#
# Usage (from repo root, on Linux or via WSL):
#   bash scripts/build_decomp_symbols.sh [path/to/Castlevania\ -\ Aria\ of\ Sorrow\ \(USA\).gba]

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ROM_PATH="${1:-$REPO_ROOT/Castlevania - Aria of Sorrow (USA).gba}"
TOOLS_DIR="${ARIA_DECOMP_TOOLS:-/tmp/aria-decomp-tools}"
BUILD_DIR="${ARIA_DECOMP_BUILD:-/tmp/cvaos-build}"

if [ ! -f "$ROM_PATH" ]; then
    echo "error: ROM not found at: $ROM_PATH" >&2
    echo "usage: $0 [path/to/Castlevania - Aria of Sorrow (USA).gba]" >&2
    exit 1
fi

# 1. Ensure arm-none-eabi binutils are on PATH (install root-free if absent)
if ! command -v arm-none-eabi-as >/dev/null 2>&1; then
    if [ ! -x "$TOOLS_DIR/root/usr/bin/arm-none-eabi-as" ]; then
        echo "==> Unpacking binutils-arm-none-eabi (root-free) into $TOOLS_DIR/root..."
        mkdir -p "$TOOLS_DIR/debs" "$TOOLS_DIR/root"
        (cd "$TOOLS_DIR/debs" && apt-get download binutils-arm-none-eabi && dpkg -x binutils-arm-none-eabi_*.deb "$TOOLS_DIR/root")
    fi
    export PATH="$TOOLS_DIR/root/usr/bin:$PATH"
fi

# 2. Build agbcc once in TOOLS_DIR
if [ ! -x "$TOOLS_DIR/agbcc/agbcc" ]; then
    echo "==> Building agbcc in $TOOLS_DIR/agbcc..."
    mkdir -p "$TOOLS_DIR"
    if [ ! -d "$TOOLS_DIR/agbcc" ]; then
        git clone --depth 1 https://github.com/jiangzhengwenjz/agbcc.git "$TOOLS_DIR/agbcc"
    fi
    (cd "$TOOLS_DIR/agbcc" && ./build.sh)
fi

# 3. Copy third_party/cvaos out-of-tree so the submodule stays completely clean
echo "==> Preparing out-of-tree decomp build in $BUILD_DIR..."
rm -rf "$BUILD_DIR"
cp -a "$REPO_ROOT/third_party/cvaos" "$BUILD_DIR"
rm -rf "$BUILD_DIR/.git"
cp "$ROM_PATH" "$BUILD_DIR/cvaos_us_baserom.gba"
(cd "$TOOLS_DIR/agbcc" && ./install.sh "$BUILD_DIR")

# 4. Build preproc, extract ROM assets, compile and verify byte-for-byte SHA-1 match
echo "==> Building preproc and extracting data..."
(cd "$BUILD_DIR/tools/preproc" && make)
(cd "$BUILD_DIR" && make extract)

JOBS="$(nproc 2>/dev/null || echo 4)"
echo "==> Building matching ROM with -j$JOBS..."
(cd "$BUILD_DIR" && make -j"$JOBS" check)

# 5. Dump ELF symbols & sections and run gbarecomp's symbol importer
echo "==> Exporting ELF symbol metadata..."
arm-none-eabi-readelf -sW "$BUILD_DIR/cvaos_us.elf" > "$BUILD_DIR/cvaos_readelf_syms.txt"
arm-none-eabi-readelf -SW "$BUILD_DIR/cvaos_us.elf" > "$BUILD_DIR/cvaos_readelf_sections.txt"

echo "==> Running gbarecomp import_decomp_symbols.py..."
python3 "$REPO_ROOT/third_party/gbarecomp/tools/symbol_import/import_decomp_symbols.py" \
    --id A2CE \
    --name "Castlevania: Aria of Sorrow (USA)" \
    --syms "$BUILD_DIR/cvaos_readelf_syms.txt" \
    --sections "$BUILD_DIR/cvaos_readelf_sections.txt" \
    --map "$BUILD_DIR/cvaos_us.map" \
    --rom "$ROM_PATH" \
    --out "$REPO_ROOT/symbols"

echo "==> Done! Updated symbols/ from verified byte-matching cvaos-decomp build."
