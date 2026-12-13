#!/usr/bin/env python3
"""Learns which motions the arcade plays for which input: build/moves/<fighter>.json.

Runs build/oracle/move_log (tools/oracle/move_log.cpp) on a one-player game with the cursor on the fighter. After the
round has started it spends a fixed time on each of a list of inputs (walk, punch, kick, guard, a combo...), standing
still in between, and writes the motions player 1's block says it played during each (in order, with how many frames
each lasted). The fight is on with full energy and a held clock, so the computer's opponent hits back and the
reactions show up as well (the log has player 2's motions too).

    python3 tools/oracle/move_log.py lau shun
"""

import csv
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)

CHEATS_AT = 1300
FIRST_TEST = 1900
SLOT = 140          # frames a test has: its inputs, then standing

# name: script lines (frames: `hold` lines are released at the end of the slot)
TESTS = [
    ("stand", []),
    ("forward", ["hold p1right", "wait 40", "release p1right"]),
    ("back", ["hold p1left", "wait 40", "release p1left"]),
    ("crouch", ["hold p1down", "wait 40", "release p1down"]),
    ("jump", ["press p1up 3"]),
    ("guard", ["hold p1guard", "wait 40", "release p1guard"]),
    ("P", ["press p1punch 3"]),
    ("K", ["press p1kick 3"]),
    ("P+K", ["press p1punch+p1kick 3"]),
    ("PP", ["press p1punch 3", "wait 7", "press p1punch 3"]),
    ("PPP", ["press p1punch 3", "wait 7", "press p1punch 3", "wait 7", "press p1punch 3"]),
    ("PK", ["press p1punch 3", "wait 7", "press p1kick 3"]),
    ("PPK", ["press p1punch 3", "wait 7", "press p1punch 3", "wait 7", "press p1kick 3"]),
    ("PPPK", ["press p1punch 3", "wait 7", "press p1punch 3", "wait 7", "press p1punch 3", "wait 7", "press p1kick 3"]),
    ("KK", ["press p1kick 3", "wait 9", "press p1kick 3"]),
    ("KKK", ["press p1kick 3", "wait 9", "press p1kick 3", "wait 9", "press p1kick 3"]),
    ("f+P", ["hold p1right", "wait 3", "press p1punch 3", "release p1right"]),
    ("f+K", ["hold p1right", "wait 3", "press p1kick 3", "release p1right"]),
    ("b+P", ["hold p1left", "wait 3", "press p1punch 3", "release p1left"]),
    ("b+K", ["hold p1left", "wait 3", "press p1kick 3", "release p1left"]),
    ("d+P", ["hold p1down", "wait 3", "press p1punch 3", "release p1down"]),
    ("d+K", ["hold p1down", "wait 3", "press p1kick 3", "release p1down"]),
    ("u+P", ["hold p1up", "wait 3", "press p1punch 3", "release p1up"]),
    ("u+K", ["hold p1up", "wait 3", "press p1kick 3", "release p1up"]),
    ("f+f+P", ["press p1right 3", "wait 3", "hold p1right", "wait 3", "press p1punch 3", "release p1right"]),
    ("f+f+K", ["press p1right 3", "wait 3", "hold p1right", "wait 3", "press p1kick 3", "release p1right"]),
    ("f+P+K", ["hold p1right", "wait 3", "press p1punch+p1kick 3", "release p1right"]),
    ("d+P+K", ["hold p1down", "wait 3", "press p1punch+p1kick 3", "release p1down"]),
    ("b+P+K", ["hold p1left", "wait 3", "press p1punch+p1kick 3", "release p1left"]),
    ("f+f+P+K", ["press p1right 3", "wait 3", "hold p1right", "wait 3", "press p1punch+p1kick 3", "release p1right"]),
    ("d+d+P", ["press p1down 3", "wait 3", "hold p1down", "wait 3", "press p1punch 3", "release p1down"]),
    ("d+d+K", ["press p1down 3", "wait 3", "hold p1down", "wait 3", "press p1kick 3", "release p1down"]),
    ("f,d,df+P", ["press p1right 3", "press p1down 3", "press p1down+p1right 3", "press p1punch 3"]),
    ("f,d,df+K", ["press p1right 3", "press p1down 3", "press p1down+p1right 3", "press p1kick 3"]),
    ("b,d,db+P", ["press p1left 3", "press p1down 3", "press p1down+p1left 3", "press p1punch 3"]),
    ("b,d,db+K", ["press p1left 3", "press p1down 3", "press p1down+p1left 3", "press p1kick 3"]),
    ("P+G", ["press p1punch+p1guard 3"]),
    ("K+G", ["press p1kick+p1guard 3"]),
    ("f+P+G", ["hold p1right", "wait 3", "press p1punch+p1guard 3", "release p1right"]),
    ("f+K+G", ["hold p1right", "wait 3", "press p1kick+p1guard 3", "release p1right"]),
    ("b+P+G", ["hold p1left", "wait 3", "press p1punch+p1guard 3", "release p1left"]),
    ("b+K+G", ["hold p1left", "wait 3", "press p1kick+p1guard 3", "release p1left"]),
]


