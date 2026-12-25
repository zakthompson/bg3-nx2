#!/usr/bin/env python3
"""Names for the game's systems in what BG3_SYSTEMS logs (runtime/src/systems.c).

  system_names.py list          writes the addresses of the numbers of all types of systems, with their names, for
                                BG3_SYSTEMS_NAMES on the Mac
  system_names.py learn <log>   keeps which function has which name, from the log of such a run
  system_names.py tell <log>    prints what BG3_SYSTEMS has logged, with names instead of addresses

What it writes comes from the game's program, so it stays in $BG3NX_FAST and out of the repo.
"""
import os
import re
import subprocess
import sys

FAST = os.environ.get("BG3NX_FAST", os.path.expanduser("~/.local/share/bg3-nx2"))
LIST, KNOWN = f"{FAST}/systems.txt", f"{FAST}/systems-known.txt"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def numbers(path):
    """(address, name) of each TypeId<system, ecs::SystemsContext>::m_TypeIndex."""
    out = subprocess.run(["nm", "-a", path], capture_output=True, text=True).stdout
    found = re.findall(r"^([0-9a-f]+) \w (_ZN2ls6TypeIdI\S+N3ecs14SystemsContextEE11m_TypeIndexE)$", out, re.M)
    names = subprocess.run(["c++filt", "-n"], input="\n".join(n for _, n in found), capture_output=True, text=True).stdout.splitlines()
    for (at, _), name in zip(found, names):
        yield 0x140000000 + int(at, 16), re.sub(r"^ls::TypeId<(.*), ecs::SystemsContext>::m_TypeIndex$", r"\1", name).replace(" ", "")


def known():
    try:
        return dict(line.split() for line in open(KNOWN))
    except FileNotFoundError:
        return {}


def main():
    what = sys.argv[1:]
    if what == ["list"]:
        with open(LIST, "w") as f:
            n = [f.write(f"{at:x} {name}\n") for at, name in numbers(f"{FAST}/game-bin/bg3")]
        print(f"{LIST}: {len(n)} systems")
    elif len(what) == 2 and what[0] == "learn":
        names = known() | dict(re.findall(r"^\[systems\] name ([0-9a-f]+) (\S+)$", open(what[1], errors="replace").read(), re.M))
        with open(KNOWN, "w") as f:
            f.writelines(f"{at} {name}\n" for at, name in sorted(names.items()))
        print(f"{KNOWN}: {len(names)} systems")
    elif len(what) == 2 and what[0] == "tell":
        names = known()
        for line in open(what[1], errors="replace"):
            if line.startswith("[systems]") and not line.startswith("[systems] name "):
                print(re.sub(r"\b14[0-9a-f]{7}\b", lambda m: names.get(m[0], m[0]), line), end="")
    else:
        sys.exit(__doc__)


main()
