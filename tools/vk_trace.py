#!/usr/bin/env python3
"""Lists the passes of a frame that BG3_VK_TRACE recorded, with the images that each reads and writes.

usage: vk_trace.py FILE
Images are numbered in the order of their creation. `=` images share memory with the one named. Reads are what is bound
when it draws, which can be more than the shader uses; [] are storage images, which it can write. `!` marks a read of an
image that nothing has written since its contents were given up (a barrier from layout 0).
"""
import collections
import sys

path = sys.argv[1]
images, views, buffers, passes, names = {}, {}, {}, {}, {}
place, users, count = {}, collections.defaultdict(list), 0
commands = collections.defaultdict(list)  # of each command buffer
frames = []  # lists of command buffers, in the order of submission
now = None


def name(image):
    if image not in images:
        return "texture"
    i = images[image]
    return f"#{i[0]}({i[1]} f{i[2]})"


def aliases(image):
    p = place.get(image)
    return [f"#{images[o][0]}" for o in users.get(p, []) if o != image and o in images and place.get(o) == p]


for line in open(path):
    w = line.split()
    if not w:
        continue
    kind = w[0]
    if kind == "image":
        count += 1
        images[w[1]] = (count, w[2].removesuffix("x1"), w[4], w[10])
    elif kind == "destroy":
        images.pop(w[1], None)
        place.pop(w[1], None)
    elif kind == "bind":
        place[w[1]] = (w[2], w[3])
        if w[1] in images:
            users[(w[2], w[3])].append(w[1])
    elif kind == "view":
        views[w[1]] = (w[2], w[4], w[8])
    elif kind == "framebuffer":
        buffers[w[1]] = (w[2], w[3:])
    elif kind == "renderpass":
        passes[w[1]] = w[2:]
    elif kind == "start":
        now = []
    elif kind == "present" and now is not None:
        frames.append(now)
        now = []
    elif kind == "submit" and now is not None:
        now.append((w[1], commands.pop(w[2], [])))
    elif kind == "cb":
        if w[2] == "begin":
            commands[w[1]] = []
            continue
        c = w[2:]
        # Resolve handles now: they are used again later.
        if c[0] == "pass":
            size, targets = buffers.get(c[2], ("?", []))
            ops = ["LCD"[int(a.split(":")[1])] if int(a.split(":")[1]) < 3 else "N" for a in passes.get(c[1], [])]
            c = ["pass", size, [f"{o}:{name(views[t][0])}" for o, t in zip(ops, targets) if t in views]]
        elif c[0] == "set":
            held = []
            for s in c[3:]:
                where, typ, rest = s.split(":", 2)
                view, layout = rest.split(":")
                if view in views and views[view][0] in images:
                    v = views[view]
                    mip = "" if v[2].startswith("0+") else f".m{v[2]}"
                    held.append((typ == "3", where, name(v[0]) + mip + ("" if v[1] == images[v[0]][2] else f"asf{v[1]}")))
            c = ["set", c[1], c[2], held]
        elif c[0] == "barrier":
            c = ["barrier", name(c[1]) if c[1] in images else None, c[3], c[5], aliases(c[1]) if c[1] in images else [], c[7]]
        elif c[0] == "execute":
            c = ["execute", commands.pop(c[1], [])]
        elif c[0] == "saved":
            c = ["saved", c[1], name(c[2])]
        elif c[0].startswith("vkCmdC") or c[0].startswith("vkCmdB") or c[0].startswith("vkCmdR"):
            c = [c[0]] + [name(x) if x != ">" else x for x in c[1:]]
        commands[w[1]].append(c)


empty = set()  # images without contents


def key(n):
    return n.split("(")[0].lstrip("[")


def read(names):
    return " ".join(("!" if key(n) in empty else "") + n for n in names)


def write(names):
    empty.difference_update(key(n) for n in names)


def show(cmds, state):
    for c in cmds:
        if c[0] == "execute":
            show(c[1], state)
        elif c[0] == "set":
            state["sets" + c[1]][c[2]] = c[3]
        elif c[0] == "pipeline":
            state["pipe" + c[1]] = c[2]
        elif c[0] == "saved":
            print(f"      saved {c[1]}: {c[2]}")
        elif c[0] == "barrier" and c[1]:
            old = ("=" + ",".join(c[4])) if c[4] else ""
            print(f"      barrier {c[1]}{old} layout {c[2]} access {c[3]} stage {c[5]}")
            if c[2].startswith("0>"):
                empty.add(key(c[1]))
        elif c[0] == "pass":
            state["pass"], state["draws"], state["reads"] = c, 0, collections.OrderedDict()
        elif c[0] == "endpass" and state.get("pass"):
            reads = read(state["reads"])
            write(t.split(":")[1] for t in state["pass"][2])
            print(f"PASS {state['pass'][1]} draws {state['draws']} into {' '.join(state['pass'][2])}  reads {reads}")
            state["pass"] = None
        elif c[0].startswith("vkCmdDraw"):
            state["draws"] += 1
            for held in state["sets0"].values():
                for storage, where, n in held:
                    state["reads"][f"[{n}]" if storage else n] = 1
        elif c[0].startswith("vkCmdDispatch"):
            held = [h for s in state["sets1"].values() for h in s]
            reads = read(dict.fromkeys(n for s, _, n in held if not s))
            write(n for s, _, n in held if s)
            print(f"{'INDIRECT' if 'Ind' in c[0] else 'DISPATCH'} {'x'.join(c[1:]) if 'Ind' not in c[0] else ''} pipe {state.get('pipe1', '?')[-5:]} "
                  f"writes {' '.join(n for s, _, n in held if s)}  reads {reads}")
        elif c[0].startswith("vk"):
            if ">" in c:
                print("     ", c[0], read(c[1:c.index(">")]), ">", c[-1])
                write([c[-1]])
            else:
                print("     ", *c)
                if "Clear" in c[0]:
                    write(c[1:])


if len(frames) > 1:
    for queue, cmds in frames[1]:
        print(f"--- command buffer on queue {queue[-4:]}")
        show(cmds, {"sets0": {}, "sets1": {}, "draws": 0, "reads": {}})
else:
    print("no whole frame in it")
