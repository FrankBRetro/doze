#!/usr/bin/env python3
"""Random instructions with 64 bits, on the real processor (x64run) and on Doze's (user64): all registers, flags and memory have to be the same.
python3 tests/insn64.py SPASM COUNT SEED     (an x86-64 with Linux)          GPL-2.0-or-later"""
import os, random, subprocess, sys, struct
S = os.path.abspath(sys.argv[1]); N = int(sys.argv[2]) if len(sys.argv) > 2 else 400; SEED = int(sys.argv[3]) if len(sys.argv) > 3 else 1
HERE = os.path.dirname(os.path.abspath(__file__)); T = os.environ.get('TMPDIR', '/tmp') + '/insn64'; os.makedirs(T, exist_ok=True)
N8 = 'al cl dl sil dil bpl r8b r9b r10b r11b r12b r13b'.split(); N16 = 'ax cx dx si di bp r8w r9w r10w r11w r12w r13w'.split(); N32 = 'eax ecx edx esi edi ebp r8d r9d r10d r11d r12d r13d'.split(); N64 = 'rax rcx rdx rsi rdi rbp r8 r9 r10 r11 r12 r13'.split()
Z = {'byte': N8, 'word': N16, 'dword': N32, 'qword': N64}; X = ['xmm%d' % i for i in range(0, 14)]
ALL, NOAF, NOOF, ONLYC, COZ, NONE = 0x8d5, 0x8c5, 0xd5 & ~16, 1, 0x801, 0
def one(r):
    z = r.choice(list(Z)); g = Z[z]; reg = lambda: r.choice(g); off = lambda: r.choice(['', '+8', '+16', '+33', '+rbx', '+rbx*4', '+rbx*8+5'])
    m = lambda q=None: '%s [%sr14%s]' % (q or z, r.choice(['', '', '', '']), off()); rm = lambda: reg() if r.random() < .5 else m(); k = r.randrange(50)
    im = str(r.choice([0, 1, 5, 100, -1, -128, 127] + ([1000, -1000] if z != 'byte' else []) + ([0x12345678, -0x12345678] if z in ('dword', 'qword') else [])))
    w, v = r.choice(['qword', 'dword', 'word']), 0; h = lambda: r.choice(Z[w])
    if k < 7: o = r.choice('add adc sbb sub cmp and or xor'.split()); return '%s %s' % (o, r.choice([rm() + ', ' + reg(), reg() + ', ' + m(), rm() + ', ' + im])), ALL if o in ('add', 'adc', 'sbb', 'sub', 'cmp') else NOAF
    if k < 9: return 'mov ' + r.choice([rm() + ', ' + reg(), reg() + ', ' + m(), m() + ', ' + im, reg() + ', ' + im, '%s, 0x%x:0x%x' % (r.choice(N64), r.getrandbits(32), r.getrandbits(32))]), ALL
    if k == 9: return 'test %s, %s' % (rm(), r.choice([reg(), im])), NOAF
    if k == 10: o = r.choice('not neg inc dec'.split()); return '%s %s' % (o, rm()), ALL
    if k == 11: return 'mul ' + rm(), COZ
    if k == 12: return 'imul ' + rm(), COZ
    if k == 13: return 'imul %s, %s%s' % (h(), r.choice([h(), m(w)]), r.choice(['', ', 10', ', -1000'])), COZ
    if k == 14: return ('mov rdx, 0\n\tdiv ' if r.random() < .5 else 'mov eax, 1000\n\tcdq\n\tcqo\n\tidiv ') + r.choice(['qword', 'dword']) + ' [r14+64]', NONE
    if k < 18: n = r.choice(['1', 'cl', '5', '3', '17'] + (['40'] if z == 'qword' else [])); o = r.choice('shl shr sar rol ror rcl rcr'.split()); return 'and ecx, %d\n\t%s %s, %s' % (31 if z == 'qword' or n != 'cl' else 7, o, rm(), n), (ALL if n == '1' else NOOF) & ~16 if o[0] == 's' and not (z == 'byte' and n == '17') else ONLYC if o[0] == 's' else (NOAF if n == '1' else 0xc5)
    if k == 18: return '%s %s, %s, %s' % (r.choice(['shld', 'shrd']), r.choice([r.choice(N64), m('qword')]), r.choice(N64), r.choice(['cl', '7', '45'])), NOOF & ~16
    if k == 19: s = r.choice(['byte', 'word']); return '%s %s, %s' % (r.choice(['movzx', 'movsx']), r.choice(N64 + N32), r.choice([r.choice(Z[s]), m(s)])), ALL
    if k == 20: return 'movsxd %s, %s' % (r.choice(N64), r.choice([r.choice(N32), m('dword')])), ALL
    if k == 21: return 'lea %s, [%s+%s*%s%+d]' % (r.choice(N64 + N32), r.choice(N64), r.choice([x for x in N64]), r.choice('1248'), r.choice([0, 5, -700])), ALL
    if k == 22: return 'xchg %s, %s' % (rm(), reg()), ALL
    if k == 23: return 'xadd %s, %s' % (rm(), reg()), ALL
    if k == 24: return 'cmpxchg %s, %s' % (rm(), reg()), ALL
    if k == 25: return r.choice(['bswap ' + r.choice(N64 + N32), 'cmov%s %s, %s' % (r.choice('o no b ae e ne be a s ns p np l ge le g'.split()), h(), r.choice([h(), m(w)])), 'set%s %s' % (r.choice('o b e be s p l le g'.split()), r.choice([r.choice(N8), m('byte')]))]), ALL
    if k == 26: return r.choice(['cbw', 'cwd', 'cdq', 'cqo', 'cdqe', 'cwde', 'sahf', 'lahf', 'clc', 'stc', 'cmc']), ALL
    if k == 27: o = r.choice(['bt', 'bts', 'btr', 'btc']); return '%s %s' % (o, r.choice(['%s, %s' % (r.choice(N64), r.choice(N64)), '%s, 5' % r.choice(N32), '%s, 50' % m('qword'), 'and r9d, 255\n\tbts qword [r14], r9'][:3])), ONLYC
    if k == 28: w = r.choice(['qword', 'dword']); return 'or %s, 64\n\t%s %s, %s' % (Z[w][2], r.choice(['bsf', 'bsr']), Z[w][0], Z[w][2]), 64
    if k == 29: o = r.choice(['movsb', 'movsw', 'movsd', 'movsq', 'stosb', 'stosd', 'stosq', 'lodsb', 'lodsq', 'scasb', 'scasq', 'cmpsb', 'cmpsw', 'cmpsq']); p = r.choice(['', 'repe ' if o[:4] in ('scas', 'cmps') else 'rep ']); return 'lea rsi, [r14+%d]\n\tlea rdi, [r14+%d]\n\tmov ecx, %d\n\t%s%s%s' % (r.randrange(40), r.randrange(40), r.randrange(0, 12), r.choice(['', '', 'std\n\t']), p, o) + '\n\tcld', ALL
    if k < 33:
        o = r.choice('addsd subsd mulsd divsd sqrtsd minsd maxsd cvtsd2ss ucomisd comisd addss subss mulss divss cvtss2sd ucomiss'.split()); a, b = r.choice(X), r.choice(X); q = o.endswith('ss') and not o.startswith('cvt') or o == 'cvtss2sd'
        return '%s %s, %s' % (o, a, r.choice([b, '[r14+%d]' % r.choice([80, 88, 96, 104] if not q else [112, 116, 120])])), ALL
    if k < 35: a = r.choice(X); return r.choice(['cvtsi2sd %s, %s' % (a, r.choice(N64 + N32)), 'cvtsi2ss %s, %s' % (a, r.choice(N64 + N32)), 'cvttsd2si %s, %s' % (r.choice(N64 + N32), a), 'cvtsd2si %s, %s' % (r.choice(N64 + N32), a), 'cvttss2si %s, %s' % (r.choice(N64 + N32), a), 'movq %s, %s' % (a, r.choice(N64)), 'movq %s, %s' % (r.choice(N64), a), 'movd %s, %s' % (a, r.choice(N32)), 'movd %s, %s' % (r.choice(N32), a)]), ALL
    if k >= 40:
        a, b, c = r.choice(X), r.choice(X), r.choice(X); k -= 40
        small = lambda x: 'pand %s, %s\n\tcvtdq2ps %s, %s' % (x, r.choice(X), x, x)          # whole numbers, without the NaNs whose bits nobody promises
        if k < 4: return '%s %s, %s' % (r.choice(PACK), a, r.choice([b, '[r14+%d]' % r.choice([0, 16, 32])])), ALL
        if k == 4: return '%s %s, %s, %d' % (r.choice('shufps shufpd pshufd pshuflw pshufhw cmpps cmppd cmpss cmpsd'.split()), a, b, r.randrange(4) if r.random() < .5 else r.randrange(8)), ALL
        if k == 5: return '%s %s, %d' % (r.choice('psrlw psrld psrlq psraw psrad psllw pslld psllq psrldq pslldq'.split()), a, r.randrange(20)), ALL
        if k < 8: o = r.choice(FL); return 'pxor %s, %s\n\tcvtdq2%s %s, %s\n\t%s %s, %s' % (b, c, 'ps' if o[-1] == 's' else 'pd', b, b, o, b, b if o[:4] == 'sqrt' and 0 else c if 0 else b), ALL
        if k == 8: return 'mov ecx, %d\n\tmovd %s, ecx\n\t%s %s, %s' % (r.randrange(70), b, r.choice('psrlw psrld psrlq psraw psrad psllw pslld psllq'.split()), a, b), ALL
        return r.choice(['movmskps %s, %s' % (r.choice(N32), a), 'pmovmskb %s, %s' % (r.choice(N32), a), 'pextrw %s, %s, %d' % (r.choice(N32), a, r.randrange(8)), 'pinsrw %s, %s, %d' % (a, r.choice(N32), r.randrange(8)), 'movhlps %s, %s' % (a, b), 'movlhps %s, %s' % (a, b), 'movlps %s, [r14+8]' % a, 'movhps [r14+16], %s' % a]), ALL
    if k < 38: return '%s %s, %s' % (r.choice('xorps andpd andnpd orpd pxor pand por punpcklbw punpckhbw packuswb paddw paddd pmullw movaps movsd movss movq'.split()), r.choice(X), r.choice(X)), ALL
    if k == 38: o = r.choice(['movups', 'movdqu', 'movsd', 'movss']); return '%s ' % o + r.choice(['%s, [r14%s]' % (r.choice(X), off()), '[r14%s], %s' % (off(), r.choice(X))]), ALL
    return r.choice(['push %s\n\tpop %s' % (r.choice(N64), r.choice(N64)), 'push qword [r14]\n\tpop qword [r14+24]', 'call .n\n.n:\tpop rax\n\tsub rax, rax', 'mov ah, dl\n\tadd ch, ah\n\tmov bh, ch\n\tmov ebx, 3']), ALL
