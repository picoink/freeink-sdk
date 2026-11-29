#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d "${TMPDIR:-/tmp}/freeink-pro-board.XXXXXX")
trap 'rm -rf "$build"' EXIT
${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -DFREEINK_DEVICE_PICOINK_PRO=1 \
  -I../../../InputManager/test/host/metalio_stubs -I../../include test_picoink_pro.cpp -o "$build/test"
"$build/test"
