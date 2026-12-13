#!/usr/bin/env python3
"""The TGP (Fujitsu MB86233 on the Model 2A board) in Python: its program from the user's ROM, run for real.

The arcade's geometry processor builds the fighters' poses (docs/formats/motions.md), and only it knows how: the
program is the reference. This runs it, so a pose can be computed on a PC without anyone having to hand-port
each function first. Port of MAME's core (extern/vf2-recomp/src/core/mb86233.cpp, BSD-3-Clause, copyright-holders
Olivier Galibert) and of the board's table units (extern/vf2-recomp/src/machine/model2a.cpp, tgp_bus): sine,
reciprocal, reciprocal square root and arctangent, read from the tables ROM.

Words are 32-bit and each float register holds an IEEE single. The program is read from `build/regions/maincpu.bin`
(0x3E90, 3802 words, see tgp_dis.py) and the tables from `build/regions/copro_tgp_tables.bin`; nothing of the ROM is
stored in the repository.

    t = Tgp()                       # a cold TGP, its program loaded
    t.send([0x01800101, ...])       # words the i960 writes to the FIFO; the TGP runs until it wants more
    t.out                           # words it wrote back for the i960
    t.buffer                        # buffer RAM (word 0x3A00 is the i960's 0x90E800)
"""

import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tgp_dis   # noqa: E402

_F = struct.Struct("<f")
_I = struct.Struct("<I")
M32 = 0xFFFFFFFF
INF = 0x7F800000

# st flags (mb86233.h)
F_ZRD, F_SGD, F_CPD, F_OVD, F_DVZD = 0x2, 0x8, 0x20, 0x80, 0x800
F_ZC0, F_ZC1 = 0x40000000, 0x80000000
ALU_FLAGS = F_ZRD | F_SGD | F_CPD | F_OVD | F_DVZD


def u2f(u):
    return _F.unpack(_I.pack(u & M32))[0]


def f2u(x):
    try:
        return _I.unpack(_F.pack(x))[0]
    except OverflowError:
        return 0xFF800000 if x < 0 else INF