PACK = ('andps andnps orps unpcklps unpckhps unpcklpd unpckhpd cvtps2dq cvttps2dq cvtdq2ps cvtdq2pd punpcklwd punpckldq punpcklqdq punpckhwd punpckhdq punpckhqdq packsswb packssdw pcmpgtb pcmpgtw pcmpgtd pcmpeqb pcmpeqw pcmpeqd pandn paddb paddq psubb psubw psubd '
        'psubq paddsw psubsw pmaxsw pminsw pmaxub pminub pmaddwd pmulhw pmuludq psadbw psrlw psrld psrlq psraw psrad psllw pslld psllq').split()
FL = 'addps mulps subps divps sqrtps minps maxps addpd mulpd subpd divpd sqrtpd minpd maxpd minss maxss'.split()
r = random.Random(SEED); src = ['\tsection\ttext', '__start32:', '\tlea r14, [buf]', '\tlea r15, [log]']; tests = []
def num(r): return r.choice([0, 1, 2 ** 64 - 1, 1 << 63, 1 << 31, 0x7fffffff, 255, r.getrandbits(64), r.getrandbits(64), r.getrandbits(32), r.getrandbits(8), 2 ** 64 - r.getrandbits(16)])
def dbl(r): return struct.unpack('<Q', struct.pack('<d', r.choice([0., -0., 1., -1.5, 1e300, 1e-300, 3.7, -2.5e9, 1e19, float('inf'), float('-inf'), r.uniform(-1e6, 1e6), r.random()])))[0] if r.random() < .93 else r.choice([0x7ff8000000000001, 0xfff8000000000000, 0x7ff0000000000001])
for i in range(N):
    t, mask = one(r); tests.append(t); src.append('t%d:' % i)
    for j in range(8): src.append('\tmov rax, 0x%x:0x%x\n\tmov [r14+%d], rax' % (*divmod(num(r), 1 << 32), 8 * j))
    src.append('\tmov rax, 0x%x:0x%x\n\tmov [r14+64], rax' % divmod(r.choice([3, 1000, 2 ** 32 + 5, r.getrandbits(62) | 1, r.getrandbits(31) | 1]) | 0, 1 << 32))
    for j in range(4): src.append('\tmov rax, 0x%x:0x%x\n\tmov [r14+%d], rax' % (*divmod(dbl(r), 1 << 32), 80 + 8 * j))
    for j in range(3): src.append('\tmov dword [r14+%d], 0x%x' % (112 + 4 * j, struct.unpack('<I', struct.pack('<f', r.choice([0., 1.5, -3.25, 1e30, 1e-30, float('inf'), r.random()])))[0]))
    for x in X:
        v = dbl(r) if r.random() < .7 else num(r); src.append('\tmov rax, 0x%x:0x%x\n\tmovq %s, rax' % (*divmod(v, 1 << 32), x))
    for g in N64: src.append('\tmov %s, 0x%x:0x%x' % (g, *divmod(num(r), 1 << 32)))
    src.append('\tpush qword 0x%x\n\tpopfq\n\tmov ebx, 3' % (r.getrandbits(12) & 0x8d5 | 2)); src.append('\t' + t); src.append('\tpushfq\n\tand qword [rsp], 0x%x\n\tpop qword [r15]' % mask)
    for j, g in enumerate(N64): src.append('\tmov [r15+%d], %s' % (8 + 8 * j, g))
    for j, x in enumerate(X): src.append('\tmovups [r15+%d], %s' % (104 + 16 * j, x))
    src.append('\tcall keep')
