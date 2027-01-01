; VESATEST.COM: every VESA mode of the BIOS, through the window at A0000 and as linear memory, each until a key is pressed
; VESATEST 112: only that one, in hexadecimal digits
; Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later
; nasm -f bin -o VESATEST.COM vesatest.asm
        org     100h
        cpu     386
        mov     si, 81h                 ; the number
        xor     dx, dx
        cld
digit:  lodsb
        cmp     al, 13
        je      none
        cmp     al, ' '
        je      digit
        or      al, 20h
        sub     al, '0'
        cmp     al, 10
        jb      .low
        sub     al, 'a' - '0' - 10
.low:   shl     dx, 4
        or      dl, al
        jmp     digit
none:   mov     [only], dx
        mov     ax, 4f00h
        mov     di, info
        mov     dword [di], 'VBE2'
        int     10h
        cmp     ax, 4fh
        jne     near end
        lds     si, [info + 14]
next:   lodsw
        cmp     ax, -1
        je      near end
        pusha
        push    ds
        push    cs
        pop     ds
        mov     [mode], ax
        mov     cx, [only]
        jcxz    any
        cmp     cx, ax
        jne     near skip
any:    mov     cx, ax
        mov     ax, 4f01h
        mov     di, minfo
        int     10h
        cmp     byte [minfo + 25], 8
        jb      near skip
        xor     bx, bx
        call    show
        test    byte [minfo], 80h
        jz      near skip
        mov     bx, 4000h
        call    show
skip:   pop     ds
        popa
        jmp     next
end:    mov     ax, 3
        int     10h
        push    cs
        pop     ds
        mov     ah, 9
        mov     dx, said
        int     21h
        mov     ax, 4c00h
        int     21h
show:   mov     [how], bx
        or      bx, [mode]
        mov     ax, 4f02h
        int     10h
        cmp     ax, 4fh
        jne     near .no
        mov     dword [place], 0
        mov     word [y], 0
.line:  call    make
        cmp     word [how], 0
        jne     .linear
        mov     si, line                ; through the window, a piece at a time
        mov     bp, [minfo + 16]
.piece: mov     dx, [place + 2]
        xor     bx, bx
        mov     ax, 4f05h
        int     10h
        mov     di, [place]
        movzx   ecx, di
        neg     ecx
        add     ecx, 10000h             ; as much as there is in this bank
        movzx   eax, bp
        cmp     ecx, eax
        jbe     .some
        mov     ecx, eax
.some:  add     [place], ecx
        sub     bp, cx
        mov     ax, 0a000h
        mov     es, ax
        cld
        rep     movsb
        push    cs
        pop     es
        or      bp, bp
        jnz     .piece
        jmp     .done
.linear:
        mov     eax, [minfo + 40]
        add     eax, [place]
        mov     [table + 1ah], ax
        shr     eax, 16
        mov     [table + 1ch], al
        mov     [table + 1fh], ah
        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        add     eax, line
        mov     [table + 12h], ax
        shr     eax, 16
        mov     [table + 14h], al
        mov     ah, 87h
        mov     cx, [minfo + 16]
        shr     cx, 1
        mov     si, table
        int     15h
        movzx   eax, word [minfo + 16]
        add     [place], eax
.done:  inc     word [y]
        mov     ax, [y]
        cmp     ax, [minfo + 20]
        jb      .line
        mov     ah, 2                   ; and some of the BIOS's letters
        mov     bh, 0
        mov     dx, 0205h
        int     10h
        mov     si, text
        cmp     word [how], 0
        je      .text
        mov     si, text2
.text:  lodsb
        or      al, al
        jz      .key
        mov     ah, 0eh
        mov     bx, 14
        int     10h
        jmp     .text
.key:   mov     ah, 0
        int     16h
        ret
.no:    inc     byte [said]
        ret
; a line: red to the right, green down, blue in squares. 256 colours: the number is their sum
make:   mov     di, line
        xor     si, si
.pixel: movzx   eax, si
        shl     eax, 8
        xor     edx, edx
        movzx   ecx, word [minfo + 18]
        div     ecx
        mov     [rgb], al
        movzx   eax, word [y]
        shl     eax, 8
        xor     edx, edx
        movzx   ecx, word [minfo + 20]
        div     ecx
        mov     [rgb + 1], al
        mov     ax, si
        xor     ax, [y]
        and     ax, 32
        shl     ax, 2
        mov     [rgb + 2], al
        cmp     byte [minfo + 25], 8
        jne     .deep
        mov     al, [rgb]
        add     al, [rgb + 1]
        stosb
        jmp     .more
.deep:  xor     ebp, ebp
        xor     bx, bx
.part:  movzx   eax, byte [rgb + bx]
        mov     cl, 8
        push    bx
        shl     bx, 1
        sub     cl, [minfo + 31 + bx]
        shr     eax, cl
        mov     cl, [minfo + 32 + bx]
        pop     bx
        shl     eax, cl
        or      ebp, eax
        inc     bx
        cmp     bx, 3
        jb      .part
        mov     eax, ebp
        stosw
        cmp     byte [minfo + 25], 32
        jne     .more
        shr     eax, 16
        stosw
.more:  inc     si
        cmp     si, [minfo + 18]
        jb      near .pixel
        ret
said:   db      '0 modes were refused', 13, 10, '$'
text:   db      'window', 0
text2:  db      'linear', 0
        align   4
table:  times 16 db 0
        dw      0ffffh, 0
        db      0, 93h, 0, 0
        dw      0ffffh, 0
        db      0, 93h, 0, 0
        times 16 db 0
mode    equ     $
how     equ     mode + 2
y       equ     mode + 4
only    equ     mode + 10
rgb     equ     mode + 6
place   equ     mode + 12
info    equ     mode + 16
minfo   equ     info + 512
line    equ     minfo + 256
