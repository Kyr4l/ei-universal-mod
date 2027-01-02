"""deadcode.py: lists the functions of game.exe that can never run, from the published tables alone (no exe needed).

    python3 deadcode.py > ../dead-code.tsv
    python3 deadcode.py why <addr>      the chain of references from a root that keeps a function live

A function is live when it can be reached from a root through code references (xref/refs.tsv): a call or jmp into it,
a fall-through from the row before it, or an address immediate / memory operand equal to its start (an immediate that
points into the middle of a function is a constant, not a code pointer). The cases of a switch table (data-refs
section .text-table) are reached from the function that uses the table. Roots:
  - the PE entry point 0x6EC2F9 (`start`) and the exception-handling funclets (the exception tables point at them);
  - every function whose START a dword in .rdata / .data holds (xref/data-refs.tsv: callback and handler tables).
A vtable (data/vtables.tsv) is no root by itself: its slots are reached from the functions that use the vtable's address
(constructors and destructors store it), so the methods of a class that is never created stay dead. A table that no
code references at all (an initializer list, a table reached through another table) stays a root, to be safe.
Everything else is dead. Code that only dead code reaches is dead too, and so are groups of dead functions that call each
other. A row tagged "[nested" (a block inside another function) is skipped.
Output: addr, size, name, kind (game below 0x6E0000, library above) and, for a function that some code still calls, the
first dead caller."""
import bisect, os
from exe import DOCS

rows = {}
for line in open(os.path.join(DOCS, 'functions.tsv'), encoding='utf-8'):
    p = line.split('\t')
    if p[0].startswith('0x') and '[nested' not in line: rows[int(p[0], 16)] = (int(p[1]), p[2])
starts = sorted(rows)


def owner(a):
    i = bisect.bisect_right(starts, a) - 1
    if i >= 0 and a < starts[i] + max(rows[starts[i]][0], 1): return starts[i]
    return None


funclets = set()
for line in open(os.path.join(DOCS, 'eh-funclets.tsv'), encoding='utf-8'):
    p = line.split('\t')
    if p[0].startswith('0x'): funclets.add(int(p[0], 16))
edges = {}          # source function (or funclet) -> set of target functions
callers = {}
with open(os.path.join(DOCS, 'xref', 'refs.tsv')) as f:
    next(f)
    for line in f:
        t, src, insn, kind, _ = line.split('\t', 4)
        tf = owner(int(t, 16))
        if tf is None: continue
        s = int(src, 16); tv = int(t, 16)
        if s == tf: continue
        if kind in ('imm', 'mem') and tv != tf: continue
        edges.setdefault(s, set()).add(tf)
        callers.setdefault(tf, set()).add(s)
# which function uses each switch table: the mem / imm references to an address inside the table
tables = []
for line in open(os.path.join(DOCS, 'not-functions.tsv'), encoding='utf-8'):
    p = line.split('\t')
    if p[0].startswith('0x'): tables.append((int(p[0], 16), int(p[0], 16) + int(p[1])))
tables.sort(); tstart = [a for a, _ in tables]
users = {}
with open(os.path.join(DOCS, 'xref', 'refs.tsv')) as f:
    next(f)
    for line in f:
        t, src, insn, kind, _ = line.split('\t', 4)
        if kind != 'mem': continue
        v = int(t, 16); i = bisect.bisect_right(tstart, v) - 1
        if i >= 0 and v < tables[i][1]: users.setdefault(tables[i][0], set()).add(int(src, 16))
vtabs = []
for line in open(os.path.join(DOCS, 'data', 'vtables.tsv'), encoding='utf-8'):
    p = line.split('\t')
    if p[0].startswith('0x') and p[2].isdigit(): vtabs.append((int(p[0], 16), int(p[0], 16) + 4 * int(p[2])))
vtabs.sort(); vstart = [a for a, _ in vtabs]
vusers = {}
with open(os.path.join(DOCS, 'xref', 'refs.tsv')) as f:
    next(f)
    for line in f:
        t, src, insn, kind, _ = line.split('\t', 4)
        if kind in ('imm', 'mem'): vusers.setdefault(int(t, 16), set()).add(int(src, 16))
roots = {owner(0x6EC2F9)} | funclets
with open(os.path.join(DOCS, 'xref', 'data-refs.tsv')) as f:
    next(f)
    for line in f:
        t, at, sec = line.rstrip('\n').split('\t')
        tv = int(t, 16); tf = owner(tv)
        if tf is None: continue
        if sec == '.text-table':
            i = bisect.bisect_right(tstart, int(at, 16)) - 1
            for u in users.get(tables[i][0], ()):
                if u != tf: edges.setdefault(u, set()).add(tf); callers.setdefault(tf, set()).add(u)
        elif tv == tf:
            i = bisect.bisect_right(vstart, int(at, 16)) - 1
            if i >= 0 and int(at, 16) < vtabs[i][1] and vusers.get(vtabs[i][0]):
                for u in vusers[vtabs[i][0]]:
                    if u != tf: edges.setdefault(u, set()).add(tf); callers.setdefault(tf, set()).add(u)
            else:
                roots.add(tf)
live = {}; todo = [(r, None) for r in roots if r is not None]       # function -> the function that reached it
while todo:
    a, via = todo.pop()
    if a in live: continue
    live[a] = via
    todo.extend((b, a) for b in edges.get(a, ()))
import sys
if len(sys.argv) > 2 and sys.argv[1] == 'why':
    a = owner(int(sys.argv[2], 16))
    if a not in live: sys.exit('dead')
    while a is not None:
        print('0x%08X %s' % (a, rows[a][1] if a in rows else 'funclet / root')); a = live[a]
    sys.exit()
print('addr\tsize\tname\tkind\tdead caller')
n = 0; size = 0
for a in starts:
    if a in live: continue
    s, name = rows[a]; n += 1; size += s
    dc = sorted(callers.get(a, ()))
    print('0x%08X\t%d\t%s\t%s\t%s' % (a, s, name, 'game' if a < 0x6E0000 else 'library',
                                       rows[dc[0]][1] if dc and dc[0] in rows else ''))
print('dead functions: %d, %d bytes' % (n, size), file=sys.stderr)
