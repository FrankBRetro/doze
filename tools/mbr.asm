; Doze: the first sector of its hard disk image: starts the active partition. GPL-2.0-or-later, (C) 2026 Francis C Bullen
	org	0x600
	cli
	xor	ax, ax
	mov	ss, ax
	mov	sp, 0x7c00
	mov	ds, ax
	mov	es, ax
	sti
	cld
	mov	si, 0x7c00
	mov	di, 0x600
	mov	cx, 256
	rep	movsw
	jmp	0:go
go:	mov	si, 0x7be
	mov	cx, 4
.find:	cmp	byte [si], 0x80
	je	.this
	add	si, 16
	loop	.find
	int	0x18
.this:	mov	dx, [si]		; drive and head
	mov	cx, [si+2]
	mov	bx, 0x7c00
	mov	ax, 0x201
	push	si
	int	0x13
	pop	si
	jnc	.ok
	int	0x18
.ok:	mov	bp, si
	jmp	0:0x7c00
	times	446-($-$$) db 0
