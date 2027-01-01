; CORES.COM: starts all processors of a PC and lets them count together, with every way there is to do that in one step.
; For Doze and for real PCs, from plain DOS (not with EMM386 or in Windows).
; Copyright (C) 2027 Francis C Bullen. GPL-2.0-or-later
; nasm -f bin -o CORES.COM cores.asm
TIMES_  equ     100000
APIC    equ     0fee00000h
        org     100h
        cpu     586
        smsw    ax
        test    al, 1
        mov     dx, m_v86
        jne     near bye
        mov     ax, 0e000h              ; is there a table of processors?
.seg:   mov     es, ax
        xor     di, di
.look:  cmp     dword [es:di], '_MP_'
        je      found
        cmp     dword [es:di], 'RSD '
        je      found
        add     di, 16
        jne     .look
        add     ax, 1000h
        jne     .seg
        mov     es, ax                  ; 0: where the BIOS keeps its own memory
        mov     ax, [es:40eh]
        mov     es, ax
        xor     di, di
.ebda:  cmp     dword [es:di], '_MP_'
        je      found
        cmp     dword [es:di], 'RSD '
        je      found
        add     di, 16
        cmp     di, 1024
        jb      .ebda
        mov     dx, m_one
        jmp     bye
found:  in      al, 21h                 ; no interrupts of the old kind meanwhile
        mov     [mask1], al
        in      al, 0a1h
        mov     [mask2], al
        mov     al, 0ffh
        out     21h, al
        out     0a1h, al
        xor     eax, eax
        mov     ax, cs
        shl     eax, 4
        mov     [base], eax
        add     [gdtr + 2], eax
        add     [idtr + 2], eax
        mov     [gdt + 8 + 2], eax      ; code and data that begin here; flat is the third. The limit's byte is none of ours: below 1 MB
        mov     [gdt + 16 + 2], eax
        mov     [gdt + 32 + 2], eax
        mov     [gdt + 40 + 2], eax
        mov     byte [gdt + 8 + 5], 9ah
        mov     byte [gdt + 16 + 5], 92h
        mov     byte [gdt + 32 + 5], 9ah
        mov     byte [gdt + 40 + 5], 92h
        ; a page below for the others' first steps
        lea     ebx, [eax + 10000h + 4095]
        and     ebx, 0fffff000h
        mov     [page], ebx
        mov     eax, ebx
        shr     eax, 4
        mov     es, ax
        mov     si, first
        xor     di, di
        mov     cx, first_end - first
        cld
        rep     movsb
        mov     eax, [gdtr]
        mov     [es:fgdt - first], eax
        mov     ax, [gdtr + 4]
        mov     [es:fgdt - first + 4], ax
        cli
        lgdt    [gdtr]
        lidt    [idtr]
        mov     eax, cr0
        mov     [cr0_], eax
        or      al, 1
        mov     cr0, eax
        jmp     dword 8:pm
bye:    mov     ah, 9
        int     21h
        mov     ax, 4c01h
        int     21h

; ---- what another one begins with, in real mode, at the start of a page ----
first:  cli
        mov     ax, cs
        mov     ds, ax
        lgdt    [fgdt - first]
        mov     eax, cr0
        and     eax, 9fffffffh          ; the caches: they are off
        or      al, 1
        mov     cr0, eax
        jmp     dword 8:other
fgdt:   dw      0
        dd      0
first_end:

        bits    32
pm:     mov     ax, 16
        mov     ds, ax
        mov     ss, ax
        mov     ax, 24
        mov     es, ax
        movzx   esp, sp
        mov     edi, APIC
        mov     eax, [es:edi + 20h]
        mov     [me], eax
        mov     dword [es:edi + 0f0h], 1ffh
        mov     dword [es:edi + 350h], 700h     ; the old controller's line goes on
        sti
        mov     dword [es:edi + 300h], 0c4500h  ; INIT, all but me
        mov     ecx, 800
        call    wait_
        mov     ebx, [page]
        shr     ebx, 12
        or      ebx, 0c4600h
        mov     [es:edi + 300h], ebx
        mov     ecx, 20
        call    wait_
        mov     [es:edi + 300h], ebx
        mov     ecx, 6000                       ; 90 ms: who has come?
        call    wait_
        mov     eax, [came]
        mov     [n], eax
        mov     dword [go], 1
        call    work
        mov     ecx, 400000
.all:   mov     eax, [done]
        cmp     eax, [n]
        je      .rang
        mov     edx, 1
        xchg    ecx, edx
        call    wait_
        mov     ecx, edx
        loop    .all
.rang:  mov     ecx, 1000
        call    wait_
        cli
        mov     dword [es:edi + 300h], 0c4500h
        mov     ecx, 100
        call    wait_
        mov     dword [es:edi + 0f0h], 0ffh     ; as it was for most BIOSes: off
        jmp     32:back
; ecx times 15 microseconds
wait_:  push    eax
        in      al, 61h
        mov     ah, al
.w:     in      al, 61h
        xor     al, ah
        test    al, 10h
        je      .w
        xor     ah, 10h
        loop    .w
        pop     eax
        ret
other:  mov     ax, 16
        mov     ds, ax
        mov     ss, ax
        mov     ax, 24
        mov     es, ax
        mov     eax, 1
        lock xadd [came], eax
        inc     eax
        shl     eax, 8
        add     eax, stacks
        cmp     eax, 0f000h             ; more than we have room for: rest
        ja      near work.9
        mov     esp, eax
        mov     edi, APIC
        mov     dword [es:edi + 0f0h], 1ffh
