#!/bin/sh
set -eu
cd "$(dirname "$0")"
build=$(mktemp -d "${TMPDIR:-/tmp}/freeink-waveform.XXXXXX")
trap 'rm -rf "$build"' EXIT
${CC:-cc} -std=c11 -DFREEINK_DEVICE_METALIO_EINK4_PLUS=1 -Istubs -I../../../../display/FreeInkDisplay/include -I../../../../display/FreeInkDisplay/src/e0470 -I../../../../display/epdiy/src \
  waveform.c ../../../../display/FreeInkDisplay/src/e0470/my_waveform.c ../../../../display/FreeInkDisplay/src/e0470/my_waveform_trim.c -o "$build/test"
"$build/test" > "$build/actual"
diff -u waveform.expected "$build/actual"
echo 'Waveform profile hashes match the pre-migration baseline'
