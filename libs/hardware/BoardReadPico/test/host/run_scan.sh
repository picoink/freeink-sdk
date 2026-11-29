#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
epd=../../../../display/epdiy
"${CC:-cc}" -std=gnu11 -fsanitize=undefined -fno-sanitize-recover=all \
  -I../../../../display/FreeInkDisplay/include -I../../include -I"$epd/src" -I"$epd/test/host/stubs" \
  scan.c ../../src/read_pico_epd_timing.c -o "$build/scan"
"$build/scan"
