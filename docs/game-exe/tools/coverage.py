"""coverage.py: checks that every byte of .text is accounted for by the documentation.

    GAME_EXE=/path/to/game.exe python3 coverage.py

A byte counts as covered when it lies in a row of functions.tsv, eh-funclets.tsv or not-functions.tsv, or is alignment
padding (int3, nop, 00 and the filler instructions such as `lea esi, [esi]` and `mov edi, edi`). The script prints the
covered share, and every uncovered piece. It also reports rows that overlap each other. Needs capstone.
Expected result for the documented build: 0 uncovered bytes, 0 overlaps."""
import os, sys
from exe import Exe, exe_path, DOCS
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

x = Exe(exe_path())
_, tlo, tvs, ro, rs = x.section('.text'); thi = tlo + min(tvs, rs)
iv = []
for fn in ('functions.tsv', 'eh-funclets.tsv', 'not-functions.tsv'):
    for line in open(os.path.join(DOCS, fn), encoding='utf-8', errors='replace'):
        p = line.split('\t')
        if p[0].startswith('0x') and p[1].isdigit():
            if '[nested' in line: continue      # a block that lies inside its function (CRT __finally blocks)
            a = int(p[0], 16); iv.append((a, a + int(p[1]), fn))
iv.sort()
over = []; far = None                           # each row against the furthest-reaching row before it
for r in iv:
    if r[2] == 'eh-funclets.tsv': continue
    if far and r[0] < far[1]: over.append((far, r))
    if not far or r[1] > far[1]: far = r
md = Cs(CS_ARCH_X86, CS_MODE_32)
FILL = ('lea esi, [esi', 'lea edi, [edi', 'lea ecx, [ecx', 'lea esp, [esp', 'mov edi, edi', 'add byte ptr [eax], al')


def real(a, b):
    """Bytes of [a, b) that are not padding, as a list of (start, end)."""
    out = []; cur = a
    while cur < b:
        o = x.off(cur); c = x.data[o]
        if c in (0xCC, 0x90, 0x00): cur += 1; continue
        ins = next(md.disasm(x.data[o:o + 16], cur), None)
        if ins is not None and ins.address + ins.size <= b and \
           (ins.mnemonic in ('nop', 'int3') or '%s %s' % (ins.mnemonic, ins.op_str) in FILL or
            any(('%s %s' % (ins.mnemonic, ins.op_str)).startswith(f) for f in FILL[:4])):
            cur += ins.size; continue
        out.append((cur, b)); break
    return out


left = []; cur = tlo
for a, b, _ in iv + [(thi, thi, '')]:
    if a > cur and cur < thi:
        left += real(cur, min(a, thi))
    cur = max(cur, b)
total = thi - tlo; miss = sum(b - a for a, b in left)
print('.text 0x%X..0x%X: %d bytes; uncovered %d bytes in %d pieces; overlapping rows %d'
      % (tlo, thi, total, miss, len(left), len(over)))
for a, b in left[:50]: print('  uncovered 0x%X..0x%X (%d bytes)' % (a, b, b - a))
for a, b in over[:50]: print('  overlap 0x%X+%d (%s) / 0x%X+%d (%s)' % (a[0], a[1] - a[0], a[2], b[0], b[1] - b[0], b[2]))
