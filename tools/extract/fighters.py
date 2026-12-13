#!/usr/bin/env python3
"""Extract the fighters' 3D models from the user's ROM, and count their polygons.

Reads the regions written by tools/extract/romset.py and writes, for each fighter:

    build/models/fighters/<name>/near.obj    the 16 body parts, close up, and what they wear that swings
    build/models/fighters/<name>/mid.obj     the same at a middle distance (record +34)
    build/models/fighters/<name>/far.obj     and far away (record +44; the same counts as +34, other models)
    build/models/fighters/<name>/faces.obj   the head's face frames (blinks, expressions): stand-ins for part 2
    build/models/fighters/<name>/hands.obj   the hands' poses: stand-ins for parts 5 and 8
    build/models/fighters/<name>/extras.obj  the other models the record names (+38, +40, +48), when it has any
    build/models/fighters/summary.json       the polygon counts

Each part is an OBJ object in its own space (the skeleton that places the parts is not decoded yet). Faces keep
the geometrizer's drawing order. UVs are normalised to the polygon's texture rectangle, and each polygon's
material names that rectangle (sheet, x, y, width, height) or "solid" when it is untextured. The texels are not
in these regions (see docs/formats/3d-objects.md), so no image is written.

Formats: docs/formats/3d-objects.md (objects, strips, texture points and headers) and docs/formats/fighters.md
(the fighter records). Output goes to build/, which is never committed.

Usage: tools/extract/fighters.py [--regions build/regions] [--out build/models/fighters] [--costume 1|2]
"""

import argparse
import json
import math
import os
import struct

RECORDS = 0x0200620C     # u32 per fighter number: its record
MODELS = 0x020E0004      # 16 bytes per model id: texture points, texture headers, object, counts
FACE_LISTS = 0x02006278  # ten tables of 13: each fighter's face lists
N_FACE_LISTS = 10
WORN = 0x000658A4        # u32 per fighter number: its list of what it wears that swings
WORN_ARGS = (0, 8, 15, 2, 5, 16)
SECOND_COSTUME = 13      # fighter numbers 13 on are the second costumes

# Fighter numbers 0-10. 11 and 12 (MUE and KOJAC) are Lion's record again.
NAMES = ("akira", "jacky", "sarah", "kage", "lau", "jeffry", "pai", "wolf", "shun", "dural", "lion")
PARTS = ("hips", "waist", "head", "near_upper_arm", "near_forearm", "near_hand", "far_upper_arm",
         "far_forearm", "far_hand", "torso", "leg_a_thigh", "leg_a_shin", "leg_a_foot", "leg_b_thigh",
         "leg_b_shin", "leg_b_foot")
LEVELS = {"near": 0x00, "mid": 0x34, "far": 0x44}


class Rom:
    def __init__(self, regions: str):
        load = lambda n: open(os.path.join(regions, n + ".bin"), "rb").read()
        self.prog, self.data = load("maincpu"), load("main_data")
        self.poly, self.tex = load("polygons"), load("textures")

    def u32(self, addr: int) -> int:
        if addr >= 0x02000000:
            return struct.unpack_from("<I", self.data, addr - 0x02000000)[0]
        return struct.unpack_from("<I", self.prog, addr)[0]

    def u16(self, addr: int) -> int:
        if addr >= 0x02000000:
            return struct.unpack_from("<H", self.data, addr - 0x02000000)[0]
        return struct.unpack_from("<H", self.prog, addr)[0]

    def u8(self, addr: int) -> int:
        return self.data[addr - 0x02000000] if addr >= 0x02000000 else self.prog[addr]

    def tex16(self, addr: int) -> int:
        return struct.unpack_from("<H", self.tex, (addr & 0x7FFFFF) * 2)[0]


def is_model(m: int) -> bool:
    return 0 < m < 0x2000


