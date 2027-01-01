#!/bin/sh
# The keys that leave full screen, on the simulated Atari. No disk is needed: a made-up one does nothing but wait.
#   sh tests/keys.sh          after make
set -e
cd "$(dirname "$0")/.."; mkdir -p build/keys; cc -std=gnu99 -O2 -w -o build/emu tests/emu/emu68.c tests/emu/gem.c tests/emu/cpu.c -lm
cp DOZE.PRG build/keys/X.PRG; cd build/keys
mkdir -p DOZE; python3 -c "b = bytearray(20 << 20); b[0:4] = b'\xfb\xf4\xeb\xfd'; b[510:512] = b'\x55\xaa'; open('C.IMG', 'wb').write(b); open('DOZE/C.IMG', 'wb').write(b)"
try() { printf "$2" > s; rm -f *.INF; k=$3; w=$1; shift 3; if env FULLKEYS="$k" LOWREZ=1 EMU_MULTI=1 "$@" ../emu -gem s X.PRG > out.txt 2>&1; then echo "$w: ok"; else echo "$w: WRONG"; tail -3 out.txt; bad=1; fi; }
bad=0
try "F9, F10 and Esc alone are the PC's; Undo leaves" 'menu Options|Pause in background\nmenu Options|Full screen\nidle 30\nabsent asleep\nmessage 30\nidle 1\nexpect paused\nmessage 50\n' "300:1,340:0x81,350:0x43,360:0xc3,370:0x44,380:0xc4,500:0x61,560:0xe1"
try "with Control-Alternate F9 sleeps" 'menu Options|Full screen\nidle 30\nexpect asleep\nmenu PC|Sleep\nidle 3\nabsent asleep\nmessage 50\n' "200:0x1d,220:0x38,300:0x43,380:0xc3,390:0x9d,391:0xb8"
try "F10 runs on in the background, until the window comes to the front" 'menu Options|Pause in background\nmenu Options|Full screen\nidle 30\nmessage 30\nidle 3\nabsent paused\nmessage 21\nidle 2\nmessage 30\nidle 1\nexpect paused\nmessage 50\n' "200:0x1d,220:0x38,300:0x44,380:0xc4,390:0x9d,391:0xb8"
try "Esc ends it" 'menu Options|Full screen\n' "200:0x1d,220:0x38,300:1,380:0x81" EMU_SPRINT=1 EMU_MINT=1
try "without GEM only Esc and Undo end it" '' "200:0x1d,220:0x38,300:0x43,320:0xc3,400:0x44,420:0xc4,600:1" EMU_NOAES=1
exit $bad
