#!/usr/bin/env python3
"""Turns the profile.txt of a run with BG3_PROFILE into names: where the processor's time goes.

  tools/profile.py <profile.txt> [--host <the program it ran in>] [--thread GameThread] [--top 40]

With stacks.bin beside it (BG3_PROFILE_STACKS=1):
  --all                 what each function takes together with all that it calls
  --callers-of 14297e400   the chains of callers that lead there
  --slow                what the slow frames in which the processor was the limit have more of than usual ones
  --outside             of a run with BG3_PROFILE_LONG: where threads were outside the game's code, and the game's functions that led there
                        (from the one in --tree-from down)
  --sides               with BG3_AB: what each function takes with all that it calls, in the turns that are on and off
What functions take with all that they call is a lower bound: a return address only counts if the call before it can have led to the
function inside it, and that loses some real ones as well, as where jobs have stacks of their own. Before 2026-12-27 left-over addresses
counted too, and such numbers came out too high.
The names come from the game's own files on this computer, so don't commit the output."""
import argparse, bisect, collections, os, re, struct, subprocess, sys
from capstone import Cs, CS_ARCH_X86, CS_MODE_64

DECODE = Cs(CS_ARCH_X86, CS_MODE_64)

FAST = os.environ.get("BG3NX_FAST", os.path.expanduser("~/.local/share/bg3-nx2"))
ROOTS = {0x1477064b0}  # where the game's threads begin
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


def called_before(code, at):
    """Whether the instruction that ends at this offset of the image is a call."""
    b = code[at - 7:at]
    return b[2] == 0xE8 or any(b[7 - k] == 0xFF and b[8 - k] & 0x38 == 0x10 for k in (2, 3, 4, 6, 7)) if len(b) == 7 else False


