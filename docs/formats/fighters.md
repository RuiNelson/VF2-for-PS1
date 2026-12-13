# Fighters: records, models and polygon counts

Where a fighter's models are, and how many polygons each fighter has. Sources: the notes in
`extern/vf2-recomp/src/machine/random_fighter.cpp` (VF2 Version 2.1's tables), checked against the user's ROM
with `tools/extract/fighters.py`. Addresses are the i960's (see [../rom-map.md](../rom-map.md)); the object
format is in [3d-objects.md](3d-objects.md).

## Fighter numbers

Akira 0, Jacky 1, Sarah 2, Kage 3, Lau 4, Jeffry 5, Pai 6, Wolf 7, Shun 8, Dural 9, Lion 10. 11 and 12 (MUE and
KOJAC) are Lion's record again. 13 on are the second costumes, in the same order (13 Akira … 23 Lion).

## Tables

| Address | What |
| --- | --- |
| 0x0200620C | u32 per fighter number: its record |
| 0x020E0004 | 16 bytes per model id: +0 texture point address, +4 texture header address, +8 object address, +12 polygon limit (low 16 bits, 0: until the end marker) and texture header count (high 16 bits) |
| 0x02006278 | ten tables of 13 (by fighter number without the costume): the face lists |
| 0x000658A4 | u32 per fighter number: its list of what it wears that swings |

Model ids are below 0x2000. Every fighter model is in polygon ROM (object address bit 23 set).

Player 2's texture headers follow player 1's: add 4 × the header count (16-bit words) to the texture header
address. The geometry and texture points are shared.

## A fighter's record (0x50 bytes)

| Offset | What |
| --- | --- |
| +00 | the parts, close up: 16 model ids (below) |
| +04 | the skeleton (15 joints; not decoded yet) |
| +14 | the basic moves |
| +18–2C | sizes and weight (floats) |
| +30 | its texture set |
| +34 | the parts again, at a middle distance |
| +38 | the torso and waist again (in place of parts 9 and 1), and a 16-polygon model for the torso |
| +3C | the hands' poses (the +00 block's +40) |
| +40 | extras: Kage's and Pai's only |
| +44 | the parts again, far away |
| +48 | the hair drawn on the select screen's portrait (none for Kage and Dural) |

The 16 parts: 0 hips, 1 waist, 2 head, 3–5 the near arm (upper arm, forearm, hand), 6–8 the far arm, 9 torso,
10–12 a leg (thigh, shin, foot), 13–15 the other. Part 0 is a single polygon for every fighter.

The block +00 points at also holds the hands' poses: 32 model ids at +40 and 32 at +1C0, which stand in for
parts 5 and 8. Dural's block is only the 16 parts (the next record's block follows it), and she has no poses.

## Faces

The head (part 2) is drawn from face lists: blinks and expressions, each frame a model. Each list's entries are
chained at +10; an entry's +08 points at its frames: +02 their count, +04 a table of 16 bytes per model (the first
costume's at +0, the second's at +4), +08 a byte per frame indexing that table. Dural has none: her head is
part 2.

Every face frame of a fighter has the same polygon count as the others (only the vertices move), and the same
count as part 2 or close to it.

## What swings

Headband tails, Jacky's hair, Lau's plait, Pai's and Sarah's hair, Kage's hood tails, Shun's gourd, and so on.
The list is a stream of ops, each a word followed by its arguments:

| Op | Arguments | What |
| --- | --- | --- |
| 0 | none | end |
| 1 | 8 | a swing's settings |
| 2 | 15 | what the strands after it hang from and rest on |
| 3 | 2 | |
| 4 | 5 | a strand: its kind, the part it hangs from (a slot of the 16; kind 1: the strand before's) |
| 5 | 16 | a link of the strand: arguments 6, 7 and 8 are its models close up, middle and far |

These models are drawn on top of the 16 parts.

## Polygon counts (Version 2.1)

Counted by `tools/extract/fighters.py`, which walks each model as the geometrizer does and counts the polygons
it draws (link type ≠ 0). As a check, every polygon's stored normal matches the one its vertices give.

"Near" is what a fighter draws close up in a fight: the 16 parts plus what swings. Faces and hand poses replace
parts 2, 5 and 8 frame by frame and don't add to it.

### First costume

| Fighter | Near | Body | Quads | Triangles | Swinging | Middle / far | Face frames | Hand poses |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Akira | **1291** | 1267 | 982 | 285 | 24 | 445 | 284 | 106 |
| Jacky | **1318** | 1111 | 861 | 250 | 207 | 452 | 248 | 106 |
| Sarah | **1283** | 1219 | 938 | 281 | 64 | 437 | 303 | 106 |
| Kage | **1138** | 1104 | 890 | 214 | 34 | 392 | 286 | 106 |
| Lau | **1347** | 1275 | 1024 | 251 | 72 | 422 | 294 | 106 |
| Jeffry | **1271** | 1193 | 969 | 224 | 78 | 452 | 325 | 106 |
| Pai | **1270** | 1144 | 950 | 194 | 126 | 425 | 253 | 106 |
| Wolf | **1300** | 1196 | 937 | 259 | 104 | 433 | 311–319 | 106 |
| Shun | **1295** | 1196 | 917 | 279 | 99 | 421 | 330 | 106 |
| Dural | **1284** | 1284 | 954 | 330 | 0 | 440 | none | none |
| Lion | **1301** | 1241 | 965 | 276 | 60 | 432 | 279 | 106 |

### Second costume

| Fighter | Near | Body | Quads | Triangles | Swinging | Middle / far |
| --- | --- | --- | --- | --- | --- | --- |
| Akira | 1269 | 1243 | 962 | 281 | 26 | 445 |
| Jacky | 1280 | 1073 | 801 | 272 | 207 | 465 |
| Sarah | 1273 | 1203 | 958 | 245 | 70 | 439 |
| Kage | 1282 | 1250 | 1042 | 208 | 32 | 437 |
| Lau | 1358 | 1286 | 1019 | 267 | 72 | 426 |
| Jeffry | 1248 | 1170 | 944 | 226 | 78 | 446 |
| Pai | 1262 | 1136 | 968 | 168 | 126 | 435 |
| Wolf | 1321 | 1217 | 955 | 262 | 104 | 447 |
| Shun | 1292 | 1193 | 907 | 286 | 99 | 437 |
| Dural | 1284 | 1284 | 954 | 330 | 0 | 440 |
| Lion | 1305 | 1181 | 933 | 248 | 124 | 444 |

In short: **1138–1358 polygons close up (about 1285 on average), 75–80% of the body in quads**, and about a third
of that (392–465) at a distance. Swinging parts add 0–207 (Jacky's hair is the most). The middle and far
levels have different models but the same counts.

For the PS1 budget ([../benchmark-polygon-budget.md](../benchmark-polygon-budget.md)): the benchmark's
stand-ins have 1216 polygons each, so the real fighters are up to about 140 more each with what swings.

## Not done yet

- The skeleton (+04): until it is decoded, each part is extracted in its own space and the parts are not put
  together.
- Texels: the UVs and texture rectangles are known, but not where the game loads the texels from.
