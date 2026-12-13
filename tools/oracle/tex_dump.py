#!/usr/bin/env python3
"""Has the arcade load a fighter's textures, and saves what colours them: build/textures/<fighter>/.

Runs build/oracle/tex_dump (tools/oracle/tex_dump.cpp) on a one-player game with the cursor on the fighter, as
player 1, and writes the texture sheets, luma RAM, palette RAM and colour translation tables once the fight is on.
tools/extract/textures.py turns them into the PS1's textures.

    python3 tools/oracle/tex_dump.py lau shun
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, HERE)
import pose_bake   # noqa: E402  (its select_script: the stock script with the cursor moved)

FIGHT_FRAME = 2300   # as pose_bake: a fight is on and the fighters' textures are in


def dump(name):
    out = os.path.join(ROOT, "build", "textures", name)
    script = pose_bake.select_script(name)
    tool = os.path.join(ROOT, "build", "oracle", "tex_dump")
    subprocess.run([tool, os.path.join(ROOT, "OriginalROM", "vf2.zip"), script, str(FIGHT_FRAME), out], check=True)
    return out


if __name__ == "__main__":
    for n in sys.argv[1:] or ["lau", "shun"]:
        dump(n.lower())
