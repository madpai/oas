#!/usr/bin/env bash
# ============================================================================
# OpenArena Sandbox — one-command build script for Linux and macOS
# ============================================================================
# This script:
#   1. Detects your OS and package manager
#   2. Checks for raylib and enet
#   3. Offers to install them via your package manager if missing
#   4. Builds the game
#   5. Tells you how to run it
#
# Usage:
#   ./scripts/build.sh            # normal build
#   ./scripts/build.sh --nonet    # build without networking
#   ./scripts/build.sh --clean    # clean first
# ============================================================================

set -e

# Move to project root regardless of where the script was invoked from
cd "$(dirname "$0")/.."

NONET=0
CLEAN=0
for arg in "$@"; do
    case "$arg" in
        --nonet) NONET=1 ;;
        --clean) CLEAN=1 ;;
        -h|--help)
            echo "Usage: $0 [--nonet] [--clean]"
            echo "  --nonet   build without networking (skips enet dependency)"
            echo "  --clean   run 'make clean' before building"
            exit 0
            ;;
    esac
done

# ----- Color output helpers -----
if [ -t 1 ]; then
    B="\033[1m"; G="\033[32m"; Y="\033[33m"; R="\033[31m"; C="\033[36m"; N="\033[0m"
else
    B=""; G=""; Y=""; R=""; C=""; N=""
fi

say()  { echo -e "${C}[oas]${N} $*"; }
ok()   { echo -e "${G}[oas]${N} $*"; }
warn() { echo -e "${Y}[oas]${N} $*"; }
err()  { echo -e "${R}[oas]${N} $*"; }

# ----- Detect OS and package manager -----
OS="unknown"
PM=""
INSTALL_CMD=""
case "$(uname -s)" in
    Linux)
        OS="linux"
        if   command -v pacman  >/dev/null 2>&1; then PM="pacman";  INSTALL_CMD="sudo pacman -S --needed"
        elif command -v apt     >/dev/null 2>&1; then PM="apt";     INSTALL_CMD="sudo apt install -y"
        elif command -v dnf     >/dev/null 2>&1; then PM="dnf";     INSTALL_CMD="sudo dnf install -y"
        elif command -v zypper  >/dev/null 2>&1; then PM="zypper";  INSTALL_CMD="sudo zypper install -y"
        elif command -v apk     >/dev/null 2>&1; then PM="apk";     INSTALL_CMD="sudo apk add"
        fi
        ;;
    Darwin)
        OS="macos"
        if command -v brew >/dev/null 2>&1; then PM="brew"; INSTALL_CMD="brew install"
        else PM=""
        fi
        ;;
esac

say "detected: ${B}$OS${N} (package manager: ${B}${PM:-none}${N})"

# ----- Map of package names per PM -----
pkg_for() {
    local tool=$1
    case "$PM" in
        pacman)
            case "$tool" in
                cc)     echo "base-devel" ;;
                raylib) echo "raylib" ;;
                enet)   echo "enet" ;;
            esac ;;
        apt)
            case "$tool" in
                cc)     echo "build-essential" ;;
                raylib) echo "libraylib-dev" ;;
                enet)   echo "libenet-dev" ;;
            esac ;;
        dnf)
            case "$tool" in
                cc)     echo "gcc make" ;;
                raylib) echo "raylib-devel" ;;
                enet)   echo "enet-devel" ;;
            esac ;;
        zypper)
            case "$tool" in
                cc)     echo "gcc make" ;;
                raylib) echo "raylib-devel" ;;
                enet)   echo "libenet-devel" ;;
            esac ;;
        apk)
            case "$tool" in
                cc)     echo "build-base" ;;
                raylib) echo "raylib-dev" ;;
                enet)   echo "enet-dev" ;;
            esac ;;
        brew)
            case "$tool" in
                cc)     echo "" ;;   # xcode command line tools assumed
                raylib) echo "raylib" ;;
                enet)   echo "enet" ;;
            esac ;;
    esac
}

# ----- Check for a header or lib and offer to install if missing -----
need_install=()

check_tool() {
    local name=$1
    local test_cmd=$2
    local pkg
    pkg=$(pkg_for "$name")
    if eval "$test_cmd" >/dev/null 2>&1; then
        ok "found $name"
    else
        if [ -n "$pkg" ]; then
            warn "missing $name (would install: $pkg)"
            need_install+=("$pkg")
        else
            warn "missing $name and no package known for $PM — install manually"
        fi
    fi
}

check_tool "cc"     "command -v cc || command -v gcc || command -v clang"
check_tool "make"   "command -v make || command -v gmake"
check_tool "pkg-config" "command -v pkg-config"
check_tool "raylib" "pkg-config --exists raylib || test -f /usr/include/raylib.h || test -f /usr/local/include/raylib.h || test -f /opt/homebrew/include/raylib.h"
if [ "$NONET" -eq 0 ]; then
    check_tool "enet" "pkg-config --exists libenet || test -f /usr/include/enet/enet.h || test -f /usr/local/include/enet/enet.h || test -f /opt/homebrew/include/enet/enet.h"
fi

# ----- Prompt to install missing packages -----
if [ ${#need_install[@]} -gt 0 ]; then
    echo
    warn "missing dependencies: ${B}${need_install[*]}${N}"
    if [ -z "$INSTALL_CMD" ]; then
        err "no supported package manager detected. Install manually and re-run."
        exit 1
    fi
    echo -e "proposed command: ${C}$INSTALL_CMD ${need_install[*]}${N}"
    read -p "Install now? [Y/n] " yn
    if [[ "$yn" =~ ^[Nn]$ ]]; then
        err "skipping install. Aborting."
        exit 1
    fi
    $INSTALL_CMD ${need_install[*]}
    ok "dependencies installed."
fi

# ----- Clean if asked -----
if [ "$CLEAN" -eq 1 ]; then
    say "make clean"
    make clean || true
fi

# ----- Build -----
say "compiling..."
MAKE_ARGS=""
if [ "$NONET" -eq 1 ]; then MAKE_ARGS="NONET=1"; fi

if make $MAKE_ARGS -j$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2); then
    echo
    ok "build succeeded!"
    echo
    echo -e "  ${B}Run the game:${N}   ./oas"
    echo -e "  ${B}Quick match:${N}    ./oas +map dm_tower +bots 3"
    echo -e "  ${B}Host dedicated:${N} ./oas -dedicated +map dm_tower +bots 4"
    echo -e "  ${B}Join server:${N}    ./oas +connect <ip>"
    echo
else
    err "build failed. Check the output above."
    exit 1
fi
