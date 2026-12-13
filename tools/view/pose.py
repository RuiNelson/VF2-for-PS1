"""A fighter's motions and poses, for the model viewer.

Reads the user's ROM regions (build/regions). Three things live here:

  - Motion: a motion's 60 channels sampled at a frame, decoded as the arcade's motion evaluator does
    (docs/formats/motions.md). The linear and Hermite interpolation the arcade does on the TGP are written out
    here; tools/oracle/pose_bake.py uses the TGP's own program instead, to the last bit.
  - the skeleton (the 15 joint offsets of a fighter's record) and the rest pose, the parts as modelled on it;
  - Baked: the poses the arcade itself makes (tools/oracle/pose_bake.py runs the game's pose builder and the TGP on
    a motion's channels and keeps the 16 parts' matrices), read back for the viewer.

A pose is 16 matrices, one per part, each 3 x 4 row-major: the part's own space to the world. Baked poses are in the
arcade's world, in metres, y up and the fighter facing +z (+x to its left); the rest pose is in the parts' own
space, where +X is up and a limb runs along its part's +X.
"""

import mmap
import os
import struct
import sys

# tools/extract holds the model and motion readers this one builds on
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "extract"))
import fighters   # noqa: E402

MOTIONS = 0x02120008    # u32 per motion number - 1: a pointer into the data ROM
MOTION_COUNT = 1359
TURN = 2 * 3.141592653589793 / 65536

# The hermite tangents are per 30 frames: the TGP's program holds 1/30 as the word at 0x0D (see tgp_dis.py)
TGP_PROGRAM_AT = 0x3E90
TANGENT_WORD = 0x0D

# Part parents: part p's joint sits at skeleton vector p - 1 in that parent's space. Part 0 is the root.
PARENTS = (-1, 0, 1, 1, 3, 4, 1, 6, 7, 0, 9, 10, 11, 9, 13, 14)
PART_NAMES = fighters.PARTS

# Where the evaluator puts each of a motion's 20 channel triples in the fighter's block (0x29714 and the code after
# 0x2859C). Triples 0-11 are angles (s16, 65536 to a turn); 12-19 are floats.
TRIPLES = (
    "near hand (+15A)", "far hand (+168)", "foot A (+17C)", "foot B (+18A)", "(+140)",
    "(+BA8)", "(+BAE)", "(+BB4)", "(+BBA)", "(+BC0)", "(+BC6)", "(+BCC)",
    "root offset (+80)", "target (+B00)", "target (+B0C)", "target (+B18)", "target (+B24)", "target (+B30)",
    "target (+B3C)", "target (+B48)",
)


def u16(data, addr):
    return struct.unpack_from("<H", data, addr - 0x02000000)[0]


def u32(data, addr):
    return struct.unpack_from("<I", data, addr - 0x02000000)[0]


def tangent_scale(root):
    """1/30 as the TGP's program holds it (one word of it, read from the user's ROM)."""
    with open(os.path.join(root, "build", "regions", "maincpu.bin"), "rb") as f:
        f.seek(TGP_PROGRAM_AT + 4 * TANGENT_WORD)
        return struct.unpack("<f", f.read(4))[0]


ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
SCALE = tangent_scale(ROOT) if os.path.exists(os.path.join(ROOT, "build", "regions", "maincpu.bin")) else 1 / 30


def linear(v0, v1, s, h):
    """TGP function 0x31: v0 to v1, s frames into h."""
    return v0 + (v1 - v0) * s / h


def hermite(h, s, v0, v1, out0, in1):
    """TGP function 0x32: a cubic from v0 to v1 over h frames, s in; the tangents are per 30 frames."""
    x = s / h
    x2, x3 = x * x, x * x * x
    return ((2 * x3 - 3 * x2 + 1) * v0 + (-2 * x3 + 3 * x2) * v1
            + (x3 - 2 * x2 + x) * h * SCALE * out0 + (x3 - x2) * h * SCALE * in1)


