; Doze: what compiled code calls, and the way in and out
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE
; Registers: see jit.c. d0 d1 a0 a1 are free everywhere.
FL	equ	0
CYC	equ	2
HT	equ	4
SSB	equ	8
MEM	equ	12
ES	equ	16
CS	equ	18
SS	equ	20
DS	equ	22
OP1	equ	24
OP2	equ	26
RES	equ	28
IFF	equ	30
DF	equ	32
MAP	equ	34
VLO	equ	38
VHI	equ	42
PEND	equ	48
	section	text
	xdef	_run_cpu,_t_disp,_t_dispi,_t_exit,_t_miss,_t_link,_t_relink,_t_one,_t_wchk,_t_rb,_t_rw,_t_wb,_t_ww
	xdef	_t_getfl,_t_setfl,_t_int,_t_iret,_t_retf,_t_callf,_t_setss,_t_movs,_t_stos,_t_mulf,_t_slow,_t_out,_t_outw,_t_in,_flush_cache

_run_cpu:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	sp,oldsp
	lea	_ctx,a6
	bsr	load
	move.w	_cpu+34,d0
	swap	d0
	move.w	_cpu+40,d0
; to CS:IP in d0; first an interrupt, if one waits and is allowed
_t_dispi:
	tst.w	PEND(a6)
	beq.s	_t_disp
	tst.w	IFF(a6)
	bne	_t_exit
_t_disp:
	tst.w	CYC(a6)
	bmi	_t_exit
	move.l	d0,d1
	swap	d1
	lsl.w	#4,d1
	add.w	d0,d1
	lsl.w	#3,d1
	and.w	#$7ff8,d1
	move.l	HT(a6),a0
	add.w	d1,a0
	cmp.l	(a0)+,d0
	bne.s	_t_miss
	move.l	(a0),a0
	jmp	(a0)
_t_miss:				; d0: CS:IP
	move.l	a4,_sp_now
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_jit_lookup
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
_t_link:
	move.l	a4,_sp_now
	move.l	(sp),a0
	move.l	d2,(sp)
	move.l	a0,-(sp)
	jsr	_jit_link
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
_t_relink:
	move.l	a4,_sp_now
	move.l	(sp),a0
	move.l	d2,(sp)
	move.l	a0,-(sp)
	jsr	_jit_relink
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.l	d0,a0
	jmp	(a0)
; out, to go on at d0 later
_t_exit:
	move.w	d0,_cpu+40
	bsr	save
	move.l	oldsp,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

; ---- registers to _cpu and back
save:	lea	_cpu,a0
	movem.l	d2-d5,(a0)
	move.l	a4,d0
	sub.l	SSB(a6),d0
	and.l	#$ffff,d0
	move.l	d0,16(a0)
	move.l	a5,d0
	sub.l	SSB(a6),d0
	and.l	#$ffff,d0
	move.l	d0,20(a0)
	movem.l	d6-d7,24(a0)
	move.l	ES(a6),32(a0)
	move.l	SS(a6),36(a0)
	bsr	_t_getfl
	move.w	d0,_cpu+42
	rts
load:	lea	_cpu,a1
	move.l	32(a1),ES(a6)
	move.l	36(a1),SS(a6)
	moveq	#0,d0
	move.w	32(a1),d0
	lsl.l	#4,d0
	add.l	MEM(a6),d0
	move.l	d0,a3
	moveq	#0,d0
	move.w	38(a1),d0
	lsl.l	#4,d0
	add.l	MEM(a6),d0
	move.l	d0,a2
	moveq	#0,d0
	move.w	36(a1),d0
	lsl.l	#4,d0
	add.l	MEM(a6),d0
	move.l	d0,SSB(a6)
	move.l	d0,a5
	move.l	d0,a4
	moveq	#0,d1
	move.w	18(a1),d1
	bne.s	.sp
	move.l	#$10000,d1		; SP 0 is the end of the 64K
.sp:	add.l	d1,a4
	add.l	20(a1),a5
	movem.l	(a1),d2-d5
	movem.l	24(a1),d6-d7
	move.w	42(a1),d0