.wait:  cmp     dword [go], 0
        je      .wait
        call    work
        mov     eax, [me]
        mov     [es:edi + 310h], eax
.sent:  test    dword [es:edi + 300h], 1000h
        jne     .sent
        mov     dword [es:edi + 300h], 4060h    ; to the first one: interrupt 60
.off:   cli
        hlt
        jmp     .off
; ---- all of them do this at the same time ----
work:   mov     ecx, TIMES_
.1:     lock inc dword [a]
        loop    .1
        mov     ecx, TIMES_
.2:     mov     eax, 1
.try:   xchg    [lock_], eax
        test    eax, eax
        je      .mine
        jmp     .2
.mine:  inc     dword [b]
        mov     [lock_], eax
        loop    .2
        mov     ecx, TIMES_
.3:     mov     eax, [c]
.again: lea     edx, [eax + 1]
        lock cmpxchg [c], edx
        jne     .again
        loop    .3
        mov     ecx, TIMES_
.4:     mov     ax, 1
        lock xadd [d], ax
        adc     word [d2], 0
        loop    .4
        mov     ecx, TIMES_
.5:     lock bts dword [e], 7
        jc      .5
        inc     dword [f]
        lock btr dword [e], 7
        loop    .5
        lock inc dword [done]
        ret
.9:     lock dec dword [came]
.10:    cli
        hlt
        jmp     .10
rings:  push    eax
        lock inc dword [rang]
        mov     dword [es:APIC + 0b0h], 0
        pop     eax
spur:   iretd

        bits    16
back:   mov     ax, 40
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     eax, cr0
        and     al, 0feh
        mov     cr0, eax
        mov     ebx, [base]
        shr     ebx, 4
        push    bx
        push    word .real
        retf
.real:  mov     ds, bx
        mov     es, bx
        mov     ss, bx
        lidt    [bios_]
        mov     al, [mask1]
        out     21h, al
        mov     al, [mask2]
        out     0a1h, al
        sti
        mov     eax, [n]
        call    number
        mov     dx, m_n
        call    say
        mov     eax, [n]
        cmp     eax, [done]
        mov     dx, m_lost
        jne     .bad
        mov     ecx, TIMES_
        mul     ecx
        mov     dx, m_a
        cmp     eax, [a]
        jne     .bad
        mov     dx, m_b
        cmp     eax, [b]
        jne     .bad
        mov     dx, m_c
        cmp     eax, [c]
        jne     .bad
        mov     dx, m_d
        cmp     ax, [d]
        jne     .bad
        mov     dx, m_f
        cmp     eax, [f]
        jne     .bad
        mov     dx, m_g
        mov     eax, [n]
        dec     eax
        je      .good                   ; of several calls with the same number one may stand for two
        cmp     dword [rang], 0
        je      .bad
.good:  mov     dx, m_good
        call    say
        mov     ax, 4c00h
        int     21h
.bad:   push    dx
        mov     dx, m_bad
        call    say
        pop     dx
        call    say
        mov     ax, 4c01h
        int     21h
say:    mov     ah, 9
        int     21h
        ret
number: mov     bx, 10
        xor     cx, cx
.d:     xor     edx, edx
        movzx   ebx, bx
        div     ebx
        push    dx
        inc     cx
        test    eax, eax
        jne     .d
.p:     pop     dx
        add     dl, '0'
        mov     ah, 2
        int     21h
        loop    .p
        ret
m_v86   db      'CORES needs DOS alone: no EMM386, no Windows.', 13, 10, '$'
m_one   db      'One processor.', 13, 10, '$'
m_n     db      ' processors', 13, 10, '$'
m_good  db      'All of them count right.', 13, 10, '$'
m_bad   db      'WRONG: $'
m_lost  db      'one did not come to its end', 13, 10, '$'
m_a     db      'lock inc', 13, 10, '$'
m_b     db      'xchg', 13, 10, '$'
m_c     db      'lock cmpxchg', 13, 10, '$'
m_d     db      'lock xadd', 13, 10, '$'
m_f     db      'lock bts', 13, 10, '$'
m_g     db      'no interrupt from the others', 13, 10, '$'
        align   8
gdt:    dq      0
        dw      0ffffh, 0, 9a00h, 00cfh         ; 8: code, 32 bits
        dw      0ffffh, 0, 9200h, 00cfh         ; 16: data, from here
        dw      0ffffh, 0, 9200h, 00cfh         ; 24: all
        dw      0ffffh, 0, 9a00h, 0             ; 32: code, 16 bits
        dw      0ffffh, 0, 9200h, 0             ; 40
gdtr:   dw      47
        dd      gdt
idtr:   dw      256 * 8 - 1
        dd      idt
bios_:  dw      3ffh
        dd      0
mask1   db      0
mask2   db      0
        align   4
base    dd      0
page    dd      0
cr0_    dd      0
me      dd      0
came    dd      1                               ; with the first
n       dd      0
go      dd      0
done    dd      0
rang    dd      0
lock_   dd      0
a       dd      0
b       dd      0
c       dd      0
d       dd      0
d2      dd      0
e       dd      0
f       dd      0
        align   8
idt:
%assign i 0
%rep 256
%if i == 60h
        dw      (rings - $$) + 100h, 8, 8e00h, 0
%else
        dw      (spur - $$) + 100h, 8, 8e00h, 0
%endif
%assign i i+1
%endrep
end_:
stacks  equ     end_                            ; 256 bytes each
