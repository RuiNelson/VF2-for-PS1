# ROM map: MAME's `vf2` set on the Model 2A board

Where each file of the user's `vf2.zip` (Virtua Fighter 2, Version 2.1) goes, and where the main CPU sees it.
Sources: MAME's `sega/model2.cpp` (`ROM_START( vf2 )`, `model2a_crx_mem`) as ported in
`extern/vf2-recomp/src/host/romset.cpp` and `src/machine/model2a.cpp`.

`tools/extract/romset.py` rebuilds these regions into `build/regions/<region>.bin`. Its output was checked
against the fork's own loader: all ten regions are byte for byte the same.

## Regions

All regions are little-endian 32-bit words, as the i960 (little-endian) sees them.

| Region | Size | Filled | Use |
| --- | --- | --- | --- |
| `maincpu` | 2 MB | 0x000000–0x07FFFF | i960 program |
| `main_data` | 36 MB | 0x0000000–0x0FFFFFF | i960 data ROMs |
| `copro_data` | 8 MB | none | TGP data ROMs (none on VF2) |
| `polygons` | 32 MB | 0x000000–0xBFFFFF | geometrizer's polygon ROM: the models |
| `textures` | 16 MB | 0x000000–0x3FFFFF, 0x800000–0xBFFFFF | geometrizer's texture ROM: texture points (UVs) and texture headers; the rest reads 0xFF |
| `audiocpu` | 512 KB | all | sound board 68000 program |
| `samples` | 8 MB | all | SCSP samples |
| `copro_tgp_tables` | 256 KB | 0x00000–0x1FFFF | TGP (MB86234) function tables |
| `other_data` | 512 KB | 0x00000–0x7FFFF | video board tables |
| `video_unk` | 2 MB | 3 byte lanes of 0x000000–0x1FFFFF | video board, use unknown |

Texels are not in any of these as such: the game uploads them into texture RAM at run time (per stage, per
fighter), from an archive in `main_data` at 0x300000 (see [formats/texture-archive.md](formats/texture-archive.md)).

## Files

