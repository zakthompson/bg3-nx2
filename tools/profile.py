#!/usr/bin/env python3
"""Turns the profile.txt of a run with BG3_PROFILE into names: where the processor's time goes.

  tools/profile.py <profile.txt> [--host <the program it ran in>] [--thread GameThread] [--top 40] [--callers-of ...]

The names come from the game's own files on this computer, so don't commit the output."""
import argparse, bisect, collections, os, re, struct, subprocess, sys

FAST = os.environ.get("BG3NX_FAST", os.path.expanduser("~/.local/share/bg3-nx2"))
IMAGES = [(0x140000000, "bg3"), (0x150000000, "libOsiris.so"), (0x158000000, "libBink2x64.so")]


def symbols(path):
    """(address, name) of the functions in an ELF file."""
    d = open(path, "rb").read()
    shoff, = struct.unpack_from("<Q", d, 40)
    size, n = struct.unpack_from("<HH", d, 58)
    s = [struct.unpack_from("<IIQQQQIIQQ", d, shoff + i * size) for i in range(n)]
    out = {}
    for h in s:
        if h[1] not in (2, 11):  # SYMTAB, DYNSYM
            continue
        names = s[h[6]][4]
        for at in range(h[4], h[4] + h[5], 24):
            name, info, _, section, value, _ = struct.unpack_from("<IBBHQQ", d, at)
            if section and info & 15 == 2:
                end = d.index(b"\0", names + name)
                out[value] = d[names + name:end].decode(errors="replace")
    return out


def nxi_functions(path):
    with open(path, "rb") as f:
        fns, = struct.unpack_from("<I", f.read(64), 20)  # nxi.rs: Header
        table = f.read(fns * 16)
    return sorted((off, va) for va, off, _ in struct.iter_unpack("<QII", table))


def host_functions(path):
    if not path or not os.path.exists(path):
        return []
    nm = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm" if path.endswith(".elf") else "nm"
    base = 0 if path.endswith(".elf") else 0x100000000
    out = []
    for line in subprocess.run([nm, path], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"([0-9a-f]+) [tTwW] (\S+)", line)
        if m:
            out.append((int(m[1], 16) - base, m[2]))
    return sorted(out)


def demangle(names):
    r = subprocess.run(["c++filt", "-n"], input="\n".join(names), capture_output=True, text=True).stdout.splitlines()
    return dict(zip(names, r))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("file")
    a.add_argument("--host", default=f"{FAST}/build/switch2/bg3-nx2.elf")
    a.add_argument("--nxi", default=f"{FAST}/aot/bg3.nxi")
    a.add_argument("--thread")
    a.add_argument("--top", type=int, default=40)
    a = a.parse_args()
    kinds, names, rows = [], {}, []
    for line in open(a.file):
        w = line.split()
        if w[0] == "kind":
            kinds.append((int(w[2]), float(w[4]), int(w[6]), line.split(": ", 1)[1].strip()))
        elif w[0] == "name":
            names[int(w[1])] = " ".join(w[2:])
        elif w[0] in "ghx":
            rows.append((w[0], names.get(int(w[1]), "?"), int(w[2], 16), [int(x) for x in w[3:6]]))
    fns, host, sym = nxi_functions(a.nxi), host_functions(a.host), {}
    for base, name in IMAGES:
        path = f"{FAST}/game-bin/{name}"
        if os.path.exists(path):
            sym.update({base + v: n for v, n in symbols(path).items()})
    offs, hoffs = [f[0] for f in fns], [h[0] for h in host]
    by_fn, by_thread, by_code = (collections.defaultdict(lambda: [0] * 3) for _ in range(3))
    for which, thread, at, n in rows:
        if which == "g":
            i = bisect.bisect_right(offs, at + 15) - 1
            key = f"{fns[i][1]:x} " + sym.get(fns[i][1], "") if i >= 0 else "stubs of the engine"
        elif which == "h":
            i = bisect.bisect_right(hoffs, at + 15) - 1
            key = "[port] " + (host[i][1] if i >= 0 else hex(at))
        else:
            key = "[system]"
        for k in range(3):
            by_thread[thread][k] += n[k]
            by_code[{"g": "game", "h": "port and driver", "x": "system"}[which]][k] += n[k]
            if not a.thread or thread.startswith(a.thread):
                by_fn[key][k] += n[k]
    for k, (frames, ms, samples, text) in enumerate(kinds):
        if not frames or not samples:
            continue
        print(f"\n== {text}: {frames} frames of {ms / frames:.1f} ms, {samples / frames:.0f} samples each")
        for title, table in (("threads", by_thread), ("code", by_code)):
            total = sum(v[k] for v in table.values()) or 1
            print(f"  {title}: " + ", ".join(f"{t} {100 * v[k] / total:.0f}%" for t, v in sorted(table.items(), key=lambda x: -x[1][k])[:10] if v[k]))
        best = sorted(by_fn.items(), key=lambda x: -x[1][k])[:a.top]
        total = sum(v[k] for v in by_fn.values()) or 1
        plain = demangle([key.split(" ", 1)[-1] for key, _ in best])
        for key, v in best:
            if v[k]:
                head, _, name = key.partition(" ")
                print(f"  {100 * v[k] / total:5.1f}%  {head:12} {plain.get(name, name)[:150]}")


if __name__ == "__main__":
    main()