; the flags from d0, as the 286 has them. Uses d1 a0
_t_setfl:
	move.w	#$200,d1
	and.w	d0,d1
	move.w	d1,IFF(a6)
	move.w	#$400,d1
	and.w	d0,d1
	move.w	d1,DF(a6)
	lea	_tabs,a0
	beq.s	.up
	addq.l	#4,a0
.up:	move.l	(a0),HT(a6)
	moveq	#1,d1
	and.w	d0,d1
	btst	#6,d0
	beq.s	.nz
	addq.w	#4,d1
.nz:	tst.b	d0
	bpl.s	.ns
	addq.w	#8,d1
.ns:	btst	#11,d0
	beq.s	.no
	addq.w	#2,d1
.no:	move.w	d1,FL(a6)
	moveq	#16,d1
	and.w	d0,d1
	move.w	d1,OP1(a6)
	clr.w	OP2(a6)
	moveq	#0,d1
	btst	#2,d0
	bne.s	.pe
	moveq	#1,d1
.pe:	move.w	d1,RES(a6)
	rts
; the flags to d0. Uses d1
_t_getfl:
	move.w	OP1(a6),d1
	move.w	OP2(a6),d0
	eor.w	d0,d1
	move.w	RES(a6),d0
	eor.w	d0,d1
	and.w	#16,d1
	or.w	IFF(a6),d1
	or.w	DF(a6),d1
	move.w	d1,-(sp)
	move.b	d0,d1			; the parity
	lsr.b	#4,d1
	eor.b	d1,d0
	move.b	d0,d1
	lsr.b	#2,d1
	eor.b	d1,d0
	move.b	d0,d1
	lsr.b	#1,d1
	eor.b	d1,d0
	not.b	d0
	and.w	#1,d0
	lsl.w	#2,d0
	or.w	(sp)+,d0
	or.w	#2,d0
	move.b	FL+1(a6),d1
	lsr.b	#1,d1
	bcc.s	.c
	or.w	#1,d0
.c:	lsr.b	#1,d1
	bcc.s	.v
	or.w	#$800,d0
.v:	lsr.b	#1,d1
	bcc.s	.z
	or.w	#$40,d0
.z:	lsr.b	#1,d1
	bcc.s	.n
	or.w	#$80,d0
.n:	rts

; ---- an instruction for the interpreter. After the call: its IP, the next one's, instructions so far
_t_one:	move.l	(sp),a0
	move.w	(a0),_cpu+40
	bsr	save
	move.l	(sp),a0
	moveq	#0,d0
	move.w	2(a0),d0
	move.l	d0,-(sp)
	jsr	_one_c
	addq.l	#4,sp
	move.w	d0,result
	bsr	load
	tst.w	result
	bne.s	.away
	addq.l	#6,(sp)
	rts
.away:	move.l	(sp)+,a0
	move.w	4(a0),d0
	sub.w	d0,CYC(a6)
	move.w	_cpu+34,d0
	swap	d0
	move.w	_cpu+40,d0
	cmp.w	#2,result
	beq	_t_exit
	bra	_t_dispi

; ---- a block that is changed all the time: up to its next jump by the interpreter
_t_slow:
	move.l	(sp)+,a0
	move.w	-8(a0),_cpu+40		; its IP: the long before the block
	bsr	save
	jsr	_slow_c
	move.w	d0,result
	bsr	load
	move.w	_cpu+34,d0
	swap	d0
	move.w	_cpu+40,d0
	tst.w	result
	bne	_t_exit
	bra	_t_dispi

; ---- a0: this address was written to. After the call: the next IP, instructions so far. Comes back if it was not code
_t_wchk:
	move.l	a0,d0
	sub.l	MEM(a6),d0
	lsr.l	#3,d0
	move.l	MAP(a6),a1
	tst.b	0(a1,d0.l)
	bne.s	.code
	addq.l	#4,(sp)
	rts
.code:	move.l	d2,-(sp)
	move.l	a0,d0
	sub.l	MEM(a6),d0
	clr.b	_code_hit
	pea	2.w
	move.l	d0,-(sp)
	jsr	_ram_changed
	addq.l	#8,sp
	move.l	(sp)+,d2
	tst.b	_code_hit
	bne.s	stop
	addq.l	#4,(sp)
	rts
