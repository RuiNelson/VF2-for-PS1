# Benchmark: the arcade fighters' polygon budget on the PS1

Can the PS1 draw two fighters with as many polygons as the arcade's, at 60 fps? This test answers that with
**original stand-in fighters**: generic mannequins with their own moves (`engine/src/fighter.c`). Only polygon
counts are taken from the arcade game. Nothing of its geometry, textures or animation is used.

## The arcade budget (measured)

`tools/analysis/fighter_budget.py` counts the polygons of each fighter record's 16 body parts in the user's
ROM. It writes only counts.

| Level of detail | Min | Max | Mean | Quads |
| --- | --- | --- | --- | --- |
| near (record +00) | 1104 | 1284 | **1209** | ~78% |
| far (records +34, +44) | 378 | 452 | 417 | ~75% |

These counts cover the 16 body parts only. Face frames and swinging extras (cloth, hair) come on top.

## The arcade's textures (measured)

At the near level, **about 80% of each fighter's polygons are textured** (79–99%). Their texture headers point
at 23–49 rectangles (32×32 to 256×256), covering **about 120–190 KB of texels at 4 bpp** per fighter (counted
as the union of the 32×32 tiles they cover).

## The test

- **Fighters:** 2 × **1216 polygons** (960 quads + 256 triangles, 1120 vertices), 16 jointed parts. Every
  joint is animated every frame (eased keyframes plus breathing), as in a fight.
- **Ring:** 16 × 16 cells, 256 quads, 10 m across (5.2 m in the first runs).
- **Rendering:** one light, one brightness per face, as on Model 2. The quads are textured (POLY_FT4, the
  texture modulated by the face's brightness) and the end caps are flat: **79% textured**. Each fighter has
  two generated 4 bpp 256×256 texture pages (**128 KB**) with a 16-colour palette: cloth, skin, belt and boots.
  Back faces are culled on screen, and polygons are sorted into a 2048-entry ordering table.
- **Camera and HUD:** a side-on fight camera that follows the fighters and backs off as they part, with an
  original fighting-game HUD (energy bars, a seven-segment clock, round lamps). Triangle switches to a 360°
  orbiting camera for debugging.
- **Screen:** 320 × 240, NTSC (263 scanlines per frame).
- **Build:** `cmake --preset release` (-O2), run in DuckStation.

Scanlines are counted with the hblank timer. "CPU" is when the CPU has finished building the frame. "GPU done"
is when the GPU has finished drawing it.

## Results

| Version | Per fighter (CPU) | Ring (CPU) | CPU total | Frame rate |
| --- | --- | --- | --- | --- |
| Straightforward C, debug build | ~200 lines | 34 | 417 | 30 |
| Optimised per-face loop | 81–91 | 28–58 | 273–300 | 30 |
| + non-blocking debug text | 82–89 | 42 | **~216** | **60** |
| + textures (79% of polygons), orbit camera | 92–106 | 35 | 235 | **60** |
| + fight camera, HUD | 93–107 | 28 | **~231** | **60** |

With textures, the fight camera and the HUD, the GPU finishes at about **line 241 of 263**, leaving about 20
lines spare. The CPU finishes at about 231.

What made the difference:

1. **The per-face loop.** At the start it read everything from main RAM, which is slow and has no data cache,
   and reloaded the same values through pointers. These changes cut it to well under half:
   - transformed vertices kept in the 1 KB scratchpad;
   - faces packed into 2 words (8-bit indices, 8-bit normals, flags);
   - a 256-entry colour ramp in place of three multiplies;
   - GPU packets written as whole words.
2. **The debug text.** PSn00bSDK's `FntFlush` calls `DrawSync(0)`, so it waited for the GPU to finish the
   scene: about 70 lines of CPU time lost each frame. Sorting the text into the frame's own ordering table
   (`FntSort`) removed the wait.

## A 3D stage

`engine/src/stage.c` adds an original 3D stage around the ring (a stone arena at dusk), **1090 polygons** in
all with the ring floor:

- the ring as a raised platform;
- the arena's ground;
- four textured stone pillars;
- a textured stone wall all round;
- a skyline of 28 textured blocks beyond the wall;
- a gradient sky band.

It is lit once when built and transformed once per frame with the camera. Whole objects whose bounding
sphere is out of view are skipped. The depth for sorting became depth / 8, so the ordering table reaches the
far scenery.

| Scene | CPU done (of 263 lines) | Stage CPU | Polygons drawn | Frame rate |
| --- | --- | --- | --- | --- |
| Fighters, ring, HUD | ~231 | none | ~1100 + 256 | 60 |
| + 3D stage | **~322** | 92 | ~1100 + ~435 | **30** |
| + sky only above the wall | ~324 | 94 | ~1100 + ~435 | 30 |

With a fighting-game camera framing (a long lens, about 26° across, the camera 10–12 m back), a 10 m ring
and a lower arena wall, the stage costs about 60 lines and the frame finishes at about **line 287**: still
30 fps.

**With a full 3D stage the frame no longer fits: 30 fps.** The CPU is the limit: about 60 lines over. The
fighters take about 105 lines each, the stage about 94 and the ring about 23. The GPU finishes just after the
CPU, so filling the screen is not what holds it back. Drawing less sky changed nothing.

This matches the choice Tekken 3 made on the PS1 (2D panoramas instead of 3D stages). It also shows the
difference with the Saturn: its VDP2 draws scrolling and rotating background planes, floors included, in
hardware, without the CPU or the polygon budget. On the PS1 every part of a background costs polygons.

## Back to 60 fps

The goal is 60 fps, with the fighters still at the arcade's full near budget (2 × 1216 polygons). Profiling
the fighters with timer 2 (system clock / 8) showed where the time went: animation 3 lines, matrices 21,
vertex transform 35, and **per-face work 160 lines** for both fighters. The R3000 has no data cache, so
every read from main RAM costs.

Changes that paid off:

- **Fighters: nothing read from memory per face.** A part is a regular grid (8 columns × its rings, then
  two fans), so each face's vertex indices and texture coordinates follow from its column and ring.
- **Fighters: lighting per column and per ring.** A face's normal is about (column across, ring's tilt), so
  its light is a column term plus a ring term: two additions, no multiply.