class Motion:
    """One of the 1359 motions: its header, and its 60 channels sampled at a frame."""

    def __init__(self, data, number):
        if not 1 <= number <= MOTION_COUNT:
            raise ValueError(f"motion {number} out of 1..{MOTION_COUNT}")
        self.data, self.number = data, number
        p = u32(data, MOTIONS + 4 * (number - 1))
        self.address = p
        at = p - 0x02000000
        self.frames = u16(data, p)
        kinds = data[at + 2:at + 22]
        self.kind = [0] * 60
        for t, k in enumerate(kinds):
            if (k >> 6) & 3:
                for c in range(3):
                    self.kind[3 * t + c] = ((k >> 6) & 3) - 1
            else:
                for c in range(3):
                    self.kind[3 * t + c] = ((k >> (2 * c)) & 3) + 3
        at += 22
        self.keys = [0] * 60
        for c in range(60):
            if self.kind[c] in (5, 6):
                self.keys[c] = data[at]
                at += 1
        start = p - 0x02000000
        at = start + (at - start + 3) // 4 * 4    # padding is relative to the motion's own start
        self.time = {}
        for c in range(60):
            if self.kind[c] in (5, 6):
                self.time[c] = struct.unpack_from("<%df" % self.keys[c], data, at)
                at += 4 * self.keys[c]
        self.value = {}
        for c in range(60):
            k = self.kind[c]
            if k == 4:
                v = struct.unpack_from("<f", data, at)[0]
                # (a motion or two has a word where a float should be; no channel reads it, so keep zero)
                self.value[c] = (v,) if abs(v) < 1e6 else (0.0,)
                at += 4
            elif k == 5:
                self.value[c] = struct.unpack_from("<%df" % self.keys[c], data, at)
                at += 4 * self.keys[c]
            elif k == 6:
                self.value[c] = [struct.unpack_from("<3f", data, at + 12 * i) for i in range(self.keys[c])]
                at += 12 * self.keys[c]

    def channel(self, channel, frame, lerp=linear, cubic=hermite):
        """Channel `channel` at a frame (1 to frames), in the arcade's units. `lerp` and `cubic` are the two
        interpolations (TGP functions 0x31 and 0x32); the defaults are the closed forms above."""
        k, v = self.kind[channel], self.value.get(channel)
        if v is None:
            return 0.0    # kinds 0 to 3: not set by the motion (left to other code)
        if k == 4:
            return v[0]    # one constant per motion
        t = self.time[channel]
        key = (lambda i: v[i][0]) if k == 6 else (lambda i: v[i])
        for i in range(len(t)):
            if t[i] >= frame:    # the first key at or after the frame
                if t[i] == frame or i == 0:
                    return key(i)
                t0, t1 = t[i - 1], t[i]
                if k == 5:
                    return lerp(v[i - 1], v[i], frame - t0, t1 - t0)
                (v0, _i0, o0), (v1, i1, _o1) = v[i - 1], v[i]
                return cubic(t1 - t0, frame - t0, v0, v1, o0, i1)
        return key(len(t) - 1)    # a channel holds its last value after its last key

    def sample(self, frame, **interp):
        """The 60 channels at a frame: 36 angles (65536 to a turn), then 24 floats."""
        return [self.channel(c, frame, **interp) for c in range(60)]


def skeleton(data, record):
    """A fighter's 15 joint offsets, as the record's +04 points at them."""
    at = u32(data, record + 4) - 0x02000000
    return [struct.unpack_from("<3f", data, at + 12 * k) for k in range(15)]


