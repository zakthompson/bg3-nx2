#!/usr/bin/env python3
"""Names and identifiers of figures, places and objects that the story knows, out of one of your saves, for BG3_STORY (docs/building.md).
Only reads. tools/story_names.py <save.lsv> [regular expression]. What it prints comes from the game: don't commit it."""
import re, struct, sys
from list_saves import lz4, unpack


def part(path, wanted):
    with open(path, "rb") as f:
        magic, version, at, _ = struct.unpack("<4sIQI", f.read(20))
        if magic != b"LSPK" or version != 18: raise ValueError(f"package version {version}")
        f.seek(at)
        n, packed = struct.unpack("<II", f.read(8))
        table = lz4(f.read(packed), n * 272)
        for i in range(n):
            e = table[i * 272:][:272]
            if e[:256].split(b"\0")[0].decode() != wanted: continue
            lo, hi, _, flags, disk, size = struct.unpack_from("<IHBBII", e, 256)
            f.seek(lo | hi << 32)
            return unpack(f.read(disk), flags & 15, size or disk)
    raise ValueError(f"no {wanted}")


def main():
    if len(sys.argv) < 2: sys.exit(__doc__)
    text = part(sys.argv[1], "StorySave.bin").translate(bytes(x ^ 0xAD for x in range(256)))  # its texts are stored like that
    names = {m.decode() for m in re.findall(rb"[A-Za-z0-9_\-]{3,90}_[0-9a-f]{8}-[0-9a-f-]{27}", text)}
    want = re.compile(sys.argv[2] if len(sys.argv) > 2 else "")
    for name in sorted(names):
        if want.search(name): print(name[-36:], name[:-37])


main()
