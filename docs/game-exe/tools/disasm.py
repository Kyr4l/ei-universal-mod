"""disasm.py: disassembles game.exe code with the documented names.

  disasm.py <addr | function name>          the whole function (its size from functions.tsv)
  disasm.py <addr> <byte count (hex)>       any range, e.g. "disasm.py 4F1330 40"

Call and jump targets get their function names. Needs GAME_EXE (or --exe PATH) and capstone.
(The file is not called dis.py on purpose: that name hides Python's own `dis` module, which capstone imports.)"""
import sys
from exe import Exe, Names, exe_path
from capstone import Cs, CS_ARCH_X86, CS_MODE_32

x = Exe(exe_path())
N = Names(with_funclets=True)
if len(sys.argv) < 2: sys.exit(__doc__)
a = N.resolve(sys.argv[1])
if len(sys.argv) > 2: n = int(sys.argv[2], 16)
elif a in N.rows: n = N.rows[a][1]; print('; %s (%d bytes)' % (N.rows[a][0], n))
else: sys.exit('not a function start; give a byte count')
md = Cs(CS_ARCH_X86, CS_MODE_32)
for ins in md.disasm(x.read(a, n), a):
    s = ins.op_str
    if ins.mnemonic in ('call', 'jmp') or ins.mnemonic.startswith('j'):
        try:
            t = int(s, 16)
            if not (a <= t < a + n): s += '    ; ' + N.name(t)
        except ValueError:
            pass
    print('%08X  %-16s %s %s' % (ins.address, ins.bytes.hex(), ins.mnemonic, s))