- **Fighters: whole columns culled.** A column facing well away from the camera is skipped; one facing well
  towards it skips the per-face back-face test. The head, close to a sphere, is still tested face by face.
- **Fighters: matrices built straight in camera space.** One matrix composition less per part.
- **Stage: whole surfaces culled before transforming.** Every wall, block side, top and ground slab is an
  object with its plane: skipped if the camera is behind it. Blocks and pillars are also skipped as a group
  when their bounding sphere is out of view.
- **Stage: geometry nobody sees isn't built.** The skyline's lower parts are hidden by the wall from the fight
  camera, and the ground slab on the camera's side is hidden by the ring.
- **Scratchpad.** The ring's vertices, each stage object's, and each fighter part's per-ring terms live in
  the 1 KB scratchpad.
- **GPU: no screen clear in the fight view.** Sky, haze, scenery and ring cover the screen.
- **Debug overlay.** It was costing a frame's worth of time: `FntFlush` waited for the GPU, and `sprintf`
  cost ~20 lines. It now uses `FntSort` and a minimal integer formatter, and the text is rebuilt twice a
  second.

Two things that did *not* matter, measured: drawing the stage untextured (the GPU time barely changed), and
CPU/GPU bus contention (with the GPU idle, the fighters cost the same).

| Scenery | Frame done (CPU, of 263) | Stage | Fighters (each) | Frame rate |
| --- | --- | --- | --- | --- |
| 2D panorama, before | ~248 + overlay | 16 | 106–111 | 30 |
| 2D panorama, after | **~225** | 5 | ~101 | **60** |
| 3D stage, before | ~287 + overlay | ~60 | ~105 | 30 |
| 3D stage, after | **~247** | 28 | ~100 | **60** |

Both run at **60 fps with the arcade's full fighter budget**. The 2D panorama leaves about 38 lines spare and
the 3D stage about 16.

## Moves and a simple fight

The stand-ins' moves are original keyframed poses, eased joint by joint. Every transition starts from the
pose the fighter is in, so an interrupted move flows into the next. The moves are jab, one-two, elbow, low
kick, front kick, high kick, uppercut, sweep, steps, guard, hit reaction, a knockdown (thrown back, a fall
with a bounce, lying on the mat) and getting up (sitting up, one knee, guard).