def decode(rom: Rom, model: int, side: int = 0) -> dict | None:
    """A model's polygons, as the geometrizer walks them (model2_video.cpp, geo_parse_np_ns).

    Returns {"polys": [...], "quads", "tris", "bad_normals"} or None if it isn't in polygon ROM. Each polygon:
    {"v": [(x, y, z), ...], "uv": [(u, v), ...] or None, "tex": (sheet, x, y, w, h) or None}.
    """
    tpa, tha, oba, counts = (rom.u32(MODELS + 16 * model + 4 * k) for k in range(4))
    if not oba & 0x00800000 or oba & 0x01000000:
        return None    # in polygon RAM: written by the game at run time
    tha += 4 * (counts >> 16) * side    # player 2's texture headers follow player 1's
    limit = counts & 0xFFFF or 0xFFFFF
    at = (oba & 0x7FFFFF) * 4
    f = lambda k: struct.unpack_from("<3f", rom.poly, at + 4 * k)
    p0, p1 = f(0), f(3)    # P0(n-1), P1(n-1): the header's first edge
    at += 24
    polys, quads, tris, bad = [], 0, 0, 0
    for _ in range(limit):
        attr = struct.unpack_from("<I", rom.poly, at)[0]
        if attr & 3 == 0:
            break
        quad = attr & 1
        normal, n0, n1 = f(1), f(4), f(7)
        nv = 4 if quad else 3
        link = (attr >> 8) & 3
        if link:
            verts = [p1, p0, n0, n1][:nv]
            uv = tex = hdr = texels = None
            if not tha & 0x00800000 and not tpa & 0x00800000:
                h0, h1, h2, h3 = (rom.tex16(tha + k) for k in range(4))
                hdr = (h0, h1, h2, h3)
                if h0 & 0x4000:
                    w, h = 32 << (h0 & 7), 32 << ((h0 >> 3) & 7)
                    tex = ((h2 >> 12) & 1, 32 * (h2 & 0x3F), 32 * ((h2 >> 6) & 0x1F), w, h)
                    # texture points: V then U per vertex, in 1/8 texel, from the texture's origin
                    uv = [(rom.tex16(tpa + 2 * i + 1) / (8 * w), rom.tex16(tpa + 2 * i) / (8 * h))
                          for i in range(nv)]
                    # the same, in texels from the texture's origin (what a PS1 texture is cut from)
                    texels = [(rom.tex16(tpa + 2 * i + 1) / 8, rom.tex16(tpa + 2 * i) / 8) for i in range(nv)]
            polys.append({"v": verts, "uv": uv, "tex": tex, "double": bool(attr & 0x20000), "hdr": hdr,
                          "texels": texels if uv else None, "normal": normal, "attr": attr})
            quads, tris = quads + quad, tris + (not quad)
            bad += not normal_agrees(verts, normal)
        # every record moves the texture points and header on, drawn or not
        tpa += 2 * nv
        tho = (attr >> 12) & 0x1F
        tha += 4 * (tho - 32 if tho & 0x10 else tho)
        if not quad:
            n1 = n0
        if link in (0, 2):
            p0, p1 = n0, n1
        elif link == 1:
            p1 = n0
        else:
            p0 = n1
        at += 40
    return {"polys": polys, "quads": quads, "tris": tris, "bad_normals": bad}


def normal_agrees(verts, normal) -> bool:
    """Whether the stored face normal is parallel to the one the vertices give (either side): a check on the
    strip decoding. Newell's normal, so that a quad that isn't flat is judged by all four corners. Degenerate
    polygons (no area) pass."""
    n = [0.0, 0.0, 0.0]
    for i, a in enumerate(verts):
        b = verts[(i + 1) % len(verts)]
        n[0] += (a[1] - b[1]) * (a[2] + b[2])
        n[1] += (a[2] - b[2]) * (a[0] + b[0])
        n[2] += (a[0] - b[0]) * (a[1] + b[1])
    ln, ls = math.sqrt(sum(x * x for x in n)), math.sqrt(sum(x * x for x in normal))
    if ln < 1e-9 or ls < 1e-9:
        return True
    return abs(sum(n[i] * normal[i] for i in range(3))) / (ln * ls) > 0.95