Interleave kinds (MAME's macros):

- **WORD32** (`ROM_LOAD32_WORD`): the file's 16-bit words fill the low half (offset +0) or the high half
  (offset +2) of each 32-bit word. Two files make one 32-bit-wide bank.
- **WORDSWAP** (`ROM_LOAD16_WORD_SWAP`): 16-bit words with their bytes swapped (68000 data).
- **BYTE32** (`ROM_LOAD32_BYTE`): the file's bytes fill one byte lane of each 32-bit word.

| File | Size | CRC32 | Region | Offset | Kind |
| --- | --- | --- | --- | --- | --- |
| epr-18385.12 | 128 KB | 78ed2d41 | maincpu | 0x000000 | WORD32 |
| epr-18386.13 | 128 KB | 3418f428 | maincpu | 0x000002 | WORD32 |
| epr-18387.14 | 128 KB | 124a8453 | maincpu | 0x040000 | WORD32 |
| epr-18388.15 | 128 KB | 8d347980 | maincpu | 0x040002 | WORD32 |
| mpr-17560.10 | 2 MB | d1389864 | main_data | 0x000000 | WORD32 |
| mpr-17561.11 | 2 MB | b98d0101 | main_data | 0x000002 | WORD32 |
| mpr-17558.8 | 2 MB | 4b15f5a6 | main_data | 0x400000 | WORD32 |
| mpr-17559.9 | 2 MB | d3264de6 | main_data | 0x400002 | WORD32 |
| mpr-17566.6 | 2 MB | fb41ef98 | main_data | 0x800000 | WORD32 |
| mpr-17567.7 | 2 MB | c3396922 | main_data | 0x800002 | WORD32 |
| mpr-17564.4 | 2 MB | d8062489 | main_data | 0xc00000 | WORD32 |
| mpr-17565.5 | 2 MB | 0517c6e9 | main_data | 0xc00002 | WORD32 |
| mpr-17554.16 | 2 MB | 27896d82 | polygons | 0x000000 | WORD32 |
| mpr-17548.20 | 2 MB | c95facc2 | polygons | 0x000002 | WORD32 |
| mpr-17555.17 | 2 MB | 4df2810b | polygons | 0x400000 | WORD32 |
| mpr-17549.21 | 2 MB | e0bce0e6 | polygons | 0x400002 | WORD32 |
| mpr-17556.18 | 2 MB | 41a47616 | polygons | 0x800000 | WORD32 |
| mpr-17550.22 | 2 MB | c36ff3f5 | polygons | 0x800002 | WORD32 |
| mpr-17553.25 | 2 MB | 5da1c5d3 | textures | 0x000000 | WORD32 |
| mpr-17552.24 | 2 MB | e91e7427 | textures | 0x000002 | WORD32 |
| mpr-17547.27 | 2 MB | be940431 | textures | 0x800000 | WORD32 |
| mpr-17546.26 | 2 MB | 042a194b | textures | 0x800002 | WORD32 |
| epr-17574.30 | 512 KB | 4d4c3a55 | audiocpu | 0x000000 | WORDSWAP |
| mpr-17573.31 | 2 MB | e43557fe | samples | 0x000000 | WORDSWAP |
| mpr-17572.32 | 2 MB | 4febecc8 | samples | 0x200000 | WORDSWAP |
| mpr-17571.36 | 2 MB | 51caa584 | samples | 0x400000 | WORDSWAP |
| mpr-17570.37 | 2 MB | bccd324b | samples | 0x600000 | WORDSWAP |
| opr-14742a.45 | 64 KB | 90c6b117 | copro_tgp_tables | 0x00000 | WORD32 |
| opr-14743a.46 | 64 KB | ae7f446b | copro_tgp_tables | 0x00002 | WORD32 |
| opr-14744.58 | 128 KB | 730ea9e0 | other_data | 0x00000 | WORD32 |
| opr-14745.59 | 128 KB | 4c934d96 | other_data | 0x00002 | WORD32 |
| opr-14746.62 | 128 KB | 2a266cbd | other_data | 0x40000 | WORD32 |
| opr-14747.63 | 128 KB | a4ad5e19 | other_data | 0x40002 | WORD32 |
| mpr-16310.15 | 512 KB | c078a780 | video_unk | 0x000000 | BYTE32 |
| mpr-16311.16 | 512 KB | 452a492b | video_unk | 0x000001 | BYTE32 |
| mpr-16312.14 | 512 KB | a25fef5b | video_unk | 0x000002 | BYTE32 |

`epr-18022.ic2` (64 KB) is in the zip but the fork does not load it into any region; its use is unknown.

## The i960's memory map

| Address | Size | What |
| --- | --- | --- |
| 0x00000000 | 2 MB | program ROM (`maincpu`) |
| 0x00200000 | 256 KB | RAM |
| 0x00500000 | 1 MB | work RAM (the game's state: fighters, camera, inputs) |
| 0x00800000 | 16 KB | geometrizer command port (display lists) |
| 0x00804000 | 16 KB | geometrizer program port |
| 0x00880000 | 16 KB | TGP function port |
| 0x00884000 | 16 KB | TGP FIFO |
| 0x00900000 | 512 KB | buffer RAM (shared with the TGP) |
| 0x00980000 | 64 B | TGP / geometrizer control |
| 0x00e00000 | 56 B | CPU control |
| 0x00e80000 | 8 B | interrupt request / enable |
| 0x00f00000 | 16 B | timers (25 MHz) |
| 0x01000000 | 64 KB | System 24 tile RAM (2D layers) |
| 0x01080000 | 512 KB | System 24 character RAM |
| 0x01800000 | 16 KB | palette RAM (2D layers; 3D colour bases from +0x2000) |
| 0x01810000 | 48 KB | colour translation tables (3D: R, G, B by luma) |
| 0x0181c000 | 4 B | Z-clip |
| 0x01c00000 | 32 B | 315-5649 I/O chip (inputs, EEPROM) |
| 0x01c80000 | 4 B | i8251 UART to the sound board |
| 0x01d00000 | 16 KB | backup RAM |
| 0x02000000 | 32 MB | data ROMs: `main_data` 0x0000000–0x1FFFFFF |
| 0x06000000 | 16 MB | data ROMs: `main_data` from 0x1000000 |
| 0x10000000 | | render mode |
| 0x10400000 | | polygon count (read) |
| 0x11600000 | 1 MB | framebuffers |
| 0x12000000 | 4 MB | texture RAM, sheet 0 (16 bits per 32-bit word written) |
| 0x12400000 | 4 MB | texture RAM, sheet 1 |
| 0x12800000 | 128 KB | luma RAM (8 bits per 32-bit word) |

## The sound board's 68000 (for later: audio comes last)

| Address | What |
| --- | --- |
| 0x000000 | sound RAM (512 KB) |
| 0x100000 | SCSP registers |
| 0x600000 | program ROM (`audiocpu`) |
| 0x800000 | `samples` 0x000000–0x1FFFFF |
| 0xa00000 | `samples` from 0x200000 |
| 0xe00000 | `samples` from 0x600000 |
