#!/usr/bin/env bash
# Fetches the SDL2 sources that the Android build needs:
#   - SDL2/ at the repository root (built by CMakeLists.txt through add_subdirectory)
#   - SDL's own Android Java classes, copied into the app module
# Safe to run repeatedly. Needs git and network access.
set -euo pipefail

SDL_TAG="release-2.30.3"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDL_DIR="$ROOT/SDL2"
JAVA_DIR="$ROOT/android/app/src/main/java/org/libsdl/app"

if [ ! -d "$SDL_DIR" ]; then
    git clone --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL.git "$SDL_DIR"
fi

mkdir -p "$JAVA_DIR"
cp "$SDL_DIR"/android-project/app/src/main/java/org/libsdl/app/*.java "$JAVA_DIR/"

echo "SDL2 ($SDL_TAG) sources are in place."
