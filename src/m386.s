; Doze: what compiled code with 32 bits calls. The brother of m68k.s
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE
; Registers: see jit3.c. d0 d1 a0 a1 are free everywhere. For a 68020 and up only.
; The places in the CTX that m68k.s knows, too, are named there.
XMAP	equ	50
HT3	equ	54
B	equ	58			; ES CS SS DS FS GS
; _c3
IP	equ	32
EFL	equ	36
BASE	equ	40
	section	text
	xdef	_run_cpu3,_t3_disp,_t3_dispi,_t3_exit,_t3_miss,_t3_link,_t3_relink,_t3_one,_t3_slow,_t3_wchk
	xdef	_t3_rb,_t3_rw,_t3_rl,_t3_wb,_t3_ww,_t3_wl,_t3_movs,_t3_stos

_run_cpu3:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	sp,oldsp3
	lea	_ctx,a6
	bsr	load3
	move.l	_c3+IP,d0
_t3_dispi:				; to EIP in d0; first an interrupt, if one waits and is allowed
	tst.w	PEND(a6)
	beq.s	_t3_disp
	tst.w	IFF(a6)
	bne.s	_t3_exit
_t3_disp:
	tst.w	CYC(a6)
	bmi.s	_t3_exit
	move.l	d0,d1
	and.l	#$3fff,d1
	lsl.l	#3,d1
	move.l	HT3(a6),a0
	add.l	d1,a0
	cmp.l	(a0)+,d0
	bne.s	_t3_miss
	move.l	(a0),a0
	jmp	(a0)
_t3_miss:
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_jit3_lookup
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
_t3_link:
	move.l	(sp),a0
	move.l	d2,(sp)
	move.l	a0,-(sp)
	jsr	_jit3_link
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
_t3_relink:
	move.l	(sp),a0
	move.l	d2,(sp)
	move.l	a0,-(sp)
	jsr	_jit3_relink
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
_t3_exit:				; out, to go on at d0 later
	move.l	d0,_c3+IP
	bsr.s	save3
	move.l	oldsp3,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts
_t3_slow:				; a block for the interpreter: its EIP is before it
	move.l	(sp)+,a0
	move.l	-10(a0),d0
	st	_slow3
	bra.s	_t3_exit

save3:	lea	_c3,a0
	movem.l	d2-d5,(a0)
	move.l	SSB(a6),d1
	move.l	a4,d0
	sub.l	d1,d0
	move.l	d0,16(a0)
	move.l	a5,d0
	sub.l	d1,d0
	move.l	d0,20(a0)
	movem.l	d6-d7,24(a0)
	jsr	_t_getfl
	move.l	_c3+EFL,d1
	and.l	#$fffff02a,d1
	and.l	#$0fd5,d0
	or.l	d0,d1
	move.l	d1,_c3+EFL
	rts
load3:	lea	_c3,a1
	move.l	MEM(a6),d1
	move.l	BASE(a1),d0
	add.l	d1,d0
	move.l	d0,B(a6)
	move.l	d0,a3
	move.l	BASE+4(a1),d0
	add.l	d1,d0
	move.l	d0,B+4(a6)
	move.l	BASE+16(a1),d0
	add.l	d1,d0
	move.l	d0,B+16(a6)
	move.l	BASE+20(a1),d0
	add.l	d1,d0
	move.l	d0,B+20(a6)
	move.l	BASE+12(a1),d0
	add.l	d1,d0
	move.l	d0,B+12(a6)
	move.l	d0,a2
	add.l	BASE+8(a1),d1
	move.l	d1,B+8(a6)
	move.l	d1,SSB(a6)
	move.l	d1,a4
	add.l	16(a1),a4
	move.l	d1,a5
	add.l	20(a1),a5
	movem.l	(a1),d2-d5
	movem.l	24(a1),d6-d7
	move.l	EFL(a1),d0
	jmp	_t_setfl

; ---- an instruction for the interpreter. After the call: its EIP, the next one's, instructions so far (long, long, word)
_t3_one:
	move.l	(sp),a0
	move.l	(a0),_c3+IP
	bsr	save3
	move.l	(sp),a0
	move.l	4(a0),-(sp)
	jsr	_one3_c
	addq.l	#4,sp
	move.w	d0,res3
	bsr	load3
	tst.w	res3
	bne.s	.away
	add.l	#10,(sp)
	rts
.away:	move.l	(sp)+,a0
	move.w	8(a0),d0
	sub.w	d0,CYC(a6)
	move.l	_c3+IP,d0
	cmp.w	#2,res3
	beq	_t3_exit
	bra	_t3_dispi

; ---- a0: this address was written to, and it was code. After the call: the next EIP, instructions so far
_t3_wchk:
	move.l	a0,d0
	sub.l	MEM(a6),d0
	move.l	d0,d1
	lsr.l	#3,d1
	move.l	MAP(a6),a1
	tst.b	0(a1,d1.l)
	bne.s	.code
	addq.l	#6,(sp)
	rts
.code:	move.l	d2,-(sp)
	clr.b	_code_hit
	pea	4.w
	move.l	d0,-(sp)
	jsr	_ram_changed
	addq.l	#8,sp
	move.l	(sp)+,d2
	tst.b	_code_hit
	bne.s	stop3
	addq.l	#6,(sp)
	rts
stop3:	clr.b	_code_hit
	move.l	(sp)+,a0
	move.w	4(a0),d0
	sub.w	d0,CYC(a6)
	move.l	(a0),d0
	bra	_t3_dispi

