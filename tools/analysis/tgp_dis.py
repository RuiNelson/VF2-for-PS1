#!/usr/bin/env python3
"""Disassembler for the TGP's program (Fujitsu MB86233), read from the user's ROM.

The i960 uploads the TGP's program at boot: 3802 words, found byte for byte at 0x3E90 in the main program ROM
(`build/regions/maincpu.bin`). Nothing of it is stored in this repository.

The decoding follows MAME's core as ported in extern/vf2-recomp/src/core/mb86233.cpp (BSD-3-Clause, Olivier
Galibert): one word per instruction, an optional ALU operation running beside a move, 32-bit registers, a custom
float format shared with IEEE single for the values this program uses.

    python3 tools/analysis/tgp_dis.py                  # the whole listing
    python3 tools/analysis/tgp_dis.py 0x100 0x140      # a range of word addresses
    python3 tools/analysis/tgp_dis.py --functions      # the function table: command number -> entry address
"""

import argparse
import os
import struct
import sys

PROGRAM_AT = 0x3E90
PROGRAM_WORDS = 3802

ALU = {
    0x00: "", 0x01: "andd", 0x02: "orad", 0x03: "eord", 0x04: "notd", 0x05: "fcpd", 0x06: "fadd", 0x07: "fsbd",
    0x08: "fml", 0x09: "fmsd", 0x0A: "fmrd", 0x0B: "fabd", 0x0C: "fsmd", 0x0D: "fspd", 0x0E: "cxfd", 0x0F: "cfxd",
    0x10: "fdvd", 0x11: "fned", 0x13: "d=b+a", 0x14: "d=b-a", 0x16: "lsrd", 0x17: "lsld", 0x18: "asrd",
    0x19: "asld", 0x1A: "addd", 0x1B: "subd",
}

COND = {
    0x00: "zrd", 0x01: "ged", 0x02: "led", 0x0A: "gpio0", 0x0B: "gpio1", 0x0C: "gpio2", 0x10: "zc0",
    0x11: "zc1", 0x12: "gpio3", 0x16: "alw",
}

REG = {
    0x00: "b0", 0x01: "b1", 0x02: "x0", 0x03: "x1", 0x05: "i0", 0x06: "i1", 0x08: "sp", 0x0A: "vsm", 0x0C: "c0",
    0x0D: "c1", 0x0F: "nul", 0x10: "a", 0x11: "a.e", 0x12: "a.m", 0x13: "b", 0x14: "b.e", 0x15: "b.m", 0x19: "d",
    0x1A: "d.e", 0x1B: "d.m", 0x1C: "p", 0x1D: "p.e", 0x1E: "p.m", 0x1F: "sft", 0x34: "rpc", 0x3C: "mask",
    0x20: "rf0", 0x21: "FIFO_IN", 0x22: "FIFO_OUT", 0x23: "BANK", 0x24: "rf4", 0x25: "rf5", 0x26: "rf6",
    0x27: "rf7", 0x28: "rf8", 0x29: "rf9", 0x2A: "rfa", 0x2B: "rfb", 0x2C: "rfc", 0x2D: "rfd", 0x2E: "rfe",
    0x2F: "rff",
}

IO_NAMES = {0x20: "SINCOS", 0x24: "ATAN", 0x28: "INV", 0x2A: "ISQRT"}


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def reg(r):
    return REG.get(r & 0x3F, "r%02x" % (r & 0x3F))


def ea(r, n):
    """An effective address: n is 0 or 1 (which index register pair)."""
    b, x, i = "b%d" % n, "x%d" % n, "i%d" % n
    mode = r & 0x180
    if mode == 0:
        return "[%02x]" % (r & 0x7F)
    if mode == 0x080:
        return "[%02x+%s+%s]" % (r & 0x7F, b, x)
    if mode == 0x100:
        return "[%02x+%s+%s]+%s" % (r & 0x7F, b, x, i)
    base = ("%s+%s" % (b, x), x, "%s+(%s&vsmr)" % (b, x), "%s&vsmr" % x)[(r >> 5) & 3]
    step = sext(r, 5)
    return "[%s]%s%d" % (base, "+" if step >= 0 else "", step) if step else "[%s]" % base


