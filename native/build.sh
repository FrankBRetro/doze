#!/bin/sh
# build.sh: DOZE.PRG with a version in this computer's own code behind the one for the 68030. SpriNTtoMac starts the right one.
#   sh native/build.sh [OUT.PRG]        SPRINTTOMAC: its folder, if it is not beside this one. OLD=none: without the old version
set -e
cd "$(dirname "$0")/.."
N=${SPRINTTOMAC:-../SpriNTtoMac}/native
[ -f "$N/ncc.sh" ] || { echo "SPRINTTOMAC: where is SpriNTtoMac's folder?"; exit 1; }
B=build/native-$(uname -s)-$(uname -m); mkdir -p "$B"; L=
for f in interp cpu386 sys386 cores hw386 sound pcisound fpu dpmi pc folder video vesa font
do
    ${CC:-cc} -DHOST -std=gnu99 -O3 -w -include ctype.h -include strings.h -include unistd.h -c src/$f.c -o "$B/$f.o"
    L="$L $B/$f.o"
done
${CC:-cc} -DHOST -std=gnu11 -O3 -Wall -Wno-misleading-indentation -Wno-unused-function -c mac/pcrun.c -o "$B/pcrun.o"
OUT=${1:-$B/DOZE.PRG}
if [ "$OLD" = none ]
then
    sh "$N/ncc.sh" "$OUT" native/gem.c "$B/pcrun.o" $L
else
    sh "$N/ncc.sh" -6 DOZE.PRG "$OUT" native/gem.c "$B/pcrun.o" $L
fi
ls -l "$OUT"
