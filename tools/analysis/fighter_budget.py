#!/usr/bin/env python3
"""Polygon budget of the arcade game's fighters: counts only, no geometry is written.

Reads the regions written by tools/extract/romset.py and, for each fighter record, counts the
polygons of its 16 body parts at the three detail levels the record lists (+00 near, +34 and +44
further away). Table and record layout: extern/vf2-recomp/src/machine/random_fighter.cpp.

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
