# VF2-for-PS1

An experimental, non-commercial proof-of-concept port of Virtua Fighter 2 (arcade, Sega Model 2A) to the
PlayStation 1: 1 player vs computer and 2 players (PvP).

> **No ROMs and nothing derived from them.** To build it you must legally own your own dump of MAME's `vf2` set
> (`vf2.zip`) and place it in `OriginalROM/`. Assets are generated locally from it into `build/`, which is never
> committed. A fan project, not affiliated with SEGA.

## Layout

| Folder | Contents |
| --- | --- |
| `OriginalROM/` | Your `vf2.zip` (ignored by git) |
| `engine/` | PS1 engine, written by hand in C on PSn00bSDK |
| `tools/extract/` | PC pipeline: `vf2.zip` → models, textures, animations and samples for the PS1 |
| `tools/bgm/` | BGM render (SCSP) to WAV → CD-DA tracks |
| `docs/` | The game's behaviour, documented from the arcade code (frame data, states, AI) |
| `extern/vf2-recomp/` | Submodule: fork of vf2-recomp, used as a reference and extraction lab |
| `extern/PSn00bSDK/` | Submodule: PSn00bSDK v0.24 |

## Setting up (macOS)

```bash
git submodule update --init --recursive
```

You need:

- CMake ≥ 3.21 and Ninja;
- the `mipsel-none-elf` GCC toolchain;
- PSn00bSDK installed (it provides `elf2x` and `mkpsxiso`), with `PSN00BSDK_LIBS` pointing to `lib/libpsn00b`;
- an emulator with a debugger: pcsx-redux or DuckStation.

See `extern/PSn00bSDK/doc/installation.md` and `doc/toolchain.md`.

## Building the engine

```bash
cd engine
cmake --preset default
cmake --build build
```

Output: `engine/build/vf2ps1.bin` + `.cue`.
