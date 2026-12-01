"""exe.py: shared helpers for the game.exe tools (loading the exe, address <-> file offset, function names).

The exe is not in the repository. Point the tools at your copy with the GAME_EXE environment variable, or pass --exe PATH.
The documentation is for the Russian build only: md5 6b6db6a470eed909b5e26018653cc07e, 3,825,725 bytes.
The tools need Python 3 and, for disassembly, capstone (pip install capstone)."""
import bisect, hashlib, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
DOCS = os.path.dirname(HERE)                      # docs/game-exe
MD5 = '6b6db6a470eed909b5e26018653cc07e'


def exe_path(argv=None):
    """The exe path from --exe PATH (removed from argv) or from GAME_EXE."""
    argv = sys.argv if argv is None else argv
    if '--exe' in argv:
        i = argv.index('--exe'); p = argv[i + 1]; del argv[i:i + 2]; return p
    p = os.environ.get('GAME_EXE')
    if not p:
        sys.exit('set GAME_EXE to the Russian game.exe (md5 %s) or pass --exe PATH' % MD5)
    return p


class Exe:
    def __init__(self, path, check=True):
        self.data = open(path, 'rb').read()
        if check and hashlib.md5(self.data).hexdigest() != MD5:
            print('warning: %s is not the documented build (md5 %s)' % (path, MD5), file=sys.stderr)
        d = self.data
        pe = struct.unpack_from('<I', d, 0x3C)[0]
        nsec = struct.unpack_from('<H', d, pe + 6)[0]
        opt = struct.unpack_from('<H', d, pe + 20)[0]
        self.base = struct.unpack_from('<I', d, pe + 24 + 28)[0]
        self.sections = []                        # (name, va, virtual size, raw offset, raw size)
        for i in range(nsec):
            o = pe + 24 + opt + 40 * i
            name = d[o:o + 8].rstrip(b'\0').decode('latin1')
            vs, va, rs, ro = struct.unpack_from('<IIII', d, o + 8)
            self.sections.append((name, self.base + va, vs, ro, rs))
        self.lo = min(s[1] for s in self.sections)
        self.hi = max(s[1] + max(s[2], s[4]) for s in self.sections)

    def section(self, name):
        return [s for s in self.sections if s[0] == name][0]

    def section_of(self, va):
        for s in self.sections:
            if s[1] <= va < s[1] + max(s[2], s[4]): return s[0]
        return None

    def off(self, va):
        """File offset of a virtual address, or None (outside the file or in uninitialised data)."""
        for name, v, vs, ro, rs in self.sections:
            if v <= va < v + max(vs, rs) and va - v < rs: return ro + va - v
        return None

    def read(self, va, n):
        o = self.off(va)
        return self.data[o:o + n] if o is not None else None

    def u32(self, va):
        b = self.read(va, 4)
        return struct.unpack('<I', b)[0] if b and len(b) == 4 else None

    def cstr(self, va):
        o = self.off(va)
        if o is None: return None
        e = self.data.find(b'\0', o)
        return self.data[o:e].decode('cp1251', 'replace')


class Names:
    """Function rows of functions.tsv (and optionally the exception funclets), for 'which function holds this address'."""
    def __init__(self, with_funclets=False):
        self.rows = {}                            # start -> (name, size)
        for line in open(os.path.join(DOCS, 'functions.tsv'), encoding='utf-8', errors='replace'):
            p = line.split('\t')
            if p[0].startswith('0x'): self.rows[int(p[0], 16)] = (p[2], int(p[1]))
        if with_funclets:
            for line in open(os.path.join(DOCS, 'eh-funclets.tsv'), encoding='utf-8', errors='replace'):
                p = line.split('\t')
                if p[0].startswith('0x') and int(p[0], 16) not in self.rows:
                    self.rows[int(p[0], 16)] = ('%s funclet of %s' % (p[2], p[3]), int(p[1]))
        self.starts = sorted(self.rows)
        self.by_name = {}
        for a, (n, _) in self.rows.items(): self.by_name.setdefault(n, a)

    def containing(self, va):
        i = bisect.bisect_right(self.starts, va) - 1
        if i < 0: return None
        a = self.starts[i]; n, s = self.rows[a]
        return a if va < a + s else None

    def name(self, va):
        a = self.containing(va)
        if a is None: return '?'
        n = self.rows[a][0]
        return n if a == va else '%s+0x%X' % (n, va - a)

    def resolve(self, text):
        """An address (hex, with or without 0x) or an exact function name -> address."""
        if text in self.by_name: return self.by_name[text]
        return int(text, 16)
