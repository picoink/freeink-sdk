#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
${CXX:-c++} -std=c++17 -Wall -Wextra -Wno-unused-parameter \
  -DFREEINK_DEVICE_PICOINK_PRO=1 -DARDUINO_USB_CDC_ON_BOOT=0 \
  -Ipicco_stubs -I../../include -I../../../BoardConfig/include -I../../../BoardPicoInkPro/include \
  test_picoink_pro_touch.cpp ../../src/InputManager.cpp -o "$build/input"
"$build/input"
