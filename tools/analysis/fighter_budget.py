#!/usr/bin/env python3
"""Polygon budget of the arcade game's fighters: counts only, no geometry is written.

Reads the regions written by tools/extract/romset.py and, for each fighter record, counts the
polygons of its 16 body parts at the three detail levels the record lists (+00 near, +34 and +44
further away). Table and record layout: extern/vf2-recomp/src/machine/random_fighter.cpp.

Also counts, at the near level, how many polygons are textured and the distinct texture
rectangles their headers point at (their total area in texels), for player 1's side.

Usage: tools/analysis/fighter_budget.py [--regions build/regions]
"""

import argparse
import os
import struct

RECORDS = 0x0200620C   # u32 per fighter number: its record
MODELS = 0x020E0004    # 16 bytes per model id: +8 object address, +12 polygon count (low 16 bits)
N_FIGHTERS = 13        # the base costumes (13 on are second costumes)
LEVELS = {"near": 0x00, "mid": 0x34, "far": 0x44}


def main() -> None:
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--regions", default=os.path.join(root, "build", "regions"))
    args = ap.parse_args()
    load = lambda n: open(os.path.join(args.regions, n + ".bin"), "rb").read()
    prog, data, poly = load("maincpu"), load("main_data"), load("polygons")
    tex = load("textures")

    def rd(addr: int) -> int:
        if addr >= 0x02000000:
            return struct.unpack_from("<I", data, addr - 0x02000000)[0]
        return struct.unpack_from("<I", prog, addr)[0]

    def count(model: int):
        """(drawn polygons, quads, triangles) of a model id, or None if it isn't in polygon ROM."""
        oba = rd(MODELS + 16 * model + 8)
        limit = rd(MODELS + 16 * model + 12) & 0xFFFF or 0xFFFFF
        if not oba & 0x00800000 or oba & 0x01000000:
            return None
        at = (oba & 0x7FFFFF) * 4 + 6 * 4
        drawn = quads = tris = 0
        for _ in range(limit):
            attr = struct.unpack_from("<I", poly, at)[0]
            if attr & 3 == 0:
                break
            if (attr >> 8) & 3:
                drawn += 1
                if attr & 1:
                    quads += 1
                else:
                    tris += 1
            at += 10 * 4
        return drawn, quads, tris

    def textured(model: int, rects: set):
        """(textured polygons, polygons) of a model, walking its texture headers as the geometrizer does."""
        oba = rd(MODELS + 16 * model + 8)
        limit = rd(MODELS + 16 * model + 12) & 0xFFFF or 0xFFFFF
        tha = rd(MODELS + 16 * model + 4)
        if not oba & 0x00800000 or oba & 0x01000000 or tha & 0x00800000:
            return 0, 0
        at = (oba & 0x7FFFFF) * 4 + 6 * 4
        n_tex = n = 0
        for _ in range(limit):
            attr = struct.unpack_from("<I", poly, at)[0]
            if attr & 3 == 0:
                break
            if (attr >> 8) & 3:
                n += 1
                h0, _h1, h2 = struct.unpack_from("<3H", tex, (tha & 0x7FFFFF) * 2)
                if h0 & 0x4000:
                    n_tex += 1
                    w, h = 32 << (h0 & 7), 32 << ((h0 >> 3) & 7)
                    rects.add(((h2 >> 12) & 1, 32 * (h2 & 0x3F), 32 * ((h2 >> 6) & 0x1F), w, h))
            tho = (attr >> 12) & 0x1F
            tha += 4 * (tho - 32 if tho & 0x10 else tho)
            at += 10 * 4
        return n_tex, n

    print("textures, near level (player 1's side):")
    for f in range(N_FIGHTERS):
        rec = rd(RECORDS + 4 * f)
        parts = rd(rec)
        rects, t_all, n_all = set(), 0, 0
        for s in range(16):
            m = rd(parts + 4 * s)
            if m and m < 0x2000:
                t, n = textured(m, rects)
                t_all, n_all = t_all + t, n_all + n
        # texels covered: the union of the rectangles, in the sheets' 32x32 tiles (headers overlap)
        tiles = {(sh, tx, ty) for sh, x, y, w, h in rects
                 for ty in range(y // 32, (y + h) // 32) for tx in range(x // 32, (x + w) // 32)}
        area = 32 * 32 * len(tiles)
        print(f"  {f:>2}: {t_all}/{n_all} polygons textured ({100 * t_all // max(n_all, 1)}%), "
              f"{len(rects)} texture rects, {area} texels covered ({area // 2048} KB at 4 bpp)")
    print()

    print(f"{'fighter':>7}  " + "  ".join(f"{k:>18}" for k in LEVELS) + "   (polygons: quads+triangles)")
    totals = {k: [] for k in LEVELS}
    for f in range(N_FIGHTERS):
        rec = rd(RECORDS + 4 * f)
        cells = []
        for name, off in LEVELS.items():
            parts = rd(rec + off)
            if not parts:
                cells.append(f"{'-':>18}")
                continue
            d = q = t = 0
            for s in range(16):
                m = rd(parts + 4 * s)
                if not m or m >= 0x2000:
                    continue
                c = count(m)
                if c:
                    d, q, t = d + c[0], q + c[1], t + c[2]
            totals[name].append(d)
            cells.append(f"{d:>6} ({q:>4}+{t:>4})")
        print(f"{f:>7}  " + "  ".join(cells))
    for name, v in totals.items():
        if v:
            print(f"{name}: min {min(v)}, max {max(v)}, mean {sum(v) / len(v):.0f}")


if __name__ == "__main__":
    main()
