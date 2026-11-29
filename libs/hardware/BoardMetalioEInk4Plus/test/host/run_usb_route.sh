#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d "${TMPDIR:-/tmp}/freeink-plus-usb.XXXXXX")
trap 'rm -rf "$build"' EXIT
usb=../../../UsbMassStorage
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 \
  -Iusb_stubs -I"$usb/test/support" -I"$usb/test/picoink/stubs" -I../../../BoardConfig/include -I"$usb/include" -I"$usb/test/picoink" \
  usb_route.cpp "$usb/src/UsbMassStorage.cpp" -o "$build/usb-route"
"$build/usb-route"
