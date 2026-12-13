#!/usr/bin/env python3
"""Draws a packed fighter (build/assets/<name>.vfm) in a baked pose, the way the PS1 engine does, into a PNG.

A check of the packed data without the console: the same vertices, faces, texture points, palettes and winding the
engine reads, drawn painter's-style with affine texture mapping and flat lighting. The pose comes from
build/poses/<name>.pbk (tools/oracle/pose_bake.py).

    python3 tools/view/preview.py lau --motion 1226 --frame 1 --out build/preview_lau.png [--yaw 0] [--size 480]
"""

import argparse
import math
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools", "extract"))
import arcade_tex   # noqa: E402
import pose         # noqa: E402


class Vfm:
    def __init__(self, path):
        d = open(path, "rb").read()
        assert d[:4] == b"VFM1"
        nb, nv, nf, _ = struct.unpack_from("<4H", d, 4)
        ncl, nso, npg, _ = struct.unpack_from("<4H", d, 12)
        offs = struct.unpack_from("<6I", d, 20)
        self.pages = [d[offs[0] + 32768 * i: offs[0] + 32768 * (i + 1)] for i in range(npg)]
        self.cluts = [struct.unpack_from("<16H", d, offs[1] + 32 * i) for i in range(ncl)]
        self.solids = [struct.unpack_from("<4B", d, offs[2] + 4 * i)[:3] for i in range(nso)]
        self.batches = [struct.unpack_from("<BBHHH", d, offs[3] + 8 * i) for i in range(nb)]
        self.verts = [struct.unpack_from("<4h", d, offs[4] + 8 * i)[:3] for i in range(nv)]
        self.faces = []
        for i in range(nf):
            r = struct.unpack_from("<4B3bB8BBBH", d, offs[5] + 20 * i)
            self.faces.append({"v": r[0:4], "n": r[4:7], "flags": r[7], "uv": r[8:16], "page": r[16], "mat": r[17]})

    def texel(self, page, u, v):
        b = self.pages[page][v * 128 + u // 2]
        return (b >> 4) & 15 if u & 1 else b & 15


def part_matrices(name, motion, frame):
    path = os.path.join(ROOT, "build", "poses", name + ".pbk")
    if not os.path.exists(path):
        raise SystemExit("no baked poses for %s: python3 tools/oracle/pose_bake.py --fighter %s" % (name, name))
    baked = pose.Baked(path)
    if motion not in baked.index:
        have = sorted(baked.index)
        raise SystemExit("motion %d is not in %s (it has %d: %s): python3 tools/oracle/pose_bake.py --fighter %s --motions %d" % (
            motion, os.path.basename(path), len(have), ", ".join(map(str, have[:12])) + (" ..." if len(have) > 12 else ""),
            name, motion))
    frames = baked.poses(motion)
    if not 1 <= frame <= len(frames):
        raise SystemExit("motion %d has frames 1 to %d" % (motion, len(frames)))
    rows = frames[frame - 1]
    out = []
    for m in rows:
        # arcade world (y up, facing +z) to the PS1's (y down, facing -z): a half turn about x; metres to millimetres
        out.append(((m[0], m[1], m[2], m[3] * 1000), (-m[4], -m[5], -m[6], -m[7] * 1000), (-m[8], -m[9], -m[10], -m[11] * 1000)))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("fighter")
    ap.add_argument("--motion", type=int, default=1226)
    ap.add_argument("--frame", type=int, default=1)
    ap.add_argument("--yaw", type=float, default=0.0, help="degrees")
    ap.add_argument("--size", type=int, default=480)
    ap.add_argument("--out")
    args = ap.parse_args()
    vfm = Vfm(os.path.join(ROOT, "build", "assets", args.fighter + ".vfm"))
    mats = part_matrices(args.fighter, args.motion, args.frame)
    W = H = args.size
    img = [[(40, 44, 52)] * W for _ in range(H)]
    zb = [[1e9] * W for _ in range(H)]
    yaw = math.radians(args.yaw)
    cy_, sy_ = math.cos(yaw), math.sin(yaw)
    focal, dist = 2.6 * W, 4200.0
    light = (0.35, 0.55, -0.75)
    ll = math.sqrt(sum(c * c for c in light))
    light = tuple(c / ll for c in light)

    tris = []
    for slot, nv, nfaces, v0, f0 in vfm.batches:
        m = mats[slot]
        sv = []
        for vx, vy, vz in vfm.verts[v0:v0 + nv]:
            x = m[0][0] * vx + m[0][1] * vy + m[0][2] * vz + m[0][3]
            y = m[1][0] * vx + m[1][1] * vy + m[1][2] * vz + m[1][3]
            z = m[2][0] * vx + m[2][1] * vy + m[2][2] * vz + m[2][3]
            x, z = cy_ * x + sy_ * z, -sy_ * x + cy_ * z    # the fighter turned about its up axis
            y += 900                                         # the hips are a metre up: centre the figure
            z += dist
            sv.append((W / 2 + focal * x / z, H * 0.55 + focal * y / z, z))
        for f in vfm.faces[f0:f0 + nfaces]:
            quad = f["flags"] & 1
            ids = f["v"][:4 if quad else 3]
            p = [sv[i] for i in ids]
            cross = (p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[1][1] - p[0][1]) * (p[2][0] - p[0][0])
            if cross <= 0 and not f["flags"] & 4:
                continue
            # lighting: the normal in the part's space, to the world
            nx, ny, nz = (c / 127 for c in f["n"])
            wx = m[0][0] * nx + m[0][1] * ny + m[0][2] * nz
            wy = m[1][0] * nx + m[1][1] * ny + m[1][2] * nz
            wz = m[2][0] * nx + m[2][1] * ny + m[2][2] * nz
            wx, wz = cy_ * wx + sy_ * wz, -sy_ * wx + cy_ * wz
            shade = 0.45 + 0.55 * max(0.0, wx * light[0] + wy * light[1] + wz * light[2])
            z = sum(q[2] for q in p) / len(p)
            tris.append((z, p, f, shade, quad))
    tris.sort(key=lambda t: -t[0])
    for _z, p, f, shade, quad in tris:
        pieces = [(0, 1, 2)] + ([(1, 2, 3)] if quad else [])
        for a, b, c in pieces:
            A, B, C = p[a], p[b], p[c]
            area = (B[0] - A[0]) * (C[1] - A[1]) - (B[1] - A[1]) * (C[0] - A[0])
            if abs(area) < 1e-6:
                continue
            minx, maxx = int(max(0, min(A[0], B[0], C[0]))), int(min(W - 1, max(A[0], B[0], C[0])))
            miny, maxy = int(max(0, min(A[1], B[1], C[1]))), int(min(H - 1, max(A[1], B[1], C[1])))
            for y in range(miny, maxy + 1):
                for x in range(minx, maxx + 1):
                    px, py = x + 0.5, y + 0.5
                    w0 = ((B[0] - px) * (C[1] - py) - (B[1] - py) * (C[0] - px)) / area
                    w1 = ((C[0] - px) * (A[1] - py) - (C[1] - py) * (A[0] - px)) / area
                    w2 = 1 - w0 - w1
                    if w0 < -1e-6 or w1 < -1e-6 or w2 < -1e-6:
                        continue
                    if f["flags"] & 2:
                        uv = f["uv"]
                        u = w0 * uv[2 * a] + w1 * uv[2 * b] + w2 * uv[2 * c]
                        v = w0 * uv[2 * a + 1] + w1 * uv[2 * b + 1] + w2 * uv[2 * c + 1]
                        t = vfm.texel(f["page"], min(255, max(0, int(u))), min(255, max(0, int(v))))
                        col = vfm.cluts[f["mat"]][t]
                        if col == 0:
                            continue
                        r, g, bl = (col & 31) << 3, (col >> 5 & 31) << 3, (col >> 10 & 31) << 3
                    else:
                        r, g, bl = vfm.solids[f["mat"]]
                    img[y][x] = (min(255, int(r * shade)), min(255, int(g * shade)), min(255, int(bl * shade)))
    out = args.out or os.path.join(ROOT, "build", "preview_%s.png" % args.fighter)
    arcade_tex.write_png(out, W, H, img)
    print("written", out)


if __name__ == "__main__":
    main()
