; LOOPS.S - the five loops of CPUBENCH. Copyright (c) 2027 Francis C Bullen. GNU GPL v2 or later, as all of Doze.
; Each is void name(int passes), called far; an int has 32 bits. What they cost is in CPUBENCH.C: if you change one here, count its clocks there again.
	cpu	86
	section	text
	piece
_loop_regs:				; registers only
	push	si
	push	di
	push	bp
	mov	bp, sp
	mov	cx, [bp+10]
	mov	ax, 1
	mov	bx, 3
	xor	dx, dx
	xor	di, di
.1:	add	ax, bx
	xor	dx, ax
	mov	si, dx
	inc	bx
	add	di, si
	shl	si, 1
	add	ax, bx
	xor	dx, ax
	mov	si, dx
	inc	bx
	add	di, si
	shl	si, 1
	add	ax, bx
	xor	dx, ax
	mov	si, dx
	inc	bx
	add	di, si
	shl	si, 1
	add	ax, bx
	xor	dx, ax
	mov	si, dx
	inc	bx
	add	di, si
	shl	si, 1
	dec	cx
	jnz	.1
	jmp	_loop_out
_loop_mem:				; a word from here, one from there, and to a third place
	push	si
	push	di
	push	bp
	mov	bp, sp
	mov	cx, [bp+10]
	mov	si, _words
	mov	bx, _words+64
	mov	di, _words+128
.1:	mov	ax, [si]
	add	ax, [bx]
	mov	[di], ax
	mov	ax, [si]
	add	ax, [bx]
	mov	[di], ax
	mov	ax, [si]
	add	ax, [bx]
	mov	[di], ax
	mov	ax, [si]
	add	ax, [bx]
	mov	[di], ax
	dec	cx
	jnz	.1
	jmp	_loop_out
_loop_mul:				; multiplies and divides by the same number
	push	si
	push	di
	push	bp
	mov	bp, sp
	mov	cx, [bp+10]
	mov	bx, $f00d
	mov	si, $7777
.1:	mov	ax, si
	mul	bx
	div	bx
	mov	ax, si
	mul	bx
	div	bx
	dec	cx
	jnz	.1
	jmp	_loop_out
_loop_call:				; routines that do nothing
	push	si
	push	di
	push	bp
	mov	bp, sp
	mov	cx, [bp+10]
.1:	push	ax
	call	.nothing
	pop	ax
	push	ax
	call	.nothing
	pop	ax
	push	ax
	call	.nothing
	pop	ax
	push	ax
	call	.nothing
	pop	ax
	dec	cx
	jnz	.1
	jmp	_loop_out
.nothing:
	ret
_loop_copy:				; 4000 bytes
	push	si
	push	di
	push	bp
	mov	bp, sp
	mov	dx, [bp+10]
	push	es
	push	ds
	pop	es
	cld
.1:	mov	si, _words
	mov	di, _words+4000
	mov	cx, 2000
	rep	movsw
	dec	dx
	jnz	.1
	pop	es
_loop_out:
	pop	bp
	pop	di
	pop	si
	retf
; int processor(void): 86, 286, 386, 486, or the family that the processor says it is, 5 and up
_processor:
	pushf				; they come back at the end: interrupts must be on
	pushf
	pop	ax
	and	ax, $0fff
	push	ax
	popf
	pushf
	pop	ax
	and	ax, $f000
	cmp	ax, $f000
	mov	ax, 86
	je	.out
	mov	ax, $7000
	push	ax
	popf
	pushf
	pop	ax
	and	ax, $7000
	mov	ax, 286
	je	.out
	cpu	386
	pushfd				; can the bit AC be changed? and ID?
	pop	eax
	mov	ecx, eax
	xor	eax, $40000
	push	eax
	popfd
	pushfd
	pop	eax
	push	ecx
	popfd
	xor	eax, ecx
	test	eax, $40000
	mov	ax, 386
	je	.out
	mov	eax, ecx
	xor	eax, $200000
	push	eax
	popfd
	pushfd
	pop	eax
	push	ecx
	popfd
	xor	eax, ecx
	test	eax, $200000
	mov	ax, 486
	je	.out
	push	ebx
	mov	eax, 1
	dc.b	$0f,$a2			; cpuid
	pop	ebx
	mov	al, ah
	and	ax, 15
	cmp	ax, 4
	jne	.out
	mov	ax, 486
	cpu	86
.out:	popf
	xor	dx, dx
	retf
; long ticks(void): the BIOS's clock, 18.2 a second
_ticks:	push	es
	mov	ax, $40
	mov	es, ax
.1:	mov	ax, [es:$6c]
	mov	dx, [es:$6e]
	cmp	ax, [es:$6c]
	jne	.1
	pop	es
	retf
	section	nearbss
	even
_words:	ds.b	8000