def stacks(a):
    fns = nxi_functions(a.nxi)
    offs, starts = [f[0] for f in fns], sorted(f[1] for f in fns)
    sym = {0x140000000 + v: n for v, n in symbols(f"{FAST}/game-bin/bg3").items()}
    raw = open(f"{FAST}/game-bin/bg3", "rb").read()
    phoff, = struct.unpack_from("<Q", raw, 32)
    size, n = struct.unpack_from("<HH", raw, 54)
    code = [struct.unpack_from("<IIQQQQQQ", raw, phoff + i * size) for i in range(n)]
    code = [(p[3], p[2], p[5]) for p in code if p[0] == 1 and p[1] & 1]  # address, place in the file, size
    known = {}

    def function(at):  # that a return address belongs to, or None
        if at not in known:
            known[at] = None
            for va, off, size in code:
                if va <= at < va + size and called_before(raw, off + at - va):
                    known[at] = starts[bisect.bisect_right(starts, 0x140000000 + at) - 1]
        return known[at]

    # Old return addresses that nothing has overwritten stay on the stack. A real one stands behind a call of the function inside it,
    # or of one that ends with a jump to that. Where a call goes through a pointer it can't be told, and counts as real.
    file_at = lambda at: next((off + at - va for va, off, size in code if va <= at < va + size), None)
    ends = {}

    def jumps_to(f):  # the functions that f goes on into; None among them: through a pointer
        if f not in ends:
            k, end = bisect.bisect_right(starts, f), set()
            b, here = file_at(f - 0x140000000), f
            size = (starts[k] if k < len(starts) else f + 64) - f
            for x in DECODE.disasm(raw[b:b + min(size, 1 << 16)], here) if b is not None else ():
                if x.mnemonic[0] != "j":
                    continue
                if not x.op_str.startswith("0x"):
                    if "rip" not in x.op_str and "*" not in x.op_str and not x.op_str.startswith("r"):
                        end.add(None)  # a member's function; what goes through a register is nearly always a switch
                    continue
                to = int(x.op_str, 16)
                n = bisect.bisect_left(starts, to)
                if n < len(starts) and starts[n] == to and to != f:
                    end.add(to)
            ends[f] = end
        return ends[f]

    fits = {}

    def calls(at, inner):  # whether the call before this return address can have led to the function `inner`
        if (at, inner) not in fits:
            b = file_at(at)
            ok = True
            if raw[b - 5] == 0xE8:
                to = 0x140000000 + at + struct.unpack_from("<i", raw, b - 4)[0]
                seen, now = set(), {to}
                for _ in range(3):
                    seen |= now
                    now = {t for f in now if f for t in jumps_to(f)} - seen
                ok = bool({inner, None} & (seen | now))
            fits[at, inner] = ok
        return fits[at, inner]

    def real(first, addresses):
        chain = [first]
        for at in addresses:
            f = function(at)
            if f and calls(at, chain[-1]):
                chain.append(f)
        return chain

    names = {int(w[1]): " ".join(w[2:]) for w in map(str.split, open(a.file)) if w[0] == "name"}
    d = open(os.path.join(os.path.dirname(a.file) or ".", os.path.basename(a.file).replace("profile.txt", "stacks.bin").replace(".txt", ".bin")), "rb").read()
    d = struct.unpack(f"<{len(d) // 4}I", d)
    i, total, whole, by, chains, threads = 0, 0, 0, collections.Counter(), collections.Counter(), collections.defaultdict(collections.Counter)
    paths, outside = collections.Counter(), collections.Counter()
    host = host_functions(a.host) if a.outside else []

    def where_in(at):
        k = bisect.bisect_right(host, (at + 3, "~")) - 1
        return host[k][1] if at and k >= 0 else "?"

    sides, slow = [collections.Counter(), collections.Counter()], [collections.Counter() for _ in range(4)]
    while i < len(d):
        n, thread, at = d[i] & 255, names.get(d[i] >> 16, "?"), d[i + 1] * 4
        off, kind = d[i] >> 10 & 1, d[i] >> 8 & 3
        if d[i] & 1 << 11:
            if a.outside and (not a.thread or thread.startswith(a.thread)):
                inside = [fns[bisect.bisect_right(offs, w * 4 - 1) - 1][1] for w in d[i + 2:i + 2 + n]]
                if not a.tree_from or a.tree_from in inside:
                    if a.tree_from:
                        inside = inside[:inside.index(a.tree_from) + 1]
                    outside[("waits " if d[i] & 1 << 12 else "works ") + where_in(at), tuple(inside[:a.depth])] += 1
            i += n + 2
            continue
        chain = real(fns[bisect.bisect_right(offs, at + 15) - 1][1], d[i + 2:i + 2 + n])
        whole += chain[-1] in ROOTS or len(chain) > 1 and chain[-2] in ROOTS
        i += n + 2
        if a.thread and not thread.startswith(a.thread):
            continue
        total += 1
        slow[kind].update({0, -chain[0], *chain})
        sides[off][0] += 1
        sides[off][-chain[0]] += 1  # the function itself, without what it calls
        for f in set(chain):
            sides[off][f] += 1
            by[f] += 1
            threads[f][thread] += 1
        if a.tree_from in chain:
            below = chain[:len(chain) - chain[::-1].index(a.tree_from)][::-1]  # from the outermost one down
            for k in range(1, min(len(below), a.depth) + 1):
                paths[tuple(below[:k])] += 1
        if a.callers_of and chain[0] == a.callers_of:
            chains[tuple(chain[:a.depth])] += 1
    if a.outside:
        print(sum(outside.values()), "samples outside the game's code")
        for (what, inside), k in outside.most_common(a.top):
            print(f"  {k:5}  {what[:60]:60} < " + " < ".join(f"{f:x}" for f in inside))
    print(f"{total} samples in the game's code; {whole} of all stacks lead to where a thread begins")
    if a.slow:  # the stacks may end before the run does, so they only give shares; how many samples a frame has is in profile.txt
        kinds = [(int(w[2]), float(w[4])) for w in map(str.split, open(a.file)) if w[0] == "kind"]
        mine = {k for k, n in names.items() if not a.thread or n.startswith(a.thread)}
        game = [sum(int(w[3 + k]) for w in map(str.split, open(a.file)) if w[0] == "g" and int(w[1]) in mine) / kinds[k][0] for k in (0, 2)]
        print("usual: %d frames of %.1f ms, %.1f samples each in the game's code; slow: %d of %.1f ms, %.1f" % (*kinds[0][:1], kinds[0][1] / kinds[0][0], game[0], kinds[2][0], kinds[2][1] / kinds[2][0], game[1]))
        per = [{f: n / slow[k][0] * g for f, n in slow[k].items()} for k, g in zip((0, 2), game)]
        for what, keep in (("with what they call", lambda f: f > 0), ("by themselves", lambda f: f < 0)):
            rows = sorted(((per[1].get(f, 0) - per[0].get(f, 0), f) for f in set(per[0]) | set(per[1]) if keep(f)), key=lambda r: -r[0])[:a.top]
            label = demangle([sym.get(abs(f), "") for _, f in rows])
            print(f"samples per frame, functions {what}: more in slow frames, usual, slow")
            for x, f in rows:
                print(f"  {x:+7.3f} {per[0].get(f, 0):8.3f} {per[1].get(f, 0):8.3f}  {abs(f):x}  {label.get(sym.get(abs(f), ''), '')[:90]}")
        return
    if a.sides:
        frames = [(int(w[2]), float(w[4])) for w in map(str.split, open(a.file)) if w[0] == "side"]
        print("frames: on %d of %.2f ms, off %d of %.2f ms" % (frames[0][0], frames[0][1] / frames[0][0], frames[1][0], frames[1][1] / frames[1][0]))
        per = [{f: k / frames[s][0] for f, k in sides[s].items()} for s in (0, 1)]
        for what, keep in (("with what they call", lambda f: f >= 0), ("by themselves", lambda f: f < 0)):
            rows = sorted(((per[0].get(f, 0) - per[1].get(f, 0), f) for f in set(per[0]) | set(per[1]) if keep(f)), key=lambda r: -abs(r[0]))[:a.top]
            label = demangle([sym.get(abs(f), "") for _, f in rows])
            print(f"samples per frame, functions {what}: difference, on, off")
            for x, f in rows:
                noise = (sides[0][f] / frames[0][0] ** 2 + sides[1][f] / frames[1][0] ** 2) ** .5
                print(f"  {x:+7.3f} ± {noise:.3f} {per[0].get(f, 0):8.3f} {per[1].get(f, 0):8.3f}  {'all' if not f else format(abs(f), 'x')}  {label.get(sym.get(abs(f), ''), '')[:90]}")
        return
    label = demangle([sym.get(f, "") for f, _ in by.most_common(a.top)]) if a.all else {}
    if a.all:
        for f, k in by.most_common(a.top):
            where = " ".join(f"{t}:{v}" for t, v in threads[f].most_common(3))
            print(f"  {100 * k / total:5.1f}%  {f:x}  {label.get(sym.get(f, ''), '')[:70]:70}  {where}")
    label = demangle([sym.get(p[-1], "") for p in paths])

    def tree(path):
        print(f"  {100 * paths[path] / total:5.1f}%  {'  ' * (len(path) - 1)}{path[-1]:x}  {label.get(sym.get(path[-1], ''), '')[:80]}")
        for p in sorted((p for p in paths if p[:-1] == path and 100 * paths[p] >= a.least * total), key=lambda p: -paths[p]):
            tree(p)

    if a.tree_from:
        tree((a.tree_from,))
    for c, k in chains.most_common(a.top):
        print(f"  {k:5}  " + " < ".join(f"{f:x}" for f in c))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("file")
    a.add_argument("--host", default=f"{FAST}/build/switch2/bg3-nx2.elf")
    a.add_argument("--nxi", default=f"{FAST}/aot/bg3.nxi")
    a.add_argument("--thread")
    a.add_argument("--top", type=int, default=40)
    a.add_argument("--all", action="store_true")
    a.add_argument("--sides", action="store_true")
    a.add_argument("--slow", action="store_true")
    a.add_argument("--outside", action="store_true")
    a.add_argument("--callers-of", type=lambda x: int(x, 16))
    a.add_argument("--tree-from", type=lambda x: int(x, 16), help="what this function calls, --depth levels down")
    a.add_argument("--least", type=float, default=1, help="percent; smaller branches aren't shown")
    a.add_argument("--depth", type=int, default=9)
    a = a.parse_args()
    if a.outside or a.all or a.callers_of or a.tree_from or a.sides or a.slow:
        return stacks(a)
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
