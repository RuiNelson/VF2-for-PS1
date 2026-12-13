# The texture archive: where the texels come from

The texture ROM holds only texture points and headers ([3d-objects.md](3d-objects.md)). The texels are in the
**data ROM**, in an archive the game uploads into texture RAM at run time, one block at a time. Sources: the
notes and loader in `extern/vf2-recomp/src/machine/random_fighter.cpp`, and the i960 code they name. Addresses
are the i960's.

## Tables

| Address | What |
| --- | --- |
| 0x02300008 | u32: pointer to the descriptor tables' index (0x02300420 in Version 2.1) |
| 0x0230000C | u32: pointer to the sets' index (0x02300C5C), 0x56 sets |
| 0x0004C120 | placement table: 24 entries of (u16 y, u16 x), in texels |

A **set** (by number: a fighter's record +30 names its first set, and the next number is its second):

```text
set         u32 descriptor table number, then one u32 per block: the block's data (data ROM address)
descriptor  u32 block count, then one u32 per block: where it goes
```

A block's place comes from its descriptor word d. Entry (d & 0xFFFF) >> 1 of the placement table gives a base
(x, y). Add (d >> 16) & 0xFF to x and d >> 24 to y.

A block's data:

```text
+0   u32   0: compressed; anything else: raw
+4   u8    height − 1, in texels
+5   u8    width − 1, in texels
+8   ...   the texels, compressed or not
```

## Upload

A background task (0x4BD24) uploads blocks for the requests at 0x550168 (0x20 bytes each). A side's two sets
are requested at 0x550188 and 0x550248 for player 1, and 0x5501A8 and 0x550268 for player 2. The uploader
starts at 0x4BE68 and picks raw or compressed at 0x4BE78.

- **Raw** blocks: 0x4C9DC.
- **Compressed** blocks: 0x4C180, then 0x4CB64 and 0x4CD18 (in that order, from 0x4D16C).

The decoder writes 16-bit units (2 × 2 texels, see the sheet layout in [3d-objects.md](3d-objects.md)) straight
into texture RAM. It writes level 0 and then each **mipmap** level, switching sheet at each level. Player 1's
level 0 goes on sheet 1 and player 2's on sheet 0, and the mipmaps go on the right halves.

**The compression itself is not documented yet.** vf2-recomp doesn't reimplement it: it runs the game's own
routines on an i960 of their own. For the PS1 tools it has to be read from those routines, or the extractor has
to run them the same way.

## Fighters' textures

Each fighter has two sets. Each set's blocks are up to 256 × 256 and hold many of the fighter's textures (face,
hair, clothes, belts, boots…) wherever its models' texture headers point. Every fighter's go in the same places
on its side's sheet. The fighters' part of a sheet is 24 × 32 tiles of 32 × 32 texels (768 × 1024).

Measured from the headers ([fighters.md](fighters.md), [../benchmark-polygon-budget.md](../benchmark-polygon-budget.md)):
23–49 rectangles per fighter, about 120–190 KB of texels at 4 bpp at the near level.

## Colours

Texels are 4-bit indices; colour comes from tables the game fills (see "Colour" in [3d-objects.md](3d-objects.md)).
The fighters' entries in the data ROM:

| Address | What |
| --- | --- |
| 0x02105800 + n × 0x2A0 | first costume: seven rows of 16 colours (the faces' and details' textures) |
| 0x02107780 + n × 0x2A0 | second costume: the same |
| 0x02101000 + n × 0x300 | two ramps of 64: the skin, and the clothes' main colour shaded (second costume's 0x2400 further on) |

n is the fighter number without the costume (block +1B4, read at load: 0x142BC; rows at 0x754, ramps at
0x8E0). Each channel is a level from 116 (black) to 255, put through the colour-adjust table at 0x544000 in
work RAM. How the rows land in palette RAM (the texture headers' colour base) is still to be checked against
the code.
