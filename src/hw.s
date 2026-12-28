; Doze: keyboard, mouse, clock, a few system calls, and lines of planes
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later: see LICENSE
	section	text
	xdef	_VgetMonitor
	xdef	_nap,_Psignal,_Pterm,_Kbdvbase,_VsetMode,_VsetScreen,_Keytables,_have_aes,_ticks,_psg
	xdef	_kbd_hook,_kbd_old,_ikbd_irq,_plane_line,_plane_get,_cell_plane,_deep_line,_deep_bits
_Kbdvbase:
	movem.l	d2/a2,-(sp)
	move.w	#34,-(sp)
	trap	#14
	addq.l	#2,sp
	movem.l	(sp)+,d2/a2
	rts
_Keytables:				; Keytbl(-1, -1, -1): the three tables of the keyboard
	movem.l	d2/a2,-(sp)
	moveq	#-1,d0
	move.l	d0,-(sp)
	move.l	d0,-(sp)
	move.l	d0,-(sp)
	move.w	#16,-(sp)
	trap	#14
	lea	14(sp),sp
	movem.l	(sp)+,d2/a2
	rts
_VgetMonitor:				; Falcon: 0 black and white, 1 RGB, 2 VGA, 3 television
	movem.l	d2/a2,-(sp)
	move.w	#89,-(sp)
	trap	#14
	addq.l	#2,sp
	movem.l	(sp)+,d2/a2
	rts
_VsetMode:				; (mode); Falcon
	movem.l	d2/a2,-(sp)
	move.w	14(sp),-(sp)
	move.w	#88,-(sp)
	trap	#14
	addq.l	#4,sp
	movem.l	(sp)+,d2/a2
	rts
_VsetScreen:				; (logical, physical, mode); Falcon
	movem.l	d2/a2,-(sp)
	move.w	22(sp),-(sp)
	move.w	#3,-(sp)
	move.l	20(sp),-(sp)
	move.l	20(sp),-(sp)
	move.w	#5,-(sp)
	trap	#14
	lea	14(sp),sp
	movem.l	(sp)+,d2/a2
	rts
_nap:	movem.l	d2/a2,-(sp)		; Fselect(5, 0, 0, 0): MiNT and SpriNT
	clr.l	-(sp)
	clr.l	-(sp)
	clr.l	-(sp)
	move.w	#5,-(sp)
	move.w	#$11d,-(sp)
	trap	#1
	lea	16(sp),sp
	movem.l	(sp)+,d2/a2
	rts
_Pterm:	move.w	6(sp),-(sp)
	move.w	#$4c,-(sp)
	trap	#1
_Psignal:				; (signal, function): MiNT and SpriNT
	movem.l	d2/a2,-(sp)
	move.l	16(sp),-(sp)
	move.w	18(sp),-(sp)
	move.w	#$112,-(sp)
	trap	#1
	addq.l	#8,sp
	movem.l	(sp)+,d2/a2
	rts
_have_aes:				; is there an AES? Not in the AUTO folder
	movem.l	d2/a2,-(sp)
	move.l	#201,d0
	trap	#2
	cmp.w	#201,d0
	sne	d0
	and.l	#1,d0
	movem.l	(sp)+,d2/a2
	rts
_ticks:	move.l	$4ba.w,d0		; 200 a second. With Supexec, or in supervisor mode
	rts
_psg:					; (register, value), in supervisor mode
	move.l	4(sp),d0
	move.l	8(sp),d1
	move.w	sr,-(sp)
	or.w	#$700,sr
	move.b	d0,$ffff8800.w
	move.b	d1,$ffff8802.w
	move.w	(sp)+,sr
	rts

; ---- in a window: a look at each key as it passes by. TOS 2 and later, MiNT, SpriNT: the vector before KBDVBASE.
	dc.b	"XBRA","DOZE"
_kbd_old:
	dc.l	0
_kbd_hook:				; d0.b: the scan code, with bit 7 if released
	st	_hook_alive
	tst.b	_kbd_on
	beq.s	.on
	movem.l	d0-d1/a0,-(sp)
	bsr.s	ring
	movem.l	(sp)+,d0-d1/a0
.on:	move.l	_kbd_old(pc),-(sp)
	rts
