#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
mkdir -p build-host
cc="${CC:-cc}"
opts=(-std=c11 -Wall -Wextra -Werror -O2 -I main)
shared=(main/ink_game.c main/ink_render.c main/ink_assets.c)
"$cc" "${opts[@]}" "$@" main/ink_game.c tests/core_test.c -o build-host/core-test
build-host/core-test
"$cc" "${opts[@]}" "$@" "${shared[@]}" tests/render_test.c -o build-host/render-test
build-host/render-test
"$cc" "${opts[@]}" "$@" "${shared[@]}" tests/preview.c -o build-host/preview
build-host/preview --bench
