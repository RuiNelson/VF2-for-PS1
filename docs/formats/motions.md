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
  in tangent → a cubic Hermite. With h = t₁ − t₀ and x = (t − t₀) / h the result is
  (2x³ − 3x² + 1)·v₀ + (−2x³ + 3x²)·v₁ + (x³ − 2x² + x)·(h / 30)·out₀ + (x³ − x²)·(h / 30)·in₁: **the tangents are per
  30 frames** (1/30 is the word at 0x0D of the TGP's program). Found by running the program (`tools/analysis/tgp_emu.py`).

Setting a motion up (0x26EF0) fills the side's motion buffer: +78C the 60 kinds, +784 the key counts, +788 the
times, +780 the values. The 60 sampled values land in a buffer of 20 triples, then at the motion buffer's +690.

## Channels

Channels 0–35 (triples 0–11) are **angles**: the float is converted to an integer and kept as an s16
(65536 per turn). Channels 36–59 (triples 12–19) stay floats. When bit 6 of the block's first word is set, some
angle channels are negated after sampling (0x28AF8), which looks like a mirror; which case sets it isn't checked.

Where the triples go (the code at 0x2859C, after the 60 values are sampled and the angles turned to s16):

| Triples | Block offset | What |
| --- | --- | --- |
| 0 | +15A | near hand (part 5) |
| 1 | +168 | far hand (part 8) |
| 2 | +17C | foot A (part 12) |
| 3 | +18A | foot B (part 15) |
| 4 | +140 | read by the limb pass (below) |
| 5–11 | +BA8 + 6 × (t − 5) | among them the head (+BAE) and the pelvis (+BC0) |
| 12 | +80 | the root's offset from the position: three floats, in the world's axes (the hips' height is the second) |
| 13–19 | +B00 + 12 × (t − 13) | seven float triples: the targets of the limb pass and the body |

The slot table at 0x29714 lists 12 offsets; only its first four are used by this code. The other slots the pose builder
reads (+146…+157, +19A…+19F) belong to the fight code, which aims the body and head at the opponent with them; a
motion's pose is without them. A few are constants of the fighter (+172, +190, +192).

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

## The TGP's side (decoded: `tools/analysis/tgp_dis.py`, run by `tgp_emu.py`)

The TGP keeps a stack of matrices in its data RAM, each 12 words: a 3 × 3 rotation stored column by column
(word 3·j + i is row i of column j), then the position. A part's world matrix is `world = Σ column_j · v_j + position`.
The functions the pose builder uses (the command word is `fn << 23 | fn << 8 | fn`):

| Function | Arguments | What |
| --- | --- | --- |
| 0x01, 0x02 | | push a copy, pop |
| 0x06 | 3 floats | move the position by R · v |
| 0x0F | | read back the position (3 floats): the joint's world position (the block's +1F4 + 12 × part) |
| 0x11 | 9 floats | replace the rotation |
| 0x35 | side, offset | store the matrix into the part's slot (side 0: word 0x20 + offset of RAM 1, side 1: 0xE0 + offset) |
| 0x3F | 3 angles | rotate by three angles in turn |
| 0x6C, 0x6D, 0x6E | angle from the ring | rotate about X, Y, Z: the angle is the next word of the ring at 0x90E000 (64 words), which the i960 writes just before |
| 0x67, 0x68 | buffer word | store the matrix to, or load it from, buffer RAM |
| 0x69 | table entry, angle | the rotation of a limb-table entry turned by the angle about its third vector (the pose builder passes the heading) |
| 0x6B | 17 words | the limb solve (below) |

**The slots are the pose**: after the main pass the 16 part matrices are in the TGP's slots, and nothing else is
needed to draw the fighter.

**The limb pass** runs first. For each arm and leg the i960 sends function 0x6B: the joint's offset (3 floats), six
angles, a target (3 floats, from the block's +B00…), the two bone lengths and the buffer addresses of two table entries.
The TGP builds the limb's frame, solves the two-bone chain to the target, and writes two 12-word entries (the upper
and lower bone: three orthonormal vectors, the second pair sharing the hinge axis, then the joint position) at
0x3A00 + 12 × part for side 0 and 0x3B00 + 12 × part for side 1. Hips and chest get entries from function 0x67.

**The main pass** (0x16504–0x175F4) then goes part by part: translate by the skeleton's vector (function 0x06), apply
the table entry through 0x69 for the hips, chest, upper arms, forearms, thighs and shins, or the Euler angles of the
part's slots (0x3F and the ring rotations) for the head, hands, torso and feet; store (0x35) and read back (0x0F).
Hands and feet start from the root's rotation (function 0x11 with the matrix read back after the heading), so they
do not follow the limb above them.

## Checked against the machine

`tools/analysis/tgp_emu.py` runs the TGP's program. `tools/oracle/replay_check.py` starts it from the real machine's
own state at the start of frames of a fight, feeds it what the i960 sent, and compares every word it answers and the
limb tables it leaves: all match to the bit (function 0x4A, a polygon list read from buffer RAM that the i960 writes
elsewhere, is not replayed; no pose uses it).

`tools/oracle/pose_bake.py` gets a whole pose from the game itself: it writes a motion's sampled channels into the
block just after the evaluator's own placement (pc 0x28634), clears what the fight code adds, lets the pose builder
and the TGP run, and reads the 16 slots. Two bakes at different moments of a fight are bit-identical, which is the
test that nothing of the fight leaks in.

## Still to do

- The i960's side of the pose builder written out as behaviour (the prepass at 0x27C00–0x28180 and its helper at
  0x2901C: what it computes for the hips and chest, and the fight code's aim, which a plain motion does without). The
  baked poses are the test vectors for it.
- The limb solve (function 0x6B, 0x73E–0x888 in the TGP's program) as formulas: the poses it makes are all in
  `build/poses`.
- Channel kinds 0–2, which a motion leaves to other code, and the mirror flag (bit 6 of the block's first word).
- The move programs at 0x0200D34C (frame data, hit boxes, which motion they play and how fast). They are
  documented separately once read.
