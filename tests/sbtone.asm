; A tone of 441 Hz through the Sound Blaster, as games do it: 8 bits, 11025 Hz, DMA 1 round and round, interrupt 5 for each half. Ends after 20 of them
; spasm86 -Fbin -o SBTONE.COM sbtone.asm	Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later
	org	$100
	bits	16
	cld
	mov	dx, $226
	mov	al, 1
	out	dx, al
	mov	cx, 20
.w:	in	al, $80
	loop	.w
	xor	al, al
	out	dx, al
	mov	cx, 1000
.r:	mov	dx, $22e
	in	al, dx
	test	al, al
	js	.there
	loop	.r
	jmp	.none
.there:	mov	dl, $2a
	in	al, dx
	cmp	al, $aa
	jne	.none
	mov	ax, cs			; a buffer of 4000 bytes at the beginning of 64 KB
	add	ax, $1000
	and	ax, $f000
	mov	es, ax
	mov	[seg_], ax
	xor	di, di
	mov	cx, 4000
	xor	bx, bx
.f:	mov	al, 88
	cmp	bl, 12
	jb	.lo
	mov	al, 168
.lo:	stosb
	inc	bx
	cmp	bl, 25
	jb	.n
	xor	bx, bx
.n:	loop	.f
	mov	ax, $3509
	mov	ax, $250d
	mov	dx, irq
	int	$21
	in	al, $21
	and	al, $df
	out	$21, al
	mov	al, 5
	out	$0a, al
	out	$0c, al
	mov	al, $59
	out	$0b, al
	xor	al, al
	out	$02, al
	out	$02, al
	mov	al, [seg_+1]
	mov	cl, 4
	shr	al, cl
	out	$83, al
	mov	ax, 3999
	out	$03, al
	mov	al, ah
	out	$03, al
	mov	al, 1
	out	$0a, al
	mov	al, $d1
	call	dsp
	mov	al, $40
	call	dsp
	mov	al, 165			; 256 - 1000000 / 11025
	call	dsp
	mov	al, $48
	call	dsp
	mov	ax, 1999
	call	dsp
	mov	al, 7
	call	dsp
	mov	al, $1c
	call	dsp
	sti
.play:	hlt
	cmp	byte [count], 20
	jb	.play
	mov	al, $d0
	call	dsp
	mov	dx, good
	jmp	.say
.none:	mov	dx, bad
.say:	mov	ah, 9
	int	$21
	mov	ax, $4c00
	int	$21
dsp:	mov	ah, al
	mov	dx, $22c
.1:	in	al, dx
	test	al, al
	js	.1
	mov	al, ah
	out	dx, al
	ret
irq:	push	ax
	push	dx
	inc	byte [cs:count]
	mov	dx, $22e
	in	al, dx
	mov	al, $20
	out	$20, al
	pop	dx
	pop	ax
	iret
seg_:	dc.w	0
count:	dc.b	0
good:	dc.b	"20 interrupts",13,10,"$"
bad:	dc.b	"no Sound Blaster",13,10,"$"