ring:	lea	_kring,a0
	moveq	#0,d1
	move.b	_khead,d1
	move.b	d0,0(a0,d1.w)
	addq.b	#1,_khead
	rts

_kbd_new:				; before the keyboard is ours
	clr.b	ctrl
	clr.b	alt
	clr.b	_leave_full
	rts
; ---- full screen: the keyboard's interrupt is ours, and the mouse moves without GEM
_ikbd_irq:
	movem.l	d0-d1/a0,-(sp)
.next:	btst	#7,$fffffc00.w
	beq	.midi
	move.b	$fffffc02.w,d0
	tst.b	packet
	bne	.in
	cmp.b	#$61,d0			; Undo is remembered
	bne.s	.no1
	move.b	#1,_leave_full
.no1:	cmp.b	#$f6,d0
	bhs.s	.head
	move.b	d0,d1
	and.b	#$7f,d1
	cmp.b	#$1d,d1			; is Control or Alternate held?
	bne.s	.no2
	move.b	d0,ctrl
.no2:	cmp.b	#$38,d1
	bne.s	.no3
	move.b	d0,alt
.no3:	tst.b	ctrl			; with both: 2 F10, 3 F9, 4 Esc. The PC does not see these
	ble.s	.its
	tst.b	alt
	ble.s	.its
	moveq	#2,d1
	cmp.b	#$44,d0
	beq.s	.leave
	moveq	#3,d1
	cmp.b	#$43,d0
	beq.s	.leave
	moveq	#4,d1
	cmp.b	#1,d0
	bne.s	.its
.leave:	move.b	d1,_leave_full
	bra.s	.midi
.its:	bsr	ring
	bra.s	.midi
.head:	move.b	d0,kind			; what follows: so many bytes
	and.w	#$ff,d0
	lea	packs(pc),a0
	sub.w	#$f6,d0
	move.b	0(a0,d0.w),packet
	bra.s	.midi
.in:	subq.b	#1,packet
	move.b	kind,d1
	and.b	#$fc,d1
	cmp.b	#$f8,d1			; the mouse: buttons, x, y
	bne.s	.midi
	ext.w	d0
	tst.b	packet
	beq.s	.y
	add.w	d0,_mouse_x
	bra.s	.midi
.y:	add.w	d0,_mouse_y
	move.b	kind,_mouse_b
.midi:	btst	#7,$fffffc04.w
	beq.s	.done
	move.b	$fffffc06.w,d0
.done:	btst	#4,$fffffa01.w		; more to come?
	beq	.next
	move.b	#$bf,$fffffa11.w
	movem.l	(sp)+,d0-d1/a0
	rte
packs:	dc.b	7,5,2,2,2,2,6,2,1,1

; ---- void plane_line(const u32 *s, u8 *d, int n): n words of 4 planes. MOVEP does just that
_plane_line:
	move.l	4(sp),a0
	move.l	8(sp),a1
	move.l	12(sp),d1
	subq.w	#1,d1
.w:	move.l	(a0)+,d0
	movep.l	d0,0(a1)
	move.l	(a0)+,d0
	movep.l	d0,1(a1)
	addq.l	#8,a1
	dbra	d1,.w
	rts
; void plane_get(const u32 *s, u32 *p): 4 longs with a byte for each plane become 4 planes of 32 pixels
_plane_get:
	move.l	4(sp),a0
	move.l	8(sp),a1
	move.b	(a0)+,(a1)
	move.b	(a0)+,4(a1)
	move.b	(a0)+,8(a1)
	move.b	(a0)+,12(a1)
	move.b	(a0)+,1(a1)
	move.b	(a0)+,5(a1)
	move.b	(a0)+,9(a1)
	move.b	(a0)+,13(a1)
	move.b	(a0)+,2(a1)
	move.b	(a0)+,6(a1)
	move.b	(a0)+,10(a1)
	move.b	(a0)+,14(a1)
	move.b	(a0)+,3(a1)
	move.b	(a0)+,7(a1)
	move.b	(a0)+,11(a1)
	move.b	(a0)+,15(a1)
	rts

