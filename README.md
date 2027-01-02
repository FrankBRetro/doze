# Doze

A PC with a 286 or 386 for the Atari ST and [SpriNT](https://github.com/FrankBRetro), in a GEM window, full screen, or without GEM.
It compiles 8086, 286 and 386 code to 68000 code while it runs, and comes with FreeDOS and OpenGEM on a hard disk image.
With the 386 it has DPMI built in, so programs made with DJGPP run, also under OpenGEM.

(C) 2026 Francis C Bullen. GPL-2.0-or-later, see `LICENSE`.

## Start

`DOZE.PRG` needs `C.IMG` beside it, and about 2 MB of free memory, better 3. Then, at the DOS prompt:

    gem

| Keys | |
|---|---|
| Control-Alternate-F or F10 | full screen; **Undo** comes back |
| Control-Alternate-F10 | in full screen: back to the window, and the PC runs on, even while another window is in front |
| Control-Alternate-F9 | sleep: back to the window, and the PC stands still. The same keys, or full screen, wake it |
| Control-Alternate-Esc | in full screen: ends Doze |
| Control-Alternate-O | a floppy disk image for A: (`.IMG`, `.IMA`, `.ST`: sectors one after another) |
| Control-Alternate-R | restart |
| Control-Alternate-Q | quit |
| Help | F11 |
| ( on the number pad | Num Lock |

All other keys go to the PC, with the characters of the ST's own keyboard layout. In the window the PC's mouse pointer is where GEM's is.
OpenGEM wants quick double-clicks, about a fifth of a second. The window has scroll bars only when it is smaller than the PC's screen: the full-size button changes between the two.

- **PC's colours** (16-colour screens): GEM's colours become the PC's while the window is in front.
- **Pause in background**: the PC stands still, and needs no processor time, while another window is in front. Off until it is chosen.
- **Exact flags**: compiles every flag. Slower; try it if a program goes wrong.

- **386 with DPMI** (menu PC): off, the PC has a 286. See below.

### Drive D: is a folder

A folder of the Atari is the PC's drive D:, so files need no disk image. Without a word in `DOZE.INF` it is the folder `DRIVE_D` beside Doze, if there is one; **Folder for D...** in the menu File takes another one, or none (`d=` in `DOZE.INF`; `d=-` is none). Both sides can write to it at the same time; DOS sees only names of the form 8.3.
SpIDE puts its programs for PC GEM there (see its preferences): in OpenGEM open drive D: and start them.
Plain TOS cannot make a file shorter without writing it anew; under MiNT and SpriNT that works. From DOS's view this is a network drive: CHKDSK, FORMAT and DEFRAG are not for it.

The settings are in `DOZE.INF`.

### 386 and DPMI

Needs a 68020 or better and 8 MB or more of free memory: Doze takes 16 MB for the PC, or half of it, and so on, if there is less (`extended=` in `DOZE.INF`, in MB, 1 to 128), and some 2 MB for itself. Otherwise the PC has a 286, and Doze takes about 2 MB in all. `cpu=286` in `DOZE.INF` asks for that.

A DPMI host (version 0.9) is part of the PC: INT 2F with AX=1687 finds it, and programs do not need `CWSDPMI.EXE`. Protected mode has selectors with a beginning, but no limits, no paging and no protection: a program with a wild pointer can do harm to Doze.
There is no XMS and no EMS. The 387 counts with 64 bits instead of 80, and is interpreted: slow.

### 386, the whole machine

The other 386 in the menu PC (`machine=1` in `DOZE.INF`), for operating systems and memory managers. It has what a 386 has: segment limits and access rights, four rings, gates, task switches, paging, virtual 8086 mode, and faults after which the instruction is tried again; from the 486 it has the WP bit and the AC flag.
Around it are the chips that such systems program themselves: two interrupt controllers, the timer, the keyboard controller with a PS/2 mouse, the CMOS clock, and the hard disk as an IDE drive. All extended memory is reported by the BIOS, and the ROM cannot be written to.

Doze's own DPMI host is off here: DOS programs that want DPMI need `CWSDPMI.EXE` or another host. HIMEM and EMM386 kinds of programs can be loaded.
**It is slow:** real mode is still compiled, but all protected and virtual 8086 code is interpreted, some 150 times slower than compiled code. A PC slower than 1 MIPS also gets a slower clock, or it would do nothing else than count its ticks.
There is no graphics card but a plain VGA, no floppy controller (floppies work through the BIOS only), no CD and no network.

### Screens

The window works with 1, 2, 4 and 8 planes, and with 16 (`RRRRRGGG GG0BBBBB`) and 32 bits (`00 RR GG BB`) a pixel.
Full screen: TT and Falcon 640 x 480 with 16 colours; ST colour 640 x 200 in four greys; ST mono 640 x 400. What does not fit follows the mouse.
On a 1-plane screen OpenGEM is nicer with its black and white driver: put `disk/drivers/SDPSM9.VGA` into `C:\GEMAPPS\GEMSYS` instead of `SDPSC9.VGA`.

### SpriNT

Full screen gets a workspace of its own (`shel_write()` 0x57), so other programs go on running. If SpriNT gives none, Doze stays in its window and does not touch the hardware.
When the PC only waits for a key, Doze gives nearly all its time away.

### In the Mac's own code

SpriNTtoMac can start programs made for the Mac's own processor (its menu *Machine > Allow Programs for the Mac's Processor*). `sh native/build.sh` puts such a Doze behind the one for the 68030, in one
`DOZE.PRG`: SpriNTtoMac takes the fast one, everything else the old one. It wants SpriNTtoMac's folder beside this one, or `SPRINTTOMAC=` with its place, and builds for the computer it runs on.

It is the engine of `Doze.app`, in a GEM window: always the whole machine, with 1 to 4 processors and 16 to 512 MB (menu *PC*; the PC starts anew for that). The picture fills a window of any size.
*Ctrl-Alternate 1* and *2* make it as large as the PC's screen or twice that, *F* gives it all of the screen below the menu bar. It reads the same `DOZE.INF`, and adds `nativememory=` and `nativecores=`.
It needs a screen with 32 bits for a pixel. `native/gem.c` is all of it that is new; the PC is `mac/pcrun.c`.

### Without GEM

Started from the AUTO folder or without an AES, Doze goes to full screen at once. It looks for `DOZE.INF` and `C.IMG` in the current folder and in `DOZE\`.


**Several processors.** *PC > 2, 3 or 4 processors* (`cores=` in DOZE.INF) gives the whole machine more than one 486, under SpriNT only: each is a process of its own, Doze once more, which
SpriNTtoMac puts on a processor of the Mac. They are as on a real PC: Intel's and ACPI's tables name them, INIT and start-up interrupts start them, and they call each other through local
APICs; there is no I/O APIC and no timer in them. `LOCK` and `XCHG` are one step for all. An ordinary write may be seen later by others than on a real PC, unless one of those follows:
that is enough for SpriNTtoDOS, and not promised for other systems. `tests/cores.asm` is CORES.COM, which lets all of them count together, in Doze or on a real PC with plain DOS.

**Sound on the PCI bus.** Instead of the Sound Blaster the whole machine can have AC'97 (`card=1` in `DOZE.INF`) or High Definition Audio (`card=2`), for systems that have drivers of those. In the Mac's own version they are in the menu PC.

**A USB key.** `tools/mkdisk.py` with the option `usb` makes an image that a real PC with a BIOS can start from, as well as Doze.

**On a Mac itself.** `mac/` is the same PC as an app for macOS (Arm or Intel), for tests and for making USB keys: double click `mac/Doze.command`, or `sh mac/build.sh run`. It needs Xcode's command line tools, nothing else. It has up to 4 processors, sound, the mouse without catching it, a folder of the Mac as drive D:, and File > Write Image for a USB Key. `mac/stub.c` runs its machine part without a window on any Unix.

## The PC

8086, 186 and 286 instructions in real mode, those of the 386 with 32 bits, too; protected mode through DPMI only, for programs with 16 or 32 bits. 640 KB, 64 KB more at FFFF:0010, extended memory through DPMI. CGA text and graphics, EGA/VGA 16 colours with all write modes, 640 x 480 in black and white, 320 x 200 with 256 colours. A VESA BIOS (VBE 2.0): 320 x 200, 640 x 480, 800 x 600, 1024 x 768 and 1280 x 1024 with 15, 16 and 32 bits a pixel; 256 colours in all of these but the first, and in 640 x 400; 800 x 600 with 16 colours. In banks of 64K, and with a 386 as a linear frame buffer, too. On an Atari screen with fewer colours a pattern makes up for the rest. The pictures take 5 MB beside the PC's extended memory; if there is less, 3 MB, for modes up to 1024 x 768, or none, and then there are only 256 colours. `tests/vesatest.asm` shows every mode. Those with more than 640 dots in a line in the window only. FreeGEM's drivers for it work (`SDW649.VGA` for 640 x 480): put one into `C:\GEMAPPS\GEMSYS` in place of `SDPSC9.VGA`.
Hard disk C:, floppies A: and B:, mouse (INT 33), clock, speaker (as a tone of the sound chip), a Sound Blaster 16 at 220 with interrupt 5 and DMA 1 and 5. What the Sound Blaster plays goes to SpriNTtoMac's `U:\DEV\AUDIO`; without that it plays in silence. It has no FM music, no MIDI and no recording. Programs that want `BLASTER`: `SET BLASTER=A220 I5 D1 H5 T6`. The BIOS is part of Doze; no ROM is needed.

## Speed

The 286, measured in a simulator that counts 68000 cycles, while OpenGEM draws: about 210 cycles for an instruction of the PC, without showing the window. That is some 0.04 MIPS at 8 MHz: a real ST is far too slow for it.
At 40 times an ST the title bar shows 1 to 1.2 MIPS, like a 286. Not measured on a real machine.

For emulators: Doze clears the instruction cache (CACR, or CPUSHA on a 68040) after each piece of code that it writes.

A long is read and turned round in four instructions: `move.l`, `ror.w #8`, `swap`, `ror.w #8`. A JIT below Doze can make one or two of them.

## Building

    make                (SPASM=../spasm: the folder with spasm and spcc)
    make disk           C.IMG from the folder disk/c
    make test           starts FreeDOS and OpenGEM and compares compiled code with an interpreter
    sh tests/run386.sh  the 386: random code, compared with a real processor (on Linux for x86) and in a simulated 68030
    make check          DOZETEST.TOS: the same without a second machine, for emulators; see tests/check.c

| | |
|---|---|
| `src/jit.c`, `m68k.s` | the compiler, and what its code calls |
| `src/jit3.c`, `m386.s` | the same for code with 32 bits |
| `src/cpu386.c`, `fpu.c` | an interpreter for the 386, and the 387 |
| `src/sys386.c`, `sys.s` | the whole 386, with protection and paging |
| `src/hw386.c` | the chips for it: interrupts, timer, keyboard, IDE |
| `src/dpmi.c` | the DPMI host: selectors, memory, calls between the modes |
| `src/interp.c`, `run.c` | rare instructions, and code that changes itself all the time |
| `src/pc.c` | the BIOS, interrupts, disks, keyboard, mouse |
| `src/video.c`, `vga.s` | the display's registers and planes |
| `src/view.c` | the picture for the Atari's screen |
| `src/main.c`, `full.c`, `hw.s` | GEM, full screen, keyboard |
| `dos/`, `tools/` | the PC's MOUSE.COM, the boot record, the disk and font makers |
| `tests/` | an 8086/286 interpreter with a VGA to compare with, and simulators of a 68000 and of GEM |

## What is on the disk

Free software, built from these sources without changes (Open Watcom), and from OpenGEM's own packages:

| | |
|---|---|
| FreeDOS kernel, `SYS`, boot sector | <https://github.com/FDOS/kernel>, 4b1a88d, GPL 2 |
| FreeCOM (`COMMAND.COM`) | <https://github.com/FDOS/freecom>, 352c845, GPL 2 |
| `CHOICE` | <https://github.com/FDOS/choice>, fba7772 |
| `DELTREE` | <https://github.com/FDOS/deltree>, ed47278 |
| `FC` | <https://github.com/FDOS/fc>, 5591875 |
| `FIND` | <https://github.com/FDOS/find>, a6e245d |
| `LABEL` | <https://github.com/FDOS/label>, 21994ae |
| `MEM` | <https://github.com/FDOS/mem>, 2b2c833 |
| `MORE` | <https://github.com/FDOS/more>, a071c3b |
| `MOVE` | <https://github.com/FDOS/move>, 44b6ad5 |
| `SORT` | <https://github.com/FDOS/sort>, f55bb17 |
| `XCOPY` | <https://github.com/FDOS/xcopy>, 0c11376 |
| OpenGEM 7 RC3 by Shane Martin Coughlan and others, with its drivers | <https://github.com/shanecoughlan/OpenGEM>, GPL 2; `C:\GEMAPPS\LICENSE.TXT` |
| `src/font.c` | made from OpenGEM's `STANDARD.PSF` |
| `MOUSE.COM`, `mbr.bin` | Doze's own, `dos/` and `tools/` |

If you pass the disk image on, pass these addresses or the sources on with it.

## How fast is it?

`bench/CPUBENCH.EXE` is a small program for DOS. It runs five loops for a second each and says which real PC would be as fast: an 8086, 286,
386DX, 486DX or Pentium, and with how many MHz. It runs on a real PC too, from the 8086 on. Start it in Doze with nothing else running.

The speed of the real ones is not measured but counted, from the clocks that Intel's manuals give for each instruction. So they are at
their best there, with no waiting for memory; many a real 286 or 386 was slower. The loops are small, which suits a translator like Doze's:
large programs can come out lower. In the normal mode it says that Doze is a 286, because programs cannot see more of the processor there.

## Tested

In simulators only so far. FreeDOS and OpenGEM did the same as a plain interpreter: 1.2 million instructions compared block by block in five ways, and 21 million at each BIOS call, with all memory and the VGA's planes.
The GEM program ran under a simulated GEM with 1 and 4 planes and with 16 and 32 bits a pixel, full screen as on an ST (colour, mono) and a TT, with a stand-in for SpriNT's calls, and without an AES.
Under SpriNT itself, in SpriNTtoMac (headless, 32 bits): OpenGEM in the window and in full screen, and `DOZETEST` with 3.4 MIPS on average without a JIT in SpriNTtoMac; on a Mac it has reported 138 MIPS.

The 386: 5.8 million random instructions did the same as a real x86 processor, and 2.8 million of the 387 (but for numbers near 1e-308); then about 150,000 pieces of random code did the same compiled and interpreted.
FView (GIF, PNG, JPEG, PDF), Fbench (all tests), EdWord, FArchive (only started) and a GEM program with 4 MB of its own ran under OpenGEM with it, in SpriNTtoMac (headless), too. None of them comes with Doze.

The whole machine: the test program test386.asm (<https://github.com/barotto/test386.asm>, not part of Doze) runs to its end, and what it prints is the same as its reference, byte by byte. FreeDOS runs with HimemX and JEMM386 in virtual 8086 mode, and with them OpenGEM, and FView, EdWord and Fbench with CWSDPMI and its paging.
Linux 4.14 (made for a 486) starts, runs several programs with memory and a 387 of their own, ends one that writes where it may not, and reads and writes a VFAT disk.
**Windows has not been tried.**

**Not yet tried:** Hatari, a real machine, screens with 2 and 8 planes, sound, floppy images, DOS programs other than those on the disk, DPMI programs with 16 bits, and what a DPMI program does after a fault.
