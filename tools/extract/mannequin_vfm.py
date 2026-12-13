#!/usr/bin/env python3
"""Writes the demo's original mannequin as a "VFM1" file (docs/formats/vfm.md): build/assets/mannequin_<a|b>.vfm.

An original, generic jointed figure of 16 parts, the same as the one the engine used to build at start-up
(engine/src/fighter_model.c's old tables): tapered tubes with generated textures and no data from any game. It is the
engine's test asset for the generic mesh renderer (engine/src/vfm.c): any file in the same format, such as the ones
tools/extract/fighter_pack.py makes, draws the same way.

Usage: tools/extract/mannequin_vfm.py [--out build/assets]
"""

import argparse
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import fighter_pack as fp   # noqa: E402

SIDES = 8
# length, r0, r1, bulge, rings, sx, sz  (millimetres; Y down, the tube runs along its own +Y; negative: upwards)
PARTS = [
    (160, 150, 160, 10, 8, 16, 11), (-180, 140, 135, 0, 6, 16, 11), (-320, 135, 195, 25, 12, 16, 10),
    (-235, 40, 30, 62, 12, 14, 16),
    (300, 72, 58, 8, 7, 16, 16), (270, 58, 46, 6, 7, 16, 16), (160, 40, 31, 10, 5, 16, 9),
    (300, 72, 58, 8, 7, 16, 16), (270, 58, 46, 6, 7, 16, 16), (160, 40, 31, 10, 5, 16, 9),
    (440, 105, 72, 10, 8, 16, 16), (440, 70, 50, 12, 8, 16, 16), (250, 52, 40, 5, 6, 16, 10),
    (440, 105, 72, 10, 8, 16, 16), (440, 70, 50, 12, 8, 16, 16), (250, 52, 40, 5, 6, 16, 10),
]
HEAD, HAND_R, HAND_L, FOOT_R, FOOT_L, HIPS = 3, 6, 9, 12, 15, 0


def noise(x, y):
    h = (x * 374761393 + y * 668265263) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return (h ^ (h >> 16)) & 15


def texel(part, x, y):
    cx, cy = x & 127, y & 63
    if part in (HEAD, HAND_R, HAND_L):
        return 8 + (cy * 3 >> 6) + (noise(x, y) > 13)
    if part in (FOOT_R, FOOT_L):
        return 13 if (cy & 7) == 3 and 4 < (cx & 15) < 12 else 14 + (noise(x, y) & 3 == 0)
    weave = ((x >> 1) ^ (y >> 1)) & 1
    fold = ((cy * 5 + (cx >> 4) * 11) >> 4) & 3
    t = 2 + fold + weave + (noise(x, y) > 12)
    if cx < 2 or cx > 125:
        t = 1
    if part == HIPS and 18 <= cy < 34:
        t = 12 + ((cx >> 3) & 1)
    return min(t, 7)


def rgb15(r, g, b):
    return (r >> 3) | (g >> 3) << 5 | (b >> 3) << 10


def make_pages():
    pages = []
    for pg in range(2):
        data = bytearray(128 * 256)
        for y in range(256):
            for x in range(256):
                part = pg * 8 + ((y >> 6) << 1) + (x >> 7)
                t = texel(part, x, y)
                i = y * 128 + x // 2
                data[i] |= t << (4 * (x & 1))
        pages.append(bytes(data))
    return pages


def make_palette(r, g, b):
    c = [rgb15(8, 8, 8)]
    c += [rgb15(r * (70 + i * 26) >> 8, g * (70 + i * 26) >> 8, b * (70 + i * 26) >> 8) for i in range(1, 8)]
    c += [rgb15(150, 112, 88), rgb15(178, 136, 108), rgb15(200, 160, 128), rgb15(222, 184, 150),
          rgb15(40, 36, 30), rgb15(200, 170, 60), rgb15(45, 42, 48), rgb15(70, 66, 74)]
    return c


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def part_batch(p):
    length, r0, r1, bulge, rings, sx, sz = PARTS[p]
    ring_v = []
    for r in range(rings + 1):
        y = length * r // rings
        radius = r0 + (r1 - r0) * r // rings + int(bulge * math.sin(math.pi * r / rings))
        row = []
        for s in range(SIDES):
            a = 2 * math.pi * s / SIDES
            row.append((int(math.cos(a) * radius * sx / 16), y, int(math.sin(a) * radius * sz / 16)))
        ring_v.append(row)
    cap = [(0, 0, 0), (0, length, 0)]
    cell_u, cell_v = (p & 1) * 128, ((p & 7) >> 1) * 64 + 256 * 0
    page = p >> 3

    def uv(s, r):
        return (cell_u + (127 if s == SIDES else s * 16), cell_v + r * 63 // rings)

    faces = []   # (cyclic vertices, uvs or None, outward normal)
    for s in range(SIDES):
        s1 = (s + 1) % SIDES
        for r in range(rings):
            quad = [ring_v[r][s], ring_v[r][s1], ring_v[r + 1][s1], ring_v[r + 1][s]]
            uvs = [uv(s, r), uv(s + 1, r), uv(s + 1, r + 1), uv(s, r + 1)]
            mx = sum(v[0] for v in quad) / 4
            mz = sum(v[2] for v in quad) / 4
            faces.append((quad, uvs, (mx, 0.0, mz)))
    for k in range(2):
        r = 0 if k == 0 else rings
        out = (0.0, -1.0 if (k == 0) == (length > 0) else 1.0, 0.0)
        for s in range(SIDES):
            s1 = (s + 1) % SIDES
            faces.append(([cap[k], ring_v[r][s], ring_v[r][s1]], None, out))

    verts, index, out_faces = [], {}, []
    for cyc, uvs, nrm in faces:
        # clockwise seen from outside: the right-handed cross of the order points inward
        n = cross(sub(cyc[1], cyc[0]), sub(cyc[2], cyc[0]))
        if sum(a * b for a, b in zip(n, nrm)) > 0:
            cyc = cyc[::-1]
            uvs = uvs[::-1] if uvs else None
        if len(cyc) == 4:
            cyc = [cyc[0], cyc[1], cyc[3], cyc[2]]
            uvs = [uvs[0], uvs[1], uvs[3], uvs[2]]
        ids = []
        for v in cyc:
            if v not in index:
                index[v] = len(verts)
                verts.append(v)
            ids.append(index[v])
        ln = math.sqrt(sum(c * c for c in nrm)) or 1.0
        flat = [c for u in (uvs or [(0, 0)] * 4) for c in u] + [0] * (8 - 2 * len(uvs or [(0, 0)] * 4))
        out_faces.append({
            "v": ids + [0] * (4 - len(ids)),
            "n": [max(-127, min(127, int(round(127 * c / ln)))) for c in nrm],
            "flags": (fp.FLAG_QUAD if len(cyc) == 4 else 0) | (fp.FLAG_TEXTURED if uvs else 0),
            "uv": flat, "page": page if uvs else 0, "mat": 0,
        })
    return {"part": p, "verts": verts, "faces": out_faces}


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "assets"))
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    batches = [part_batch(p) for p in range(16)]
    for name, (r, g, b) in (("a", (210, 75, 60)), ("b", (60, 110, 215))):
        # the caps' solid colour: the cloth's
        size = fp.write_vfm(os.path.join(args.out, "mannequin_%s.vfm" % name), batches, make_pages(),
                            [make_palette(r, g, b)], [(r, g, b)])
        print("mannequin_%s.vfm: %d bytes" % (name, size))


if __name__ == "__main__":
    main()
