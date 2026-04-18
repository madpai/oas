#!/usr/bin/env bash
# ============================================================================
# OpenArena Sandbox — cross-compile for Windows from Linux or macOS
# ============================================================================
# Requires:
#   - mingw-w64 (x86_64)
#   - raylib and enet built for mingw (or their -dev packages for mingw)
#
# On Arch / CachyOS:
#   sudo pacman -S mingw-w64-gcc mingw-w64-raylib mingw-w64-enet
#
# On Debian / Ubuntu:
#   sudo apt install mingw-w64 libraylib-dev  # enet mingw package is usually unavailable;
#   # build enet from source into your mingw prefix, or use NONET=1
#
# Usage:
#   ./scripts/build_windows.sh           # with networking
#   ./scripts/build_windows.sh --nonet   # without networking
# ============================================================================

set -e
cd "$(dirname "$0")/.."

NONET=0
for arg in "$@"; do
    case "$arg" in
        --nonet) NONET=1 ;;
    esac
done

if ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    echo "[oas] x86_64-w64-mingw32-gcc not found."
    echo "      Install it with your package manager (e.g. 'sudo pacman -S mingw-w64-gcc')."
    exit 1
fi

MAKE_ARGS="PLATFORM=windows"
if [ "$NONET" -eq 1 ]; then MAKE_ARGS="$MAKE_ARGS NONET=1"; fi

make clean || true
make $MAKE_ARGS

echo
echo "[oas] built oas.exe"
echo "[oas] copy oas.exe and the assets/ directory to your Windows machine."
echo "[oas] on Windows you'll also need raylib.dll (and enet.dll if built with networking)."
echo "      The easiest way to get those: grab the official raylib release for Windows,"
echo "      and build enet from source or grab a prebuilt DLL."
echo "      Or: build natively on Windows with MSYS2 (see scripts/build_msys2.sh for the"
echo "      commands — it's the same as build.sh on Linux once you're inside MSYS2)."
