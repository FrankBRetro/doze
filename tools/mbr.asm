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
.this:	mov	dl, [si]		; the drive. A BIOS may have given us another number for it
	mov	bp, 5			; a USB key may need a moment
.again:	push	si
	mov	ah, 0x41		; can it count sectors from the beginning? Then the geometry does not matter
	mov	bx, 0x55aa
	int	0x13
	pop	si
	jc	.old
	cmp	bx, 0xaa55
	jne	.old
	test	cl, 1
	je	.old
	push	si
	xor	ax, ax
	push	ax
	push	ax
	push	word [si+10]
	push	word [si+8]
	push	ax
	push	word 0x7c00
	inc	ax
	push	ax
	push	word 16
	mov	si, sp
	mov	ah, 0x42
	int	0x13
	lea	sp, [si+16]
	pop	si
	jnc	.ok
.old:	mov	dh, [si+1]		; head, sector and cylinder
	mov	cx, [si+2]
	mov	bx, 0x7c00
	mov	ax, 0x201
	push	si
	int	0x13
	pop	si
	jnc	.ok
	push	si
	xor	ah, ah
	int	0x13
	pop	si
	dec	bp
	jne	.again
	int	0x18
.ok:	cmp	word [0x7dfe], 0xaa55
	jne	$
	mov	bp, si
	jmp	0:0x7c00
	times	446-($-$$) db 0
