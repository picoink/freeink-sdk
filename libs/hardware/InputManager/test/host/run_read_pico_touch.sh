#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter \
  -DFREEINK_DEVICE_READ_PICO=1 -DARDUINO_USB_CDC_ON_BOOT=1 \
  -Ipicco_stubs -I../../include -I../../../BoardConfig/include \
  test_read_pico_touch.cpp ../../src/InputManager.cpp -o "$build/input"
"$build/input"