def rest_pose(data, record):
    """The parts as modelled, each on its joint: translations down the skeleton, no rotation."""
    offsets = skeleton(data, record)
    world = [None] * 16
    for p in range(16):
        parent = world[PARENTS[p]] if p else (0.0, 0.0, 0.0)
        o = offsets[p - 1] if p else (0.0, 0.0, 0.0)
        world[p] = (parent[0] + o[0], parent[1] + o[1], parent[2] + o[2])
    return [(1, 0, 0, w[0], 0, 1, 0, w[1], 0, 0, 1, w[2]) for w in world]


def tgp_to_rows(m):
    """A matrix as the TGP holds it (3 x 3 column by column, then the position) as 3 x 4 row-major."""
    return (m[0], m[3], m[6], m[9], m[1], m[4], m[7], m[10], m[2], m[5], m[8], m[11])


class Baked:
    """build/poses/<fighter>.pbk, written by tools/oracle/pose_bake.py: every frame of the motions it holds."""

    def __init__(self, path):
        self.file = open(path, "rb")
        self.map = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)
        if self.map[:4] != b"PBK1":
            raise ValueError(f"{path} is not a baked pose file")
        self.fighter, n = struct.unpack_from("<II", self.map, 4)
        self.index = {}
        for i in range(n):
            number, frames, first = struct.unpack_from("<III", self.map, 12 + 12 * i)
            self.index[number] = (frames, first)
        self.base = 12 + 12 * n

    def poses(self, number):
        """The motion's frames: each 16 matrices of 12 numbers (3 x 4 row-major, part space to the world)."""
        frames, first = self.index[number]
        at = self.base + first * 768
        out = []
        for f in range(frames):
            m = struct.unpack_from("<192f", self.map, at + 768 * f)
            out.append([tgp_to_rows(m[12 * p:12 * p + 12]) for p in range(16)])
        return out


def channels(motion):
    """Every frame's 60 channel values, for the viewer's readout."""
    return [motion.sample(frame) for frame in range(1, motion.frames + 1)]


def main():
    """Print a baked pose, or write one as an OBJ where it belongs (for a quick look in another tool)."""
    import argparse

    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--fighter", default="pai", choices=fighters.NAMES)
    ap.add_argument("--motion", type=int, default=1)
    ap.add_argument("--frame", type=int, default=1)
    ap.add_argument("--obj", help="write the posed parts as OBJ here")
    args = ap.parse_args()

    rom = fighters.Rom(os.path.join(ROOT, "build", "regions"))
    number = fighters.NAMES.index(args.fighter)
    baked = Baked(os.path.join(ROOT, "build", "poses", args.fighter + ".pbk"))
    frames = baked.poses(args.motion)
    matrices = frames[min(max(args.frame, 1), len(frames)) - 1]
    print(f"{args.fighter}, motion {args.motion} of {len(frames)} frames, frame {args.frame}")
    for p in range(16):
        m = matrices[p]
        print("  %2d %-16s %7.3f %7.3f %7.3f" % (p, PART_NAMES[p], m[3], m[7], m[11]))

    if not args.obj:
        return
    parts = fighters.Fighter(rom, number).levels["near"]
    lines = [f"# {args.fighter} posed by the arcade, motion {args.motion}, frame {args.frame}"]
    start = 1
    for p, model in enumerate(parts):
        if not fighters.is_model(model):
            continue
        g = fighters.decode(rom, model)
        if not g:
            continue
        lines.append(f"o {PART_NAMES[p]}")
        m = matrices[p]
        for poly in g["polys"]:
            for v in poly["v"]:
                w = [m[4 * r] * v[0] + m[4 * r + 1] * v[1] + m[4 * r + 2] * v[2] + m[4 * r + 3] for r in range(3)]
                lines.append("v %.6f %.6f %.6f" % tuple(w))
        n = start
        for poly in g["polys"]:
            lines.append("f " + " ".join(str(n + k) for k in range(len(poly["v"]))))
            n += len(poly["v"])
        start = n
    with open(args.obj, "w") as out:
        out.write("\n".join(lines) + "\n")
    print("written", args.obj)


if __name__ == "__main__":
    main()
