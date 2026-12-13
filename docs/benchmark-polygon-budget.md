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

## The test

- **Fighters:** 2 × **1216 polygons** (960 quads + 256 triangles, 1120 vertices), 16 jointed parts. Every
  joint is animated every frame (eased keyframes plus breathing), as in a fight.
- **Ring:** 16 × 16 cells, 256 quads, 5.2 m across.
- **Rendering:** flat-shaded polygons with one light, lit per face as on Model 2. Back faces are culled on
  screen, and polygons are sorted into a 2048-entry ordering table.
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

At 60 fps there are about 30–45 lines left over in each frame (CPU done at about 216, GPU at about 229, of 263).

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

## What this does not cover yet

- **Textures.** The arcade's fighters are textured, and these are not. Textured polygons cost the GPU more:
  fill rate, texture page changes. The GPU finished at line 229, so the GPU side has the least room left.
- **A stage.** Only a floor is drawn here. The arcade game has full 3D stages.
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

What this suggests for the comparison: a 2 × ~1200-polygon fighter budget at 60 fps is about what the PS1's
best-known fighting game managed. But Tekken 3 got there with textured characters only because it gave up 3D
stages, so the next test should add textures and a stage background.

Sources:
[Wikipedia: Tekken 3](https://en.wikipedia.org/wiki/Tekken_3) ·
[GameSpot review](https://www.gamespot.com/ps/action/tekken3/review.html) ·
[Edge: The Making Of…](https://www.pressreader.com/australia/edge/20150115/283334700662377) ·
[Virtua Fighter forum: "a question of Poly's"](https://virtuafighter.com/threads/a-question-of-polys.1401/) ·
[Beyond3D forum: average PS1 polygon counts](https://forum.beyond3d.com/threads/psone-what-was-the-avg-polygon-count-for-the-avg-game.13574/) ·
[PlayStation Blog: polygonal evolution](https://blog.playstation.com/archive/2019/12/16/from-kratos-to-the-fearsome-rathalos-see-the-polygonal-evolution-of-5-iconic-playstation-characters) ·
[drew1440: Tekken 3](https://drew1440.com/2022/08/02/tekken-3/)