stop:	clr.b	_code_hit		; the block may be the one that was changed
	move.l	(sp)+,a0
	move.w	2(a0),d0
	sub.w	d0,CYC(a6)
	move.w	CS(a6),d0
	swap	d0
	move.w	(a0),d0
	bra	_t_dispi

; ---- while the screen is planes: memory by way of a look at the address in a0, which stays
_t_rb:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo	vget
.mem:	moveq	#0,d0
	move.b	(a0),d0
	rts
_t_rw:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo.s	.vga
.mem:	moveq	#0,d0
	move.b	1(a0),d0
	lsl.w	#8,d0
	move.b	(a0),d0
	rts
.vga:	bsr	vget
	move.w	d0,-(sp)
	addq.l	#1,a0
	bsr	vget
	subq.l	#1,a0
	lsl.w	#8,d0
	add.w	(sp)+,d0
	rts
; and writes, d1. After the call: as for t_wchk
_t_wb:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo.s	.vga
.mem:	move.b	d1,(a0)
	bra	_t_wchk
.vga:	addq.l	#4,(sp)
	bra	vput
_t_ww:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo.s	.vga
.mem:	move.b	d1,(a0)
	move.w	d1,-(sp)
	move.b	(sp)+,1(a0)
	bra	_t_wchk
.vga:	move.w	d1,-(sp)
	bsr	vput
	move.b	(sp)+,d1
	addq.l	#1,a0
	bsr	vput
	subq.l	#1,a0
	addq.l	#4,(sp)
	rts

; ---- ports: d0 which, AX d2. After the call: as for t_one, which does all but the display's
port	macro
	cmp.w	#$3c0,d0
	blo	_t_one
	cmp.w	#$3e0,d0
	bhs	_t_one
	and.l	#$ffff,d0
	endm
_t_out:	port				; OUT, a byte
	move.l	d2,-(sp)
	moveq	#0,d1
	move.b	d2,d1
	move.l	d1,-(sp)
	move.l	d0,-(sp)
	jsr	_vga_out
	addq.l	#8,sp
	move.l	(sp)+,d2
	addq.l	#6,(sp)
	rts
_t_outw:
	port
	move.l	d2,-(sp)
	moveq	#0,d1
	move.b	d2,d1
	lsr.w	#8,d2
	move.l	d1,-(sp)
	move.l	d0,-(sp)
	jsr	_vga_out
	move.l	8(sp),d0
	lsr.w	#8,d0
	move.l	d0,4(sp)
	addq.l	#1,(sp)
	jsr	_vga_out
	addq.l	#8,sp
	move.l	(sp)+,d2
	addq.l	#6,(sp)
	rts
_t_in:	port				; IN, a byte
	move.l	d2,-(sp)
	move.l	d0,-(sp)
	jsr	_pc_in
	addq.l	#4,sp
	move.l	(sp)+,d2
	move.b	d0,d2
	addq.l	#6,(sp)
	rts

; ---- the stack and far ways
push0	macro
	move.w	d0,-(sp)
	move.b	(sp)+,-(a4)
	move.b	d0,-(a4)
	endm
pop0	macro
	move.b	1(a4),d0
	lsl.w	#8,d0
	move.b	(a4),d0
	addq.l	#2,a4
	endm
_t_int:	move.l	(sp)+,a1		; after the call: which, the next IP, instructions so far
	bsr	_t_getfl
	push0
	move.w	CS(a6),d0
	push0
	move.w	2(a1),d0
	push0
	clr.w	IFF(a6)
	move.w	4(a1),d0
	sub.w	d0,CYC(a6)
	move.w	(a1),d0
	and.w	#255,d0
	lsl.w	#2,d0
	move.l	MEM(a6),a0
	add.w	d0,a0
far:	move.b	3(a0),d0		; to the address at a0
	lsl.w	#8,d0
	move.b	2(a0),d0
	move.w	d0,CS(a6)
	swap	d0
	move.b	1(a0),d0
	lsl.w	#8,d0
	move.b	(a0),d0
	bra	_t_disp
_t_iret:
	pop0
	move.w	d0,d1
	pop0
	move.w	d0,CS(a6)
	swap	d0
	move.w	d1,d0
	move.l	d0,-(sp)
	pop0
	bsr	_t_setfl
	move.l	(sp)+,d0
	bra	_t_dispi
