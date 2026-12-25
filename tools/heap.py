#!/usr/bin/env python3
"""Looks into a snapshot of the game's memory (Mac harness, BG3_PIECES=1 BG3_SNAPSHOT=<file>, then kill -USR2).
  heap.py pages <file>              how much is zero, one repeated pattern, or a copy of another page
  heap.py blocks <file>             the allocator's account: by size, by thread, the largest blocks
  heap.py touched <file> <touch-n.bin>   the same by whether it was used (platform/mac/touch.h, from the same run)
A snapshot holds the game's data: never commit one, or anything copied out of it."""
import collections, mmap, multiprocessing, os, struct, sys
import numpy as np

PIECE, MIB, UNIT = 2 << 20, 1 << 20, 16384
SEGMENT, SLICE = 32 << 20, 65536  # mimalloc 2
COOKIE = 0x454b450228ec8935  # ^ the segment's address ^ a random number, the same in all of one run

class Snapshot:
    """platform/os/pieces.c, pieces_snapshot: the image, then for each piece its address, which pages were announced, its content"""
    def __init__(self, path):
        self.m = mmap.mmap(os.open(path, os.O_RDONLY), 0, access=mmap.ACCESS_READ)
        self.image, self.image_size = struct.unpack_from('<QQ', self.m, 0)
        first, step = 16 + self.image_size, 72 + PIECE
        self.at = {struct.unpack_from('<Q', self.m, p)[0]: p + 72 for p in range(first, len(self.m) - step + 1, step)}
        self.used = {a: np.frombuffer(self.m, 'u8', 8, p - 64) for a, p in self.at.items()}
    def read(self, at, n):
        out = b''
        while n:
            base = at & ~(PIECE - 1)
            if base not in self.at: return None
            k = min(n, base + PIECE - at)
            p = self.at[base] + at - base
            out += self.m[p:p + k]
            at, n = at + k, n - k
        return out

Page = collections.namedtuple('Page', 'segment slice slices size used capacity reserved start thread')
def allocator_pages(s):
    """Every page of the allocator; size 0 or 1 is a free span."""
    heads = [(a, np.frombuffer(s.read(a, 0x108), 'u8')) for a in sorted(s.at) if a % SEGMENT == 0]
    keys = collections.Counter(int(h[27]) ^ a for a, h in heads)
    if not keys: return
    key = keys.most_common(1)[0][0]
    for a, h in heads:
        if int(h[27]) ^ a != key: continue
        n = int(h[31])
        t = np.frombuffer(s.read(a + 0x108, 96 * (n + 1)), 'u1').reshape(-1, 96)
        i = 1
        while i < n:
            r = t[i].tobytes()
            count, = struct.unpack_from('<I', r, 0)
            if not count:
                i += 1
                continue
            capacity, reserved = struct.unpack_from('<HH', r, 0xa)
            used, = struct.unpack_from('<H', r, 0x20)
            size, start = struct.unpack_from('<QQ', r, 0x28)
            yield Page(a, i, count, size, used, capacity, reserved, start, int(h[32]))
            i += count

def look(args):
    path, addresses = args
    s, out = Snapshot(path), []
    for a in addresses:
        d = np.frombuffer(s.m, 'u8', PIECE // 8, s.at[a]).reshape(512, 512)
        there = np.unpackbits(s.used[a].view('u1'), bitorder='little').astype(bool)
        zero = ~d.any(1)
        same = (d == np.tile(d[:, :2], 256)).all(1) & ~zero
        out.append((int(there.sum()), int((zero & there).sum()), int((same & there).sum()),
                    [hash(d[i].tobytes()) for i in np.flatnonzero(there & ~zero & ~same)]))
    return out
def pages(path):
    a = sorted(Snapshot(path).at)
    with multiprocessing.get_context('fork').Pool(6) as pool:  # forked, so that hashes agree
        r = sum(pool.map(look, [(path, a[i::24]) for i in range(24)]), [])
    there, zero, same = (sum(x[i] for x in r) for i in range(3))
    copies = sum(n - 1 for n in collections.Counter(h for x in r for h in x[3]).values())
    print(f'{len(a) * 2} MiB in pieces, {there // 256} announced: zero {zero // 256}, one repeated 16-byte pattern {same // 256}, '
          f'copies of another page {copies // 256}, others {(there - zero - same - copies) // 256}')

def size_class(size):
    for limit in (64, 256, 1024, 8192, 65536, MIB, 16 * MIB):
        if size <= limit: return f'<= {limit}'
    return 'larger'
def table(rows, names):
    print(f'{"block size":>14}' + ''.join(f'{n:>12}' for n in names))
    for k, v in rows.items(): print(f'{k:>14}' + ''.join(f'{x / MIB:12.0f}' for x in v))
    print(f'{"all":>14}' + ''.join(f'{sum(v[i] for v in rows.values()) / MIB:12.0f}' for i in range(len(names))))
def blocks(path):
    s = Snapshot(path)
    rows, threads, free, big = collections.OrderedDict(), collections.Counter(), 0, []
    for p in sorted(allocator_pages(s), key=lambda p: p.size):
        held = p.slices * SLICE
        if p.size <= 1 or not p.used:
            free += held
            continue
        r = rows.setdefault(size_class(p.size), [0, 0])
        r[0] += held
        r[1] += p.used * p.size
        threads[p.thread] += held
        if p.size >= 16 * MIB: big.append(p)
    print('MiB')
    table(rows, ['held', 'in use'])
    print(f'free spans: {free // MIB} MiB, not all of it backed\nby thread:', ', '.join(f'{t:x}: {n // MIB}' for t, n in threads.most_common(8)))
    for p in big: print(f'{p.size / MIB:.1f} MiB at {p.start:x}, thread {p.thread:x}')
def touched(path, marks):
    s = Snapshot(path)
    t = np.fromfile(marks, 'u1')
    first = min(s.at)  # the allocator begins with the lowest address
    rows = collections.OrderedDict()
    for p in sorted(allocator_pages(s), key=lambda p: p.size):
        a, n = (p.segment + p.slice * SLICE - first) // UNIT, p.slices * SLICE // UNIT
        w = t[a:a + n]
        kind = 'free' if p.size <= 1 or not p.used else size_class(p.size)
        r = rows.setdefault(kind, [0, 0, 0])
        now = [int((w >= 2).sum()) * UNIT, int((w == 1).sum()) * UNIT, 0]
        whole = w[:len(w) // 4 * 4].reshape(-1, 4)
        now[2] = int((whole == 1).all(1).sum()) * 4 * UNIT
        for i in range(3): r[i] += now[i]
        if p.size >= 16 * MIB: print(f'{p.size / MIB:.1f} MiB at {p.start:x}: {now[0] / MIB:.0f} MiB used, {now[1] / MIB:.0f} not')
    table(rows, ['used', 'not used', '64K units'])

if __name__ == '__main__':
    how = {'pages': pages, 'blocks': blocks, 'touched': touched}
    if len(sys.argv) < 3 or sys.argv[1] not in how: sys.exit(__doc__)
    how[sys.argv[1]](*sys.argv[2:])
