# user64.sh SPASM: build/user64, and the tests of spasm's compiler for 64 bits on Doze's processor
set -e
cd "$(dirname "$0")/.."
S=$(cd "${1:-../spasm}" && pwd)
mkdir -p build
cc -DHOST -DX64_ENGINE -std=gnu99 -O2 -w -D_GNU_SOURCE -include ctype.h -o build/user64 tests/user64.c "$S/tests/x64run.c" src/cpu386.c src/fpu.c -lm
cd "$S"
SPCC_TARGET=pc64 python3 -W ignore tests/run_cc_tests.py bin/spcc86 bin/spasm86 "$OLDPWD/build/user64"
