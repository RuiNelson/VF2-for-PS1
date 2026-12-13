# engine

The PS1 engine: C on PSn00bSDK, built with CMake. Right now it runs the polygon-budget benchmark: two original
stand-in fighters (meshes embedded from `build/assets`, made by `python3 tools/extract/mannequin_vfm.py`) at the arcade fighters' polygon budget, fighting at 60 fps (see
[../docs/benchmark-polygon-budget.md](../docs/benchmark-polygon-budget.md)).

## Building and running

The demo's models are files in `build/assets`; make them first with `python3 tools/extract/mannequin_vfm.py`.

```bash
cmake --preset release        # -O2: use this one to measure
cmake --build build-release
```

Release builds compile our sources at `-O3`. The SDK adds `-O2` to every target, so `-O3` is set on the sources, which come last. `cmake --preset default` builds a debug build (`-Og`) into `build/`. Either gives `vf2ps1.bin` + `.cue`, which
you can open in DuckStation or pcsx-redux. To start in the 3D stage or the sprite backdrop instead of the panorama, add
`-DCMAKE_C_FLAGS=-DSTART_IN_3D` or `-DCMAKE_C_FLAGS=-DSTART_IN_SPRITES` when configuring.

Controls (player 1):

| Button | What it does |
| --- | --- |
| Circle | cycles the scenery: 2D panorama, 3D stage, full-screen sprite backdrop (no ring) |
| Triangle | switches between the fight camera and the orbiting camera (d-pad: turn, move in and out) |
| Select | shows or hides the timings overlay |
| Cross | pauses the fighters |

### Building with clang (optional)

GCC is the default and what the presets use. clang (LLVM) also builds a working engine with our PSn00bSDK
fork; its code runs about as fast (see the benchmark's compiler comparison). To compile a file with it, use
these flags:

```text
--target=mipsel-none-elf -march=mips1 -mabi=32 -msoft-float -mno-abicalls -fno-pic -G0
-mno-check-zero-division -ffreestanding -fno-builtin -fdata-sections -ffunction-sections -fsigned-char
```

Then link with GCC's command as the presets do. `-mno-check-zero-division` is required: clang's check uses
`teq`, which the R3000 doesn't have.

## Modules

Each module has one job and a small header. Headers say what a module does and how to call it; the `.c`
files say how.

| Module | Job |
| --- | --- |
| `main.c` | Start-up, and the frame loop: it calls the modules in order and holds no logic of its own |
| `gfx` | Video: screen, the two frame buffers (ordering table + primitive room), the `DrawContext` every drawing module draws into, primitive helpers (`gfx_link`, `gfx_rect`, `gfx_band`) |
| `input` | Controllers: what is held, what was just pressed |
| `camera` | The fight camera (side-on, long lens, following the fighters) and the orbit camera; the horizon |
| `ring` | The ring's floor |
| `stage` | The 3D stage around the ring, and the sky |
| `panorama` | The 2D panorama that can replace the distant stage |
| `backdrop` | A full-screen 2D backdrop of sprites, replacing ring, stage and sky |
| `vfm` | The generic mesh renderer: loads a model in the VFM1 format ([../docs/formats/vfm.md](../docs/formats/vfm.md)) and draws it from one matrix per part |
| `fighter` | A fighter's public API (`fighter.h`). `fighter_model.c` holds the skeleton and the part matrices, and draws through `vfm`. `fighter_moves.c` holds the poses, moves, hits and the simple AI. `fighter_internal.h` is what the two share |
| `match` | A match's rules: clock, energy, rounds |
| `hud` | The HUD: energy bars, clock, round lamps |
| `stats` | The timings overlay |
| `world.h` | Units and fixed measures (ring, ground, arena, light) |
| `vram.h` | The VRAM layout: framebuffers, texture pages, palettes |
| `scratch.h` | The scratchpad's rules: who uses it, when |
| `profile.h` | Timing: scanlines (`VSync(1)`) and timer 2 ticks |
| `texgen.h`, `text.h` | Helpers: generated textures (`bgr15`, `noise`), integer text without `sprintf` |

## A frame

1. `input_poll`, then the toggles; `camera_control`.
2. `gfx_begin_frame`: the OT is cleared and the context reset; `camera_update` points the camera.
3. Drawing, each module sorting its polygons into the OT:
   - `ring_draw`;
   - `stage_draw`;
   - for each fighter, `fighter_update` (its moves, then whether it hits) and `fighter_draw`.
4. `match_update`, then `hud_draw` (OT slot 0, in front of everything).
5. `panorama_draw` and `stage_sky` (the deepest slot, behind everything), then the overlay.
6. `gfx_end_frame`: it waits for the GPU to finish the previous frame and for the vertical blank, then shows
   this frame and starts drawing it.

## Rules that keep it fast

The R3000 has no data cache, and 60 fps leaves 263 scanlines of CPU time a frame. So:

- **Per-polygon loops read as little main RAM as possible.** Hot data goes in the scratchpad (see
  `scratch.h`). Data that doesn't change between frames is written once: the fighters' GPU packets are
  pre-built, and each frame only writes the link, colour and positions.
- **No `sprintf` or `FntFlush` in the frame.** `sprintf` costs about 20 scanlines; `FntFlush` waits for the
  GPU. Use `text.h` and `FntSort`.
- **Measure before and after.** The overlay shows each stage's scanlines. `fighter_profile` splits a
  fighter's time between animation, matrices, vertex transform and faces.
- **Every scratchpad layout is checked by a `_Static_assert`, and every VRAM area is listed in `vram.h`.**

## Units

Millimetres; Y points down (negative is up); angles are 4096 to the turn; matrices and normals use 4096 = 1.0
(GTE fixed point), unless a comment says otherwise. Colours in primitives are BGR words.
