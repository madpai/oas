#!/usr/bin/env bash
# ============================================================================
# OpenArena Sandbox — native Windows build via MSYS2
# ============================================================================
# Run this inside an MSYS2 MinGW 64-bit shell (not the MSYS2 shell).
#
# First time setup (once):
#   pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-make \
#             mingw-w64-x86_64-pkg-config mingw-w64-x86_64-raylib \
#             mingw-w64-x86_64-enet
#
# Then:
#   ./scripts/build_msys2.sh
# ============================================================================

set -e
cd "$(dirname "$0")/.."

if [ -z "$MSYSTEM" ] || [ "$MSYSTEM" != "MINGW64" ]; then
    echo "[oas] This script is for MSYS2 MinGW 64-bit shell."
    echo "      Open 'MSYS2 MinGW 64-bit' from your Start menu and run this script."
    exit 1
fi

NONET=0
for arg in "$@"; do
    case "$arg" in
        --nonet) NONET=1 ;;
    esac
done

# Check deps
missing=()
command -v gcc        >/dev/null 2>&1 || missing+=("mingw-w64-x86_64-gcc")
command -v make       >/dev/null 2>&1 || missing+=("mingw-w64-x86_64-make")
command -v pkg-config >/dev/null 2>&1 || missing+=("mingw-w64-x86_64-pkg-config")
pkg-config --exists raylib || missing+=("mingw-w64-x86_64-raylib")
if [ "$NONET" -eq 0 ]; then
    pkg-config --exists libenet 2>/dev/null || {
        if [ ! -f /mingw64/include/enet/enet.h ]; then
            missing+=("mingw-w64-x86_64-enet")
        fi
    }
fi

if [ ${#missing[@]} -gt 0 ]; then
    echo "[oas] missing packages: ${missing[*]}"
    echo "      install with: pacman -S --needed ${missing[*]}"
    exit 1
fi

MAKE_ARGS=""
if [ "$NONET" -eq 1 ]; then MAKE_ARGS="NONET=1"; fi

mingw32-make clean || true
mingw32-make $MAKE_ARGS -j$(nproc)

echo
echo "[oas] built oas.exe!"
echo "[oas] run: ./oas.exe"
echo
echo "To distribute to other Windows machines, copy oas.exe and the assets/ folder,"
echo "along with these DLLs from C:\\msys64\\mingw64\\bin\\ :"
echo "  - raylib.dll"
echo "  - libwinpthread-1.dll"
if [ "$NONET" -eq 0 ]; then
    echo "  - libenet-7.dll (name may vary)"
fi