class Fighter:
    """A fighter number's models, by what they are."""

    def __init__(self, rom: Rom, number: int):
        self.rom, self.number = rom, number
        self.record = rec = rom.u32(RECORDS + 4 * number)
        self.levels = {}
        for name, off in LEVELS.items():
            q = rom.u32(rec + off)
            self.levels[name] = [rom.u32(q + 4 * s) for s in range(16)] if q else None
        self.worn = self._worn()
        self.faces = self._faces()
        self.hands = self._hands()
        self.extras = self._extras()

    def _worn(self):
        """What it wears that swings (headband tails, hair, plaits...): each link's model at the three distances,
        and the body part it hangs from."""
        rom, links, slot = self.rom, [], -1
        a = rom.u32(WORN + 4 * self.number)
        while a and a + 4 <= len(rom.prog):
            op = rom.u32(a)
            if op == 0 or op >= len(WORN_ARGS):
                break
            args = [rom.u32(a + 4 + 4 * i) for i in range(WORN_ARGS[op])]
            if op == 4 and args[0] != 1:
                slot = args[1]
            if op == 5:
                links.append({"slot": slot, "near": args[6], "mid": args[7], "far": args[8]})
            a += 4 + 4 * WORN_ARGS[op]
        return links

    def _faces(self):
        """The head's face frames: every model the face lists draw in place of part 2."""
        rom, out = self.rom, []
        base = self.number % SECOND_COSTUME
        column = 4 * (self.number >= SECOND_COSTUME)    # the costume's model in the frame's 16 bytes
        for t in range(N_FACE_LISTS):
            e = rom.u32(rom.u32(FACE_LISTS + 4 * t) + 4 * base)
            for _ in range(64):
                if e < 0x02000000:
                    break
                fr = rom.u32(e + 8)
                if fr >= 0x02000000:
                    n, tab = min(rom.u16(fr + 2), 64), rom.u32(fr + 4)
                    for i in range(n):
                        m = rom.u32(tab + 16 * rom.u8(fr + 8 + i) + column)
                        if is_model(m) and m not in out:
                            out.append(m)
                nx = rom.u32(e + 16)
                if nx == e:
                    break
                e = nx
        return out

    def _hands(self):
        """The hands' poses (the record's block, +40 and +1c0: 32 each), when the block has them."""
        rom = self.rom
        blk = rom.u32(self.record)
        # Dural's block is only the 16 parts: the next record's follows it
        nxt = [rom.u32(rom.u32(RECORDS + 4 * f)) for f in range(len(NAMES))]
        if any(blk < b < blk + 0x240 for b in nxt):
            return []
        out = []
        for k in list(range(0x40, 0xC0, 4)) + list(range(0x1C0, 0x240, 4)):
            m = rom.u32(blk + k)
            if is_model(m) and m not in out:
                out.append(m)
        return out

    def _extras(self):
        """Other models the record names: +38 (the torso and waist again, and the torso's swinging part),
        +40 (Kage's and Pai's extras), +48 (the hair drawn on the select screen's portrait)."""
        rom, rec, out = self.rom, self.record, []
        for off, n in ((0x38, 4), (0x40, 4), (0x48, 1)):
            q = rom.u32(rec + off)
            for k in range(n if q else 0):
                m = rom.u32(q + 4 * k)
                if is_model(m):
                    out.append((f"rec{off:02x}_{k}", m))
        return out


def write_obj(path: str, objects: list, rom: Rom) -> dict:
    """Write objects [(name, model)] as one OBJ. Returns {name: (polygons, quads, triangles)}."""
    counts = {}
    lines = [f"# {os.path.basename(path)}: extracted from the user's ROM by tools/extract/fighters.py",
             "# one object per model, in its own space; never commit this file"]
    nv = nt = 0
    for name, model in objects:
        g = decode(rom, model)
        if g is None:
            counts[name] = None
            continue
        counts[name] = (len(g["polys"]), g["quads"], g["tris"], g["bad_normals"])
        lines.append(f"o {name}_m{model:04x}")
        index, vts = {}, []
        for p in g["polys"]:
            for v in p["v"]:
                if v not in index:
                    index[v] = nv + 1 + len(index)
                    lines.append("v %.6f %.6f %.6f" % v)
        material = None
        for p in g["polys"]:
            mtl = "tex_s%d_x%d_y%d_%dx%d" % p["tex"] if p["tex"] else "solid"
            if mtl != material:
                lines.append(f"usemtl {mtl}")
                material = mtl
            if p["uv"]:
                for u, v in p["uv"]:
                    lines.append("vt %.6f %.6f" % (u, 1 - v))
                ids = [f"{index[v]}/{nt + 1 + i}" for i, v in enumerate(p["v"])]
                nt += len(p["uv"])
            else:
                ids = [str(index[v]) for v in p["v"]]
            lines.append("f " + " ".join(ids))
        nv += len(index)
    with open(path, "w") as out:
        out.write("\n".join(lines) + "\n")
    return counts


