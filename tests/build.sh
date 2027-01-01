#!/bin/sh
# builds the tester, the host program and the PC with the plain interpreter in build/. SPASM: where spasm is
set -e
cd "$(dirname "$0")/.."; SPASM=${SPASM:-../spasm}; mkdir -p build
S="src/jit.c src/jit3.c src/run.c src/interp.c src/cpu386.c src/sys386.c src/cores.c src/corehost.c src/hw386.c src/sound.c src/pcisound.c src/fpu.c src/dpmi.c src/pc.c src/folder.c src/share.c src/video.c src/vesa.c src/font.c src/m68k.s src/m386.s src/sys.s src/vga.s src/cores386.s"
cc -std=gnu99 -O3 -w -o build/host tests/emu/cpu.c tests/emu/x86.c tests/emu/host.c -lm
cc -DHOST -std=gnu99 -O2 -w -include ctype.h -o build/host386 tests/host386.c src/interp.c src/cpu386.c src/sys386.c src/cores.c src/hw386.c src/sound.c src/pcisound.c src/fpu.c src/dpmi.c src/pc.c src/folder.c src/video.c src/vesa.c src/font.c -lm
"$SPASM/bin/spcc" -quiet "-L$SPASM/lib" -o build/tester.s tests/tmain.c $S
"$SPASM/bin/spasm" -quiet -align -monst -Ftos -o build/TESTER.TOS build/tester.s
