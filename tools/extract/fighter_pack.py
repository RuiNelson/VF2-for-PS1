#!/usr/bin/env python3
"""Packs a fighter's close-up models and textures into the file the PS1 engine embeds: build/assets/<name>.vfm.

Reads the regions (tools/extract/romset.py) and the texture dump of the machine (tools/oracle/tex_dump.py), and
writes, for each fighter named on the command line, one file in the "VFM1" format (docs/formats/vfm.md):

  * the near level's 16 body parts, and what each wears that swings, cut into batches of at most MAX_BATCH
    vertices (what the engine's scratchpad holds), each part in its own space in millimetres;
  * the textures the polygons use, cut from the texture sheet, put side by side on 4 bpp pages of 256 x 256 texels
    (made smaller by 2 or 4 where they don't fit), and one 16-colour palette for every texture header (the
    arcade's luma table and colour base baked in, at full brightness: the PS1 does the shading);
  * the colours of the polygons that have no texture.

Nothing it writes is committed (build/ is ignored).

Usage: tools/extract/fighter_pack.py lau shun [--pages 4] [--out build/assets]
"""

import argparse
import json
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import arcade_tex   # noqa: E402
import fighters     # noqa: E402

MAX_BATCH = 120          # vertices a batch can have: the scratchpad holds a batch's screen positions and depths
PAGE = 256               # texels a page is wide and tall
FLAG_QUAD, FLAG_TEXTURED, FLAG_DOUBLE = 1, 2, 4
SLOT_NAMES = fighters.PARTS


class Poly:
    __slots__ = ("part", "verts", "normal", "double", "hdr", "texels", "region", "mat", "uv")


def part_polys(rom, fighter):
    """Every polygon of the near level: the 16 parts, then what swings (attached to the part it hangs from)."""
    out = []
    models = [(s, m) for s, m in enumerate(fighter.levels["near"]) if fighters.is_model(m)]
    models += [(w["slot"], w["near"]) for w in fighter.worn if fighters.is_model(w["near"]) and 0 <= w["slot"] < 16]
    for slot, model in models:
        g = fighters.decode(rom, model)
        if g is None:
            continue
        for d in g["polys"]:
            p = Poly()
            p.part = slot
            p.verts = d["v"]
            p.normal = d["normal"]
            p.double = d["double"]
            p.hdr = d["hdr"]
            p.texels = d["texels"]
            out.append(p)
    return out


def newell(verts):
    n = [0.0, 0.0, 0.0]
    for i, a in enumerate(verts):
        b = verts[(i + 1) % len(verts)]
        n[0] += (a[1] - b[1]) * (a[2] + b[2])
        n[1] += (a[2] - b[2]) * (a[0] + b[0])
        n[2] += (a[0] - b[0]) * (a[1] + b[1])
    return n


# ---- Textures -------------------------------------------------------------------------------------------------

class Region:
    """A rectangle of one sheet that some polygons' texture points land in (in texels, as the sheet has them)."""

    def __init__(self, sheet, x0, y0, x1, y1):
        self.sheet, self.x0, self.y0, self.x1, self.y1 = sheet, x0, y0, x1, y1
        self.scale = 1
        self.page = self.ox = self.oy = None

    def overlaps(self, o):
        return self.sheet == o.sheet and self.x0 < o.x1 and o.x0 < self.x1 and self.y0 < o.y1 and o.y0 < self.y1

    def merge(self, o):
        self.x0, self.y0 = min(self.x0, o.x0), min(self.y0, o.y0)
        self.x1, self.y1 = max(self.x1, o.x1), max(self.y1, o.y1)

    @property
    def w(self):
        return self.x1 - self.x0

    @property
    def h(self):
        return self.y1 - self.y0


