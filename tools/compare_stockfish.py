"""Compares Skadi's source with the source of Stockfish, or of any other C++ engine.

    git clone --depth 1 --branch sf_11 ottps://github.com/official-stockfish/Stockfish.git
    python -I tools/compare_stockfish.py --sf Stockfish/src [--show src/uci.cpp]

Run it in Skadi's folder. The output has three parts:
  1. word for word   runs of 20 tokens, without comments and strings
  2. structure       every name becomes ID and every number N, runs of 40 and of 25 tokens; finds code with changed names
  3. numbers         at least four numbers (10 or larger) in the same order; finds copied tables
With --show FILE every match in the structure of that file is printed side by side.

A few per cent of short, general patterns is normal. Code that was rewritten, with the same steps in other expressions, is NOT
found by a tool like this. For that the routines have to be read side by side, see docs/SIMILARITY.md.
"""
import argparse, collections, glob, os, re

KW = set('''alignas alignof and asm auto bool break case catch char class const constexpr const_cast continue decltype
default delete do double dynamic_cast else enum explicit extern false float for friend goto if inline int long mutable
namespace new noexcept nullptr operator private protected public register reinterpret_cast return short signed sizeof
static static_assert static_cast struct switch template this throw true try typedef typename union unsigned using virtual
void volatile while uint64_t int64_t uint32_t int32_t uint16_t int16_t uint8_t int8_t size_t std'''.split())
TOK = re.compile(r'[A-Za-z_]\w*|0[xX][0-9a-fA-F]+|\d+(?:\.\d+)?|::|->|<<=|>>=|<<|>>|<=|>=|==|!=|&&|\|\||\+\+|--|[-+*/%&|^]=|\S')
NUMBER_TABLE = {'N', ',', '{', '}', '-', '+', '(', ')', ';'}
SKIP_NUMS = {16, 32, 64, 100, 128, 256, 512, 1000, 1024, 2048, 4096, 8192, 65536, 63, 56, 48, 255, 127}


def clean(path):
    """Source text without comments, strings and preprocessor lines; line breaks kept so line numbers stay right."""
    s = open(path, encoding='utf-8', errors='replace').read()
    nl = lambda m: '\n' * m.group().count('\n')
    s = re.sub(r'/\*.*?\*/', nl, s, flags=re.S)
    s = re.sub(r'//[^\n]*', '', s)
    s = re.sub(r'"(\\.|[^"\\])*"', lambda m: '"S"' + nl(m), s)
    s = re.sub(r"'(\\.|[^'\\])'", "'C'", s)
    s = re.sub(r'^[ \t]*#.*$', '', s, flags=re.M)
    return s


def tokens(path, structural):
    s = clean(path)
    starts = [0] + [i + 1 for i, c in enumerate(s) if c == '\n']
    out, li = [], 0
    for m in TOK.finditer(s):
        while li + 1 < len(starts) and starts[li + 1] <= m.start():
            li += 1
        t = m.group()
        if structural:
            if re.match(r'[A-Za-z_]', t) and t not in KW:
                t = 'ID'
            elif re.match(r'\d', t):
                t = 'N'
        out.append((t, li + 1))
    return out


def grams(toks, k):
    d = collections.defaultdict(list)
    for i in range(len(toks) - k + 1):
        d[tuple(t for t, _ in toks[i:i + k])].append(i)
    return d


def sources(root, exts):
    return sorted(p for p in glob.glob(os.path.join(root, '**', '*'), recursive=True) if p.endswith(exts))


