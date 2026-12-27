#!/usr/bin/env python3
"""What platform/mac/watch.c found: which parts of the update change what the drawing of the frame before uses.

  tools/watch.py <folder with watch-<n>.txt> [--names <log with "[systems] name" lines>] [--who <part of a name>] [--jobs] [--late] [--early] [--from <n>]

Lists the parts of the update in the order in which they begin, each with the jobs of the drawing that use the same 8 bytes. Uses where
both sides do it in one atomic step are left out, as those are how threads are meant to share something.
--who: every pair of places of these. --jobs: the other way round, for each job of the drawing. --late: only what the drawing used after all
jobs that read the level were done, which is what BG3_OVERLAP=2 lets run at the same time; without the threads that never wait for each
other in the game either. --early: only what the update did before the system at which it waits with BG3_OVERLAP=1; what is left there without
the allocator's own notes (--plain leaves those out) has to be held back."""
import argparse, collections, glob, os, re, sys

a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
a.add_argument('folder'); a.add_argument('--names'); a.add_argument('--who'); a.add_argument('--jobs', action='store_true'); a.add_argument('--late', action='store_true'); a.add_argument('--early', action='store_true'); a.add_argument('--plain', action='store_true'); a.add_argument('--from', dest='first', type=int, default=0)
a = a.parse_args()
names = {}
if a.names:
    for l in open(a.names, errors='replace'):
        m = re.search(r'\[systems\] name (\w+) (\S+)', l)
        if m: names[m[1]] = m[2]
ALLOCATOR = {'host', *'1477bcc00 1477b46d0 1477b4660 14218f1e0 14218f0c0 14218f370 142283570 14239fb20 1424e5290 142bf7ae0 1426dc9a0 1424525d0 1424544d0 142194350'.split()}
def named(who):
    if who.startswith('early-'): return 'early ' + named(who[6:])
    kind, _, at = who.partition(':')
    return names.get(at, who) if kind == 'system' else 'server ' + names.get(at, at) if kind == 'server' else who
KIND = {'1': 'writes what was read and written', '2': 'reads what was written', '3': 'writes what was written', '4': 'writes what was only read'}
order, seen, pairs = collections.defaultdict(list), collections.defaultdict(set), []
files = sorted(glob.glob(os.path.join(a.folder, 'watch-*.txt')), key=lambda f: int(re.findall(r'\d+', os.path.basename(f))[0]))[a.first:]
for n, f in enumerate(files):
    bits = {}
    for l in open(f, errors='replace'):
        p = l.rstrip('\n').split('\t')
        if p[0] == 'who':
            bits.setdefault(min(int(p[1]), 63), []).append(named(p[3]))
            if int(p[2]) and p[3].removeprefix('early-').startswith('system'): order[named(p[3])].append(int(p[2]))
        elif p[0] == 'use':
            by, first = p[5].split(' '), p[6].split(' ')
            if by[2] == 'atomic' and first[2] == 'atomic': continue
            if a.early and not by[0].startswith('early-'): continue
            if a.plain and ALLOCATOR & {by[1].split('+')[0], first[1].split('+')[0]}: continue
            if a.late and (not int(p[1]) & 8 or by[0].removeprefix('early-').startswith(('thread', 'server', 'drawing'))): continue
            mask = int(p[4], 16)
            who = {b for i, w in bits.items() if mask >> i & 1 for b in (w if i < 63 else ['others'])} if not a.late else {named(first[0])}
            pairs.append((n, named(by[0]), KIND[str(int(p[1]) & 7)], int(p[2]), p[3], who, by, first))
def when(who): return sorted(order[who])[len(order[who]) // 2] if order[who] else 100000
if a.who:
    for n, by, kind, times, at, who, b, f in sorted(pairs, key=lambda p: (p[1], p[0])):
        if a.who in by or any(a.who in w for w in who): print(f'{n} {by} {kind} {times}x {at}\n    {" ".join(b[1:])}\n    {" ".join(f)}   {", ".join(sorted(who))}')
    sys.exit()
sums = collections.defaultdict(lambda: [set(), 0, collections.Counter(), collections.Counter()])
for n, by, kind, times, at, who, b, f in pairs:
    for key, others in ([(by, who)] if not a.jobs else [(w, [by]) for w in who]):
        s = sums[key]
        s[0].add(n); s[1] += times; s[2][kind] += 1
        for w in others: s[3][w] += times
print(f'{len(files)} watched frames, {len(pairs)} pairs of places')
for key, s in sorted(sums.items(), key=lambda k: (when(k[0]), -k[1][1])):
    print(f'{when(key) if when(key) < 100000 else "-":>4} {key}: in {len(s[0])} frames, {s[1]} uses, {dict(s[2])}: ' + ', '.join(f'{w} {c}' for w, c in s[3].most_common(8)))
clean = [w for w in order if w not in sums]
print(f'{len(clean)} systems of {len(order)} without any')
