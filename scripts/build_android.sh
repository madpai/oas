#!/usr/bin/env bash
# ============================================================================
# OpenArena Sandbox — Android build
# ============================================================================
# Android is more involved than desktop because raylib's Android template
# requires the Android NDK and SDK. This script automates what it can and
# points you to what you need to install manually.
#
# Prerequisites (one-time setup):
#   1. Android Studio OR just: Android SDK Platform Tools + NDK
#      On Arch / CachyOS:  yay -S android-sdk android-ndk  (AUR)
#      Or download from: https://developer.android.com/studio#downloads
#   2. raylib Android template:
#      git clone https://github.com/raysan5/raylib /tmp/raylib
#
# Usage:
#   export ANDROID_SDK=/path/to/Android/Sdk
#   export ANDROID_NDK=/path/to/Android/Sdk/ndk/<version>
#   ./scripts/build_android.sh
# ============================================================================

set -e
cd "$(dirname "$0")/.."

echo "[oas] Android build — read this script's comments first."
echo

if [ -z "$ANDROID_SDK" ] || [ -z "$ANDROID_NDK" ]; then
    cat <<'EOF'
[oas] Android build requires ANDROID_SDK and ANDROID_NDK environment variables.

Example on CachyOS (using AUR packages):
  export ANDROID_SDK=/opt/android-sdk
  export ANDROID_NDK=/opt/android-ndk

Example with Android Studio:
  export ANDROID_SDK=$HOME/Android/Sdk
  export ANDROID_NDK=$HOME/Android/Sdk/ndk/26.0.10792818

Then re-run this script.

---
Full detailed Android build walkthrough:

1. Download the raylib source (it includes an Android template):
     git clone https://github.com/raysan5/raylib ~/raylib

2. Copy the Android template out:
     cp -r ~/raylib/projects/Android/raylib_game ~/oas-android

3. Replace the example game sources with ours:
     rm ~/oas-android/src/*.c ~/oas-android/src/*.h
     cp src/*.c src/*.h ~/oas-android/src/
     cp -r assets ~/oas-android/assets/

4. Edit ~/oas-android/Makefile:
     - set PROJECT_NAME = oas
     - set PROJECT_SOURCE_FILES to list every src/*.c file

5. Build:
     cd ~/oas-android
     make PLATFORM=PLATFORM_ANDROID

6. Install on a plugged-in device:
     adb install bin/oas.apk

Note: Android builds currently do NOT include networking (enet on Android
requires extra work). The game will run in single-player-vs-bots mode on
Android for now. Networking support is on the roadmap.
EOF
    exit 1
fi

echo "[oas] ANDROID_SDK=$ANDROID_SDK"
echo "[oas] ANDROID_NDK=$ANDROID_NDK"
echo "[oas] This script is a scaffold — follow the comments at the top for the full procedure."
echo "[oas] The actual APK build happens via raylib's Android template Makefile."
