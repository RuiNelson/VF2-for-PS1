"""A fighter's textures as the arcade colours them, read from the dump tools/oracle/tex_dump.py makes.

The texels are 4-bit luma indices on a texture sheet; the colour of a pixel comes from the polygon's texture header
(luma table, colour base) and the tables the game fills in (docs/formats/3d-objects.md, "Colour"). This module
reproduces the renderer's draw_scanline_tex / draw_scanline_solid at full brightness, which is what the PS1 port's
palettes (CLUTs) are made of: the lighting is left to the PS1's texture modulation.

Nothing here is written to the repository: the dump and everything made from it lives under build/.
"""

import os
import struct
import zlib


class Dump:
    """The machine's texture sheets, luma RAM, palette RAM, colour translation tables and gamma, as dumped."""

    def __init__(self, folder: str):
        rd = lambda n: open(os.path.join(folder, n), "rb").read()
        self.sheet = [rd("sheet0.bin"), rd("sheet1.bin")]
        self.luma = rd("luma.bin")
        self.pal = struct.unpack("<8192H", rd("pal.bin"))
        self.xlat = struct.unpack("<24576H", rd("xlat.bin"))
        self.gamma = rd("gamma.bin")
        self.words = [struct.unpack("<%dI" % (len(s) // 4), s) for s in self.sheet]
        self.fighters = tuple(int(x) for x in rd("fighters.txt").split())

    def texel(self, sheet: int, x: int, y: int) -> int:
        """The sheets are 2048 x 1024 texels, kept as 1024 x 2048 (docs/formats/3d-objects.md)."""
        x &= 2047
        y &= 1023
        right = 1024 if x >= 1024 else 0
        x2, y2 = x - right, y ^ right
        offset = ((y2 >> 1) << 9) + (x2 >> 1)
        shift = ((offset & 1) << 4) + ((~y & 1) << 3) + ((~x & 1) << 2)
        return (self.words[sheet][offset >> 1] >> shift) & 0xF

    def colour_base(self, base: int) -> int:
        """A header's colour base (word 3, bits 6-15): the 5:5:5 colour the polygon's colour tables are picked by."""
        return self.pal[0x1000 + base] & 0x7FFF

    def _colour(self, cb: int, luma: int) -> tuple:
        r = self.xlat[0x0000 + (cb & 31) * 256 + luma] & 0xFF
        g = self.xlat[0x2000 + ((cb >> 5) & 31) * 256 + luma] & 0xFF
        b = self.xlat[0x4000 + ((cb >> 10) & 31) * 256 + luma] & 0xFF
        return self.gamma[r], self.gamma[g], self.gamma[b]

    def texel_colour(self, texel: int, luma_base: int, cb: int) -> tuple:
        """A texel's colour at full brightness (draw_scanline_tex with the polygon's luma at 256)."""
        luma = min(self.luma[((luma_base << 7) + texel * 8) & 0x7FFF], 0x3F)
        return self._colour(cb, luma)

    def solid_colour(self, cb: int, brightness: int = 255) -> tuple:
        """A solid polygon's colour (draw_scanline_solid: its brightness / 4 picks the entry)."""
        return self._colour(cb, brightness >> 2)


def rgb15(rgb: tuple) -> int:
    """A PS1 colour word (bit 15, the semi-transparency bit, clear)."""
    r, g, b = rgb
    return (r >> 3) | (g >> 3) << 5 | (b >> 3) << 10


def write_png(path: str, width: int, height: int, rows) -> None:
    """A 24-bit PNG from rows of (r, g, b) tuples; a development aid (the tools carry no image library)."""
    raw = bytearray()
    for row in rows:
        raw.append(0)
        for r, g, b in row:
            raw += bytes((r, g, b))

    def chunk(kind: bytes, data: bytes) -> bytes:
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 6)))
        f.write(chunk(b"IEND", b""))