src.append('''	mov	dword [args+2], 1
	mov	word [args], 64
	mov	dword [args+4], %d
	mov	dword [args+8], log
	lea	rsp, [args]
	int	$81
	mov	word [args], 0
	int	$81
keep:	lea	rsi, [r14-64]
	lea	rdi, [r15+328]
	mov	ecx, 16
	rep	movsq
	add	r15, 456
	ret
	section	bss
args:	ds.b	512
buf:	ds.b	512
log:	ds.b	%d
''' % (456 * N, 456 * N))
open(T + '/t.s', 'w').write('\n'.join(src)); subprocess.run([S + '/bin/spasm86', '-quiet', '-Fsprint', '-m64', '-o', T + '/t.prg', T + '/t.s'], check=True)
a, b = [subprocess.run([e, T + '/t.prg'], capture_output=True) for e in (S + '/build/x64run', os.path.join(HERE, '..', 'build', 'user64'))]
if len(a.stdout) != 456 * N: sys.exit('the real processor: %d of %d bytes %s' % (len(a.stdout), 456 * N, a.stderr.decode()))
if len(b.stdout) != 456 * N: sys.exit('Doze: %d of %d bytes %s' % (len(b.stdout), 456 * N, b.stderr.decode()))
bad = 0; names = ['flags'] + N64
for i in range(N):
    x, y = a.stdout[456 * i:456 * i + 456], b.stdout[456 * i:456 * i + 456]
    if x == y: continue
    bad += 1; w = []
    for j in range(13):
        if x[8 * j:8 * j + 8] != y[8 * j:8 * j + 8]: w.append('%s %x not %x' % (names[j], *struct.unpack('<Q', y[8 * j:8 * j + 8]), *struct.unpack('<Q', x[8 * j:8 * j + 8])))
    for j in range(14):
        if x[104 + 16 * j:120 + 16 * j] != y[104 + 16 * j:120 + 16 * j]: w.append('xmm%d %s not %s' % (j, y[104 + 16 * j:120 + 16 * j][::-1].hex(), x[104 + 16 * j:120 + 16 * j][::-1].hex()))
    if x[328:] != y[328:]: w.append('memory')
    if bad <= 25: print(tests[i].replace('\n\t', '; ') + ': ' + ', '.join(w))
print('%d instructions, %d different' % (N, bad)); sys.exit(bad != 0)
