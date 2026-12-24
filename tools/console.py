#!/usr/bin/env python3
"""Sends the port to the console over FTP (the ftpd homebrew), and fetches its logs. Only what differs is sent.

usage: console.py code        the program, the translated code and the game's three code files
       console.py data        the game's Data folder (145 GB); goes on where it stopped
       console.py logs DIR    the console's logs and pictures into DIR, one folder for each start
BG3NX_CONSOLE=<address>:<port>, BG3NX_STORE and BG3NX_FAST come from tools/env.sh.

A file is up to date when its size is the same and it is no older than ours. It is sent under the name FILE.part, and
renamed when it is complete.
"""
import calendar
import ftplib
import os
import posixpath
import sys
import time

ROOT = "/bg3-nx2"
# What the game needs before it can show its menu comes first.
LAST = ("VirtualTextures", "Voice.pak", "SharedSounds.pak", "Gustav_Video")


def connect():
    host, _, port = os.environ["BG3NX_CONSOLE"].partition(":")
    ftp = ftplib.FTP()
    ftp.connect(host, int(port or 21), timeout=30)
    ftp.login()
    ftp.voidcmd("TYPE I")
    return ftp


def listing(ftp, folder):
    try:
        return {n: (int(f.get("size", 0)), calendar.timegm(time.strptime(f["modify"][:14], "%Y%m%d%H%M%S")) if "modify" in f else 0)
                for n, f in ftp.mlsd(folder) if f.get("type") == "file"}
    except ftplib.error_perm:
        return {}


def make_folders(ftp, folder):
    path = ""
    for part in folder.strip("/").split("/"):
        path += "/" + part
        try:
            ftp.mkd(path)
        except ftplib.error_perm:
            pass  # it exists


def send(ftp, local, remote):
    folder, name = posixpath.split(remote)
    there = listing(ftp, folder)
    size, mtime = os.path.getsize(local), os.path.getmtime(local)
    if name in there and there[name][0] == size and there[name][1] >= int(mtime):
        return
    make_folders(ftp, folder)
    part = there.get(name + ".part", (0, 0))
    start = part[0] if 0 < part[0] < size and part[1] >= int(mtime) else 0
    began = time.time()
    with open(local, "rb") as f:
        f.seek(start)
        ftp.storbinary(f"STOR {remote}.part", f, 1 << 20, rest=start or None)
    if listing(ftp, folder).get(name + ".part", (0,))[0] != size:
        raise OSError(f"{remote}.part doesn't have the size it should")
    if name in there:
        ftp.delete(remote)
    ftp.rename(remote + ".part", remote)
    took = time.time() - began
    print(f"{time.strftime('%H:%M:%S')} {remote}: {size >> 20} MiB, {(size - start) / took / 1e6:.0f} MB/s", flush=True)


def files(what):
    store, fast = os.environ["BG3NX_STORE"] + "/game-linux", os.environ["BG3NX_FAST"]
    if what == "code":
        yield f"{fast}/build/switch2/bg3-nx2.nro", "/switch/bg3-nx2/bg3-nx2.nro"
        for name in ("bg3", "libOsiris.so", "libBink2x64.so"):
            yield f"{store}/bin/{name}", f"{ROOT}/game/bin/{name}"
        for name in ("settings-zl.txt", "settings-zr.txt"):
            yield os.path.join(os.path.dirname(__file__), "../platform/switch2/settings", name), f"{ROOT}/{name}"
        yield f"{fast}/aot/bg3.nxi", f"{ROOT}/bg3.nxi"
        return
    found = [os.path.join(d, n) for d, _, names in os.walk(store + "/Data") for n in names]
    found.sort(key=lambda p: (os.path.basename(p).startswith(LAST), os.path.getsize(p)))
    for p in found:
        yield p, f"{ROOT}/game/Data/{os.path.relpath(p, store + '/Data')}"


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ("code", "data", "logs") or (sys.argv[1] == "logs") != (len(sys.argv) == 3):
        sys.exit(__doc__)
    if sys.argv[1] == "logs":
        ftp = connect()
        starts = [n for n, f in ftp.mlsd(ROOT + "/logs") if f.get("type") == "dir" and n.isdigit()]
        for start in sorted(starts, key=int):
            here = os.path.join(sys.argv[2], start)
            os.makedirs(here, exist_ok=True)
            for name, (size, _) in listing(ftp, f"{ROOT}/logs/{start}").items():
                local = os.path.join(here, os.path.basename(name))
                if os.path.exists(local) and os.path.getsize(local) == size:
                    continue
                with open(local, "wb") as f:
                    ftp.retrbinary(f"RETR {ROOT}/logs/{start}/{name}", f.write)
                print(f"{start}/{name}")
        return
    ftp = connect()
    for local, remote in files(sys.argv[1]):
        send(ftp, local, remote)
    print(f"{sys.argv[1]}: all there", flush=True)


try:
    main()
except (OSError, EOFError, *ftplib.all_errors) as e:
    sys.exit(f"console.py: {type(e).__name__}: {e}")
