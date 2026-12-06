#!/bin/sh
# build.sh — the FinderDrop example application.
#
# SPDX-License-Identifier: 0BSD
# Copyright (C) 2026 by the FinderDrop authors (LICENSE).
#
#   sh examples/app/build.sh [-DFDROP_DIAG=1]
#
# Builds build/examples/app/FinderDropApp.bin, a MacBinary application
# ("FinderDrop Example", creator FDrp).  -DFDROP_DIAG=1 makes the window
# show the library's diagnostic words.  Any -D goes to the library too.
# OUT=dir and RETRO68=toolchain override the defaults.
#
# The application code is compiled normally, with an A5 world.  The
# library is compiled -mpcrel, because its trap patches run while the
# Finder's A5 world is current.  Both are linked into one CODE resource.
#
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/../.." && pwd)
T=${RETRO68:-/opt/Retro68-build/toolchain}
CC=$T/bin/m68k-apple-macos-gcc
REZ=$T/bin/Rez
REZTPL=$T/RIncludes
OUT=${OUT:-$LIB/build/examples/app}
mkdir -p "$OUT"
rm -f "$OUT"/*.o "$OUT"/*.code.bin "$OUT"/*.bin

DEFS="$*"
# Retro68 puts each function's name after its code, for MacsBug.  With one
# section per function the linker can strip them (about 2.4 KB here).
# MACSBUG=1 keeps them.
if [ "${MACSBUG:-0}" = 1 ]; then
    SECT=""; STRIP=""
else
    SECT="-ffunction-sections"; STRIP="-Wl,--mac-strip-macsbug"
fi
APPFLAGS="-c -Os $SECT -std=c99 -m68000 --param=min-pagesize=0 \
 -Wall -Wextra -Werror -Wno-pointer-sign -I$HERE -I$LIB $DEFS"
# The library: position independent, no A5.
LIBFLAGS="-c -Os $SECT -std=c99 -m68000 -mpcrel -ffreestanding -fno-common \
 --param=min-pagesize=0 -Wall -Wextra -Werror -I$HERE -I$LIB $DEFS"

$CC $APPFLAGS -o "$OUT/finderdrop_app.o" "$HERE/finderdrop_app.c"
$CC $LIBFLAGS -o "$OUT/fdrop.o" "$LIB/fdrop.c"
$CC -c -m68000 -I"$HERE" -I"$LIB" $DEFS -o "$OUT/fdrop_asm.o" "$LIB/fdrop.S"

# The library objects go first, so they start the CODE resource and their
# PC-relative references stay short.
$CC $STRIP -o "$OUT/FinderDropApp.code.bin" \
    "$OUT/fdrop_asm.o" "$OUT/fdrop.o" "$OUT/finderdrop_app.o"

$REZ -I"$REZTPL" "$T/RIncludes/Retro68APPL.r" "$HERE/finderdrop_app.r" \
    --copy "$OUT/FinderDropApp.code.bin" \
    -o "$OUT/FinderDropApp.bin" -t APPL -c "FDrp"
echo "build: $OUT/FinderDropApp.bin, $(wc -c < "$OUT/FinderDropApp.bin") bytes"