_t_retf:				; d1: how much to drop
	move.w	d1,-(sp)
	pop0
	move.w	d0,d1
	pop0
	move.w	d0,CS(a6)
	swap	d0
	move.w	d1,d0
	moveq	#0,d1
	move.w	(sp)+,d1
	add.l	d1,a4
	bra	_t_disp
_t_callf:				; a0: where the address is; d1: 1 call, 0 jump. After the call: as for t_wchk
	move.l	(sp)+,a1
	move.w	2(a1),d0
	sub.w	d0,CYC(a6)
	tst.w	d1
	beq	far
	move.w	(a1),-(sp)
	lea	pbuf,a1			; it may lie on the stack
	move.b	(a0)+,(a1)+
	move.b	(a0)+,(a1)+
	move.b	(a0)+,(a1)+
	move.b	(a0)+,(a1)+
	move.w	CS(a6),d0
	push0
	move.w	(sp)+,d0
	push0
	lea	pbuf,a0
	bra	far
_t_setss:				; SS = d0
	move.w	d0,SS(a6)
	move.l	SSB(a6),d1
	sub.l	d1,a4
	sub.l	d1,a5
	lsl.l	#4,d0
	add.l	MEM(a6),d0
	move.l	d0,SSB(a6)
	add.l	d0,a4
	add.l	d0,a5
	rts
; MUL and IMUL: C and V are on unless Z says that the upper half means nothing
_t_mulf:
	btst	#2,FL+1(a6)
	beq.s	.big
	and.b	#$fc,FL+1(a6)
	rts
.big:	or.b	#3,FL+1(a6)
	rts

; ---- REP MOVS and STOS: a0 from, a1 to, CX d3. After the call: 1 for words, IP, next IP, instructions so far
slow:	addq.l	#2,(sp)			; it goes round the end of a segment
	bra	_t_one
; bytes to d0, and whether DI stays inside its segment: else CC is NE. 4(sp): the words after the call
howmuch:
	moveq	#0,d0
	move.w	d3,d0
	move.l	a0,-(sp)
	move.l	8(sp),a0
	tst.w	(a0)
	move.l	(sp)+,a0
	beq.s	.b
	add.l	d0,d0
.b:	move.l	d0,bytes
	move.l	d7,d1
	add.l	d0,d1
	subq.l	#1,d1
	swap	d1
	tst.w	d1
	rts
_t_movs:
	tst.w	d3
	beq	strend
	bsr.s	howmuch
	bne.s	slow
	move.l	d6,d1
	add.l	d0,d1
	subq.l	#1,d1
	swap	d1
	tst.w	d1
	bne.s	slow
	tst.l	VHI(a6)
	beq.s	.plain
	move.l	a0,d1			; the screen is planes: is it at one end?
	sub.l	VLO(a6),d1
	cmp.l	#$10000,d1
	blo.s	.vga
	move.l	a1,d1
	sub.l	VLO(a6),d1
	cmp.l	#$10000,d1
	bhs.s	.plain
.vga:	move.l	a1,-(sp)
	move.l	a0,-(sp)
	move.l	8(sp),a0
	move.w	(a0),d1
	move.l	(sp)+,a0
	bsr	vmovs
	move.l	(sp),d1			; the map means nothing there
	sub.l	VLO(a6),d1
	cmp.l	#$10000,d1
	bhs	.did
	addq.l	#4,sp
	move.l	bytes,d0
	add.w	d0,d6
	add.w	d0,d7
	moveq	#0,d3
	bra	strend
.plain:	move.l	a1,-(sp)
	move.l	a1,d1
	sub.l	a0,d1
	bls.s	.fast			; to a lower address: forwards is right
	cmp.l	d0,d1
	bhs.s	.fast
	subq.w	#1,d3			; the pieces overlap: unit by unit, as the 286 does it
	move.l	4(sp),d1
	move.l	a2,-(sp)
	move.l	d1,a2
	tst.w	(a2)
	bne.s	.w
.one:	move.b	(a0)+,(a1)+
	dbra	d3,.one
	bra.s	.o
.w:	move.b	(a0)+,d0
	move.b	(a0)+,d1
	move.b	d0,(a1)+
	move.b	d1,(a1)+
	dbra	d3,.w
