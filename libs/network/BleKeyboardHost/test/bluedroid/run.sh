#!/bin/sh
set -eu
cd "$(dirname "$0")"
BUILD_DIR=$(mktemp -d "${TMPDIR:-/tmp}/freeink-bluedroid.XXXXXX")
trap 'rm -rf "$BUILD_DIR"' EXIT
cc -std=c11 -Wall -Wextra -Werror -c ../../src/ble_hid.c -o "$BUILD_DIR/ble_hid.o"
c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -Istubs -I../../include \
  lifecycle.cpp ../../src/BleKeyboardHost.cpp ../../src/HidKeymap.cpp "$BUILD_DIR/ble_hid.o" -o "$BUILD_DIR/test"
"$BUILD_DIR/test"

c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -Istubs -I../../include \
  page_turner.cpp ../../src/BleKeyboardHost.cpp ../../src/HidKeymap.cpp "$BUILD_DIR/ble_hid.o" -o "$BUILD_DIR/page_turner"
"$BUILD_DIR/page_turner"
