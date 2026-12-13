#!/usr/bin/env python3
"""Serve the model viewer: a fighter's parts, its skeleton, and a motion's frames, as JSON.

    python3 tools/view/serve.py            (then open http://localhost:8000/)

Reads build/regions (write them first with tools/extract/romset.py) and never writes anything. The page it
serves is tools/view/viewer.html; the pose comes from tools/view/pose.py. See tools/view/README.md.

Endpoints:
    /                                  the viewer
    /api/fighters                      the fighters' names and levels
    /api/model?fighter=&level=         the parts' triangles, the skeleton, and what swings from what
    /api/motions?fighter=              every motion's number, length and whether its arcade pose is baked
    /api/motion?fighter=&motion=&mode=         every frame's part matrices (mode arcade: the poses the arcade makes,
                                               read from build/poses; rest: the parts as modelled) and the channels
"""

import argparse
import csv
import json
import os
import socket
import sys
import webbrowser
from functools import lru_cache
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "extract"))
sys.path.insert(0, HERE)

import fighters   # noqa: E402  (tools/extract: the models)
import pose       # noqa: E402  (this folder: the motions and the skeleton)

LEVELS = ("near", "mid", "far")
ROM = None


def rom():
    global ROM
    if ROM is None:
        ROM = fighters.Rom(os.path.join(ROOT, "build", "regions"))
    return ROM


@lru_cache(maxsize=64)
def model(fighter, level):
    """A fighter's parts as triangles, each in its own space, and the skeleton that places them."""
    r = rom()
    number = fighters.NAMES.index(fighter)
    f = fighters.Fighter(r, number)
    if level not in LEVELS or f.levels[level] is None:
        raise ValueError(f"{fighter} has no {level} models")
    record = r.u32(fighters.RECORDS + 4 * number)

    parts = []
    for slot, m in enumerate(f.levels[level]):
        if not fighters.is_model(m):
            continue
        g = fighters.decode(r, m)
        if not g:
            continue
        parts.append({"name": fighters.PARTS[slot], "slot": slot, "worn": False, "triangles": triangles(g),
                      "quads": quads(g)})
    for i, w in enumerate(f.worn):
        m = w[level]
        if not fighters.is_model(m):
            continue
        g = fighters.decode(r, m)
        if not g:
            continue
        slot = w["slot"] if 0 <= w["slot"] < 16 else 0
        parts.append({"name": f"worn{i:02d}_from_{fighters.PARTS[slot]}", "slot": slot, "worn": True,
                      "triangles": triangles(g), "quads": quads(g)})
    return {
        "fighter": fighter,
        "level": level,
        "record": record,
        "skeleton": pose.skeleton(r.data, record),
        "parents": list(pose.PARENTS),
        "part_names": list(pose.PART_NAMES),
        "parts": parts,
    }


def quads(g):
    """How many of a model's polygons are quads (triangles() splits each into two)."""
    return sum(len(poly["v"]) == 4 for poly in g["polys"])


def triangles(g):
    """A model's polygons as one flat list of triangle corners: [x, y, z, ...] for GL_TRIANGLES."""
    out = []
    for poly in g["polys"]:
        v = poly["v"]
        corners = (v[0], v[1], v[2]) if len(v) == 3 else (v[0], v[1], v[2], v[0], v[2], v[3])
        for c in corners:
            out.extend(c)
    return out