.o:	move.l	(sp)+,a2
	bra.s	.did
.fast:	tst.b	_cpu020
	bne.s	.long
	move.w	a0,d1
	move.w	a1,d3
	or.w	d3,d1
	lsr.w	#1,d1
	bcs.s	.bytes
.long:	move.l	d0,d1
	lsr.l	#2,d1
	bra.s	.l1
.l0:	move.l	(a0)+,(a1)+
.l1:	dbra	d1,.l0
	and.w	#3,d0
.bytes:	bra.s	.b1
.b0:	move.b	(a0)+,(a1)+
.b1:	dbra	d0,.b0
.did:	move.l	bytes,d0
	add.w	d0,d6
	bra	filled
_t_stos:
	tst.w	d3
	beq	strend
	bsr	howmuch
	bne	slow
	tst.l	VHI(a6)
	beq.s	.plain
	move.l	a1,d1
	sub.l	VLO(a6),d1
	cmp.l	#$10000,d1
	bhs.s	.plain
	move.l	(sp),a0
	move.w	(a0),d1
	bsr	vstos
	move.l	bytes,d0
	add.w	d0,d7
	moveq	#0,d3
	bra	strend
.plain:	move.l	a1,-(sp)
	move.l	4(sp),a0
	move.w	d2,d1
	tst.w	(a0)
	bne.s	.w
	move.b	d2,-(sp)		; AL AL
	move.w	(sp)+,d1
	move.b	d2,d1
	bra.s	.go
.w:	ror.w	#8,d1			; AL AH, as in memory
.go:	move.w	d1,d3
	swap	d1
	move.w	d3,d1
	tst.b	_cpu020
	bne.s	.long
	move.w	a1,d3
	lsr.w	#1,d3
	bcs.s	.odd
.long:	move.l	d0,d3
	lsr.l	#2,d3
	bra.s	.l1
.l0:	move.l	d1,(a1)+
.l1:	dbra	d3,.l0
	and.w	#3,d0
	bra.s	.o1
.odd:	bra.s	.o1
.o0:	rol.l	#8,d1
	move.b	d1,(a1)+
.o1:	dbra	d0,.o0
filled:	move.l	(sp)+,a1		; where it began
	move.l	bytes,d0
	add.w	d0,d7
	moveq	#0,d3
	move.l	a1,d1
	sub.l	MEM(a6),d1
	add.l	d1,d0
	subq.l	#1,d0
	lsr.l	#3,d1
	lsr.l	#3,d0
	sub.l	d1,d0
	move.l	MAP(a6),a0
	add.l	d1,a0
.look:	tst.b	(a0)+
	dbne	d0,.look
	bne.s	fcode
strend:	addq.l	#8,(sp)
	rts
fcode:	move.l	d2,-(sp)
	move.l	bytes,-(sp)
	sub.l	MEM(a6),a1
	move.l	a1,-(sp)
	clr.b	_code_hit
	jsr	_ram_changed
	addq.l	#8,sp
	move.l	(sp)+,d2
	tst.b	_code_hit
	beq.s	strend
	addq.l	#4,(sp)
	bra	stop

; ---- after code was written: nothing on a 68000, the instruction cache on a 68020 and up
_flush_cache:
	tst.w	_cpu_type
	beq.s	.no
	move.l	d2,-(sp)
	move.l	a2,-(sp)
	pea	flushit(pc)
	move.w	#38,-(sp)
	trap	#14
	addq.l	#6,sp
	move.l	(sp)+,a2
	move.l	(sp)+,d2
.no:	rts
flushit:
	cmp.w	#40,_cpu_type
	bhs.s	.40
	dc.w	$4e7a,$0002		; movec cacr,d0
	or.w	#$0808,d0		; clear both caches
	dc.w	$4e7b,$0002
	rts
.40:	dc.w	$f4f8			; cpusha bc
	rts

	section	data
	xdef	_op_movesr
_op_movesr:
	dc.w	$40c0

	section	bss
	xdef	_sp_now
_sp_now:	ds.l	1
	xdef	_cpu_type
oldsp:	ds.l	1
bytes:	ds.l	1
pbuf:	ds.l	1
result:	ds.w	1
_cpu_type:	ds.w	1
