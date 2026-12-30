#!/usr/bin/env bash
# Linux host, SDL2 + GLES2 + EGL runtime installed, project-pinned SDL2 headers.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${CXX:=c++}"
exe="$(mktemp)"
trap 'rm -f "$exe"' EXIT
"$CXX" -std=c++20 -Wall -Wextra -Werror -I source -I SDL2/include -I SDL2/src/video/khronos \
    tests/android_presentation_smoke.cpp source/AndroidPresentation.cpp source/Emulation/Controller.cpp \
    -l:libSDL2-2.0.so.0 -l:libGLESv2.so.2 -o "$exe"
cd assets
SDL_VIDEODRIVER=offscreen LIBGL_ALWAYS_SOFTWARE=1 "$exe" "$@"
