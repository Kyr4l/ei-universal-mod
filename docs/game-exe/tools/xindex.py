"""xindex.py: builds the cross-reference index in docs/game-exe/xref/ from the exe and functions.tsv / eh-funclets.tsv.

    GAME_EXE=/path/to/game.exe python3 xindex.py

One disassembly pass over every function and exception funclet. Writes three files (one header line each):
  refs.tsv       target  func  insn  kind  text
                 every direct call / jmp to an address outside the function (kind call / jmp), every 32-bit immediate that
                 points into the image (kind imm), every absolute memory operand (kind mem), and kind fall when a row
                 does not end in ret / jmp and its code runs on into the next row
  fields.tsv     disp  func  insn  access  size  base  text
                 every [reg + disp] memory operand whose base is not esp / ebp-local: the structure-field accesses.
                 access = r / w / rw / lea; size = operand bytes; base = the base register
  data-refs.tsv  target  at  section
                 every aligned dword in .rdata / .data that points into .text: vtables, function-pointer tables, callbacks;
                 and every dword of the switch tables listed in not-functions.tsv (section `.text-table`)
`func` is the start of the function (or funclet) row that holds the instruction. Addresses are hex without 0x.
Needs capstone. Uses about 300 MB and takes a few minutes on one core."""
import os, struct, sys
from exe import Exe, exe_path, DOCS
from capstone import Cs, CS_ARCH_X86, CS_MODE_32, CS_AC_READ, CS_AC_WRITE
from capstone.x86 import X86_OP_MEM, X86_OP_IMM, X86_REG_ESP, X86_REG_EBP, X86_REG_INVALID

x = Exe(exe_path())
out = os.path.join(DOCS, 'xref')
os.makedirs(out, exist_ok=True)
rows = []
for fn in ('functions.tsv', 'eh-funclets.tsv'):
    for line in open(os.path.join(DOCS, fn), encoding='utf-8', errors='replace'):
        p = line.split('\t')
        if p[0].startswith('0x') and p[1].isdigit(): rows.append((int(p[0], 16), int(p[1])))
rows = sorted(set(rows))
md = Cs(CS_ARCH_X86, CS_MODE_32); md.detail = True
code_lo = x.base + 0x1000
F = open(os.path.join(out, 'fields.tsv'), 'w'); R = open(os.path.join(out, 'refs.tsv'), 'w')
F.write('disp\tfunc\tinsn\taccess\tsize\tbase\ttext\n'); R.write('target\tfunc\tinsn\tkind\ttext\n')
n = 0
for fa, size in rows:
    o = x.off(fa)
    if o is None or size <= 0: continue
    last = None
    for ins in md.disasm(x.data[o:o + size], fa):
        n += 1
        txt = '%s %s' % (ins.mnemonic, ins.op_str)
        if ins.mnemonic not in ('nop', 'int3') and not txt.startswith(('lea esi, [esi', 'lea edi, [edi', 'mov edi, edi')):
            last = ins                               # the last instruction that is not alignment padding
        if ins.mnemonic in ('call', 'jmp') and ins.operands and ins.operands[0].type == X86_OP_IMM:
            t = ins.operands[0].imm & 0xFFFFFFFF
            if not (fa <= t < fa + size):
                R.write('%X\t%X\t%X\t%s\t%s\n' % (t, fa, ins.address, ins.mnemonic, txt))
            continue
        for op in ins.operands:
            if op.type == X86_OP_IMM:
                v = op.imm & 0xFFFFFFFF
                if x.lo <= v < x.hi and v >= code_lo:
                    R.write('%X\t%X\t%X\timm\t%s\n' % (v, fa, ins.address, txt))
            elif op.type == X86_OP_MEM:
                m = op.mem; d = m.disp & 0xFFFFFFFF
                if m.base == X86_REG_INVALID:
                    if x.lo <= d < x.hi:
                        R.write('%X\t%X\t%X\tmem\t%s\n' % (d, fa, ins.address, txt))
                elif m.base != X86_REG_ESP and not (m.base == X86_REG_EBP and m.disp < 0):
                    if ins.mnemonic == 'lea': acc = 'lea'
                    else:
                        a = op.access
                        acc = ('r' if a & CS_AC_READ else '') + ('w' if a & CS_AC_WRITE else '')
                    F.write('%X\t%X\t%X\t%s\t%d\t%s\t%s\n' % (d, fa, ins.address, acc or '?', op.size,
                                                             ins.reg_name(m.base), txt))
    # a row whose code runs on into the next row (no ret / jmp / int3 at its end): kind `fall`
    if last is not None and last.mnemonic not in ('ret', 'jmp', 'retf') \
       and not (last.mnemonic == 'call' and last.op_str == '0x6e7819'):   # _CxxThrowException never returns
        R.write('%X\t%X\t%X\tfall\t(falls through into the next row)\n' % (fa + size, fa, last.address))
F.close(); R.close()
# pointers into .text stored in the data sections
_, tlo, tvs, _, trs = x.section('.text'); thi = tlo + min(tvs, trs)
D = open(os.path.join(out, 'data-refs.tsv'), 'w'); D.write('target\tat\tsection\n'); nd = 0
for name, va, vs, ro, rs in x.sections:
    if name not in ('.rdata', '.data'): continue
    for k in range(0, rs - 3, 4):
        v = struct.unpack_from('<I', x.data, ro + k)[0]
        if tlo <= v < thi:
            D.write('%X\t%X\t%s\n' % (v, va + k, name)); nd += 1
for line in open(os.path.join(DOCS, 'not-functions.tsv'), encoding='utf-8', errors='replace'):
    p = line.split('\t')
    if not p[0].startswith('0x') or 'jump table' not in line and 'switch' not in line: continue
    a = int(p[0], 16)
    for k in range(a, a + int(p[1]) - 3):
        v = x.u32(k)
        if v is not None and tlo <= v < thi and (k - a) % 4 == 0:
            D.write('%X\t%X\t.text-table\n' % (v, k)); nd += 1
D.close()
print('instructions', n, '; data pointers into .text', nd, '; written to', out)
