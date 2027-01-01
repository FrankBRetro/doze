#!/bin/sh
# A folder as drive D:, on the simulated Atari: FreeDOS lists, copies, appends, renames and deletes there.
#   sh tests/folder.sh        after make
set -e
cd "$(dirname "$0")/.."; cc -std=gnu99 -O2 -w -o build/emu tests/emu/emu68.c tests/emu/gem.c tests/emu/cpu.c -lm
D=build/folder; rm -rf $D; mkdir -p $D/c $D/DRIVE_D/SUB; cp -r disk/c/. $D/c; cp DOZE.PRG $D/X.PRG; printf 'from the Atari\r\n' > $D/DRIVE_D/SUB/A.TXT
printf '@ECHO OFF\r\nD:\r\nDIR > DIR.TXT\r\nCOPY SUB\\A.TXT B.TXT\r\nECHO more>> B.TXT\r\nMD NEW\r\nCOPY C:\\FDOS\\*.COM NEW > NUL\r\nREN B.TXT C.TXT\r\nDEL SUB\\A.TXT\r\nRD SUB\r\nECHO x > DONE\r\n' > $D/c/AUTOEXEC.BAT
python3 tools/mkdisk.py $D/C.IMG 20 disk/boot/mbr.bin disk/boot/fat16.bin $D/c > /dev/null
cd $D; printf 'idle 6000\nmessage 50\n' > s
for cpu in 68000 68030; do
    rm -rf DRIVE_D/NEW DRIVE_D/DONE DRIVE_D/C.TXT; mkdir -p DRIVE_D/SUB; printf 'from the Atari\r\n' > DRIVE_D/SUB/A.TXT
    EMU_CPU=$cpu EMU_KB=40000 EMU_MULTI=1 ../emu -gem s X.PRG > out.txt 2>&1 || true
    printf 'from the Atari\r\nmore\r\n' | cmp - DRIVE_D/C.TXT; for f in ../../disk/c/FDOS/*.COM; do cmp "$f" "DRIVE_D/NEW/$(basename "$f")"; done
    [ -f DRIVE_D/DONE ] && [ ! -d DRIVE_D/SUB ] && grep -q "SUB .*<DIR>" DRIVE_D/DIR.TXT && echo "$cpu: ok"
done
