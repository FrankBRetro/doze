#!/bin/sh
# builds the tester, the host program and the PC with the plain interpreter in build/. SPASM: where spasm is
set -e
cd "$(dirname "$0")/.."; SPASM=${SPASM:-../spasm}; mkdir -p build
cc -std=gnu99 -O2 -w -o build/host tests/emu/cpu.c tests/emu/x86.c tests/emu/host.c -lm
cc -DHOST -std=gnu99 -O2 -w -include ctype.h -o build/hostpc tests/hostpc.c tests/emu/x86.c src/pc.c src/video.c src/font.c
"$SPASM/bin/spcc" -quiet "-L$SPASM/lib" -o build/tester.s tests/tmain.c src/jit.c src/run.c src/interp.c src/pc.c src/video.c src/font.c src/m68k.s src/vga.s
"$SPASM/bin/spasm" -quiet -align -monst -Ftos -o build/TESTER.TOS build/tester.s
