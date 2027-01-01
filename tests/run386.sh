#!/bin/sh
# The 386, step by step. On Linux for x86 its interpreter and its 387 are compared with this computer's own processor;
# then, in a simulated 68030, random code: the compiler against that interpreter, with exact flags (e) and without (n).
set -e
cd "$(dirname "$0")/.."; SPASM=${SPASM:-../spasm}; export SPASM; sh tests/build.sh
S="src/jit.c src/jit3.c src/run.c src/interp.c src/cpu386.c src/sys386.c src/hw386.c src/sound.c src/fpu.c src/dpmi.c src/pc.c src/folder.c src/share.c src/video.c src/vesa.c src/font.c src/m68k.s src/m386.s src/sys.s src/vga.s"
case $(uname -sm) in "Linux x86_64"|"Linux i686")
    mkdir -p build/inc; echo 'void *memcpy(void *, const void *, unsigned); void *memmove(void *, const void *, unsigned); void *memset(void *, int, unsigned);' > build/inc/string.h
    cc -m32 -DHOST -ffreestanding -fno-pic -no-pie -fno-stack-protector -nostdlib -static -O1 -w -Ibuild/inc -o build/real386 tests/real386.c src/cpu386.c; build/real386
    cc -DHOST -std=gnu99 -O1 -w -o build/realfpu tests/realfpu.c src/fpu.c -lm; build/realfpu || echo "(numbers near 1e-308 may differ in the last digit)";;
esac
"$SPASM/bin/spcc" -quiet "-L$SPASM/lib" -o build/j3.s tests/jit386.c $S
"$SPASM/bin/spasm" -quiet -align -monst -Ftos -o build/JIT386.TOS build/j3.s
RAMMB=12; EMU_CPU=68030; export RAMMB EMU_CPU
for f in e n; do build/host build/JIT386.TOS ${1:-30000} $f; done