def poly_region(p):
    h0, _h1, h2, _h3 = p.hdr
    x0, y0 = 32 * (h2 & 0x3F), 32 * ((h2 >> 6) & 0x1F)
    us = [u for u, _v in p.texels]
    vs = [v for _u, v in p.texels]
    ax0, ay0 = x0 + int(math.floor(min(us))), y0 + int(math.floor(min(vs)))
    # (at least one texel each way: a polygon seen edge-on in the texture still has texels)
    return Region((h2 >> 12) & 1, ax0, ay0, max(x0 + int(math.ceil(max(us))), ax0 + 1),
                  max(y0 + int(math.ceil(max(vs))), ay0 + 1))


def merge_regions(polys):
    """The regions the polygons use, those that overlap made one; each polygon gets its region."""
    regions = []
    for p in polys:
        if p.texels:
            p.region = poly_region(p)
            regions.append(p.region)
    merged = []
    for r in regions:
        group = [m for m in merged if m.overlaps(r)]
        for m in group:
            merged.remove(m)
            r.merge(m)
        merged.append(r)
    # (growing one region can make it overlap another: until nothing does)
    again = True
    while again:
        again = False
        for i, a in enumerate(merged):
            for b in merged[i + 1:]:
                if a.overlaps(b):
                    a.merge(b)
                    merged.remove(b)
                    again = True
                    break
            if again:
                break
    for p in polys:
        if p.texels:
            r = poly_region(p)
            p.region = next(m for m in merged if m.overlaps(r))
    return merged


def pack_regions(regions, pages):
    """Puts the regions on `pages` pages of PAGE x PAGE texels, shelf by shelf, the biggest first. A region wider or
    taller than a page is halved (and halved again) first; while they don't all fit, the biggest is halved.
    Returns the number of pages used."""
    for r in regions:
        r.scale = 1
        while r.w // r.scale > PAGE or r.h // r.scale > PAGE:
            r.scale *= 2

    def scaled(r):
        return math.ceil(r.w / r.scale), math.ceil(r.h / r.scale)

    while sum(scaled(r)[0] * scaled(r)[1] for r in regions) > 0.9 * pages * PAGE * PAGE:
        max(regions, key=lambda r: scaled(r)[0] * scaled(r)[1]).scale *= 2
    for attempt in range(40):
        order = sorted(regions, key=lambda r: (-scaled(r)[1], -scaled(r)[0]))
        shelves = []     # [page, y, height, x used]
        used_pages = 0
        ok = True
        for r in order:
            rw, rh = scaled(r)
            for s in shelves:
                if s[2] >= rh and s[3] + rw <= PAGE:
                    r.page, r.ox, r.oy = s[0], s[3], s[1]
                    s[3] += rw
                    break
            else:
                # a new shelf: on the first page that has room under its last shelf
                placed = False
                for pg in range(pages):
                    ys = [s[1] + s[2] for s in shelves if s[0] == pg]
                    y = max(ys) if ys else 0
                    if y + rh <= PAGE:
                        shelves.append([pg, y, rh, rw])
                        r.page, r.ox, r.oy = pg, 0, y
                        placed = True
                        used_pages = max(used_pages, pg + 1)
                        break
                if not placed:
                    ok = False
                    break
        if ok:
            return used_pages
        max(regions, key=lambda r: scaled(r)[0] * scaled(r)[1]).scale *= 2
    raise SystemExit("the textures do not fit on %d pages" % pages)


def material_key(dump, p):
    h0, h1, _h2, h3 = p.hdr
    return (h1 & 0xFF, dump.colour_base((h3 >> 6) & 0x3FF), bool(h0 & 0x2000))


