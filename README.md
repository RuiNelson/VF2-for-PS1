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
| `engine/` | PS1 engine, written by hand in C on PSn00bSDK (modules and conventions: `engine/README.md`) |
| `tools/extract/` | PC pipeline: `vf2.zip` → models, textures, animations and samples for the PS1 |
| `tools/view/` | Development viewer: a fighter and its motions in the browser (`tools/view/README.md`) |
| `tools/bgm/` | BGM render (SCSP) to WAV → CD-DA tracks |
| `docs/` | The game's behaviour, documented from the arcade code (frame data, states, AI) |
| `extern/vf2-recomp/` | Submodule: fork of vf2-recomp, used as a reference and extraction lab |
| `extern/PSn00bSDK/` | Submodule: our fork of PSn00bSDK ([RuiNelson/PSn00bSDK](https://github.com/RuiNelson/PSn00bSDK)), upstream master plus fixes for current compilers (GCC 15's C23, clang) |

## Setting up (macOS)

```bash
git submodule update --init --recursive
```

You need CMake ≥ 3.21, Ninja, Homebrew's `gmp`, `mpfr` and `libmpc`, and an emulator (DuckStation with a BIOS,
or pcsx-redux). There is no prebuilt MIPS toolchain for macOS, so it is built from source. Tested on Apple
silicon with binutils 2.45 and GCC 15.2.0, installed under `~/.local` (no `sudo`):

```bash
# binutils (the bundled zlib does not build against the current macOS SDK: use the system one)
../binutils-2.45/configure --prefix=$HOME/.local/mipsel-none-elf --target=mipsel-none-elf \
  --disable-docs --disable-nls --disable-werror --with-float=soft \
  --disable-gdb --disable-gdbserver --disable-sim --with-system-zlib
make -j10 && make install-strip

# GCC (C and C++ only, freestanding)
../gcc-15.2.0/configure --prefix=$HOME/.local/mipsel-none-elf --target=mipsel-none-elf \
  --disable-docs --disable-nls --disable-werror --disable-libada --disable-libssp \
  --disable-libquadmath --disable-threads --disable-libgomp --disable-libstdcxx-pch \
  --disable-hosted-libstdcxx --enable-languages=c,c++ --without-isl --without-headers \
  --with-float=soft --with-gnu-as --with-gnu-ld --with-system-zlib \
  --with-gmp=$(brew --prefix gmp) --with-mpfr=$(brew --prefix mpfr) --with-mpc=$(brew --prefix libmpc)
make -j10 && make install-strip
```

Then PSn00bSDK, from the submodule (our fork builds with GCC 15 as it is):

```bash
export PATH=$HOME/.local/mipsel-none-elf/bin:$PATH
cmake -S extern/PSn00bSDK -B /tmp/psn00b-build -G Ninja \
  --install-prefix $HOME/.local/psn00bsdk -DPSN00BSDK_TARGET=mipsel-none-elf
cmake --build /tmp/psn00b-build && cmake --install /tmp/psn00b-build
```

The fork keeps the original as its `upstream` remote, to bring in upstream changes.

Add to your shell profile:

```bash
export PATH=$HOME/.local/mipsel-none-elf/bin:$HOME/.local/psn00bsdk/bin:$PATH
export PSN00BSDK_LIBS=$HOME/.local/psn00bsdk/lib/libpsn00b
```

## Building the engine

```bash
cd engine
cmake --preset default
cmake --build build
```

Output: `engine/build/vf2ps1.bin` + `.cue`. Open the `.cue` in DuckStation or pcsx-redux.
