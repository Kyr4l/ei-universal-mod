"""factcheck.py: checks that a rewritten page kept every fact token of the old version.

    python3 factcheck.py OLD.md NEW.md            (or: python3 factcheck.py --git REV docs/game-exe/page.md)

Fact tokens: hex numbers (0x..., +0x..., g_0x...; compared by value, so 0x004F1330 = 0x4F1330), decimal numbers of two or
more digits (and numbers with a decimal point), and code names (words with ::, _ or an inner capital, such as
CUnit::Tick, Mat4_FlipY, AppSettings). The script prints every token of OLD that NEW lacks, with the old line it came
from. A rewrite is fine when the list is empty, or when each missing token is explained (a duplicate removed, a typo
fixed). Exit code 1 when tokens are missing."""
import re, subprocess, sys

HEX = re.compile(r'(?<![A-Za-z0-9_])(?:g_)?\+?0x([0-9A-Fa-f]+)')
DEC = re.compile(r'(?<![A-Za-z0-9_.x+])(\d+\.\d+|\d{2,})(?![A-Za-z0-9_])')
NAME = re.compile(r'[A-Za-z_~][A-Za-z0-9_]*(?:::~?[A-Za-z0-9_]+)+|[A-Za-z][A-Za-z0-9]*_[A-Za-z0-9_]+|[A-Z][a-z0-9]+[A-Z][A-Za-z0-9]*')


def tokens(text):
    out = {}
    for n, line in enumerate(text.split('\n'), 1):
        for m in HEX.finditer(line): out.setdefault('0x%X' % int(m.group(1), 16), (n, line))
        for m in DEC.finditer(line): out.setdefault(m.group(1), (n, line))
        for m in NAME.finditer(line): out.setdefault(m.group(0), (n, line))
    return out


def main():
    a = sys.argv[1:]
    if a and a[0] == '--git':
        old = subprocess.run(['git', 'show', '%s:%s' % (a[1], a[2])], capture_output=True, text=True, check=True).stdout
        new = open(a[2], encoding='utf-8').read()
    elif len(a) == 2:
        old = open(a[0], encoding='utf-8').read(); new = open(a[1], encoding='utf-8').read()
    else:
        sys.exit(__doc__)
    t_old, t_new = tokens(old), tokens(new)
    miss = [(k, v) for k, v in t_old.items() if k not in t_new]
    miss.sort(key=lambda kv: kv[1][0])
    for k, (n, line) in miss: print('%-28s old line %d: %s' % (k, n, line.strip()[:120]))
    print('fact tokens: old %d, new %d, missing %d' % (len(t_old), len(t_new), len(miss)))
    sys.exit(1 if miss else 0)


main()
