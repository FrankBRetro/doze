; Doze: a byte at A0000 while the screen is planes, and REP MOVS and STOS there
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE
; The four planes of a byte are one long. The registers are spread over longs in video.c, regs().
	section	text
	xdef	_vga_rd,_vga_wr,vget,vput,vstos,vmovs

_vga_rd:				; int vga_rd(u32 a)
	move.l	#$ffff,d0
	and.l	4(sp),d0
	bsr.s	get
	and.l	#255,d0
	rts
_vga_wr:				; void vga_wr(u32 a, int v)
	move.l	8(sp),d1
	move.l	#$ffff,d0
	and.l	4(sp),d0
	bra.s	put

; a0: where. d0: the byte, a clean long. Keeps a0 and d1
vget:	move.l	a0,d0
	sub.l	VLO(a6),d0
get:	lsl.l	#2,d0
	move.l	_vplane,a1
	add.l	d0,a1
	move.l	(a1),_v_latch
	moveq	#0,d0
	move.w	_v_rp,d0
	bmi.s	.cmp
	move.b	0(a1,d0.w),d0
	rts
.cmp:	movem.l	d1-d2/a0,-(sp)
	jsr	_vga_same
	movem.l	(sp)+,d1-d2/a0
	rts

; a0: where, d1: the byte. Keeps a0
vput:	move.l	a0,d0
	sub.l	VLO(a6),d0
put:	move.w	d0,-(sp)
	lsl.l	#2,d0
	move.l	_vplane,a1
	add.l	d0,a1
	moveq	#0,d0
	move.b	(sp)+,d0
	add.l	#_v_dirty,d0
	move.l	a0,-(sp)
	move.l	d0,a0
	st	(a0)
	move.l	(sp)+,a0
	bsr.s	vcomp
	move.l	(a1),d0
	eor.l	d0,d1
	and.l	_v_s,d1
	eor.l	d1,(a1)
	rts

; what the byte d1 becomes in the four planes: d1. Uses d0
all4	macro
	move.b	d1,d0
	lsl.w	#8,d1
	move.b	d0,d1
	move.w	d1,d0
	swap	d1
	move.w	d0,d1
	endm
vcomp:	move.w	_v_mode,d0
	bne.s	.not0
	move.w	_v_rot,d0
	ror.b	d0,d1
	all4
	and.l	_v_ne,d1
	or.l	_v_sr,d1
.func:	move.w	_v_f,d0
	bne.s	.logic
.mask:	and.l	_v_m,d1
	move.l	_v_latch,d0
	and.l	_v_nm,d0
	or.l	d0,d1
	rts
.logic:	subq.w	#2,d0
	bmi.s	.and
	beq.s	.or
	move.l	_v_latch,d0
	eor.l	d0,d1
	bra.s	.mask
.and:	and.l	_v_latch,d1
	bra.s	.mask
.or:	or.l	_v_latch,d1
	bra.s	.mask
.not0:	subq.w	#2,d0
	bmi.s	.m1
	bne.s	.m3
	and.w	#15,d1			; mode 2: the byte is a colour
	add.w	d1,d1
	add.w	d1,d1
	move.l	a0,-(sp)
	lea	_v_exp,a0
	move.l	0(a0,d1.w),d1
	move.l	(sp)+,a0
	bra.s	.func
.m1:	move.l	_v_latch,d1
	rts
.m3:	move.w	_v_rot,d0		; mode 3: the byte is one more mask for the colour of set/reset
	ror.b	d0,d1
	all4
	and.l	_v_m,d1
	move.l	d1,d0
	not.l	d0
	and.l	_v_latch,d0
	and.l	_v_srf,d1
	or.l	d0,d1
	rts

; the 256-byte pieces from d0 (offset) on, d1 bytes, are new. Uses d0 d1 a0
dirty:	add.l	d0,d1
	subq.l	#1,d1
	lsr.l	#8,d0
	lsr.l	#8,d1
	sub.w	d0,d1
	lea	_v_dirty,a0
	add.l	d0,a0
.d:	st	(a0)+
	dbra	d1,.d
	rts

; REP STOS to the planes: a1 where, d0 how many bytes, d1 = 0 for bytes, d2 AX. The latches stay what they are, so
; every byte becomes the same long. Uses d0 d1 a0 a1
vstos:	movem.l	d3-d6,-(sp)
	move.l	d0,d3
	move.w	d1,d6
	move.w	d2,d1
	bsr	vcomp
	move.l	d1,d4
	move.l	d1,d5
	tst.w	d6
	beq.s	.b
	move.w	d2,d1
	lsr.w	#8,d1
	bsr	vcomp
	move.l	d1,d5
