#!/usr/bin/env python3
"""Has the graphics driver keep its commands in memory that the processor caches. usage: patch_driver.py <program.elf>   (after linking, before elf2nro)

libouncevk (MIT, github.com/ouncebrew/ouncevk) writes its commands and what it uploads with them to memory that goes past the processor's cache, word for
word, and the header of each packet again with every word. In Act 3 a draw took 6 to 9 us to record that way, and the time showed up at whatever had
to wait for these writes. It already brings what is needed for the other kind: the flag NVKMD_MEM_CPU_CACHED, and vkEndCommandBuffer writes the used part
of each block out of the cache (flush_mem_list in nvk_cmd_buffer.c). Only nvk_cmd_mem_create doesn't ask for it. There the flags are
`force_gart + 1` (1: LOCAL, 2: GART); this makes them `force_gart + 0x201`. The driver would then have the graphics chip cache them, too, and
that goes wrong; platform/switch2/gpu_cache.c prevents it.

Changes this one instruction, and only if everything around it is as in the version it was written for (20261123.1); else it fails."""
import re, struct, subprocess, sys

FUNCTION, CALLS = "nvk_cmd_pool_alloc_mem", "nvkmd_dev_alloc_mapped_mem"
OLD, NEW = 0x11000484, 0x11080484  # add w4, w4, #0x1 / #0x201
BLOCK = 0xD2A00022                 # mov x2, #0x10000: the size of a block, NVK_CMD_MEM_SIZE


def main(path):
    names = subprocess.run(["aarch64-none-elf-nm", "-S", path], check=True, capture_output=True, text=True).stdout
    at = {}
    for a, size, name in re.findall(rf"^(\w+) (\w+) [tT] ({FUNCTION}|{CALLS}|flush_mem_list\S*)$", names, re.M):
        if name in at:
            sys.exit(f"patch_driver: {name} is there twice")
        at[name] = int(a, 16), int(size, 16)
    if FUNCTION not in at or CALLS not in at or not any(n.startswith("flush_mem_list") for n in at):
        sys.exit("patch_driver: the driver's functions aren't all there; is it another version?")
    data = bytearray(open(path, "rb").read())
    start, size = at[FUNCTION]
    phoff, = struct.unpack_from("<Q", data, 32)
    phsize, phnum = struct.unpack_from("<HH", data, 54)
    for i in range(phnum):
        kind, _, off, va, _, filesz = struct.unpack_from("<IIQQQQ", data, phoff + i * phsize)
        if kind == 1 and va <= start and start + size <= va + filesz:
            break
    else:
        sys.exit("patch_driver: the function is in no segment")
    base = off + start - va
    code = struct.unpack_from(f"<{size // 4}I", data, base)
    if NEW in code and OLD not in code:
        print("patch_driver: done before")
        return
    calls = [i for i, w in enumerate(code) if w >> 26 == 0b100101 and start + i * 4 + ((w & 0x3FFFFFF ^ 0x2000000) - 0x2000000) * 4 == at[CALLS][0]]
    places = [i for i, w in enumerate(code) if w == OLD]
    if len(calls) != 1 or len(places) != 1 or not 0 < calls[0] - places[0] <= 4 or code.count(BLOCK) != 1:
        sys.exit("patch_driver: the code isn't what was expected; is it another version of the driver?")
    struct.pack_into("<I", data, base + places[0] * 4, NEW)
    open(path, "wb").write(data)
    print(f"patch_driver: commands in cached memory ({FUNCTION}+{places[0] * 4:#x})")


main(sys.argv[1])