The hips' joint turns the whole body, which is how a fighter leans, falls and lies down. Attacks land on the
last frame of their hitting key if the opponent is within reach. The opponent then guards (sometimes), is
hurt or is knocked down, and the energy bars and rounds follow the hits. A small random AI closes in, picks
attacks and gets up.

All of this costs about **2–3 scanlines a frame** for both fighters.

## CPU use (fight camera, 60 fps)

| Work | Panorama | 3D stage |
| --- | --- | --- |
| Fighters (2 × 1216 polygons) | ~204 lines (78%) | ~201 lines (76%) |
| Ring | 9 (3%) | 9 (3%) |
| Stage | 5 (2%) | 28 (11%) |
| HUD, overlay, frame set-up | ~8 (3%) | ~9 (3%) |
| **Frame total** | **~226 of 263 (86%)** | **~247 of 263 (94%)** |

Within the fighters: faces about 145 lines, vertex transform 35, matrices 18, moves and AI 2–3.

## Freeing CPU time for the game

Moves and AI cost almost nothing, but the drawing left only 6–14% of the CPU for the rest of a real game
(fight logic, AI, sound driver). Two further changes, with the engine split into modules
(`engine/README.md`):

- **Pre-built GPU packets for the fighters.** Every face has its own packet, one set per frame buffer. What
  never changes (texture coordinates, palette, texture page) is written once at start-up. Each frame writes
  only the OT link, the colour and the four screen positions: 6 words of a textured quad's 10, and no
  per-frame primitive room is used.
- **One map for the scratchpad.** Each user's layout is checked at compile time. This caught the ring's
  per-vertex flags overflowing it; they now live in RAM.

| Scenery | Frame done (of 263) | CPU used | Fighters (each) | Frame rate |
| --- | --- | --- | --- | --- |
| 2D panorama | ~226 → **~182** | 86% → **69%** | ~102 → ~79 | 60 |
| 3D stage | ~247 → **~200** | 94% → **76%** | ~100 → ~78 | 60 |

That leaves about 24–31% of the CPU for the game itself.

## Compilers: GCC against LLVM

The same engine, built with GCC 15.2 and with clang 23 (LLVM), measured in the same scene (2D panorama, fight
camera, 60 fps):

| Compiler | Frame done (of 263) | Fighters' faces | Executable |
| --- | --- | --- | --- |
| GCC 15.2, -O2 | ~182 | 100 | 44 KB |
| clang 23, -O2 | ~183 | 101 | 48 KB |
| clang 23, -O3 | **~179** | 97 | 58 KB |

LLVM produces working PS1 code (MIPS I, with load delay slots handled), but it is no faster at -O2 and only
1–2% faster at -O3, for a 30% bigger executable. As the profile showed, the time goes into memory traffic,
which no compiler removes. GCC stays the default; clang is a second opinion.

Getting there needed, in our PSn00bSDK fork:

- **Numeric register names** in the GTE macros' clobber lists.
- **Assembler macros** standing in for `ctc2`, `cfc2` and `cop2`, which LLVM's assembler refuses for MIPS I.
- **An `elf2x` fix:** it converted a `GNU_STACK` program header as if it were code at address 0.

It also needed **`-mno-check-zero-division`** for clang. Its division-by-zero check uses `teq`, a MIPS II
instruction the R3000 doesn't have, so the first division crashed the program at start-up.

## Towards 50 scanlines a fighter

The aim was 50 scanlines a fighter, at -O3. Measured at each step, 60 fps throughout:

| Step | Scanlines a fighter |
| --- | --- |
| Before (GCC -O2) | ~79 |
| -O3 (set on our sources; the SDK forces -O2 on targets) | ~72 |
| Joint matrices rebuilt only when the animation changes them, in closed form | matrices: 9 → 4 |
| Vertices column by column; columns the camera can't see not transformed | (transform unchanged within noise) |
| Faces chained per column, at the column's depth (a part is convex) | |
| Facing per face = column term + ring term; exact test only near edge-on | |
| Colour written only when a column's light changes; caps chained the same way | |
| Arguments in registers with `restrict` (a struct had forced reloads from RAM) | **~67–72 (panorama), ~62–71 (sprite backdrop)** |

50 was not reached. What stands in the way, measured:

