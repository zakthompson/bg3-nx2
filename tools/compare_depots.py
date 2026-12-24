#!/usr/bin/env python3
"""Which files of BG3's Linux data depot are not already in the Mac install?

usage: compare_depots.py <linux manifest .txt from DepotDownloader> <mac .manifest from Steam's depotcache>
                         [--filelist OUT]   write a DepotDownloader -filelist of the files to fetch
Files are matched by content hash (SHA-1) and size, so names may differ, and no game data is read.
"""
import argparse, io, re, struct, zipfile

def varint(b, p):
    r = s = 0
    while True:
        c = b[p]; p += 1; r |= (c & 127) << s; s += 7
        if c < 128: return r, p

def fields(b):
    p = 0
    while p < len(b):
        k, p = varint(b, p)
        if k & 7 == 0: v, p = varint(b, p)
        elif k & 7 == 2: n, p = varint(b, p); v = b[p:p + n]; p += n
        elif k & 7 == 1: v = b[p:p + 8]; p += 8
        elif k & 7 == 5: v = b[p:p + 4]; p += 4
        else: raise SystemExit(f"unexpected wire type {k & 7}")
        yield k >> 3, v

def mac(path):
    d = open(path, "rb").read()
    if d[:2] == b"PK":
        z = zipfile.ZipFile(io.BytesIO(d)); d = z.read(z.namelist()[0])
    magic, n = struct.unpack_from("<II", d)
    if magic != 0x71F617D0: raise SystemExit(f"{path}: unknown manifest magic {magic:#x}")
    out = {}
    for num, v in fields(d[8:8 + n]):
        if num == 1:
            f = dict((a, b) for a, b in fields(v) if a in (1, 2, 5))
            if f.get(5): out[(bytes(f[5]).hex(), f.get(2, 0))] = f.get(1, b"").decode("utf8", "replace").strip("\0\n")
    return out

def linux(path):
    out = []
    for line in open(path):
        m = re.match(r"\s*(\d+)\s+(\d+)\s+([0-9a-fA-F]{40})\s+([0-9a-fA-F]+)\s+(.+?)\s*$", line)
        if m: out.append((m[5], int(m[1]), m[3].lower()))
    if not out: raise SystemExit(f"{path}: no files parsed")
    return out

def main():
    a = argparse.ArgumentParser(); a.add_argument("linux"); a.add_argument("mac"); a.add_argument("--filelist")
    a = a.parse_args(); m = mac(a.mac); l = linux(a.linux)
    miss = [f for f in l if f[1] and (f[2], f[1]) not in m]
    tot = sum(f[1] for f in l); need = sum(f[1] for f in miss)
    print(f"linux: {len(l)} files, {tot/1e9:.2f} GB; mac manifest: {len(m)} files")
    print(f"already in the Mac install: {(tot-need)/1e9:.2f} GB; to fetch: {len(miss)} files, {need/1e9:.3f} GB")
    for n, s, _ in sorted(miss, key=lambda f: -f[1]): print(f"  {s/1e6:10.2f} MB  {n}")
    if a.filelist: open(a.filelist, "w").write("".join(f[0] + "\n" for f in miss))
if __name__ == "__main__": main()
