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
