"""gsfuncs.py: dumps the script function table of game.exe (g_0x78BCA0: records of 16 bytes {name*, id, signature*, params*},
ended by a record without a valid name). Output = docs/game-exe/data/script-function-table.tsv (index, id, name, signature,
params). The id is the case number of the script interpreter's switches (gs-functions.md).

    GAME_EXE=/path/to/game.exe python3 gsfuncs.py > ../data/script-function-table.tsv"""
import struct
from exe import Exe, exe_path

x = Exe(exe_path())
print('index\tid\tname\tsignature\tparams')
i = 0
while True:
    name, fid, sig, params = struct.unpack('<IIII', x.read(0x78BCA0 + 16 * i, 16))
    s = x.cstr(name) if name else None
    if not s or not all(32 <= ord(c) < 127 for c in s): break
    print('%d\t0x%x\t%s\t%s\t%s' % (i, fid, s, x.cstr(sig) if sig else '', x.cstr(params) if params else ''))
    i += 1
