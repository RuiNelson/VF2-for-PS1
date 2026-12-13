#!/usr/bin/env python3
"""Has the arcade pose a fighter: motion data in, the 16 parts' matrices the TGP made of it out.

Runs build/oracle/pose_bake (tools/oracle/pose_bake.cpp), which drives the game's own pose builder and TGP with the
motion channels sampled here (tools/view/pose.py's Motion), and reads the result back. The ROM is read from
OriginalROM/vf2.zip and the regions in build/regions, as everything else in tools/.

    python3 tools/oracle/pose_bake.py --motion 1 --frames 1-20 --out build/poses/test.bin
"""

import argparse
import math
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "view"))
sys.path.insert(0, os.path.join(ROOT, "tools", "extract"))
sys.path.insert(0, os.path.join(ROOT, "tools", "analysis"))
import fighters   # noqa: E402
import pose       # noqa: E402
import tgp_emu    # noqa: E402

ANGLE_CHANNELS = 36


def f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


def u32(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def as_float(w):
    return struct.unpack("<f", struct.pack("<I", w))[0]


class TgpInterpolation:
    """The motion evaluator's two interpolations, run on the TGP's own program: function 0x31 (linear) and 0x32
    (Hermite). The i960 hands it the key times as differences in single precision; so does this."""

    def __init__(self):
        self.tgp = tgp_emu.Tgp()
        self.tgp.send([])    # its start-up, until it waits for a command

    def call(self, fn, args):
        self.tgp.out = []
        self.tgp.send([fn << 23 | fn << 8 | fn] + [u32(a) for a in args])
        return as_float(self.tgp.out[0])

    def lerp(self, v0, v1, s, h):
        return self.call(0x31, [v0, v1, f32(s), f32(h)])

    def hermite(self, h, s, v0, v1, out0, in1):
        return self.call(0x32, [f32(h), f32(s), v0, v1, out0, in1])


INTERPOLATION = None


def sample(motion, frame):
    """A motion's 60 channels at a frame, interpolated as the arcade does."""
    global INTERPOLATION
    if INTERPOLATION is None:
        INTERPOLATION = TgpInterpolation()
    return motion.sample(frame, lerp=INTERPOLATION.lerp, cubic=INTERPOLATION.hermite)


def s16(v):
    v = int(round(v))   # the arcade's cvtri rounds to nearest, ties to even: Python's round does too
    return ((v + 0x8000) & 0xFFFF) - 0x8000


def request_words(channels, position=(0.0, 0.0, 0.0), heading=0):
    """One side's request: the 60 channels as the evaluator leaves them (36 s16 angles, 24 floats)."""
    angles = [s16(c) for c in channels[:ANGLE_CHANNELS]]
    values = [float(c) for c in channels[ANGLE_CHANNELS:]]
    return struct.pack("<36h24f3fhh", *angles, *values, *position, heading, 0)


def write_requests(path, sides):
    """sides: two equally long lists of 60-channel samples (side 0 and side 1)."""
    n = len(sides[0])
    with open(path, "wb") as f:
        f.write(b"PBQ1" + struct.pack("<I", n))
        for k in range(n):
            for s in (0, 1):
                f.write(request_words(sides[s][k]))


def read_results(path):
    """Returns (fighters, [per request: [per side: (done, matrices[16][12], joints[16][3], adjustments[32], slots[48])]])."""
    with open(path, "rb") as f:
        d = f.read()
    assert d[:4] == b"PBR2"
    n, f0, f1 = struct.unpack_from("<3I", d, 4)
    at = 16
    out = []
    for _ in range(n):
        sides = []
        for _s in range(2):
            done = struct.unpack_from("<I", d, at)[0]
            m = struct.unpack_from("<192f", d, at + 4)
            j = struct.unpack_from("<48f", d, at + 4 + 768)
            a = struct.unpack_from("<32h", d, at + 4 + 768 + 192)
            sl = struct.unpack_from("<48h", d, at + 4 + 768 + 192 + 64)
            at += 4 + 768 + 192 + 64 + 96
            sides.append((done, [m[12 * p:12 * p + 12] for p in range(16)], [j[3 * p:3 * p + 3] for p in range(16)], a, sl))
        out.append(sides)
    return (f0, f1), out


def bake(channel_lists, out, script=None, fight_frame=2100, extra=()):
    """channel_lists: [side 0's samples, side 1's samples]; runs the machine; returns read_results()."""
    tool = os.path.join(ROOT, "build", "oracle", "pose_bake")
    script = script or os.path.join(ROOT, "extern", "vf2-recomp", "tools", "scripts", "start_game.txt")
    req = out + ".req"
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    write_requests(req, channel_lists)
    subprocess.run([tool, os.path.join(ROOT, "OriginalROM", "vf2.zip"), script, str(fight_frame), req, out, *extra],
                   check=False)   # (a non-zero status only says some poses were not built: see `done`)
    return read_results(out)


# The select screen's cursor: how many presses to the right from the first fighter (Akira) reach each fighter
SELECT = {"akira": 0, "pai": 1, "lau": 2, "wolf": 3, "jeffry": 4, "kage": 5, "sarah": 6, "jacky": 7, "shun": 8, "lion": 9}
DURAL = 9    # not on the select: the machine's secret-character option puts her where Akira is


def select_script(name):
    """The stock one-player script (extern/vf2-recomp/tools/scripts/start_game.txt) with the cursor moved to `name`."""
    stock = os.path.join(ROOT, "extern", "vf2-recomp", "tools", "scripts", "start_game.txt")
    with open(stock) as f:
        text = f.read()
    old = "press p1right 4      # move the cursor one fighter to the right\nwait 30\n"
    assert old in text
    moves = SELECT.get(name, 0)
    path = os.path.join(ROOT, "build", "oracle", "scripts", "select_%s.txt" % name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text.replace(old, "press p1right 4\nwait 30\n" * moves))
    return path


def bake_all(name, out, motions=None):
    """Every motion of the fighter `name` (side 0), written as build/poses/<name>.pbk-style: see write_pbk()."""
    rom = fighters.Rom(os.path.join(ROOT, "build", "regions"))
    numbers = list(motions or range(1, pose.MOTION_COUNT + 1))
    samples, index = [], []
    for n in numbers:
        m = pose.Motion(rom.data, n)
        index.append((n, m.frames, len(samples)))
        samples.extend(sample(m, t) for t in range(1, m.frames + 1))
    extra = ["--secret", str(DURAL)] if name == "dural" else []
    script = select_script("akira" if name == "dural" else name)
    (f0, f1), res = bake([samples, samples[:1] * len(samples)], out + ".raw", script=script, fight_frame=2300, extra=extra)
    missing = [i for i, sides in enumerate(res) if not sides[0][0]]
    return (f0, f1), index, [sides[0] for sides in res], missing


def write_pbk(path, fighter, index, poses):
    """The baked poses of one fighter: "PBK1", fighter, motion count, per motion (number, frames, first frame), then
    the matrices: float32 [frame][part 0-15][12], frames in the order of the index."""
    with open(path, "wb") as f:
        f.write(b"PBK1" + struct.pack("<II", fighter, len(index)))
        for n, frames, first in index:
            f.write(struct.pack("<III", n, frames, first))
        for done, m, _j, _a, _s in poses:
            f.write(struct.pack("<192f", *[x for part in m for x in part]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--motion", type=int, default=1)
    ap.add_argument("--frames", default="1-8")
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "poses", "test.bin"))
    ap.add_argument("--fighter", help="bake every motion of this fighter into build/poses/<fighter>.pbk")
    ap.add_argument("--motions", help="with --fighter: only these (a-b or a,b,c)")
    args = ap.parse_args()
    if args.fighter:
        name = args.fighter.lower()
        numbers = None
        if args.motions:
            numbers = []
            for part in args.motions.split(","):
                lo, _, hi = part.partition("-")
                numbers.extend(range(int(lo), int(hi or lo) + 1))
        out = os.path.join(ROOT, "build", "poses", name + ".pbk")
        (f0, f1), index, poses, missing = bake_all(name, out, numbers)
        write_pbk(out, f0, index, poses)
        bad = sum(1 for _d, _m, _j, a, _s in poses if any(a))
        print("%s: fighter %d, %d motions, %d frames, %d missing, %d with adjustments; written %s"
              % (name, f0, len(index), len(poses), len(missing), bad, out))
        return
    a, b = (args.frames.split("-") + [args.frames])[:2]
    rom = fighters.Rom(os.path.join(ROOT, "build", "regions"))
    motion = pose.Motion(rom.data, args.motion)
    frames = range(int(a), min(int(b), motion.frames) + 1)
    samples = [sample(motion, t) for t in frames]
    (f0, f1), res = bake([samples, samples], args.out)
    print("fighters on the two sides:", f0, f1)
    for t, sides in zip(frames, res):
        done, m, j, a, _sl = sides[0]
        print("frame %3d done %d adjust %s hips %s head %s" % (t, done, "zero" if not any(a) else a, tuple(round(x, 3) for x in m[0][9:12]), tuple(round(x, 3) for x in m[2][9:12])))


if __name__ == "__main__":
    main()
