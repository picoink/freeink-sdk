#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d "${TMPDIR:-/tmp}/freeink-msc.XXXXXX")
trap 'rm -rf "$build"' EXIT
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -pthread -I../support -Istubs -I../../include \
  test_msc.cpp ../../src/UsbMassStorage.cpp -o "$build/test"
"$build/test"
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -DFREEINK_INTERNAL_FAT=1 -I../support -Istubs -I../../include \
  test_flash.cpp ../../src/FlashUsbStorage.cpp -o "$build/flash"
"$build/flash"

sh ../../../BoardMetalioEInk4Plus/test/host/run_usb_route.sh
