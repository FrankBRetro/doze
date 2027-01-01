#!/bin/sh
# build.sh: Doze.app, for this Mac. It needs Xcode's command line tools: xcode-select --install
#   sh build.sh          builds Doze.app in this folder
#   sh build.sh run      and starts it
set -e
cd "$(dirname "$0")"
S="interp cpu386 sys386 cores hw386 sound pcisound fpu dpmi pc folder video vesa font"
B=build; A=Doze.app; mkdir -p $B "$A/Contents/MacOS" "$A/Contents/Resources"
export MACOSX_DEPLOYMENT_TARGET=12.0
L=
for f in $S
do
    cc -DHOST -std=gnu99 -O3 -w -include ctype.h -include strings.h -include unistd.h -c ../src/$f.c -o $B/$f.o
    L="$L $B/$f.o"
done
cc -DHOST -std=gnu11 -O3 -Wall -Wno-misleading-indentation -Wno-unused-function -c pcrun.c -o $B/pcrun.o
cc -O2 -Wall -fobjc-arc -c main.m -o $B/main.o
cc -o "$A/Contents/MacOS/Doze" $B/main.o $B/pcrun.o $L -framework Cocoa -framework QuartzCore -framework AudioToolbox -framework Carbon
cp Info.plist "$A/Contents/Info.plist"
[ -f Doze.icns ] && cp Doze.icns "$A/Contents/Resources/" || true
codesign --force --sign - "$A" 2> /dev/null || true
echo "built $PWD/$A"
if [ "$1" = run ]
then
    open "$A"
fi
