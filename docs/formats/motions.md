# Motions: how a fighter is posed

How VF2 turns its motion data into the 16 parts' matrices. Found in Version 2.1's i960 program with
`extern/vf2-recomp`'s `vf2dis`; addresses are the i960's. The skeleton and the parts are in
[fighters.md](fighters.md).

## Overview

1. A fighter's **move** (a bytecode program, table at 0x0200D34C) picks a **motion** by number and plays it.
2. Each frame the **motion evaluator** samples the motion's 60 channels at the current time. The keyframe
   interpolation itself runs on the TGP.
3. The 60 values (20 triples) are spread over the fighter's **angle slots** in its block.
4. The **pose builder** sends the TGP, part by part down the hierarchy: a translation by the skeleton's offset,
   then that joint's rotations. It keeps the 16 resulting matrices for drawing.

## The player block (the parts used here)

Each side has a block in work RAM (player 1's address at 0x500804, player 2's at 0x500808).

| Offset | Size | What |
| --- | --- | --- |
| +04 | u8 | side (0 or 1) |
| +18 | 3 floats | position |
| +26 | s16 | heading (65536 per turn) |
| +40 | 16 × u32 | the parts' model ids, copied from the record's +00 block |
| +8C | 15 × 3 floats | the skeleton, copied from the record's +04 |
| +140 | 40 × s16 | joint angles (cleared when the fighter is loaded) |
| +190 | u32 | the record |
| +1A0 | u32 | the basic moves (record +14) |
| +1A8 | u16 | the motion playing |
| +1B0 | u8 | fighter number |
| +1F4 | 16 × 12 bytes | the parts' matrix results, one per part (+1F4 + 12 × part) |
| +BA8 | 7 × 3 × s16 | more joint angles (from motion triples 5–11) |
| +BD8 | u32 | the side's motion buffer (0x520000 for side 0, 0x5207C8 for side 1) |
| +BE6–C22 | s16 | angle adjustments added per joint (zero when idle) |

Copying the record into the block: 0x13F08.

## Motion table and data

`0x02120004`: u32 per motion number, a pointer into the data ROM. Version 2.1 has motions 1–1359 (about 4.9 MB);
the words after that aren't motions. A motion's data is **not 4-byte aligned**: its padding is relative to its
own start.

```text
+0          u16   frame count
+2          20 bytes, one per triple of channels: the channels' kinds
            then one byte per channel of kind 5 or 6: its key count
            padding to a multiple of 4 from the motion's start
times       one float per key of every kind-5/6 channel, in channel order: the key's frame
values      per channel, in channel order (below)
```

The kinds byte of triple t gives channels 3t, 3t+1, 3t+2:

- bits 6–7 not zero: all three channels are of kind (bits 6–7) − 1, that is 0, 1 or 2;
- bits 6–7 zero: channel 3t+i is of kind ((byte >> 2i) & 3) + 3, that is 3 to 6.

| Kind | Values | Meaning |
| --- | --- | --- |
| 0, 1, 2 | 1 word | not set by the motion (left to other code; not decoded) |
| 3 | none | zero |
| 4 | 1 float | constant |
| 5 | 1 float per key | linear between keys |
| 6 | 3 floats per key: value, in tangent, out tangent | Hermite curve between keys |

Times are floats in frames. Keys start at frame 1.0, and the last key's time is the frame count (true of all
1358 motions with keys). A channel holds its last value after its last key.

Evaluator: 0x28780 (frame 1), 0x28918 (frame t). To sample a channel of kind 5 or 6 at time t, find the first key
whose time is ≥ t. If it is equal, that key's value is the answer. Otherwise the previous key and this one are
sent to the TGP:

- kind 5, function 0x31: previous value, next value, t − t₀, t₁ − t₀ → a linear blend;
- kind 6, function 0x32: t₁ − t₀, t − t₀, previous value, next value, previous key's out tangent, next key's
  in tangent → a cubic Hermite.

