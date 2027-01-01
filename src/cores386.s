; Doze: what one core must do in a single step, as the others see it. On SpriNTtoMac CAS is that for all processors, and a barrier
; Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later: see LICENSE
	section	text
	mc68020
	xdef	_core_cas,_core_fence
; int core_cas(u8 *at, u32 was, u32 v, int z): 1 if 'was' was there, and v is now
_core_cas:
	move.l	4(sp),a0
	move.l	8(sp),d0
	move.l	12(sp),d1
	tst.l	16(sp)
	beq.s	.one
	cmp.l	#1,16(sp)
	beq.s	.two
	cas.l	d0,d1,(a0)
	bra.s	.did
.two:	cas.w	d0,d1,(a0)
	bra.s	.did
.one:	cas.b	d0,d1,(a0)
.did:	beq.s	.yes
	moveq	#0,d0
	rts
.yes:	moveq	#1,d0
	rts
_core_fence:
	lea	fence,a0
	moveq	#0,d0
	moveq	#0,d1
	cas.l	d0,d1,(a0)
	rts
	section	bss
	even
fence:	ds.l	1
