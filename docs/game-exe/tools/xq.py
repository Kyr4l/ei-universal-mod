"""xq.py: questions about game.exe answered from the cross-reference index (docs/game-exe/xref) and functions.tsv.

  xq.py name   <addr>                      the function (or exception funclet) that holds addr
  xq.py info   <addr | name>               the functions.tsv row of a function
  xq.py callers <addr | name>              every call / jmp / pointer to the function, with the calling function
  xq.py callees <addr | name>              every call / jmp the function makes, and the addresses it references
  xq.py refs   <addr> [name filter]        every code reference to addr (call, jmp, imm, mem) and every data pointer to it
  xq.py field  <disp> [r|w|rw|lea] [name filter]   every [reg + disp] access, e.g. "xq.py field 4C w CUnit"
  xq.py find   <text>                      functions whose name or purpose contains text (case-insensitive)
  xq.py dword  <value>                     every place in the exe file that holds the 32-bit value (needs GAME_EXE)
  xq.py raw    <addr>                      every direct call / jump byte pattern to addr anywhere in .text (needs GAME_EXE)

Addresses are hex, with or without 0x. Only `dword` and `raw` need the exe; the rest work from the published tables alone."""
import os, struct, sys
from exe import DOCS, Names

X = os.path.join(DOCS, 'xref')
N = Names(with_funclets=True)


def rows(fn):
    with open(os.path.join(X, fn)) as f:
        next(f)
        for line in f: yield line.rstrip('\n').split('\t')


def hexa(a): return '%X' % a


def show_refs(target, flt=None):
    t = hexa(target)
    for p in rows('refs.tsv'):
        if p[0] != t: continue
        nm = N.name(int(p[1], 16))
        if flt and flt not in nm.lower(): continue
        print('%s\t%s\t%s\t%s' % (p[2], p[3], nm, p[4]))
    for p in rows('data-refs.tsv'):
        if p[0] == t: print('%s\tdata\t(%s)\tdword pointer' % (p[1], p[2]))


def main():
    if len(sys.argv) < 3: sys.exit(__doc__)
    cmd, arg = sys.argv[1], sys.argv[2]
    if cmd == 'name':
        print(N.name(int(arg, 16)))
    elif cmd == 'info':
        a = N.resolve(arg)
        for line in open(os.path.join(DOCS, 'functions.tsv'), encoding='utf-8'):
            if line.startswith('0x%08X\t' % a): print(line.rstrip('\n').replace('\t', '\n  ', 4))
    elif cmd == 'callers':
        show_refs(N.resolve(arg))
    elif cmd == 'callees':
        a = N.resolve(arg); f = hexa(a)
        for p in rows('refs.tsv'):
            if p[1] == f: print('%s\t%s\t%s\t%s' % (p[2], p[3], N.name(int(p[0], 16)), p[4]))
    elif cmd == 'refs':
        show_refs(int(arg, 16), sys.argv[3].lower() if len(sys.argv) > 3 else None)
    elif cmd == 'field':
        d = hexa(int(arg, 16))
        acc = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] in ('r', 'w', 'rw', 'lea') else None
        rest = sys.argv[4 if acc else 3:]
        flt = rest[0].lower() if rest else None
        for p in rows('fields.tsv'):
            if p[0] != d: continue
            if acc and (p[3] != acc if acc != 'w' else 'w' not in p[3]): continue
            nm = N.name(int(p[1], 16))
            if flt and flt not in nm.lower(): continue
            print('%s\t%s\t%s\t%s' % (p[2], p[3], nm, p[6]))
    elif cmd == 'find':
        q = ' '.join(sys.argv[2:]).lower()
        for line in open(os.path.join(DOCS, 'functions.tsv'), encoding='utf-8'):
            p = line.split('\t')
            if p[0].startswith('0x') and (q in p[2].lower() or q in p[4].lower()):
                print('%s\t%s\t%s' % (p[0], p[2], p[4][:160].rstrip()))
    elif cmd in ('dword', 'raw'):
        from exe import Exe, exe_path
        x = Exe(exe_path())
        want = int(arg, 16)
        if cmd == 'dword':
            pat = struct.pack('<I', want)
            for name, va, vs, ro, rs in x.sections:
                k = x.data.find(pat, ro, ro + rs)
                while k >= 0:
                    v = va + k - ro
                    print('%X\t%s\t%s' % (v, name, N.name(v) if name == '.text' else ''))
                    k = x.data.find(pat, k + 1, ro + rs)
        else:
            _, va, vs, ro, rs = x.section('.text'); d = x.data; hits = 0
            for k in range(ro, ro + rs - 6):
                op = d[k]; src = va + k - ro; t = None
                if op in (0xE8, 0xE9): t = (src + 5 + struct.unpack_from('<i', d, k + 1)[0]) & 0xFFFFFFFF
                elif op == 0xEB or 0x70 <= op <= 0x7F: t = src + 2 + struct.unpack_from('<b', d, k + 1)[0]
                elif op == 0x0F and 0x80 <= d[k + 1] <= 0x8F: t = (src + 6 + struct.unpack_from('<i', d, k + 2)[0]) & 0xFFFFFFFF
                if t == want: hits += 1; print('%X\t%02X\t%s' % (src, op, N.name(src)))
            print('byte-pattern hits:', hits, '(a hit can lie inside another instruction: check it with disasm.py)')
    else:
        sys.exit(__doc__)


main()
