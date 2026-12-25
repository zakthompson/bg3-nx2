#!/usr/bin/env python3
"""Lists the saves in a folder with the level, the party and the time played, from the SaveInfo.json inside each.
Only reads. tools/list_saves.py [folder] [text that the line must contain]"""
import json, os, struct, subprocess, sys, zlib

STEAM = os.path.expanduser("~/Library/Application Support/Steam/userdata")


def lz4(b, size):
    out, i = bytearray(), 0
    while i < len(b):
        token = b[i]; i += 1
        n = token >> 4
        while n >= 15 and (n - 15) % 255 == 0:
            n += b[i]; i += 1
            if b[i - 1] != 255: break
        out += b[i:i + n]; i += n
        if i >= len(b): break
        back = b[i] | b[i + 1] << 8; i += 2
        n = token & 15
        if n == 15:
            while True:
                n += b[i]; i += 1
                if b[i - 1] != 255: break
        for _ in range(n + 4): out.append(out[-back])
    if len(out) != size: raise ValueError("lz4: wrong size")
    return bytes(out)


def unpack(b, how, size):
    if how == 0: return b
    if how == 1: return zlib.decompress(b)
    if how == 2: return lz4(b, size)
    return subprocess.run(["zstd", "-dc"], input=b, capture_output=True, check=True).stdout


def info(path):
    with open(path, "rb") as f:
        magic, version, at, _ = struct.unpack("<4sIQI", f.read(20))
        if magic != b"LSPK" or version not in (15, 16, 18): raise ValueError(f"package version {version}")
        f.seek(at)
        n, packed = struct.unpack("<II", f.read(8))
        entry = 272 if version == 18 else 296
        table = lz4(f.read(packed), n * entry)
        for i in range(n):
            e = table[i * entry:][:entry]
            if e[:256].split(b"\0")[0].lower() != b"saveinfo.json": continue
            if version == 18: lo, hi, _, flags, disk, size = struct.unpack_from("<IHBBII", e, 256); start = lo | hi << 32
            else: start, disk, size, _, flags, *_ = struct.unpack_from("<QQQIII", e, 256)
            f.seek(start)
            return json.loads(unpack(f.read(disk), flags & 15, size or disk))
    raise ValueError("no SaveInfo.json")


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else STEAM
    rows = []
    for d, _, names in os.walk(root):
        for name in names:
            if not name.endswith(".lsv"): continue
            p = os.path.join(d, name)
            try: j = info(p)
            except Exception as e: rows.append(("?", 0, f"{name}: {type(e).__name__}: {e}")); continue
            party = [c.get("Origin") or c.get("Race") or "?" for c in j.get("Active Party", {}).get("Characters", [])]
            rows.append((str(j.get("Current Level")), os.path.getmtime(p), f"{os.path.getsize(p) >> 20:3} MB  v{j.get('Game Version')}  {len(party)} in party  {j.get('Difficulty')}  {os.path.basename(d)}"))
    for level, _, text in sorted(rows):
        if len(sys.argv) < 3 or sys.argv[2].lower() in (level + text).lower(): print(f"{level:14} {text}")


if __name__ == "__main__":
    main()
