"""A fighter placed on its skeleton, posed from a motion, for the model viewer.

Reads the user's ROM regions (build/regions) and turns a motion number and a frame into one matrix per part.
The skeleton, the hierarchy and the geometry are exact (docs/formats/fighters.md); the motion decoding follows
docs/formats/motions.md.

What is not exact is the pose. The arcade's pose builder hands the shoulders, elbows, hips and knees to TGP
functions that are not decoded yet (0x11, 0x3F, 0x69, docs/formats/motions.md), so:

  - RIG is an invented stance: the parts are modelled with every limb along +X (up) and the head lying on its
    back, so the arms, the legs, the feet and the head have to be turned by hand to make a figure stand at all.
    It is not the arcade's rest pose.
  - CHANNELS is known for six joints - the hands, the feet, the head and the pelvis, the block offsets the pose
    builder reads - and guessed for the rest. The six known ones are all that moves by default.
  - MOTION mode applies the change from the motion's frame 1, not its absolute angles: the absolute orientation
    of a joint comes out of the TGP, so at frame 1 the figure would fold in on itself.

Units: metres in the fighter's own space, where +X is up and a limb runs along its part's +X. Angles are s16,
65536 to a turn; a motion stores them as floats in those units.
"""

import math
import os
import struct
import sys

# tools/extract holds the model and motion readers this one builds on
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "extract"))
import fighters   # noqa: E402

MOTIONS = 0x02120008    # u32 per motion number - 1: a pointer into the data ROM
MOTION_COUNT = 1359
TURN = 2 * math.pi / 65536

# Part parents: part p's joint sits at skeleton vector p - 1 in that parent's space. Part 0 is the root.
PARENTS = (-1, 0, 1, 1, 3, 4, 1, 6, 7, 0, 9, 10, 11, 9, 13, 14)
PART_NAMES = fighters.PARTS

# Which motion triple turns which part: (part, triple, known, channel per axis x, y, z). The hands, the feet,
# the head and the pelvis are the offsets the pose builder reads (the slot table at 0x29714, and +BA8 for the
# head and the pelvis); the chest, the torso, the two thighs and the two upper arms are a guess from the
# channels' own values, and the viewer keeps them still unless "guessed joints" is ticked. The channel order is
# the order the pose builder applies the rotations in: for the near hand it reads +15E, +15C, +15A.
CHANNELS = (
    (5, 0, True, (2, 1, 0)),      # near hand
    (8, 1, True, (2, 1, 0)),      # far hand
    (12, 2, True, (2, 1, 0)),     # foot A
    (15, 3, True, (2, 1, 0)),     # foot B
    (2, 6, True, (0, 1, 2)),      # head: +BAE, +BB0, +BB2
    (0, 9, True, (0, 1, 2)),      # pelvis: +BC0, +BC2, +BC4 (the root, so the whole figure leans with it)
    (1, 5, False, (0, 1, 2)),     # chest
    (9, 4, False, (0, 1, 2)),     # torso
    (10, 7, False, (0, 1, 2)),    # leg A thigh
    (13, 8, False, (0, 1, 2)),    # leg B thigh
    (3, 10, False, (0, 1, 2)),    # near upper arm
    (6, 11, False, (0, 1, 2)),    # far upper arm
)
KNOWN = tuple(c[0] for c in CHANNELS if c[2])

# The invented stance, in degrees: what each of those joints is turned by before the motion is added. A limb is
# modelled along its part's +X, which is up, so the arms and the legs turn 180 about Z to hang; a foot is
# modelled along +Z (toes out to the side) and turns -90 about X to point forward.
RIG = {
    2: (-90, 0, 0),                      # the head is modelled lying on its back, face up
    3: (0, 0, 180), 6: (0, 0, 180),      # upper arms hang
    10: (0, 0, 180), 13: (0, 0, 180),    # thighs hang
    12: (-90, 0, 0), 15: (-90, 0, 0),    # feet point forward
}

SIGN = (1, 1, 1)    # a rotation's sign per axis: flip a component if a joint turns the wrong way


def u16(data, addr):
    return struct.unpack_from("<H", data, addr - 0x02000000)[0]


def u32(data, addr):
    return struct.unpack_from("<I", data, addr - 0x02000000)[0]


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
        at = (at + 3) // 4 * 4    # padding is relative to the motion's own start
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

    def channel(self, channel, frame):
        """Channel `channel` at a frame (1 to frames), in the arcade's units."""
        k, v = self.kind[channel], self.value.get(channel)
        if v is None:
            return 0.0    # kinds 0 to 3: not set by the motion (left to other code)
        if k == 4:
            return v[0]    # one constant per motion
        t = self.time[channel]
        last = len(t) - 1
        if frame <= t[0]:
            return v[0][0] if k == 6 else v[0]
        if frame >= t[last]:
            return v[last][0] if k == 6 else v[last]
        for i in range(1, len(t)):
            if t[i] >= frame:
                t0, t1 = t[i - 1], t[i]
                h = t1 - t0
                if k == 5:      # TGP function 0x31: a linear blend
                    return v[i - 1] + (v[i] - v[i - 1]) * (frame - t0) / h
                # TGP function 0x32: a cubic Hermite, with the keys' out and in tangents
                (v0, _i0, o0), (v1, i1, _o1) = v[i - 1], v[i]
                s = (frame - t0) / h
                s2, s3 = s * s, s * s * s
                return ((2 * s3 - 3 * s2 + 1) * v0 + (s3 - 2 * s2 + s) * h * o0
                        + (-2 * s3 + 3 * s2) * v1 + (s3 - s2) * h * i1)
        return v[last][0] if k == 6 else v[last]

    def sample(self, frame):
        """The 60 channels at a frame: 36 angles (s16, 65536 to a turn), then 24 floats."""
        return [self.channel(c, frame) for c in range(60)]