; void deep_line(const u32 *s, u8 *d, int n, const u32 *t, int wide): n longs of 4 planes to 8 n pixels of 16 or 32 bits.
; nib makes 8 nibbles of a plane's byte; t has two pixels for two nibbles
nibble	macro
	moveq	#0,d0
	move.b	(a0)+,d0
	add.w	d0,d0
	add.w	d0,d0
	move.l	0(a2,d0.w),\1
	and.l	\2,\1
	endm
eight	macro				; the 8 colours in d1 as pixels
	tst.w	d2
	bne.s	.w\@
	rept	4
	rol.l	#8,d1
	moveq	#0,d0
	move.b	d1,d0
	add.w	d0,d0
	add.w	d0,d0
	move.l	0(a3,d0.w),(a1)+
	endr
	bra.s	.e\@
.w\@:
	rept	4
	rol.l	#8,d1
	moveq	#0,d0
	move.b	d1,d0
	lsl.w	#3,d0
	move.l	0(a3,d0.w),(a1)+
	move.l	4(a3,d0.w),(a1)+
	endr
.e\@:
	endm
_deep_line:
	movem.l	d2-d7/a2-a4,-(sp)
	movem.l	40(sp),a0-a1
	move.l	48(sp),d7
	move.l	52(sp),a3
	move.l	56(sp),d2
	lea	_nib,a2
	move.l	#$11111111,d3
	move.l	#$22222222,d4
	move.l	#$44444444,d5
	move.l	#$88888888,d6
	move.w	d7,a4
.go:	nibble	d1,d3
	nibble	d7,d4
	or.l	d7,d1
	nibble	d7,d5
	or.l	d7,d1
	nibble	d7,d6
	or.l	d7,d1
	eight
	subq.w	#1,a4
	move.w	a4,d0
	bne	.go
	movem.l	(sp)+,d2-d7/a2-a4
	rts
; void deep_bits(const u8 *s, u8 *d, int n, const u32 *t, int wide, u32 fg, u32 bg, long skip)
_deep_bits:
	movem.l	d2-d7/a2-a4,-(sp)
	movem.l	40(sp),a0-a1
	move.l	48(sp),d7
	move.l	52(sp),a3
	move.l	56(sp),d2
	move.l	60(sp),d3
	move.l	64(sp),d4
	lea	_nib,a2
	subq.w	#1,d7
.go:	move.l	a1,a4
	nibble	d1,d3
	move.l	0(a2,d0.w),d5
	not.l	d5
	and.l	d4,d5
	or.l	d5,d1
	eight
	move.l	a4,a1
	add.l	68(sp),a1
	dbra	d7,.go
	movem.l	(sp)+,d2-d7/a2-a4
	rts

; void cell_plane(u8 *d, const u8 *g, long line, int h, int how): how 0 none, 1 the letter, 2 all but the letter, 3 all
_cell_plane:
	move.l	4(sp),a0
	move.l	8(sp),a1
	move.l	d2,-(sp)
	move.l	16(sp),d2
	move.l	20(sp),d1
	subq.w	#1,d1
	move.l	24(sp),d0
	beq.s	.fill
	subq.w	#2,d0
	bmi.s	.let
	beq.s	.not
	moveq	#-1,d0
.fill:	move.b	d0,(a0)
	add.l	d2,a0
	dbra	d1,.fill
	bra.s	.end
.let:	move.b	(a1)+,(a0)
	add.l	d2,a0
	dbra	d1,.let
	bra.s	.end
.not:	move.b	(a1)+,d0
	not.b	d0
	move.b	d0,(a0)
	add.l	d2,a0
	dbra	d1,.not
.end:	move.l	(sp)+,d2
	rts

	section	bss
	xdef	_kring,_khead,_kbd_on,_hook_alive,_leave_full,_kbd_new,_mouse_x,_mouse_y,_mouse_b
_mouse_x:	ds.w	1
_mouse_y:	ds.w	1
_kring:	ds.b	256
_khead:	ds.b	1
_kbd_on:	ds.b	1
_hook_alive:	ds.b	1
_leave_full:	ds.b	1
ctrl:	ds.b	1			; the last byte of these keys: 0 or below: up
alt:	ds.b	1
_mouse_b:	ds.b	1
packet:	ds.b	1
kind:	ds.b	1
