# VFM1: the engine's model file

The format the PS1 engine's generic mesh renderer (`engine/src/vfm.c`) reads. It is our own: the tools in
`tools/extract` write it (`fighter_pack.py` from a fighter's models in the user's ROM, `mannequin_vfm.py` for the
demo's original mannequins), and the engine embeds the files with `psn00bsdk_target_incbin`. Everything is little-endian
and 4-byte aligned.

## Layout

```text
header (44 bytes)
  char[4]  "VFM1"
  u16      batches, vertices, faces, 0
  u16      palettes, solid colours, pages, 0
  u32      offsets of: pages, palettes, solid colours, batches, vertices, faces
pages      4 bpp, 256 x 256 texels each (32768 bytes; the first texel of a pair in the low nibble)
palettes   16 x u16 each, PS1 colours; zero is clear (so black is stored as 1)
solids     4 bytes each: r, g, b, 0 (a flat face's colour at full light)
batches    8 bytes each: u8 part, u8 vertices, u16 faces, u16 first vertex, u16 first face
vertices   4 x s16 each: x, y, z in millimetres, in the part's own space, then 0
faces      20 bytes each (below)
```

A part (0 to 15) is cut into batches of at most 120 vertices, so that a batch's screen positions fit the
scratchpad. A vertex is repeated in each batch that uses it; a face's indices are within its batch.

```text
face
  u8[4]    vertex indices (a triangle's fourth is 0)
  s8[3]    the normal, outward, 127 = 1.0, in the part's space
  u8       flags: 1 quad, 2 textured, 4 double-sided
  u8[8]    texture points (u, v) of each corner, in texels on the face's page
  u8       page
  u8       palette (textured) or solid colour (flat)
  u16      0
```

## Conventions

- A quad's corners are in the GPU's order (a Z: 0, 1, 2, 3 with 0-1 and 2-3 the two edges), as `POLY_FT4` takes them.
- Winding is clockwise seen from outside in the part's own space (y down, right-handed): after the transform the
  face is visible when `(b - a) x (c - a)` on the screen is positive, for corners a, b, c. Double-sided faces skip
  the test.
- Textures are baked at full brightness: the engine's modulation darkens them (128 is the texture as it is).

## What the engine does with it

One matrix per part (part space to camera space) is all a pose is: `vfm_draw` takes 16. Each face has a packet of its
own, built at load time for each frame buffer; a frame writes only the OT link, the colour and the corners' screen
positions. A face's light is one value from its normal against the light in the part's space, as on the arcade's
Model 2.