.b:	move.l	a1,d0
	sub.l	VLO(a6),d0
	move.l	_vplane,a1
	add.l	d0,a1
	add.l	d0,a1
	add.l	d0,a1
	add.l	d0,a1
	move.l	d3,d1
	bsr.s	dirty
	move.l	_v_s,d6
	lsr.l	#1,d3			; pairs of bytes
	scs	d1
	cmp.l	#-1,d6
	bne.s	.part
	bra.s	.f1
.f0:	move.l	d4,(a1)+
	move.l	d5,(a1)+
.f1:	dbra	d3,.f0
	tst.b	d1
	beq.s	.end
	move.l	d4,(a1)
	bra.s	.end
.part:	and.l	d6,d4
	and.l	d6,d5
	not.l	d6
	bra.s	.p1
.p0:	move.l	(a1),d0
	and.l	d6,d0
	or.l	d4,d0
	move.l	d0,(a1)+
	move.l	(a1),d0
	and.l	d6,d0
	or.l	d5,d0
	move.l	d0,(a1)+
.p1:	dbra	d3,.p0
	tst.b	d1
	beq.s	.end
	move.l	(a1),d0
	and.l	d6,d0
	or.l	d4,d0
	move.l	d0,(a1)
.end:	movem.l	(sp)+,d3-d6
	rts

; REP MOVS with the planes at one end or both: a0 from, a1 to, d3 how many units, not 0, d1 = 0 for bytes. Uses d0 d1 a0 a1
vmovs:	movem.l	d2-d5/a2-a3,-(sp)
	move.l	a0,a2
	move.l	a1,a3
	subq.w	#1,d3
	move.w	d1,d5
	bne.s	.loop
	cmp.w	#1,_v_mode
	bne.s	.loop
	bsr	inside			; mode 1, screen to screen: all planes at once
	bne.s	.loop
	exg	a0,a1
	bsr	inside
	bne.s	.loop
	move.l	a3,d0
	sub.l	VLO(a6),d0
	moveq	#0,d1
	move.w	d3,d1
	addq.l	#1,d1
	bsr	dirty
	move.l	a2,d0
	sub.l	VLO(a6),d0
	lsl.l	#2,d0
	move.l	_vplane,a0
	move.l	a0,a1
	add.l	d0,a0
	move.l	a3,d0
	sub.l	VLO(a6),d0
	lsl.l	#2,d0
	add.l	d0,a1
	move.l	_v_s,d2
	move.l	d2,d4
	not.l	d4
	beq.s	.all
.some:	move.l	(a0)+,d0
	move.l	(a1),d1
	and.l	d4,d1
	and.l	d2,d0
	or.l	d1,d0
	move.l	d0,(a1)+
	dbra	d3,.some
	move.l	-4(a0),_v_latch
	bra.s	.end
.all:	move.l	(a0)+,d0
	move.l	d0,(a1)+
	dbra	d3,.all
	move.l	d0,_v_latch
	bra.s	.end
.loop:	move.l	a2,a0
	addq.l	#1,a2
	bsr.s	rd
	move.b	d0,d1
	tst.w	d5
	beq.s	.one
	move.b	d0,d4
	move.l	a2,a0
	addq.l	#1,a2
	bsr.s	rd
	move.b	d0,d2
	move.b	d4,d1
	move.l	a3,a0
	addq.l	#1,a3
	bsr.s	wr
	move.b	d2,d1
.one:	move.l	a3,a0
	addq.l	#1,a3
	bsr.s	wr
	dbra	d3,.loop
.end:	movem.l	(sp)+,d2-d5/a2-a3
	rts
inside:	cmp.l	VLO(a6),a0		; EQ: a0 is on the screen
	blo.s	.no
	cmp.l	VHI(a6),a0
	bhs.s	.no
	cmp.l	a0,a0
	rts
.no:	moveq	#1,d0
	rts
rd:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo	vget
.mem:	move.b	(a0),d0
	rts
wr:	cmp.l	VLO(a6),a0
	blo.s	.mem
	cmp.l	VHI(a6),a0
	blo	vput
.mem:	move.b	d1,(a0)
	rts

	section	data
	xdef	_v_exp
_v_exp:	dc.l	0,$ff000000,$ff0000,$ffff0000,$ff00,$ff00ff00,$ffff00,$ffffff00
	dc.l	$ff,$ff0000ff,$ff00ff,$ffff00ff,$ffff,$ff00ffff,$ffffff,$ffffffff