# The select screen's cursor in a two-player game: presses to the right (+) or left (-) from Akira, for each side
VS_CURSOR = {"lau": 2, "shun": -1}
VS_OTHER = {"lau": "shun", "shun": "lau"}   # the other side is on the other of the two, standing still


def build_script(name):
    """A two-player game, both on the cursor's fighter and its opposite, then the tests as player 1."""
    def cursor(side, who):
        n = VS_CURSOR[who]
        return ["press %s%s 4\nwait 20" % (side, "right" if n > 0 else "left")] * abs(n)
    lines = ["at 1000"] + ["press coin1 6\nwait 20"] * 4 + ["wait 40", "press start1 6", "wait 30", "press start2 6", "wait 60"]
    lines += cursor("p1", name) + ["press p1punch 4", "wait 10"] + cursor("p2", VS_OTHER[name]) + ["press p2punch 4"]
    lines.append("at %d" % FIRST_TEST)
    for i, (_t, steps) in enumerate(TESTS):
        lines.append("at %d" % (FIRST_TEST + i * SLOT))
        lines.extend(steps)
        lines.append("release p1right+p1left+p1up+p1down+p1guard+p1punch+p1kick")
    path = os.path.join(ROOT, "build", "oracle", "scripts", "moves_%s.txt" % name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")
    return path


def run(name):
    script = build_script(name)
    last = FIRST_TEST + len(TESTS) * SLOT
    out = os.path.join(ROOT, "build", "moves", name + ".csv")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    tool = os.path.join(ROOT, "build", "oracle", "move_log")
    subprocess.run([tool, os.path.join(ROOT, "OriginalROM", "vf2.zip"), script, str(CHEATS_AT), str(last), out, "--cheats"],
                   check=True)
    rows = list(csv.DictReader(open(out)))
    by_frame = {int(r["frame"]): r for r in rows}
    result = {}
    for i, (test, _steps) in enumerate(TESTS):
        t0 = FIRST_TEST + i * SLOT
        seq = []
        for side in "01":
            runs, prev, start = [], None, t0
            for f in range(t0, t0 + SLOT):
                r = by_frame.get(f)
                if not r:
                    continue
                m = int(r["motion" + side])
                if m != prev:
                    if prev is not None:
                        runs.append([prev, f - start])
                    prev, start = m, f
            if prev is not None:
                runs.append([prev, t0 + SLOT - start])
            seq.append(runs)
        result[test] = {"p1": seq[0], "p2": seq[1], "x0": by_frame[t0]["x0"], "x1": by_frame[t0 + SLOT - 1]["x0"]}
    path = os.path.join(ROOT, "build", "moves", name + ".json")
    json.dump(result, open(path, "w"), indent=1)
    return result


if __name__ == "__main__":
    for n in sys.argv[1:] or ["lau", "shun"]:
        res = run(n.lower())
        print(n)
        for test, v in res.items():
            print("  %-10s %s" % (test, " ".join("%d:%d" % (m, c) for m, c in v["p1"])))