def disasm(op, pc):
    top = (op >> 26) & 0x3F
    alu = ALU.get((op >> 21) & 0x1F, "alu%02x" % ((op >> 21) & 0x1F))
    a = ("  || " + alu) if alu else ""
    if top == 0x00:
        sub = (op >> 18) & 7
        r1, r2 = op & 0x1FF, (op >> 9) & 0x1FF
        if sub in (0, 1):
            return "lab    data%s, io%s%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 3:
            return "lab    data%s, data%s+200%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 4:
            return "lab    data%s+200, data%s%s" % (ea(r1, 0), ea(r2, 1), a)
        return "lab?%d %03x %03x%s" % (sub, r1, r2, a)
    if top == 0x07:
        sub = (op >> 18) & 7
        r1, r2 = op & 0x1FF, (op >> 9) & 0x1FF
        if sub in (0, 1):
            return "mov    data%s -> io%s%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 2:
            return "mov    io%s -> data%s%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 3:
            return "mov    data%s -> data%s+200%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 4:
            return "mov    data%s+200 -> data%s%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 5:
            return "mov    prog%s -> data%s%s" % (ea(r1, 0), ea(r2, 1), a)
        if sub == 7:
            k = r2 >> 6
            if k == 0:
                return "mov    %s -> data%s%s" % (reg(r2), ea(r1, 1), a)
            if k == 1:
                return "mov    %s -> io%s%s" % (reg(r2), ea(r1, 1), a)
            if k == 2:
                return "mov    data%s+200 -> %s%s" % (ea(r1, 1), reg(r2), a)
            if k == 3:
                return "mov    data%s -> %s%s" % (ea(r1, 1), reg(r2), a)
            if k == 4:
                return "mov    io%s -> %s%s" % (ea(r1, 1), reg(r2), a)
            if k == 5:
                return "mov    prog%s -> %s%s" % (ea(r1, 0), reg(r2), a)
            if k == 6:
                return "mov    %s -> %s%s" % (reg(r1), reg(r2), a)
        return "mov?%d %03x %03x%s" % (sub, r1, r2, a)
    if top == 0x0D:
        return "stmh   %06x" % (op & 0xFFFFFF) if ((op >> 17) & 7) == 5 else "stm?   %08x" % op
    if top == 0x0E:
        return ("lipl", "lia", "lib", "lid")[(op >> 24) & 3] + "   %06x" % (op & 0xFFFFFF) + (
            " (%d)" % sext(op, 24) if (op >> 24) & 3 else "")
    if top == 0x0F:
        s2 = (op >> 17) & 7
        alu = ALU.get((op >> 20) & 0x1F, "alu%02x" % ((op >> 20) & 0x1F))
        a = ("  || " + alu) if alu != "" else ""
        if s2 == 0:
            what = [n for bit, n in ((4, "a"), (8, "b"), (16, "d")) if op & bit]
            return "clr0   %s%s" % ("".join(what), a)
        if s2 == 1:
            return "clr1   %04x%s" % (op & 0xFFFF, a)
        if s2 == 2:
            return "rep    %s%s" % (reg(op) if op & 0x8000 else str(op & 0xFF), a)
        if s2 == 3:
            return "set    %04x%s" % (op & 0xFFFF, a)
        return "op0f/%d %08x" % (s2, op)
    if 0x10 <= top <= 0x1F:
        v = sext(op, 24)
        return "ldi    %s, %06x (%d)" % (reg(op >> 24), op & 0xFFFFFF, v)
    if top in (0x2F, 0x3F):
        cond = COND.get((op >> 20) & 0x1F, "c%02x" % ((op >> 20) & 0x1F))
        if op & 0x40000000:
            cond = "!" + cond
        sub = (op >> 17) & 7
        data = op & 0xFFFF
        if sub == 0:
            return "brif   %s, %04x" % (cond, data)
        if sub == 1:
            return "brul   %s, %s" % (cond, reg(op) if op & 0x4000 else "data" + ea(op, 0))
        if sub == 2:
            return "bsif   %s, %04x" % (cond, data)
        if sub == 3:
            return "bsul   %s, %s" % (cond, reg(op) if op & 0x4000 else "data" + ea(op, 0))
        if sub == 5:
            return "rtif   %s" % cond
        if sub == 6:
            return "ldif   %s, data%s -> %s" % (cond, ea(op, 0), reg(op >> 9))
        return "br?%d   %s %04x" % (sub, cond, data)
    return "?      %08x" % op


def load(root=None):
    root = root or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
    with open(os.path.join(root, "build", "regions", "maincpu.bin"), "rb") as f:
        f.seek(PROGRAM_AT)
        return list(struct.unpack("<%dI" % PROGRAM_WORDS, f.read(4 * PROGRAM_WORDS)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("start", nargs="?", default="0", type=lambda s: int(s, 0))
    ap.add_argument("end", nargs="?", default=str(PROGRAM_WORDS), type=lambda s: int(s, 0))
    ap.add_argument("--functions", action="store_true", help="print the command table")
    args = ap.parse_args()
    prog = load()
    for pc in range(args.start, min(args.end, len(prog))):
        print("%04x: %08x  %s" % (pc, prog[pc], disasm(prog[pc], pc)))


if __name__ == "__main__":
    sys.exit(main())
