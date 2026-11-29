#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
epd=../../../../display/epdiy
"${CXX:-c++}" -std=c++20 -fsanitize=undefined -fno-sanitize-recover=all \
  -DGPIO_NUM_NC=-1 -DGPIO_NUM_1=1 -DESP_OK=0 \
  -Istubs -I../../include -I../../../BoardConfig/include -I"$epd/src" -I"$epd/test/host/stubs" \
  peripherals.cpp ../../src/ReadPicoHardware.cpp -o "$build/peripherals"
"$build/peripherals"
