# Doze - a PC with a 286 or 386 for the Atari ST and SpriNT
#   make            DOZE.PRG           (SPASM: the folder with spasm and spcc; built there with make tools)
#   make test       runs FreeDOS and compares the compiled code with a plain interpreter
#   make disk       C.IMG from the folder disk (20 MB, FreeDOS and OpenGEM)
SPASM ?= ../spasm
SRC := src/main.c src/full.c src/view.c src/run.c src/jit.c src/jit3.c src/interp.c src/cpu386.c src/sys386.c src/cores.c src/corehost.c src/hw386.c src/sound.c src/pcisound.c src/fpu.c src/dpmi.c src/pc.c src/folder.c src/share.c src/video.c src/vesa.c src/font.c src/m68k.s src/m386.s src/sys.s src/vga.s src/cores386.s src/hw.s
DOZE.PRG: $(SRC) $(wildcard src/*.h)
	@mkdir -p build
	"$(SPASM)/bin/spcc" -quiet "-L$(SPASM)/lib" -o build/doze.s $(SRC)
	"$(SPASM)/bin/spasm" -quiet -align -nosym -DSTACK=16384 -Ftos -tos-flags=23 -o $@ build/doze.s
	@ls -l $@
disk:
	python3 tools/mkdisk.py C.IMG 20 disk/boot/mbr.bin disk/boot/fat16.bin disk/c
test:
	SPASM="$(SPASM)" sh tests/run.sh
PC := src/jit.c src/jit3.c src/run.c src/interp.c src/cpu386.c src/sys386.c src/cores.c src/corehost.c src/hw386.c src/sound.c src/pcisound.c src/fpu.c src/dpmi.c src/pc.c src/folder.c src/share.c src/video.c src/vesa.c src/font.c src/m68k.s src/m386.s src/sys.s src/vga.s src/cores386.s
check: DOZETEST.TOS JIT386.TOS
JIT386.TOS: tests/jit386.c $(PC)
	@mkdir -p build
	"$(SPASM)/bin/spcc" -quiet "-L$(SPASM)/lib" -o build/j3.s tests/jit386.c $(PC)
	"$(SPASM)/bin/spasm" -quiet -align -nosym -DSTACK=16384 -Ftos -tos-flags=23 -o $@ build/j3.s
DOZETEST.TOS: tests/check.c $(PC)
	@mkdir -p build
	"$(SPASM)/bin/spcc" -quiet "-L$(SPASM)/lib" -o build/check.s tests/check.c $(PC)
	"$(SPASM)/bin/spasm" -quiet -align -nosym -DSTACK=16384 -Ftos -tos-flags=23 -o $@ build/check.s
clean:
	rm -rf build
.PHONY: check test clean disk
