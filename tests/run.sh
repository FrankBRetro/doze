#!/bin/sh
# Starts FreeDOS from the disk image and compares the compiled code with the interpreter in tests/emu/x86.c:
#   se one instruction a block, eu exact flags, u normal; with 2 as for a 68020; and OpenGEM (n), at each slice and BIOS call
# The BIOS runs once: its results are copied to the interpreter. Processor flags that a 286 leaves undefined may differ.
set -e
cd "$(dirname "$0")/.."; SPASM=${SPASM:-../spasm}; export SPASM; sh tests/build.sh
python3 tools/mkdisk.py build/T.IMG 20 disk/boot/mbr.bin disk/boot/fat16.bin disk/c
for m in se eu u 2se 2u; do
    cp build/T.IMG build/U.IMG; case $m in 2*) EMU_CPU=68030; export EMU_CPU;; *) unset EMU_CPU;; esac
    echo "$m"; build/host -c 2 build/TESTER.TOS build/U.IMG 60 $m
done
cp build/T.IMG build/U.IMG; echo "OpenGEM, some minutes; pictures in build/"; SCRIPT=tests/gem.txt build/host -c 1 build/TESTER.TOS build/U.IMG 1050 n
