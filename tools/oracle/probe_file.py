"""Reader for the files tools/oracle/pose_probe.cpp writes (see the header of that file)."""

import struct


def parse_fifos(blob):
    """The machine's "fifos" section: per FIFO a queue of values, a queue of extras and two flags."""
    at = 0
    fifos = []
    for _ in range(2):
        queues = []
        for _ in range(2):
            n = struct.unpack_from("<Q", blob, at)[0]
            at += 8
            queues.append(list(struct.unpack_from("<%dI" % n, blob, at)))
            at += 4 * n
        at += 2
        fifos.append(queues[0] + queues[1])
    return fifos


class Frame:
    def __init__(self, path):
        with open(path, "rb") as f:
            d = f.read()
        if d[:4] != b"PRB3":
            raise ValueError("%s is not a pose probe file" % path)
        at = 4

        def block(item):
            nonlocal at
            n = struct.unpack_from("<I", d, at)[0]
            at += 4
            size = n * item
            out = d[at:at + size]
            at += size
            return out
        self.tgp_state = block(1)
        self.fifo_in, self.fifo_out = parse_fifos(block(1))
        self.buffer_start = list(struct.unpack("<%dI" % 0x8000, block(4)))
        self.blocks = [block(1), block(1)]
        self.window_end = list(struct.unpack("<%dI" % 0x400, block(4)))
        n = struct.unpack_from("<I", d, at)[0]
        at += 4
        ev = struct.unpack_from("<%dI" % (2 * n), d, at)
        self.events = [(ev[2 * i], ev[2 * i + 1]) for i in range(n)]
