#!/usr/bin/env python3
"""Checks tools/analysis/tgp_emu.py against the real machine, frame by frame.

For each file written by pose_probe (build/oracle/pose_probe), the TGP is started from the machine's own state at the
start of the frame, fed every word the i960 sent it (with the angle ring's writes in their places), and what it
answers is compared word for word with what the i960 read back. The limb tables the TGP wrote into buffer RAM
(words 0x3A00 and up) are compared at the end, but for the position words the i960 writes itself.

Function 0x4A (a model's polygon list read from buffer RAM) is left out of the verdict: it reads data the i960
writes into buffer RAM outside the angle ring, which this replay does not carry. No pose function reads it.

    python3 tools/oracle/replay_check.py build/oracle/probe/f0*.bin
"""

import bisect
import collections
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "analysis"))
sys.path.insert(0, HERE)
import probe_file   # noqa: E402
import tgp_emu      # noqa: E402

IGNORED = {0x4A}
RING = 0x3800
TABLES = (0x3A00, 0x3B00)   # the limb tables, one per side: 12 words per part, the last three a position


def i960_owned(word):
    """Position words of the tables (the hips' and waist's height, for one) are written by the i960 itself."""
    return word >= TABLES[0] and (word - TABLES[word >= TABLES[1]]) % 12 >= 9


def replay(frame):
    """Run one frame; returns (the TGP, [(function, got, expected)] per word read back)."""
    t = tgp_emu.Tgp()
    t.load_state(frame.tgp_state)
    t.buffer = list(frame.buffer_start)
    t.fifo, t.fifo_at, t.out = list(frame.fifo_in), 0, list(frame.fifo_out)
    starts = []
    step = t.step

    def hooked():   # the command word is in b once the dispatcher's read (0x35) has retired
        at = t.pc
        step()
        if at == 0x35:
            starts.append(((t.b >> 23) & 0xFF, len(t.out)))
    t.step = hooked
    t.run()
    expected = []
    for kind, value in frame.events:
        what = kind & 0xFF
        if what == 3:
            t.buffer[RING + (kind >> 8)] = value
        elif what == 0:
            t.send([value])
        elif what == 1:
            expected.append(value)
    at = [s[1] for s in starts]
    results = []
    for i, want in enumerate(expected):
        j = bisect.bisect_right(at, i) - 1
        got = t.out[i] if i < len(t.out) else None
        results.append((starts[j][0] if j >= 0 else -1, got, want))
    return t, results


def main(paths):
    bad = collections.Counter()
    good = 0
    tables = 0
    for path in paths:
        frame = probe_file.Frame(path)
        t, results = replay(frame)
        for fn, got, want in results:
            if got == want:
                good += 1
            else:
                bad[fn] += 1
        tables += sum(1 for i in range(0x400) if t.buffer[RING + i] != frame.window_end[i] and not i960_owned(RING + i))
    wrong = sum(n for fn, n in bad.items() if fn not in IGNORED)
    print("%d frames: %d words read back match; %d do not (%d in ignored functions: %s); %d table words differ" % (
        len(paths), good, sum(bad.values()), sum(bad.values()) - wrong,
        ", ".join("0x%02X" % fn for fn in sorted(IGNORED & set(bad))) or "-", tables))
    for fn, n in sorted(bad.items()):
        if fn not in IGNORED:
            print("  function 0x%02X: %d words wrong" % (fn, n))
    return 1 if wrong or tables else 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    sys.exit(main(sys.argv[1:]))