def sext(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def f2s32(v):
    if v != v or not (-2147483648.0 <= v < 2147483648.0):
        return 0x80000000
    return int(v) & M32


def fdiv(a, b):
    if b == 0:
        if a == 0 or a != a:
            return float("nan")
        neg = (math.copysign(1.0, a) < 0) != (math.copysign(1.0, b) < 0)
        return -math.inf if neg else math.inf
    return a / b


class Stall(Exception):
    """The input FIFO was empty: the instruction is retried when more arrives."""


class Tgp:
    def __init__(self, root=None):
        root = root or os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
        self.prog = tgp_dis.load(root) + [0] * (0x1000 - tgp_dis.PROGRAM_WORDS)
        with open(os.path.join(root, "build", "regions", "copro_tgp_tables.bin"), "rb") as f:
            self.tables = struct.unpack("<%dI" % 0x10000, f.read(0x40000))
        self.ram0 = [0] * 0x100
        self.ram1 = [0] * 0x200
        self.buffer = [0] * 0x8000
        self.bank_reg = self.sincos_base = self.inv_base = self.isqrt_base = 0
        self.atan_base = [0, 0, 0, 0]
        self.fifo = []
        self.fifo_at = 0
        self.out = []
        self.instructions = 0
        self.reset()

    # ---- the core -----------------------------------------------------------------------------------------

    def reset(self):
        self.pc = self.ppc = 0
        self.st = 0x1 | 0x2 | 0x08000000 | 0x10000000 | 0x20000000 | F_ZC0 | F_ZC1
        self.sp = 0
        self.a = self.b = self.d = self.p = 0
        self.r = self.rpc = 1
        self.c0 = self.c1 = 1
        self.b0 = self.b1 = self.x0 = self.x1 = self.i0 = self.i1 = 0
        self.sft = self.vsm = 0
        self.vsmr = 7
        self.mask = 0
        self.m = 1
        self.alu_stmask = self.alu_stset = self.alu_r1 = self.alu_r2 = 0
        self.pcs = [0, 0, 0, 0]
        self.gpio = [False, False, False, False]

    def send(self, words, limit=50_000_000):
        """Words the i960 wrote to the FIFO: the TGP runs until it needs more."""
        self.fifo.extend(words)
        self.run(limit)

    def run(self, limit=50_000_000):
        n = 0
        while n < limit:
            try:
                self.step()
            except Stall:
                self.pc = self.ppc
                return
            n += 1
        raise RuntimeError("the TGP did not wait for input in %d instructions (pc %04x)" % (limit, self.ppc))

    # -- the table units and the bus

    def io_r(self, a):
        a &= 0xFFFF
        if self.bank_reg & 0xC00000:
            return self.memory_r(a)
        if 0x20 <= a < 0x24:
            return self.sincos_r(a - 0x20)
        if 0x24 <= a < 0x28:
            return self.atan_r()
        if 0x28 <= a < 0x2A:
            return self.inv_r(a - 0x28)
        if 0x2A <= a < 0x2C:
            return self.isqrt_r(a - 0x2A)
        return 0

    def io_w(self, a, v):
        a &= 0xFFFF
        if self.bank_reg & 0xC00000:
            self.memory_w(a, v)
        elif 0x20 <= a < 0x24:
            self.sincos_base = v
        elif 0x24 <= a < 0x28:
            self.atan_base[a - 0x24] = v
            self.gpio[0] = (self.atan_base[0] & 0x7FFFFFFF) <= (self.atan_base[1] & 0x7FFFFFFF)
        elif 0x28 <= a < 0x2A:
            self.inv_base = v
        elif 0x2A <= a < 0x2C:
            self.isqrt_base = v

    def memory_r(self, offset):
        adr = (self.bank_reg & 0xFF0000) | offset
        if adr & 0x800000:
            return 0
        if adr & 0x400000:
            return self.buffer[adr & 0x7FFF]
        return 0

    def memory_w(self, offset, v):
        adr = (self.bank_reg & 0xFF0000) | offset
        if adr & 0x400000:
            self.buffer[adr & 0x7FFF] = v & M32

    def sincos_r(self, offset):
        ang = (self.sincos_base + offset * 0x4000) & M32
        index = ang & 0x3FFF
        if ang & 0x4000:
            index = min(0x4000 - index, 0x3FFF)
        result = self.tables[index]
        if ang & 0x8000:
            result ^= 0x80000000
        return result

    def inv_r(self, offset):
        index = ((self.inv_base >> 9) & 0x3FFE) | (offset & 1)
        result = self.tables[index | 0x8000]
        bexp = (self.inv_base >> 23) & 0xFF
        exp = ((result >> 23) + (0x7F - bexp)) & 0xFF
        result = (result & 0x007FFFFF) | (exp << 23)
        if self.inv_base & 0x80000000 and offset:
            result |= 0x80000000
        return result

    def isqrt_r(self, offset):
        index = 0x2000 ^ (((self.isqrt_base >> 10) & 0x3FFE) | (offset & 1))
        result = self.tables[index | 0xC000]
        bexp = (self.isqrt_base >> 24) & 0x7F
        exp = ((result >> 23) + (0x3F - bexp)) & 0xFF
        result = (result & 0x807FFFFF) | (exp << 23)
        if not offset & 1:
            result &= 0x7FFFFFFF
        return result

    def atan_r(self):
        ie = (0x88 - (self.atan_base[3] >> 23)) & 0xFF
        s0 = bool(self.atan_base[0] & 0x80000000)
        s1 = bool(self.atan_base[1] & 0x80000000)
        s2 = (self.atan_base[0] & 0x7FFFFFFF) <= (self.atan_base[1] & 0x7FFFFFFF)
        im = self.atan_base[3] & 0x7FFFFF
        index = (im | 0x800000) >> ie if ie <= 0x17 else 0
        if index == 0x4000:
            index = 0x3FFF
        result = self.tables[(index | 0x4000) & 0xFFFF]
        if s0 ^ s1 ^ s2:
            result >>= 16
        if s2:
            result += 0x4000
        if (s0 and not s2) or (s1 and s2):
            result += 0x8000
        return result & 0xFFFF

    def data_r(self, a):
        a &= 0xFFFF
        if a < 0x100:
            return self.ram0[a]
        if 0x200 <= a < 0x400:
            return self.ram1[a - 0x200]
        return 0

    def data_w(self, a, v):
        a &= 0xFFFF
        if a < 0x100:
            self.ram0[a] = v & M32
        elif 0x200 <= a < 0x400:
            self.ram1[a - 0x200] = v & M32

    def rf_r(self, a):
        if a & 0xF == 1:   # copro_fifo_in
            if self.fifo_at >= len(self.fifo):
                raise Stall
            v = self.fifo[self.fifo_at]
            self.fifo_at += 1
            if self.fifo_at > 4096:
                del self.fifo[:self.fifo_at]
                self.fifo_at = 0
            return v
        return 0

    def rf_w(self, a, v):
        a &= 0xF
        if a == 2:
            self.out.append(v & M32)
        elif a == 3:
            self.bank_reg = v & M32

    # -- effective addresses and registers

    def ea0(self, r):
        m = r & 0x180
        if m == 0:
            return r & 0x7F
        if m in (0x80, 0x100):
            return ((r & 0x7F) + self.b0 + self.x0) & 0xFFFF
        s = r & 0x60
        if s == 0:
            return (self.b0 + self.x0) & 0xFFFF
        if s == 0x20:
            return self.x0
        if s == 0x40:
            return (self.b0 + (self.x0 & self.vsmr)) & 0xFFFF
        return self.x0 & self.vsmr

    def post0(self, r):
        if not r & 0x100:
            return
        if not r & 0x80:
            self.x0 = (self.x0 + self.i0) & 0xFFFF
        else:
            self.x0 = (self.x0 + sext(r, 5)) & 0xFFFF

    def ea1(self, r):
        m = r & 0x180
        if m == 0:
            return r & 0x7F
        if m in (0x80, 0x100):
            return ((r & 0x7F) + self.b1 + self.x1) & 0xFFFF
        s = r & 0x60
        if s == 0:
            return (self.b1 + self.x1) & 0xFFFF
        if s == 0x20:
            return self.x1
        if s == 0x40:
            return (self.b1 + (self.x1 & self.vsmr)) & 0xFFFF
        return self.x1 & self.vsmr

    def post1(self, r):
        if not r & 0x100:
            return
        if not r & 0x80:
            self.x1 = (self.x1 + self.i1) & 0xFFFF
        else:
            self.x1 = (self.x1 + sext(r, 5)) & 0xFFFF

    @staticmethod
    def get_exp(v):
        return (v >> 23) & 0xFF

    @staticmethod
    def get_mant(v):
        return (v | 0x7F800000) & M32 if v & 0x80000000 else v & 0x807FFFFF

    @staticmethod
    def set_exp(v, e):
        return (v & 0x807FFFFF) | ((e & 0xFF) << 23)

    @staticmethod
    def set_mant(v, mant):
        return (v & 0x07F800000) | ((mant & 0x00800000) << 8) | (mant & 0x007FFFFF)

    def read_reg(self, r):
        r &= 0x3F
        if 0x20 <= r < 0x30:
            return self.rf_r(r & 0x1F)
        if r == 0x00: return self.b0
        if r == 0x01: return self.b1
        if r == 0x02: return self.x0
        if r == 0x03: return self.x1
        if r == 0x0C: return self.c0
        if r == 0x0D: return self.c1
        if r == 0x10: return self.a
        if r == 0x11: return self.get_exp(self.a)
        if r == 0x12: return self.get_mant(self.a)
        if r == 0x13: return self.b
        if r == 0x14: return self.get_exp(self.b)
        if r == 0x15: return self.get_mant(self.b)
        if r == 0x19: return self.d
        if r == 0x1A: return self.get_exp(self.d)
        if r == 0x1B: return self.get_mant(self.d)
        if r == 0x1C: return self.p
        if r == 0x1D: return self.get_exp(self.p)
        if r == 0x1E: return self.get_mant(self.p)
        if r == 0x1F: return self.sft
        if r == 0x34: return self.rpc
        raise RuntimeError("read_reg(%02x) at %04x" % (r, self.ppc))

    def write_reg(self, r, v):
        r &= 0x3F
        if 0x20 <= r < 0x30:
            self.rf_w(r & 0x1F, v)
            return
        v &= M32
        if r == 0x00: self.b0 = v & 0xFFFF
        elif r == 0x01: self.b1 = v & 0xFFFF
        elif r == 0x02: self.x0 = v & 0xFFFF
        elif r == 0x03: self.x1 = v & 0xFFFF
        elif r == 0x05: self.i0 = v & 0xFFFF
        elif r == 0x06: self.i1 = v & 0xFFFF
        elif r == 0x08: self.sp = v & 0xFFFF
        elif r == 0x0A:
            self.vsm = v & 7
            self.vsmr = (8 << self.vsm) - 1
        elif r == 0x0C:
            self.c0 = v & 0xFF
            self.st = self.st | F_ZC0 if self.c0 == 1 else self.st & ~F_ZC0
        elif r == 0x0D:
            self.c1 = v & 0xFF
            self.st = self.st | F_ZC1 if self.c1 == 1 else self.st & ~F_ZC1
        elif r == 0x0F: pass
        elif r == 0x10: self.a = v
        elif r == 0x11: self.a = self.set_exp(self.a, v)
        elif r == 0x12: self.a = self.set_mant(self.a, v)
        elif r == 0x13: self.b = v
        elif r == 0x14: self.b = self.set_exp(self.b, v)
        elif r == 0x15: self.b = self.set_mant(self.b, v)
        elif r == 0x19: self.d = v
        elif r == 0x1A: self.d = self.set_exp(self.d, v)
        elif r == 0x1B: self.d = self.set_mant(self.d, v)
        elif r == 0x1C: self.p = v
        elif r == 0x1D: self.p = self.set_exp(self.p, v)
        elif r == 0x1E: self.p = self.set_mant(self.p, v)
        elif r == 0x1F: self.sft = v & 0xFF
        elif r == 0x34: self.rpc = v & 0xFF
        elif r == 0x3C: self.mask = v & 0xFFFF
        else:
            raise RuntimeError("write_reg(%02x) at %04x" % (r, self.ppc))

    def write_mem_internal_1(self, r, v, bank):
        ea = self.ea1(r)
        if bank:
            ea = (ea + 0x200) & 0xFFFF
        self.data_w(ea, v)
        self.post1(r)

    def write_mem_io_1(self, r, v):
        ea = self.ea1(r)
        self.io_w(ea, v)
        self.post1(r)

    # -- the ALU, which runs beside the moves

    def sz_int(self, v):
        self.alu_stset = (F_SGD if v & 0x80000000 else 0) if v else F_ZRD

    def sz_fp(self, v):
        self.alu_stset = (F_SGD if v & 0x80000000 else 0) if v & 0x7FFFFFFF else F_ZRD

    def alu_pre(self, alu):
        if alu == 0:
            return
        d, a, b, p = self.d, self.a, self.b, self.p
        self.alu_stmask = ALU_FLAGS
        if alu == 0x01:
            self.alu_r1 = d & a; self.sz_int(self.alu_r1)
        elif alu == 0x02:
            self.alu_r1 = d | a; self.sz_int(self.alu_r1)
        elif alu == 0x03:
            self.alu_r1 = d ^ a; self.sz_int(self.alu_r1)
        elif alu == 0x04:
            self.alu_r1 = ~d & M32; self.sz_int(self.alu_r1)
        elif alu == 0x05:
            self.sz_fp(f2u(u2f(d) - u2f(a)))
        elif alu == 0x06:
            self.alu_r1 = f2u(u2f(d) + u2f(a)); self.sz_fp(self.alu_r1)
        elif alu == 0x07:
            self.alu_r1 = f2u(u2f(d) - u2f(a)); self.sz_fp(self.alu_r1)
        elif alu == 0x08:
            self.alu_stmask = 0
            self.alu_r1 = f2u(u2f(a) * u2f(b))
            self.alu_stset = 0
        elif alu == 0x09:
            self.alu_r1 = f2u(u2f(d) + u2f(p)); self.alu_r2 = f2u(u2f(a) * u2f(b)); self.sz_fp(self.alu_r1)
        elif alu == 0x0A:
            self.alu_r1 = f2u(u2f(d) - u2f(p)); self.alu_r2 = f2u(u2f(a) * u2f(b)); self.sz_fp(self.alu_r1)
        elif alu == 0x0B:
            self.alu_r1 = d & 0x7FFFFFFF; self.sz_fp(self.alu_r1)
        elif alu == 0x0C:
            self.alu_r1 = f2u(u2f(d) + u2f(p)); self.sz_fp(self.alu_r1)
        elif alu == 0x0D:
            self.alu_r1 = p; self.alu_r2 = f2u(u2f(a) * u2f(b)); self.sz_fp(self.alu_r1)
        elif alu == 0x0E:
            s = d - (1 << 32) if d & 0x80000000 else d
            self.alu_r1 = f2u(float(s)); self.sz_int(self.alu_r1)
        elif alu == 0x0F:
            x = u2f(d)
            mode = (self.m >> 1) & 3
            if x != x or math.isinf(x):
                v = f2s32(x)
            elif mode == 0:
                v = f2s32(math.floor(abs(x) + 0.5) * (-1 if x < 0 else 1))   # roundf: half away from zero
            elif mode == 1:
                v = f2s32(math.ceil(x))
            elif mode == 2:
                v = f2s32(math.floor(x))
            else:
                v = f2s32(x)
            self.alu_r1 = v; self.sz_int(v)
        elif alu == 0x10:
            self.alu_r1 = f2u(fdiv(u2f(d), u2f(a))); self.sz_fp(self.alu_r1)
        elif alu == 0x11:
            self.alu_r1 = (d ^ 0x80000000) if d else 0; self.sz_fp(self.alu_r1)
        elif alu == 0x13:
            self.alu_r1 = f2u(u2f(b) + u2f(a)); self.sz_fp(self.alu_r1)
        elif alu == 0x14:
            self.alu_r1 = f2u(u2f(b) - u2f(a)); self.sz_fp(self.alu_r1)
        elif alu == 0x16:
            self.alu_r1 = d >> (self.sft & 31); self.sz_int(self.alu_r1)
        elif alu == 0x17:
            self.alu_r1 = (d << (self.sft & 31)) & M32; self.sz_int(self.alu_r1)
        elif alu == 0x18:
            s = d - (1 << 32) if d & 0x80000000 else d
            self.alu_r1 = (s >> (self.sft & 31)) & M32; self.sz_int(self.alu_r1)
        elif alu == 0x19:
            self.alu_r1 = (d << (self.sft & 31)) & M32; self.sz_int(self.alu_r1)
        elif alu == 0x1A:
            self.alu_r1 = (d + a) & M32; self.sz_int(self.alu_r1)
        elif alu == 0x1B:
            self.alu_r1 = (d - a) & M32; self.sz_int(self.alu_r1)
        else:
            raise RuntimeError("alu %02x at %04x" % (alu, self.ppc))

    def alu_update_st(self):
        self.st = (self.st & ~self.alu_stmask) | self.alu_stset

    def alu_post_1(self, alu):
        if alu in (0x01, 0x02, 0x03, 0x04, 0x0E, 0x0F, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B):
            self.d = self.alu_r1
            self.alu_update_st()

    def alu_post_2(self, alu):
        if alu == 0x05:
            self.alu_update_st()
        elif alu in (0x06, 0x07, 0x0B, 0x0C, 0x10, 0x11, 0x13, 0x14):
            self.d = self.alu_r1
            self.alu_update_st()
        elif alu == 0x08:
            self.p = self.alu_r1
        elif alu in (0x09, 0x0A, 0x0D):
            self.d = self.alu_r1
            self.p = self.alu_r2
            self.alu_update_st()

    # -- one instruction

    def pcs_push(self):
        self.pcs = [self.pc] + self.pcs[:3]

    def pcs_pop(self):
        self.pc = self.pcs[0]
        self.pcs = self.pcs[1:] + [0]

    def step(self):
        self.ppc = self.pc
        op = self.prog[self.pc & 0xFFF]
        self.pc = (self.pc + 1) & 0xFFFF
        top = (op >> 26) & 0x3F
        repeat = True
        if top == 0x00:
            r1, r2, alu, sub = op & 0x1FF, (op >> 9) & 0x1FF, (op >> 21) & 0x1F, (op >> 18) & 7
            self.alu_pre(alu)
            if sub in (0, 1):
                v1 = self.data_r(self.ea0(r1))
                v2 = self.io_r(self.ea1(r2))
                self.post0(r1); self.post1(r2)
            elif sub == 3:
                v1 = self.data_r(self.ea0(r1))
                v2 = self.data_r(self.ea1(r2) + 0x200)
                self.post0(r1); self.post1(r2)
            elif sub == 4:
                v1 = self.data_r(self.ea0(r1) + 0x200)
                v2 = self.data_r(self.ea1(r2))
                self.post0(r1); self.post1(r2)
            else:
                raise RuntimeError("lab subop %d at %04x" % (sub, self.ppc))
            self.a, self.b = v1, v2
            self.alu_post_1(alu)
            self.alu_post_2(alu)
        elif top == 0x07:
            r1, r2, alu, sub = op & 0x1FF, (op >> 9) & 0x1FF, (op >> 21) & 0x1F, (op >> 18) & 7
            self.alu_pre(alu)
            if sub in (0, 1):
                v = self.data_r(self.ea0(r1)); self.post0(r1)
                self.alu_post_1(alu); self.write_mem_io_1(r2, v)
            elif sub == 2:
                v = self.io_r(self.ea0(r1)); self.post0(r1)
                self.alu_post_1(alu); self.write_mem_internal_1(r2, v, False)
            elif sub == 3:
                v = self.data_r(self.ea0(r1)); self.post0(r1)
                self.alu_post_1(alu); self.write_mem_internal_1(r2, v, True)
            elif sub == 4:
                v = self.data_r(self.ea0(r1) + 0x200); self.post0(r1)
                self.alu_post_1(alu); self.write_mem_internal_1(r2, v, False)
            elif sub == 5:
                v = self.prog[self.ea0(r1) & 0xFFF]; self.post0(r1)
                self.alu_post_1(alu); self.write_mem_internal_1(r2, v, False)
            elif sub == 7:
                k = r2 >> 6
                if k == 0:
                    v = self.read_reg(r2); self.alu_post_1(alu); self.write_mem_internal_1(r1, v, False)
                elif k == 1:
                    v = self.read_reg(r2); self.alu_post_1(alu); self.write_mem_io_1(r1, v)
                elif k == 2:
                    v = self.data_r(self.ea1(r1) + 0x200); self.post1(r1); self.alu_post_1(alu); self.write_reg(r2, v)
                elif k == 3:
                    v = self.data_r(self.ea1(r1)); self.post1(r1); self.alu_post_1(alu); self.write_reg(r2, v)
                elif k == 4:
                    v = self.io_r(self.ea1(r1)); self.post1(r1); self.alu_post_1(alu); self.write_reg(r2, v)
                elif k == 5:
                    v = self.prog[self.ea0(r1) & 0xFFF]; self.post0(r1); self.alu_post_1(alu); self.write_reg(r2, v)
                elif k == 6:
                    v = self.read_reg(r1); self.alu_post_1(alu); self.write_reg(r2, v)
                else:
                    raise RuntimeError("mov subop 7/%d at %04x" % (k, self.ppc))
            else:
                raise RuntimeError("mov subop %d at %04x" % (sub, self.ppc))
            self.alu_post_2(alu)
        elif top == 0x0D:
            if (op >> 17) & 7 == 5:
                self.m = op & 0xFFFF
            else:
                raise RuntimeError("stm %08x at %04x" % (op, self.ppc))
        elif top == 0x0E:
            k = (op >> 24) & 3
            if k == 0:
                self.p = (self.p & 0xFF000000) | (op & 0xFFFFFF)
            elif k == 1:
                self.a = sext(op, 24) & M32
            elif k == 2:
                self.b = sext(op, 24) & M32
            else:
                self.d = sext(op, 24) & M32
        elif top == 0x0F:
            alu, sub2 = (op >> 20) & 0x1F, (op >> 17) & 7
            self.alu_pre(alu)
            if sub2 == 0:
                if op & 4: self.a = 0
                if op & 8: self.b = 0
                if op & 0x10: self.d = 0
            elif sub2 in (1, 3):
                pass
            elif sub2 == 2:
                r = self.read_reg(op) if op & 0x8000 else op
                self.r = r & 0xFF
                repeat = False   # rep_start: the repeat count is not stepped for the rep itself
            else:
                raise RuntimeError("op0f/%d at %04x" % (sub2, self.ppc))
            if sub2 != 2:
                self.alu_post_1(alu)
        elif 0x10 <= top <= 0x1F:
            self.write_reg(op >> 24, sext(op, 24) & M32)
        elif top in (0x2F, 0x3F):
            self.branch(op)
        else:
            raise RuntimeError("opcode %02x at %04x" % (top, self.ppc))
        if repeat and self.r != 1:
            self.pc = self.ppc
            self.r = (self.r - 1) & 0xFF
        self.instructions += 1

    def cond_passed(self, cond):
        st = self.st
        if cond == 0x00: return bool(st & F_ZRD)
        if cond == 0x01: return not st & F_SGD
        if cond == 0x02: return bool(st & (F_ZRD | F_SGD))
        if cond == 0x0A: return self.gpio[0]
        if cond == 0x0B: return self.gpio[1]
        if cond == 0x0C: return self.gpio[2]
        if cond == 0x10: return not st & F_ZC0
        if cond == 0x11: return not st & F_ZC1
        if cond == 0x12: return self.gpio[3]
        if cond == 0x16: return True
        raise RuntimeError("condition %02x at %04x" % (cond, self.ppc))

    def branch(self, op):
        cond, sub, data = (op >> 20) & 0x1F, (op >> 17) & 7, op & 0xFFFF
        passed = self.cond_passed(cond)
        if op & 0x40000000:
            passed = not passed
        if passed:
            if sub == 0:
                self.pc = data
            elif sub in (1, 3):
                if op & 0x4000:
                    v = self.read_reg(op)
                else:
                    v = self.data_r(self.ea0(op))
                    self.post0(op)
                if sub == 3:
                    self.pcs_push()
                self.pc = v & 0xFFFF
            elif sub == 2:
                self.pcs_push()
                self.pc = data
            elif sub == 5:
                self.pcs_pop()
            elif sub == 6:
                v = self.data_r(self.ea0(op)); self.post0(op)
                self.write_reg(op >> 9, v)
            else:
                raise RuntimeError("branch subtype %d at %04x" % (sub, self.ppc))
        if sub < 2:
            if cond == 0x10 and self.c0 != 1:
                self.c0 = (self.c0 - 1) & 0xFF
                if self.c0 == 1:
                    self.st |= F_ZC0
            elif cond == 0x11 and self.c1 != 1:
                self.c1 = (self.c1 - 1) & 0xFF
                if self.c1 == 1:
                    self.st |= F_ZC1

    # ---- state saved by the machine (tools/oracle/pose_probe.cpp) ----------------------------------------

    STATE_SIZE = 87 + 0x4000 + 0x400 + 0x800 + 32

    def load_state(self, blob):
        """The "tgp" section of the machine's save state: registers, program, RAMs, table unit bases."""
        if len(blob) != self.STATE_SIZE:
            raise ValueError("TGP state of %d bytes, not %d" % (len(blob), self.STATE_SIZE))
        at = 0

        def take(fmt):
            nonlocal at
            v = struct.unpack_from(fmt, blob, at)
            at += struct.calcsize(fmt)
            return v
        take("<ii")
        self.st, self.a, self.b, self.d, self.p = take("<5I")
        self.alu_stmask, self.alu_stset, self.alu_r1, self.alu_r2 = take("<4I")
        self.ppc, self.pc, self.sp, self.b0, self.b1, self.x0, self.x1, self.i0, self.i1, self.vsmr = take("<10H")
        self.pcs = list(take("<4H"))
        self.mask, self.m = take("<2H")
        self.r, self.rpc, self.c0, self.c1, self.sft, self.vsm = take("<6B")
        self.gpio = [bool(x) for x in take("<4B")]
        take("<B")   # stall
        self.prog = list(take("<%dI" % 0x1000))
        self.ram0 = list(take("<%dI" % 0x100))
        self.ram1 = list(take("<%dI" % 0x200))
        self.bank_reg, self.sincos_base, self.inv_base, self.isqrt_base = take("<4I")
        self.atan_base = list(take("<4I"))
        self.fifo, self.fifo_at, self.out = [], 0, []


if __name__ == "__main__":
    t = Tgp()
    t.send([0x00000000])
    print("cold TGP ran %d instructions, pc %04x, waiting for input" % (t.instructions, t.ppc))