def main() -> None:
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--regions", default=os.path.join(root, "build", "regions"))
    ap.add_argument("--out", default=os.path.join(root, "build", "models", "fighters"))
    ap.add_argument("--costume", type=int, choices=(1, 2), default=1)
    args = ap.parse_args()
    rom = Rom(args.regions)
    os.makedirs(args.out, exist_ok=True)

    summary = {}
    bad_total = 0
    for number, name in enumerate(NAMES):
        fighter = Fighter(rom, number + SECOND_COSTUME * (args.costume - 1))
        out = os.path.join(args.out, name)
        os.makedirs(out, exist_ok=True)
        entry = {"number": fighter.number}
        levels = ["near", "far"] + (["mid"] if fighter.levels["mid"] != fighter.levels["far"] else [])
        for level in levels:
            parts = fighter.levels[level] or []
            objs = [(PARTS[s], m) for s, m in enumerate(parts) if is_model(m)]
            objs += [(f"worn{i:02d}_{PARTS[w['slot']] if 0 <= w['slot'] < 16 else 'none'}", w[level])
                     for i, w in enumerate(fighter.worn) if is_model(w[level])]
            c = write_obj(os.path.join(out, f"{level}.obj"), objs, rom)
            body = [c[PARTS[s]] for s, m in enumerate(parts) if is_model(m) and c.get(PARTS[s])]
            worn = [v for k, v in c.items() if k.startswith("worn") and v]
            entry[level] = {
                "body": sum(x[0] for x in body),
                "body_quads": sum(x[1] for x in body),
                "body_triangles": sum(x[2] for x in body),
                "worn": sum(x[0] for x in worn),
                "parts": {k: v[0] for k, v in c.items() if v},
            }
            entry[level]["total"] = entry[level]["body"] + entry[level]["worn"]
            bad_total += sum(v[3] for v in c.values() if v)
        for kind, models in (("faces", fighter.faces), ("hands", fighter.hands)):
            if models:
                c = write_obj(os.path.join(out, f"{kind}.obj"), [(f"{kind}{i:02d}", m) for i, m in enumerate(models)], rom)
                n = sorted({v[0] for v in c.values() if v})
                entry[kind] = {"models": len(models), "polygons": n}
                bad_total += sum(v[3] for v in c.values() if v)
        if fighter.extras:
            c = write_obj(os.path.join(out, "extras.obj"), fighter.extras, rom)
            entry["extras"] = {k: v[0] for k, v in c.items() if v}
            bad_total += sum(v[3] for v in c.values() if v)
        summary[name] = entry

    with open(os.path.join(args.out, "summary.json"), "w") as out:
        json.dump(summary, out, indent=1)

    print(f"{'fighter':<8} {'near':>5} {'(body':>6} {'quads':>6} {'tris':>5} {'worn)':>6} {'far':>5} "
          f"{'faces':>9} {'hands':>9}")
    for name, e in summary.items():
        n, f = e["near"], e["far"]
        faces = e.get("faces", {}).get("polygons", [])
        hands = e.get("hands", {}).get("polygons", [])
        print(f"{name:<8} {n['total']:>5} {n['body']:>6} {n['body_quads']:>6} {n['body_triangles']:>5} "
              f"{n['worn']:>6} {f['total']:>5} {'/'.join(map(str, faces)) or '-':>9} "
              f"{'/'.join(map(str, hands)) or '-':>9}")
    print(f"polygons whose stored normal disagrees with their vertices: {bad_total}")
    print(f"written to {args.out}")


if __name__ == "__main__":
    main()
