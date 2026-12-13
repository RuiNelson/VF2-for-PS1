# 3D: display lists, models, textures and colour

How the Model 2A draws VF2's 3D, as far as the port needs it. Source: MAME's geometrizer HLE and renderer
(`sega/model2_v.cpp`, `model2rd.ipp`), as kept in `extern/vf2-recomp/src/machine/model2_video.cpp`. Addresses
into the regions are those `tools/extract/romset.py` writes (see [../rom-map.md](../rom-map.md)).

## The pipeline

1. The **i960** runs the game and writes a **display list** into buffer RAM (0x00900000): matrices, lights,
   windows, and "draw object" commands. The TGP (MB86234) does matrix and trigonometry work for it.
2. The **geometrizer** walks the list. For each object it reads the model's polygons (from polygon ROM or
   RAM), transforms the vertices by the current 3×4 matrix, lights each polygon (one brightness per polygon:
   flat shading), and passes them on.
3. The **Z-sort / clip / renderer** clips to the window, sorts polygons by **one depth value per polygon**
   (painter's algorithm, no Z-buffer) and draws them, textured and/or translucent.

Steps 2–3 map well onto the PS1: GTE transforms, one ordering-table slot per polygon, flat-shaded or
textured primitives.

## Display list

A stream of little-endian 32-bit words in buffer RAM.

- A word with **bit 31 set** is a jump: continue at buffer RAM byte offset `word & 0x1FFFF`.
- Otherwise the command is `(word >> 23) & 0x1F`, followed by its parameter words.

| Cmd | Name | Parameters (32-bit words) |
| --- | --- | --- |
| 0x00 | nop | none |
| 0x01, 0x11 | object data | texture point address, texture header address, object address, polygon count (0: until the object's end marker) |
| 0x02, 0x12 | direct data | polygons inline in the list |
| 0x03, 0x13 | window | viewport, then 4 projection centres (12-bit signed X/Y pairs) |
| 0x04 | texture / log data | address, count, then count words into the geometrizer's small texture RAM or log (LOD) RAM |
| 0x05, 0x15 | polygon data | address, count, then count words into polygon RAM (models built at run time) |
| 0x06 | texture parameters | start index (`(w >> 2) & 0x1F`), count, then count pairs: lighting word, LOD coefficient (float) |
| 0x07, 0x17 | mode | bits 0–1 choose how objects are read: normals given or computed, specular or not |
| 0x08, 0x18 | Z-sort mode | Z adjust |
| 0x09, 0x19 | focal distance | 2 floats (X and Y) |
| 0x0A, 0x1A | light | light vector, 3 floats |
| 0x0B, 0x1B | matrix | 12 floats: the 3×3 rotation by columns, then the translation |
| 0x0C, 0x1C | translation | 3 floats (the matrix's last 3) |
| 0x0D | data memory push | (the DSP's own RAM; not emulated) |
| 0x0E | test | FIFO and checksum test |
| 0x0F, 0x1F | end | end of the list |
| 0x14 | log data | LOD table |
| 0x16 | LOD | float |

In an object-data command word, bit 27 is "reverse" and bits 29–30 pick which of the window's four projection
centres the object uses.

The **texture parameters** table has 32 entries, chosen per polygon. Lighting word: bits 0–7 diffuse,
8–15 ambient, 16–23 specular scale, 24–31 specular control.

## Where an object's data is

The object address picks the memory by its high bits:

| Address bits | Memory | Byte offset |
| --- | --- | --- |
| bit 24 set (0x01000000) | fast polygon RAM (32K words) | `(addr & 0x7FFF) * 4` |
| bit 23 set (0x00800000) | **polygon ROM** (`polygons.bin`) | `(addr & 0x7FFFFF) * 4` |
| neither | slow polygon RAM (32K words) | `(addr & 0x7FFF) * 4` |

Models stored in ROM can be read straight out of `polygons.bin`. Models in polygon RAM are written by the game
at run time with command 0x05.

Texture point and texture header addresses count **16-bit words**. With bit 23 set they point into the
geometrizer's small texture RAM (64K words, written by command 0x04). Otherwise they point into the **texture
ROM** (`textures.bin`), at byte offset `(addr & 0x7FFFFF) * 2`.

## Object (model) data

32-bit little-endian words. All coordinates and normals are IEEE-754 single-precision floats, in the model's
own space.

```text
header      Va.x Va.y Va.z  Vb.x Vb.y Vb.z          6 words: the strip's first edge
polygon[i]  attr                                     10 words each
            N.x  N.y  N.z                            face normal
            P0.x P0.y P0.z                           new vertex P0(n)
            P1.x P1.y P1.z                           new vertex P1(n) (unused by triangles)
...
end         a polygon whose attr has bits 0–1 == 0
```

The record size is the same in all four modes. In the "no normals" modes the normal words are present but
ignored, and the normal is computed from the polygon's first three vertices.

### Polygons as strips

The geometrizer keeps the two vertices of the previous edge, **P0(n−1)** and **P1(n−1)**. At the start they
are the header's Va and Vb. Each record adds P0(n) (and P1(n) for a quad), and the polygon is:

| Kind | Vertices, in drawing order |
| --- | --- |
| quad | P1(n−1), P0(n−1), P0(n), P1(n) |
| triangle | P1(n−1), P0(n−1), P0(n) |

For a triangle, P1(n) is taken to be P0(n) for the linking below. After each polygon the link type
(attr bits 8–9) says which edge the next polygon builds on:

| Link | Next P0(n−1) | Next P1(n−1) | Drawn? |
| --- | --- | --- | --- |
| 0 | P0(n) | P1(n) | **no**: it only moves the strip (starts a new one inside the object) |
| 1 | P0(n−1) (kept) | P0(n) | yes |
| 2 | P0(n) | P1(n) | yes |
| 3 | P1(n) | P1(n−1) (kept) | yes |

### Polygon attribute word

| Bits | Meaning |
| --- | --- |
| 0–1 | 0: end of object; 2: triangle; 1 or 3: quad |
| 8–9 | link type (table above) |
| 10–11 | depth used for sorting: 0 the previous polygon's, 1 its nearest vertex, 2 its farthest vertex |
| 12–16 | texture header step: signed 5-bit count of 4-word headers to move the header address by, after this polygon |
| 17 | double-sided (0: back faces are culled) |
| 18–22 | texture parameters entry (lighting) |
| 27–31 | LOD coefficient entry |

The texture point address moves on by 2 words per vertex after each polygon, so the texture points are
sequential, in polygon order. The texture header address moves only by the step in bits 12–16, so many
polygons can share one header.

## Texture points (UVs)

Per vertex, in drawing order: two 16-bit words, **V then U**, in units of 1/8 texel. They are relative to
the texture's origin in its sheet (header word 2).

## Texture header (4 × 16-bit words)

| Word | Bits | Meaning |
| --- | --- | --- |
| 0 | 0–2 | width: 32 << n texels |
| 0 | 3–5 | height: 32 << n texels |
| 0 | 6 / 7 | wrap U / wrap V |
| 0 | 8 / 9 | mirror U / mirror V |
| 0 | 10–11 | microtexture minimum LOD |
| 0 | 12 | microtexture on |
| 0 | 13 | translucent: texels under half alpha are not drawn |
| 0 | 14 | textured (0: solid colour) |
| 0 | 15 | checker: every other pixel only (a 50% stipple) |
| 1 | 0–7 | luma table base, in units of 128 entries of luma RAM |
| 2 | 0–5 | X in the sheet, × 32 texels |
| 2 | 6–10 | Y in the sheet, × 32 texels |
| 2 | 12 | sheet: 0 or 1 |
| 2 | 13 / 14–15 | microtexture X / Y, × 128 |
| 3 | 6–15 | colour base: entry (0x1000 + n) of palette RAM, a 5:5:5 colour |

## Texture sheets and texels

There are **two texture sheets** in texture RAM (0x12000000 and 0x12400000). Each is **2048 × 1024 texels of
4 bits**, stored as 1024 × 2048 (the right half sits below the left). A texel at (x, y):

```text
if x >= 1024: x -= 1024, y ^= 1024
offset = (y / 2) * 512 + x / 2                    16-bit units in the sheet
word   = sheet[offset / 2]                         32-bit word
shift  = (offset & 1) * 16 + (~y & 1) * 8 + (~x & 1) * 4
texel  = (word >> shift) & 0xF
```

A 2×2 block of texels shares one 16-bit unit. The texture ROM holds the points and headers, not the texels.
**The game uploads texels into texture RAM at run time** (per stage and per fighter), from an archive in the
data ROM: see [texture-archive.md](texture-archive.md).

## Colour

Model 2 does not store colours with the texels. A pixel's colour comes from three tables the game sets up in
RAM:

- **luma RAM** (0x12800000): tables of 128 entries that map a texel to a brightness (texture header word 1
  selects the table);
- **palette RAM** from entry 0x1000: a 5:5:5 **colour base** per texture (header word 3);
- **colour translation** (0x01810000): for each 5-bit level of R, G and B, 256 entries by brightness. A colour
  base picks a row for each channel.

For a textured pixel: texel (4 bits, filtered to 8 bits) → luma table entry → × the polygon's brightness / 256,
clamped to 0–63 → R, G and B from the colour base's rows of the translation tables → gamma.

For a solid polygon: brightness / 4 → the same tables.

The polygon's brightness comes from flat lighting: |normal · light| × diffuse + ambient (0 when the light is
behind the face as seen), clamped to 0–255.

## Notes for the PS1

- One depth per polygon and painter's sorting: the same as an ordering table.
- 4-bit texels: the same depth as PS1 4bpp textures. But both sheets are 2 × 1 MB of texels, and the PS1 has
  1 MB of VRAM including the framebuffers, so each fight needs its own subset.
- Colour: the luma + colour base pipeline can be baked into 16-colour CLUTs per (texture, colour base, luma
  table). The polygon's lighting can then come from the PS1's texture × vertex colour modulation.
- Floats are converted to fixed point when the data is converted, not at run time.