def skeleton(data, record):
    """A fighter's 15 joint offsets, as the record's +04 points at them."""
    at = u32(data, record + 4) - 0x02000000
    return [struct.unpack_from("<3f", data, at + 12 * k) for k in range(15)]


# ---- 4 x 4 matrices, row major ------------------------------------------------

def mat_rotation(axis, angle):
    s, c = math.sin(angle), math.cos(angle)
    if axis == 0:
        return [1.0, 0.0, 0.0, 0.0, 0.0, c, -s, 0.0, 0.0, s, c, 0.0, 0.0, 0.0, 0.0, 1.0]
    if axis == 1:
        return [c, 0.0, s, 0.0, 0.0, 1.0, 0.0, 0.0, -s, 0.0, c, 0.0, 0.0, 0.0, 0.0, 1.0]
    return [c, -s, 0.0, 0.0, s, c, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def mat_translation(x, y, z):
    return [1.0, 0.0, 0.0, x, 0.0, 1.0, 0.0, y, 0.0, 0.0, 1.0, z, 0.0, 0.0, 0.0, 1.0]


def mat_identity():
    return [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def mat_mul(a, b):
    return [sum(a[4 * r + k] * b[4 * k + c] for k in range(4)) for r in range(4) for c in range(4)]


def euler(angles):
    """A joint's rotation: X first, then Y, then Z (the order the pose builder calls 0x6C, 0x6D, 0x6E in)."""
    m = mat_rotation(0, angles[0] * SIGN[0])
    m = mat_mul(mat_rotation(1, angles[1] * SIGN[1]), m)
    return mat_mul(mat_rotation(2, angles[2] * SIGN[2]), m)


def joint_angles(channels, moving):
    """The 16 parts' (x, y, z) angles: only the joints in `moving` take any."""
    out = [[0.0, 0.0, 0.0] for _ in range(16)]
    for part, triple, _known, order in CHANNELS:
        if part in moving:
            out[part] = [channels[3 * triple + c] * TURN for c in order]
    return out


def pose(joints, offsets, rig=True):
    """The 16 parts' world matrices: a joint's translation, its stance and its rotation, down from the root."""
    world = [None] * 16
    for p in range(16):
        local = mat_translation(*offsets[p - 1]) if p else mat_identity()
        if rig and p in RIG:
            local = mat_mul(local, euler([math.radians(a) for a in RIG[p]]))
        local = mat_mul(local, euler(joints[p]))
        world[p] = local if p == 0 else mat_mul(world[PARENTS[p]], local)
    return world


def wrap(angle):
    """A delta angle brought back into a half turn, since the arcade's angles wrap."""
    return (angle + math.pi) % (2 * math.pi) - math.pi


def poses(data, record, motion, mode="motion", guess=False):
    """Every frame of a motion as 16 compact 3 x 4 matrices, for the viewer.

    mode: "stance" (the stance alone), "rest" (the parts as modelled, on the skeleton) or "motion" (the stance
    plus the change from the motion's first frame). guess: let the guessed joints move too.
    """
    offsets = skeleton(data, record)
    moving = set(KNOWN) | {c[0] for c in CHANNELS} if guess else set(KNOWN)
    first = joint_angles(motion.sample(1), moving) if mode == "motion" else None
    still = [[0.0, 0.0, 0.0] for _ in range(16)]
    out = []
    for frame in range(1, motion.frames + 1):
        if first is None:
            joints = still
        else:
            joints = joint_angles(motion.sample(frame), moving)
            joints = [[wrap(joints[p][a] - first[p][a]) for a in range(3)] for p in range(16)]
        out.append([m[0:12] for m in pose(joints, offsets, rig=(mode != "rest"))])
    return out


def channels(motion):
    """Every frame's 60 channel values, for the viewer's readout."""
    return [motion.sample(frame) for frame in range(1, motion.frames + 1)]


def main():
    """Print a pose, or write one as an OBJ posed where it belongs (for a quick look in another tool)."""
    import argparse
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))

    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--regions", default=os.path.join(root, "build", "regions"))
    ap.add_argument("--fighter", default="akira", choices=fighters.NAMES)
    ap.add_argument("--motion", type=int, default=1)
    ap.add_argument("--frame", type=int, default=1)
    ap.add_argument("--mode", default="motion", choices=("motion", "stance", "rest"))
    ap.add_argument("--guess", action="store_true", help="move the six guessed joints too")
    ap.add_argument("--obj", help="write the posed parts as OBJ here")
    args = ap.parse_args()

    rom = fighters.Rom(args.regions)
    number = fighters.NAMES.index(args.fighter)
    record = rom.u32(fighters.RECORDS + 4 * number)
    motion = Motion(rom.data, args.motion)
    frames = poses(rom.data, record, motion, args.mode, args.guess)
    matrices = frames[min(max(args.frame, 1), motion.frames) - 1]
    print(f"{args.fighter}, motion {args.motion} of {motion.frames} frames, frame {args.frame}, mode {args.mode}")
    for p in range(16):
        m = matrices[p]
        print("  %2d %-16s %7.3f %7.3f %7.3f" % (p, PART_NAMES[p], m[3], m[7], m[11]))

    if not args.obj:
        return
    parts = fighters.Fighter(rom, number).levels["near"]
    lines = [f"# {args.fighter} posed by tools/view/pose.py, motion {args.motion}, frame {args.frame}"]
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
