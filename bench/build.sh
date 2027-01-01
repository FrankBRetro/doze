#!/bin/sh
# builds CPUBENCH.EXE, a program for DOS. SPASM: where spasm is, with its PC tools (make pctools there)
set -e
cd "$(dirname "$0")"; S=${SPASM:-../../spasm}
"$S/bin/spcc86" -quiet -m16 "-L$S/libpc" "-L$S/lib" -o BUILD.S CPUBENCH.C LOOPS.S
"$S/bin/spasm86" -quiet -Fdos16 "-I$S/libpc" "-I$S/lib" -o CPUBENCH.EXE BUILD.S
rm -f BUILD.S
ls -l CPUBENCH.EXE