; ---- memory by way of a look at the address in a0: the display, or none at all. d0 or d1 has the value
; to C with the linear address: rb_ and wb_ know everything
where	macro
	move.l	a0,d0
	sub.l	MEM(a6),d0
	cmp.l	_ramsize,d0
	bhs.s	\1
	tst.l	VHI(a6)
	bne.s	\1
	endm
_t3_rb:	where	.c
	move.b	(a0),d0
	rts
.c:	move.l	a0,-(sp)
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_rb_
	bra.s	rback
_t3_rw:	where	.c
	move.w	(a0),d0
	ror.w	#8,d0
	rts
.c:	move.l	a0,-(sp)
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_rw_
	bra.s	rback
_t3_rl:	where	.c
	move.l	(a0),d0
	ror.w	#8,d0
	swap	d0
	ror.w	#8,d0
	rts
.c:	move.l	a0,-(sp)
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_rl
rback:	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	(sp)+,a0
	rts
_t3_wb:	where	.c
	move.b	d1,(a0)
	bra	_t3_wchk
.c:	move.l	d2,-(sp)
	and.l	#$ff,d1
	move.l	d1,-(sp)
	move.l	d0,-(sp)
	jsr	_wb_
	bra.s	wback
_t3_ww:	where	.c
	ror.w	#8,d1
	move.w	d1,(a0)
	bra	_t3_wchk
.c:	move.l	d2,-(sp)
	and.l	#$ffff,d1
	move.l	d1,-(sp)
	move.l	d0,-(sp)
	jsr	_ww_
	bra.s	wback
_t3_wl:	where	.c
	ror.w	#8,d1
	swap	d1
	ror.w	#8,d1
	move.l	d1,(a0)
	bra	_t3_wchk
.c:	move.l	d2,-(sp)
	move.l	d1,-(sp)
	move.l	d0,-(sp)
	jsr	_wl
wback:	addq.l	#8,sp
	move.l	(sp)+,d2
	addq.l	#6,(sp)
	rts

; ---- REP MOVS and STOS: a0 from, a1 to, ECX d3. After the call: size 0 1 2 (word), EIP, next EIP, instructions so far
slow3_:	addq.l	#2,(sp)
	bra	_t3_one
; bytes to d0. NE: too many
sizes3:	move.l	d3,d0			; bytes to d0
	move.l	4(sp),a0
	move.w	(a0),d1
	cmp.l	#$1000000,d0
	bhs.s	.no
	lsl.l	d1,d0
	move.l	d0,bytes3
	moveq	#0,d1
	rts
.no:	moveq	#1,d1
	rts
in3	macro				; address, scratch
	move.l	\1,d1
	sub.l	MEM(a6),d1
	cmp.l	_ramsize,d1
	bhs	slow3_
	add.l	d0,d1
	cmp.l	_ramsize,d1
	bhi	slow3_
	tst.l	VHI(a6)
	beq.s	\@ok
	cmp.l	#$a0000,d1		; the screen is planes: stay away from it
	bls.s	\@ok
	sub.l	d0,d1
	cmp.l	#$b0000,d1
	blo	slow3_
\@ok:
	endm
_t3_movs:
	tst.l	d3
	beq	end3
	move.l	a0,from3
	bsr.s	sizes3
	bne	slow3_
	move.l	from3,a0
	in3	a0
	in3	a1
	move.l	a1,to3
	move.l	a1,d1
	sub.l	a0,d1
	bls.s	.fast
	cmp.l	d0,d1
	blo	slow3_			; the pieces overlap
.fast:	move.l	d0,d1
	lsr.l	#4,d1
	beq.s	.small
.l4:	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	subq.l	#1,d1
	bne.s	.l4
.small:	and.w	#15,d0
	bra.s	.b1
.b0:	move.b	(a0)+,(a1)+
.b1:	dbra	d0,.b0
	add.l	bytes3,d6
	bra	wrote3
_t3_stos:
	tst.l	d3
	beq	end3
	bsr	sizes3
	bne	slow3_
	in3	a1
	move.l	a1,to3
	move.l	(sp),a0
	move.w	(a0),d1
	beq.s	.b
	subq.w	#1,d1
	beq.s	.w
	move.l	d2,d1
	ror.w	#8,d1
	swap	d1
	ror.w	#8,d1
	bra.s	.go
.b:	move.b	d2,-(sp)
	move.w	(sp)+,d1
	move.b	d2,d1
	bra.s	.two
.w:	move.w	d2,d1
	ror.w	#8,d1
.two:	move.w	d1,-(sp)
	swap	d1
	move.w	(sp)+,d1
.go:	move.l	d3,-(sp)
	move.l	d0,d3
	lsr.l	#2,d3
	beq.s	.few
.l:	move.l	d1,(a1)+
	subq.l	#1,d3
	bne.s	.l
.few:	and.w	#3,d0
	bra.s	.o1
.o0:	rol.l	#8,d1
	move.b	d1,(a1)+
.o1:	dbra	d0,.o0
	move.l	(sp)+,d3
wrote3:	move.l	bytes3,d0
	add.l	d0,d7
	moveq	#0,d3
	move.l	to3,d1
	sub.l	MEM(a6),d1
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	move.l	d1,-(sp)
	clr.b	_code_hit
	jsr	_ram_changed
	addq.l	#8,sp
	move.l	(sp)+,d2
	tst.b	_code_hit
	bne.s	code3_
end3:	add.l	#12,(sp)
	rts
code3_:	addq.l	#6,(sp)
	bra	stop3

	section	bss
oldsp3:	ds.l	1
bytes3:	ds.l	1
from3:	ds.l	1
to3:	ds.l	1
res3:	ds.w	1
