#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Run from the project root: tests/run.sh [current.fwsc [previous.fwsc]]
set -eu
cd "$(dirname "$0")/.."
current=${1:-build/cherry-rain-1.3.12.fwsc}
previous=${2:-}
if [ "$#" -gt 2 ] || [ ! -f "$current" ]; then
    echo "Usage: tests/run.sh [current.fwsc [previous.fwsc]]. Build with ./build.sh first, or supply a package." >&2
    exit 2
fi
if [ -n "$previous" ] && [ ! -f "$previous" ]; then
    echo "Previous package missing: $previous" >&2
    exit 2
fi

cc=${CC:-cc}
out=$(mktemp -d "${TMPDIR:-/tmp}/cherry-tests.XXXXXX")
trap 'rm -rf "$out"' EXIT
trap 'exit 1' HUP INT TERM
compile() {
    name=$1
    shift
    "$cc" -std=c11 -O2 -ffp-contract=off "tests/${name}_test.c" "$@" -lm -o "$out/$name"
}
audio=firmware/src/dsp/cherry_audio.c
fx=firmware/src/dsp/cherry_fx.c
for name in cherry_audio range noise sound_palette scene_hue; do
    compile "$name" "$audio" "$fx"
    "$out/$name"
done
compile cherry_fx "$fx"
"$out/cherry_fx"
compile horizon
"$out/horizon"
compile panel "$audio" "$fx" firmware/src/app/cherry_scene.c
"$out/panel"
compile ota
"$out/ota" "$current"
compile ldr
if [ -n "$previous" ]; then
    "$out/ldr" "$previous" "$current"
else
    "$out/ldr" "$current"
fi
echo "All ten Cherry Rain host test suites passed."
