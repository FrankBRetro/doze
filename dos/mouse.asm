; MOUSE.COM for Doze: the mouse driver is in Doze's BIOS, so that it takes no memory. This only tells DOS where.
; Copyright (C) 2026 Francis C Bullen. GPL-2.0-or-later
	org	0x100
	push	ds
	mov	ax, 0xf000
	mov	ds, ax
	mov	dx, 0x33*8
	mov	bx, dx
	cmp	word [bx], 0xff0f	; is this Doze?
	jne	.no
	mov	ax, 0x2533
	int	0x21
	pop	ds
	xor	ax, ax
	int	0x33
	mov	dx, yes
	jmp	.say
.no:	pop	ds
	mov	dx, no
.say:	mov	ah, 9
	int	0x21
	ret
yes:	db	"Mouse on.", 13, 10, "$"
no:	db	"This mouse driver is for Doze only.", 13, 10, "$"