- **Unit costs in DuckStation** (cycles):
  - a read from main RAM: ~7, a read from the scratchpad: ~2;
  - a vertex transformed (two `lwc2` from RAM, RTPT, stores): ~28;
  - a quad written from its pre-built packet: ~15, or ~28 with its colour;
  - the same with the exact back-face test: ~53.
- **The same code costs more inside a frame than at start-up.** With the sprite backdrop (two sprites for the
  GPU to fetch) a fighter costs ~6 scanlines less than with the panorama. The GPU's DMA reading the previous
  frame's packets from RAM competes with the CPU for the bus.
- **The floor of the work:**
  - ~1000 vertices to transform (~13 scanlines at isolated cost);
  - ~650 quads examined and ~530 polygons drawn a fighter (~10–14 scanlines);
  - matrices and set-up (~8 scanlines).

  Reaching 50 means cutting work, not code.

Options that do:

- **A lower level of detail when the camera backs off.** The arcade game itself has ~417-polygon far models.
- **Sorting per part** rather than per column. This is fewer OT links, but joints can sort wrongly.
- **Fewer, larger triangles at the ends of limbs.**

## A full-screen sprite backdrop

`engine/src/backdrop.c` replaces ring, stage and sky with an original 2D picture (a courtyard at dusk: dithered
sky, mountains, a low wall with lamps, a stone floor in perspective). It is 512 × 240 at 4 bpp in two texture
pages, drawn as **two `SPRT`s** (each after the `DR_TPAGE` selecting its page) and scrolled with the camera.

| Scenery | Frame done (of 263) | CPU |
| --- | --- | --- |
| 3D stage | ~187 | 71% |
| 2D panorama, 3D ring | ~170 | 65% |
| **Sprite backdrop, no ring** | **~145** | **55%** |

On the Saturn, VDP2 gives this kind of background, scrolling and with its floor plane rotating, for free. On
the PS1 it is two sprites and some fill, the cheapest of the three.

## What this does not cover yet

- **Real textures.** The generated textures have the arcade's share and size, but not its mipmaps or texture
  page layout.
- **Resolution.** The arcade runs at 496 × 384, and this test at 320 × 240.
- **Real hardware.** DuckStation's timing is close to the real console but not exact. The numbers should be
  checked on a real console.
- **Game logic, collisions and sound,** which also need CPU time in a real fight.

## For comparison: Tekken 3 on the PS1

Little has been published about Tekken 3's internals, and what there is consists mostly of estimates:

- Reviews and retrospectives agree that the port **reduced the character polygon counts** and the resolution
  slightly compared with the arcade (System 12), and **replaced the 3D backgrounds with 2D panoramas**, to
  keep 60 fps.
- One forum estimate puts its characters at **about 1500 polygons**. An emulator counter reading quoted on
  another forum gives **1000–2000 triangles per frame**. Neither says how it was measured.
- Sony's PlayStation Blog estimates **about 100 polygons** for Kazuya's face on the PS1.
- An Edge "Making Of" feature says Namco **compressed the animation data** heavily for the console versions.

What this suggests for the comparison: a 2 × ~1200-polygon textured fighter budget at 60 fps is about what
the PS1's best-known fighting game managed, and it fits here with about 20 lines to spare. Tekken 3 got there
by giving up 3D stages, so the next test is a stage background: 2D panoramas as Tekken 3 used, against a 3D
stage.

Sources:
[Wikipedia: Tekken 3](https://en.wikipedia.org/wiki/Tekken_3) ·
[GameSpot review](https://www.gamespot.com/ps/action/tekken3/review.html) ·
[Edge: The Making Of…](https://www.pressreader.com/australia/edge/20150115/283334700662377) ·
[Virtua Fighter forum: "a question of Poly's"](https://virtuafighter.com/threads/a-question-of-polys.1401/) ·
[Beyond3D forum: average PS1 polygon counts](https://forum.beyond3d.com/threads/psone-what-was-the-avg-polygon-count-for-the-avg-game.13574/) ·
[PlayStation Blog: polygonal evolution](https://blog.playstation.com/archive/2019/12/16/from-kratos-to-the-fearsome-rathalos-see-the-polygonal-evolution-of-5-iconic-playstation-characters) ·
[drew1440: Tekken 3](https://drew1440.com/2022/08/02/tekken-3/)