Setting a motion up (0x26EF0) fills the side's motion buffer: +78C the 60 kinds, +784 the key counts, +788 the
times, +780 the values. The 60 sampled values land in a buffer of 20 triples, then at the motion buffer's +690.

## Channels

Channels 0–35 (triples 0–11) are **angles**: the float is converted to an integer and kept as an s16
(65536 per turn). Channels 36–59 (triples 12–19) stay floats. When bit 6 of the block's first word is set, some
angle channels are negated after sampling (0x28AF8), which looks like a mirror; which case sets it isn't checked.

Where the angle triples go (0x2859C, slot table at 0x29714):

| Triples | Block offset | Joint |
| --- | --- | --- |
| 0 | +15A | near hand (part 5) |
| 1 | +168 | far hand (part 8) |
| 2 | +17C | foot A (part 12) |
| 3 | +18A | foot B (part 15) |
| 4 | +140 | (+140–144) |
| 5–11 | +BA8 + 6 × (t − 5) | among them the head (+BAE) and the pelvis (+BC0) |

Triples 12–19 (floats) aren't placed yet. The joints that take no Euler angles of their own are the ones the
pose builder hands to TGP function 0x69 (next section), so these floats are probably the limbs' targets (hand
and foot positions, then a two-bone solve). **This is a guess, not checked.**

## The pose builder (0x16504–0x1769C)

The i960 writes TGP commands into the FIFO. Function numbers are the command word's bits 23–28 (0x03000606 is
function 6, for example). Per part, in hierarchy order:

| Part | Translation | Rotations | Result |
| --- | --- | --- | --- |
| 0 hips | block +18 (position) | heading (+26), then function 0x69 | +1F4 |
| 1 chest | skeleton vector 0 (+8C) | function 0x69, table entry 1; adjustment +BE6 | +200 |
| 2 head | vector 1 (+98) | Euler angles +BAE/+BB0/+BB2 (function 0x3F), then +C0E, +C0C, +C10, +150, +14E | +20C |
| 3, 4 near arm | vectors 2, 3 | function 0x69 | +218, +224 |
| 5 near hand | vector 4 | +15E, +15C, +15A, then adjustments +BEA, +BE8, +BEC | +230 |
| 6, 7 far arm | vectors 5, 6 | function 0x69 | +23C, +248 |
| 8 far hand | vector 7 | +16C, +16A, +168, then +BF0, +BEE, +BF2 | +254 |
| 9 pelvis | vector 8 | Euler angles +BC0/+BC2/+BC4, then +C20, +C1E, +C22, +172, +170 | +260 |
| 10, 11 leg A | vectors 9, 10 | function 0x69 | +26C, +278 |
| 12 foot A | vector 11 | function 0x11, then +180, +17E, +17C, +BF6, +BF4, +BF8 | +284 |
| 13, 14 leg B | vectors 12, 13 | function 0x69 | +290, +29C |
| 15 foot B | vector 14 | function 0x11, then +18E, +18C, +18A, +BFC, +BFA, +BFE | +2A8 |

Single-axis rotations are TGP functions 0x6C, 0x6D and 0x6E (one s16 angle each, through buffer RAM at
0x90E000). Functions 1 and 2 bracket the arms and legs (they look like push and pop of the matrix stack).

Function 0x69 takes an address in the TGP's memory, 0x3A00 + 12 × part for side 0 and 0x3B00 + 12 × part for
side 1, plus the heading. What it does there needs the TGP's own program (`copro_tgp_tables`), which isn't read
yet.

## Still to do

- The TGP functions 0x11, 0x3F and 0x69, and which axis 0x6C–0x6E turn about. The MB86234 program in the
  `copro_tgp_tables` region holds the answer.
- Triples 12–19 and channel kinds 0–2.
- The move programs at 0x0200D34C (frame data, hit boxes, which motion they play and how fast). They are
  documented separately once read.
