# CLAUDE.md

Guidance for Claude Code (and other contributors) working in this repository.

## Project

An experimental, non-commercial proof-of-concept port of Virtua Fighter 2 (arcade, Sega Model 2A) to the
PlayStation 1, with 1P vs CPU and 2P (PvP) modes. See [README.md](README.md) for the layout and build steps.

- **The goal is a faithful port of the original game, not a new game.** The PS1 version must look and play like
  the arcade as closely as the hardware allows. All of the game's content (models, textures, animations, move
  and AI data, 2D graphics, sound) is read from the user's ROM at build time and converted; nothing is redrawn,
  remodelled or redesigned. Where the PS1 forces a change (polygon budget, texture depth, resolution), keep it
  as close to the original as possible and document it.
- **Order of work:** native formats and extraction first, then drawing fighters and stages, then the game
  engine (fights, 1P vs CPU, 2P), then menus and 2D. **Audio comes last.**
- **The PS1 engine is written by hand** in C on PSn00bSDK (`engine/`). The arcade code is studied for
  *behaviour* (frame data, state machines, hitboxes, AI, data formats), which is documented in `docs/` and then
  reimplemented for the PS1. Do not translate i960 code line by line.
- **`extern/vf2-recomp`** (the user's fork) is a reference and extraction lab, not part of the PS1 build. Its
  online play, random fighters, netplay, i18n, GPU renderers and SDL host are out of scope.
- **Audio:** sound effects play on the SPU (ADPCM); BGM is CD-DA (Red Book). The disc cannot be read while CD-DA
  plays, so a fight must be fully loaded before its music starts.

## Legal: BYO-ROM

- Never commit ROMs, files extracted from them, or anything generated from them (models, textures, samples, WAVs,
  disc images). The user's `vf2.zip` lives in `OriginalROM/`; generated output goes to `build/`. Both are ignored.
- Tools may hold addresses, offsets and format descriptions, but no bytes copied from the ROM.
- Files taken from MAME (through vf2-recomp) keep their own licence and copyright lines. Keep GPL code out of the
  PS1 engine.

## Hardware constraints to design around

R3000A at 33.8 MHz with **no FPU** (use fixed point and the GTE), 2 MB RAM, 1 MB VRAM, 512 KB SPU RAM, no
z-buffer (ordering tables), affine texture mapping. Target 60 fps in fights.

## Building

```bash
cd engine
cmake --preset default
cmake --build build
```

Needs the `mipsel-none-elf` toolchain and PSn00bSDK installed under `~/.local`, on `PATH`, with `PSN00BSDK_LIBS` set (see README.md). Test in pcsx-redux or
DuckStation (not MAME-based emulators).

## Conventions

- **Language:** everything in the repo is in English: docs, code comments, strings, commit messages. (Chat with
  the user may be in Portuguese.)
- **Commits:** use [Conventional Commits](https://www.conventionalcommits.org/):
  `<type>(<optional scope>): <description>`, imperative mood, lower case, no trailing full stop.
  - Types: `feat`, `fix`, `docs`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`, `style`, `revert`.
  - Scopes: `engine`, `extract`, `bgm`, `docs`, `iso`, `deps` (submodules).
  - Breaking changes: `!` after the type/scope, and a `BREAKING CHANGE:` footer.
  - Examples: `feat(engine): read both controller ports`, `build(deps): pin PSn00bSDK to v0.24`.
- **Commit automatically, without asking:** once a coherent piece of work is done and checked (it builds, or it
  was tested as far as possible), commit it straight away. One commit per logical change; do not commit
  half-finished or broken work. Pushing still needs the user's go-ahead.
- **C style:** C17 (GNU), tabs for indentation, `snake_case` names, `-Wall -Wextra` clean.
- **Engine structure** (see [engine/README.md](engine/README.md)): one job per module, a small header that
  says what it does. `main.c` only starts up and runs the frame in order. Shared measures go in `world.h`,
  VRAM areas in `vram.h`, scratchpad use follows `scratch.h` (each layout checked by a `_Static_assert`). No
  magic numbers repeated between modules.
- **Performance:** 60 fps is a requirement. Measure with the timings overlay before and after a change,
  release preset, in DuckStation (and on hardware when possible). In per-polygon code, avoid main RAM reads,
  `sprintf` and anything that waits for the GPU.