def build_textures(dump, polys, pages):
    """Pages, palettes, and each polygon's material and texture points on its page."""
    regions = merge_regions(polys)
    npages = pack_regions(regions, pages)
    area = sum(math.ceil(r.w / r.scale) * math.ceil(r.h / r.scale) for r in regions)
    print("  %d regions, %d texels on %d pages (halved: %s)" % (
        len(regions), area, npages, sum(r.scale > 1 for r in regions)))

    bitmaps = [bytearray(PAGE * PAGE) for _ in range(npages)]    # a texel's 4 bits, a byte each, until packed
    for r in regions:
        for y in range(math.ceil(r.h / r.scale)):
            sy = r.y0 + min(y * r.scale, r.h - 1)
            row = r.oy * PAGE + y * PAGE
            for x in range(math.ceil(r.w / r.scale)):
                bitmaps[r.page][row + r.ox + x] = dump.texel(r.sheet, r.x0 + min(x * r.scale, r.w - 1), sy)
    page_bytes = []
    for bm in bitmaps:
        out = bytearray(PAGE * PAGE // 2)
        for i in range(0, len(bm), 2):
            out[i // 2] = bm[i] | bm[i + 1] << 4      # (the first texel in the low nibble)
        page_bytes.append(bytes(out))

    cluts, clut_of = [], {}
    solids, solid_of = [], {}
    for p in polys:
        h0, _h1, _h2, h3 = p.hdr
        if p.texels:
            key = material_key(dump, p)
            if key not in clut_of:
                luma_base, cb, trans = key
                colours = []
                for t in range(16):
                    if trans and t == 15:
                        colours.append(0)           # clear: a PS1 palette's zero
                    else:
                        c = arcade_tex.rgb15(dump.texel_colour(t, luma_base, cb))
                        colours.append(c if c else 1)    # (black is not zero: that is clear)
                clut_of[key] = len(cluts)
                cluts.append(colours)
            p.mat = clut_of[key]
            r = p.region
            us, vs = [], []
            for u, v in p.texels:
                h2 = p.hdr[2]
                au = 32 * (h2 & 0x3F) + u - r.x0
                av = 32 * ((h2 >> 6) & 0x1F) + v - r.y0
                pu = r.ox + min(int(round(au / r.scale)), math.ceil(r.w / r.scale) - 1)
                pv = r.oy + min(int(round(av / r.scale)), math.ceil(r.h / r.scale) - 1)
                us.append(max(r.ox, pu))
                vs.append(max(r.oy, pv))
            p.uv = list(zip(us, vs))
            p.region = r.page
        else:
            rgb = dump.solid_colour(dump.colour_base((h3 >> 6) & 0x3FF))
            if rgb not in solid_of:
                solid_of[rgb] = len(solids)
                solids.append(rgb)
            p.mat = solid_of[rgb]
            p.uv = None
            p.region = None
    return page_bytes, cluts, solids


# ---- Meshes ---------------------------------------------------------------------------------------------------

def to_mm(v):
    return tuple(int(round(c * 1000)) for c in v)


def build_meshes(polys):
    """Faces in vertex order for the engine (see docs/formats/vfm.md), cut into batches per part."""
    batches = []
    stats = [0, 0]
    for slot in range(16):
        faces = [p for p in polys if p.part == slot]
        cur = None
        for p in faces:
            if cur is None or len(cur["index"]) + len(p.verts) > MAX_BATCH:
                cur = {"part": slot, "index": {}, "verts": [], "faces": []}
                batches.append(cur)
            nv = len(p.verts)
            cyc = [to_mm(v) for v in p.verts]
            # the polygon's own winding against its stored normal: the order is made clockwise seen from outside
            n = newell(p.verts)
            agree = sum(n[i] * p.normal[i] for i in range(3))
            stats[agree < 0] += 1
            order = list(range(nv))
            if agree > 0:
                order = [0, 2, 1] if nv == 3 else [0, 3, 2, 1]
            cyc = [cyc[i] for i in order]
            uvs = [p.uv[i] for i in order] if p.uv else None
            if nv == 4:
                cyc = [cyc[0], cyc[1], cyc[3], cyc[2]]      # a quad's corners as the GPU takes them: a Z
                uvs = [uvs[0], uvs[1], uvs[3], uvs[2]] if uvs else None
            ids = []
            for c in cyc:
                if c not in cur["index"]:
                    cur["index"][c] = len(cur["verts"])
                    cur["verts"].append(c)
                ids.append(cur["index"][c])
            nx, ny, nz = p.normal
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
            cur["faces"].append({
                "v": ids + [0] * (4 - nv),
                "n": [max(-127, min(127, int(round(127 * c / ln)))) for c in (nx, ny, nz)],
                "flags": (FLAG_QUAD if nv == 4 else 0) | (FLAG_TEXTURED if p.uv else 0) | (FLAG_DOUBLE if p.double else 0),
                "uv": [c for uv in (uvs or [(0, 0)] * 4) for c in uv] + [0] * (8 - 2 * len(uvs or [(0, 0)] * 4)),
                "page": p.region if p.uv else 0,
                "mat": p.mat,
            })
    print("  winding: %d polygons agree with their stored normal, %d do not" % (stats[0], stats[1]))
    return batches


def write_vfm(path, batches, pages, cluts, solids):
    verts, faces, heads = bytearray(), bytearray(), bytearray()
    nv = nf = 0
    for b in batches:
        heads += struct.pack("<BBHHH", b["part"], len(b["verts"]), len(b["faces"]), nv, nf)
        for x, y, z in b["verts"]:
            verts += struct.pack("<4h", x, y, z, 0)
        for f in b["faces"]:
            faces += struct.pack("<4B3bB8BBBH", *f["v"], *f["n"], f["flags"], *[c & 0xFF for c in f["uv"]], f["page"], f["mat"], 0)
        nv += len(b["verts"])
        nf += len(b["faces"])
    body_pages = b"".join(pages)
    body_cluts = b"".join(struct.pack("<16H", *c) for c in cluts)
    body_solid = b"".join(struct.pack("<4B", *c, 0) for c in solids)
    header = 4 + 8 + 8 + 24
    offs, at = [], header
    for blob in (body_pages, body_cluts, body_solid, bytes(heads), bytes(verts), bytes(faces)):
        offs.append(at)
        at += len(blob)
    with open(path, "wb") as f:
        f.write(b"VFM1")
        f.write(struct.pack("<4H", len(batches), nv, nf, 0))
        f.write(struct.pack("<4H", len(cluts), len(solids), len(pages), 0))
        f.write(struct.pack("<6I", *offs))
        for blob in (body_pages, body_cluts, body_solid, bytes(heads), bytes(verts), bytes(faces)):
            f.write(blob)
    return at


def pack(rom, name, args):
    number = fighters.NAMES.index(name)
    fighter = fighters.Fighter(rom, number)
    dump = arcade_tex.Dump(os.path.join(ROOT, "build", "textures", name))
    if dump.fighters[0] != number:
        raise SystemExit("build/textures/%s holds fighter %d: run tools/oracle/tex_dump.py %s" % (name, dump.fighters[0], name))
    polys = part_polys(rom, fighter)
    print("%s: %d polygons" % (name, len(polys)))
    pages, cluts, solids = build_textures(dump, polys, args.pages)
    batches = build_meshes(polys)
    os.makedirs(args.out, exist_ok=True)
    path = os.path.join(args.out, name + ".vfm")
    size = write_vfm(path, batches, pages, cluts, solids)
    print("  %d batches (%d vertices, %d faces), %d palettes, %d solid colours, %d pages: %s, %d bytes" % (
        len(batches), sum(len(b["verts"]) for b in batches), sum(len(b["faces"]) for b in batches),
        len(cluts), len(solids), len(pages), path, size))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("fighters", nargs="+")
    ap.add_argument("--regions", default=os.path.join(ROOT, "build", "regions"))
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "assets"))
    ap.add_argument("--pages", type=int, default=4, help="pages of 256 x 256 texels a fighter may use")
    args = ap.parse_args()
    rom = fighters.Rom(args.regions)
    for n in args.fighters:
        pack(rom, n.lower(), args)


if __name__ == "__main__":
    main()