def fighter_motions(fighter):
    """The motion numbers that belong to a fighter, as far as they are known: its basic-moves table (the record's
    +14: u16 motion numbers, up to the next fighter's table; entries that are not motion numbers are dropped), the
    motions the arcade was seen to play for it (build/moves/<fighter>.csv, tools/oracle/move_log.py) and the ones
    baked for it. The move programs, which hold the rest, are not decoded yet (docs/formats/motions.md)."""
    r = rom()
    tables = sorted({r.u32(r.u32(fighters.RECORDS + 4 * n) + 0x14) for n in range(len(fighters.NAMES))})
    at = r.u32(r.u32(fighters.RECORDS + 4 * fighters.NAMES.index(fighter)) + 0x14)
    nxt = [t for t in tables if t > at]
    size = (nxt[0] - at) if nxt else 0x150
    found = set()
    for k in range(size // 2):
        n = pose.u16(r.data, at + 2 * k)
        if 1 <= n <= pose.MOTION_COUNT:
            found.add(n)
    log = os.path.join(ROOT, "build", "moves", fighter + ".csv")
    if os.path.exists(log):
        with open(log) as f:
            for row in csv.DictReader(f):
                for key in ("motion0", "motion1"):
                    if 1 <= int(row[key]) <= pose.MOTION_COUNT:
                        found.add(int(row[key]))
    path = os.path.join(ROOT, "build", "poses", fighter + ".pbk")
    have = set(baked(fighter).index) if os.path.exists(path) else set()
    return sorted(found | have), have


def motion_list(fighter):
    """The fighter's motions: number, length, and whether the arcade's pose for it is baked."""
    r = rom()
    numbers, have = fighter_motions(fighter)
    return [{"n": n, "frames": pose.Motion(r.data, n).frames, "baked": n in have} for n in numbers]


class NotBaked(Exception):
    pass


BAKED = {}


def baked(fighter):
    """build/poses/<fighter>.pbk, opened again when it is rewritten."""
    path = os.path.join(ROOT, "build", "poses", fighter + ".pbk")
    if not os.path.exists(path):
        raise NotBaked(f"no baked poses for {fighter}: python3 tools/oracle/pose_bake.py --fighter {fighter}")
    stamp = os.stat(path).st_mtime_ns
    if fighter not in BAKED or BAKED[fighter][0] != stamp:
        BAKED[fighter] = (stamp, pose.Baked(path))
    return BAKED[fighter][1]


@lru_cache(maxsize=32)
def motion(fighter, number, mode, stamp):
    r = rom()
    record = r.u32(fighters.RECORDS + 4 * fighters.NAMES.index(fighter))
    m = pose.Motion(r.data, number)
    if mode == "arcade":
        b = baked(fighter)
        if number not in b.index:
            raise NotBaked(f"motion {number} is not in build/poses/{fighter}.pbk (it has {len(b.index)} motions): "
                           f"python3 tools/oracle/pose_bake.py --fighter {fighter} --motions {number}")
        poses, space = b.poses(number), "world"
    else:
        poses, space = [pose.rest_pose(r.data, record)] * m.frames, "model"
    return {
        "fighter": fighter,
        "motion": number,
        "frames": m.frames,
        "mode": mode,
        "space": space,
        "poses": poses,
        "channels": pose.channels(m),
        "triples": list(pose.TRIPLES),
    }


def motion_request(fighter, number, mode):
    """The cache key includes the baked file's time, so a re-bake shows up without restarting the server."""
    path = os.path.join(ROOT, "build", "poses", fighter + ".pbk")
    stamp = os.stat(path).st_mtime_ns if mode == "arcade" and os.path.exists(path) else 0
    return motion(fighter, number, mode, stamp)


class Handler(BaseHTTPRequestHandler):
    server_version = "vf2view"

    def log_message(self, fmt, *args):
        pass    # (the viewer asks for a motion on every change: keep the console quiet)

    def send(self, body, kind="application/json"):
        data = body if isinstance(body, bytes) else json.dumps(body, separators=(",", ":")).encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def fail(self, status, text):
        data = text.encode()
        self.send_response(status)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        url = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(url.query).items()}
        try:
            if url.path in ("/", "/index.html"):
                with open(os.path.join(HERE, "viewer.html"), "rb") as f:
                    self.send(f.read(), "text/html; charset=utf-8")
            elif url.path == "/api/fighters":
                self.send({"names": list(fighters.NAMES), "levels": list(LEVELS)})
            elif url.path == "/api/model":
                self.send(model(q.get("fighter", "akira"), q.get("level", "near")))
            elif url.path == "/api/motions":
                self.send(motion_list(q.get("fighter", "akira")))
            elif url.path == "/api/motion":
                self.send(motion_request(q.get("fighter", "akira"), int(q.get("motion", 1)), q.get("mode", "arcade")))
            else:
                self.fail(404, "not found")
        except NotBaked as e:
            self.fail(404, str(e))
        except (ValueError, KeyError, IndexError) as e:
            self.fail(400, str(e))
        except FileNotFoundError:
            self.fail(500, "build/regions is missing: run tools/extract/romset.py first")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", type=int, default=8000, help="0 picks a free one")
    ap.add_argument("--open", action="store_true", help="open the viewer in a browser")
    args = ap.parse_args()

    if not os.path.exists(os.path.join(ROOT, "build", "regions", "polygons.bin")):
        sys.exit("build/regions is missing: run tools/extract/romset.py first")

    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    port = server.server_address[1]
    url = f"http://127.0.0.1:{port}/"
    print(f"VF2 model viewer: {url}  (Ctrl-C to stop)")
    if args.open:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
