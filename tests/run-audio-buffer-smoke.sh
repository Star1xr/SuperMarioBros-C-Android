#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
bin="$(mktemp)"
trap 'rm -f "$bin"' EXIT
"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror "$here/audio-buffer-smoke.cpp" -o "$bin"
"$bin"
echo 'PCM queue smoke tests passed'
