; Doze: the way back from an instruction of the whole 386 that has failed, as setjmp and longjmp
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE
	section	text
	xdef	_sys_mark,_sys_back
_sys_mark:				; 0, and 1 when sys_back comes here
	lea	regs,a0
	move.l	(sp),(a0)+
	movem.l	d2-d7/a2-a7,(a0)
	moveq	#0,d0
	rts
_sys_back:
	lea	regs,a0
	move.l	(a0)+,d1
	movem.l	(a0),d2-d7/a2-a7
	move.l	d1,(sp)
	moveq	#1,d0
	rts
	section	bss
	even
regs:	ds.l	13