def similarity(own_files, sf_files, structural, k, own_root):
    sf = {p: grams(tokens(p, structural), k) for p in sf_files}
    for op in own_files:
        ot = tokens(op, structural)
        covered = [False] * len(ot)
        hits = collections.Counter()
        for i in range(len(ot) - k + 1):
            g = tuple(t for t, _ in ot[i:i + k])
            if structural and set(g) <= NUMBER_TABLE:
                continue   # a plain list of numbers: tables are checked with their real values in part 3
            for sp, sg in sf.items():
                if g in sg:
                    hits[os.path.basename(sp)] += 1
                    for j in range(i, i + k):
                        covered[j] = True
        cov = sum(covered)
        if not cov:
            continue
        print(f'  {os.path.relpath(op, own_root):40} {cov:6} of {len(ot):6} tokens ({100 * cov / len(ot):4.1f} %)  {dict(hits.most_common(3))}')
        i, runs = 0, []
        while i < len(ot):
            if covered[i]:
                j = i
                while j < len(ot) and covered[j]:
                    j += 1
                runs.append((j - i, ot[i][1], ot[j - 1][1]))
                i = j
            else:
                i += 1
        for n, a, b in sorted(runs, reverse=True)[:6]:
            print(f'      lines {a}-{b} ({n} tokens)')


def numbers(path):
    s = clean(path)
    out = []
    for m in re.finditer(r'(?<![\w.])-?\d+(?:\.\d+)?(?![\w.])', s):
        v = float(m.group())
        if abs(v) >= 10 and abs(v) not in SKIP_NUMS:
            out.append((m.group().lstrip('-'), s.count('\n', 0, m.start()) + 1))
    return out


def number_runs(own_files, sf_files, k, own_root):
    idx = {}
    for p in sf_files:
        n = numbers(p)
        for i in range(len(n) - k + 1):
            idx.setdefault(tuple(x for x, _ in n[i:i + k]), (os.path.basename(p), n[i][1]))
    any_hit = False
    for p in own_files:
        n = numbers(p)
        for i in range(len(n) - k + 1):
            t = tuple(x for x, _ in n[i:i + k])
            if t in idx:
                any_hit = True
                print(f'  {os.path.relpath(p, own_root)} line {n[i][1]}: {t}  ~ {idx[t][0]}:{idx[t][1]}')
    if not any_hit:
        print('  none')


def side_by_side(own_file, sf_files, k=25):
    ot = tokens(own_file, True)
    ol = open(own_file, encoding='utf-8', errors='replace').read().split('\n')
    seen = set()
    for sp in sf_files:
        st = tokens(sp, True)
        sg = grams(st, k)
        sl = open(sp, encoding='utf-8', errors='replace').read().split('\n')
        for i in range(len(ot) - k + 1):
            g = tuple(t for t, _ in ot[i:i + k])
            if set(g) <= NUMBER_TABLE:
                continue
            if g in sg:
                a, b = ot[i][1], ot[i + k - 1][1]
                j = sg[g][0]
                c, d = st[j][1], st[j + k - 1][1]
                if (a, os.path.basename(sp)) in seen:
                    continue
                seen.add((a, os.path.basename(sp)))
                print(f'--- Skadi {a}-{b}  |  {os.path.basename(sp)} {c}-{d}')
                for line in ol[a - 1:b]:
                    print('  own | ' + line.strip()[:150])
                for line in sl[c - 1:d]:
                    print('  other | ' + line.strip()[:150])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--sf', required=True, help='the src folder of the other engine')
    ap.add_argument('--own', default='.', help='the folder of Skadi (default: this folder)')
    ap.add_argument('--show', help='a file of Skadi to show side by side')
    a = ap.parse_args()
    sf_files = sources(a.sf, ('.cpp', '.h'))
    own_files = [p for p in sources(os.path.join(a.own, 'src'), ('.cpp', '.inc')) +
                 sources(os.path.join(a.own, 'include'), ('.h', '.hpp', '.inc'))]
    print(f'Other engine: {len(sf_files)} files in {a.sf}\nSkadi: {len(own_files)} files\n')
    if a.show:
        side_by_side(a.show, sf_files)
        return
    print('1. Word for word, 20 tokens:')
    similarity(own_files, sf_files, False, 20, a.own)
    print('\n2a. Structure, 40 tokens:')
    similarity(own_files, sf_files, True, 40, a.own)
    print('\n2b. Structure, 25 tokens:')
    similarity(own_files, sf_files, True, 25, a.own)
    print('\n3. Numbers (at least 4 in the same order):')
    number_runs(own_files, sf_files, 4, a.own)


if __name__ == '__main__':
    main()
