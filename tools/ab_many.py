#!/usr/bin/env python3
"""What each of several savings brings by itself, from a run with BG3_AB=<name>/<name>[/…]:<seconds> (runtime/src/vk_ab.c).

  tools/ab_many.py <bg3.txt> [<seconds of standing before the walk>]

Each turn is followed by one with everything the other way round. The difference of the two is the sum of what each saving brings, with
its sign; least squares take it apart. The uncertainty comes from leaving out one pair after the other."""
import re, sys


def solve(a, b):
    n = len(b); m = [r[:] + [v] for r, v in zip(a, b)]
    for i in range(n):
        p = max(range(i, n), key=lambda r: abs(m[r][i])); m[i], m[p] = m[p], m[i]
        if abs(m[i][i]) < 1e-9: raise SystemExit("too few turns for so many names")
        for r in range(n):
            if r != i:
                f = m[r][i] / m[i][i]
                for c in range(i, n + 1): m[r][c] -= f * m[i][c]
    return [m[i][n] / m[i][i] for i in range(n)]


def read(text):
    names, turns = [], []
    for m in re.finditer(r'\[many\] (\d+) off ([0-9a-f]+): (\d+) frames, ([\d.]+) ms, (\d+) over 35 ms(?:, chip ([\d.]+) ms)?; ?\+(\S+)\+', text):
        names = m[7].split('+'); turns.append((int(m[2], 16), int(m[3]), float(m[4]), int(m[5]), float(m[6] or 0)))
    return names, turns


def effects(names, turns, value):
    k = len(names); rows = []
    for a, b in zip(turns[::2], turns[1::2]):
        if a[1] and b[1]: rows.append(([1 if a[0] >> i & 1 else -1 for i in range(k)], value(a) - value(b)))
    A = [[sum(r[0][i] * r[0][j] for r in rows) for j in range(k)] for i in range(k)]; B = [sum(r[0][i] * r[1] for r in rows) for i in range(k)]
    all_ = solve(A, B); out = []
    for x, d in rows: out.append(solve([[A[i][j] - x[i] * x[j] for j in range(k)] for i in range(k)], [B[i] - x[i] * d for i in range(k)]))
    n = len(rows)
    return n, [(e, ((n - 1) / n * sum((o[i] - e) ** 2 for o in out)) ** .5) for i, e in enumerate(all_)]


if __name__ == '__main__':
    names, turns = read(open(sys.argv[1], errors='replace').read())
    if not turns: raise SystemExit("no turns in this log")
    at, stand = 0, float(sys.argv[2]) * 1000 if len(sys.argv) > 2 else 0
    seconds = float((re.search(r'BG3_AB=\S+?:([\d.]+)', open(sys.argv[1], errors='replace').read()) or [0, 3])[1])
    cut = int(stand / (seconds * 1000)) // 2 * 2
    for title, part in (('standing', turns[2:cut]), ('walking', turns[cut + 2:-4])) if cut else (('all', turns[2:]),):
        n, ms = effects(names, part, lambda t: t[2] / t[1]); _, late = effects(names, part, lambda t: 100 * t[3] / t[1]); _, chip = effects(names, part, lambda t: t[4] / t[1])
        print(f'{title}: {n} pairs of turns; what each saves')
        for i, name in enumerate(names): print(f'  {name:9s} {ms[i][0]:+5.2f} ± {ms[i][1]:.2f} ms   frames over 35 ms {-late[i][0]:+5.1f} ± {late[i][1]:.1f} points   chip {chip[i][0]:+5.2f} ± {chip[i][1]:.2f} ms')
