#!/usr/bin/env python3
"""Rebuild the Model 2A board's memory regions from the user's own vf2.zip.

Reads MAME's "vf2" set (Virtua Fighter 2, Version 2.1), checks every file by its CRC32, and writes each
region of the board as one flat little-endian binary, interleaved as the board sees it:

    build/regions/<region>.bin

The ROM layout follows MAME's ROM_START( vf2 ) (MODEL2_CPU_BOARD + MODEL2A_VID_BOARD), as the
vf2-recomp fork loads it (extern/vf2-recomp/src/host/romset.cpp). No ROM content is stored here:
only file names, CRC32s, sizes and where each file goes. See docs/rom-map.md.

Usage: tools/extract/romset.py [--rom OriginalROM/vf2.zip] [--out build/regions]
"""

import argparse
import json
import os
import sys
import zipfile
import zlib

# name -> (size in bytes, fill byte for the parts no file covers)
REGIONS = {
    "maincpu":          (0x0200000, 0x00),  # i960 program
    "main_data":        (0x2400000, 0x00),  # i960 data ROMs
    "copro_data":       (0x0800000, 0x00),  # TGP data ROMs (none on VF2)
    "polygons":         (0x2000000, 0x00),  # geometrizer: polygon ROM (models)
    "textures":         (0x1000000, 0xFF),  # geometrizer: texture ROM (texture points and headers)
    "audiocpu":         (0x0080000, 0x00),  # sound board 68000 program
    "samples":          (0x0800000, 0x00),  # SCSP samples
    "copro_tgp_tables": (0x0040000, 0x00),  # TGP function tables
    "other_data":       (0x0080000, 0x00),  # video board tables
    "video_unk":        (0x0200000, 0x00),  # video board, unknown use
}

# How a file is laid into its region (MAME's ROM_LOAD macros):
#   WORD32   ROM_LOAD32_WORD: the file's 16-bit words fill one half of each 32-bit word
#   WORDSWAP ROM_LOAD16_WORD_SWAP: 16-bit words, bytes swapped (68000 big-endian data)
#   BYTE32   ROM_LOAD32_BYTE: the file's bytes fill one byte lane of each 32-bit word
WORD32, WORDSWAP, BYTE32 = "WORD32", "WORDSWAP", "BYTE32"

# (file, CRC32, region, offset, kind)
ROMS = [
    ("epr-18385.12",  0x78ED2D41, "maincpu",          0x000000, WORD32),
    ("epr-18386.13",  0x3418F428, "maincpu",          0x000002, WORD32),
    ("epr-18387.14",  0x124A8453, "maincpu",          0x040000, WORD32),
    ("epr-18388.15",  0x8D347980, "maincpu",          0x040002, WORD32),
    ("mpr-17560.10",  0xD1389864, "main_data",        0x000000, WORD32),
    ("mpr-17561.11",  0xB98D0101, "main_data",        0x000002, WORD32),
    ("mpr-17558.8",   0x4B15F5A6, "main_data",        0x400000, WORD32),
    ("mpr-17559.9",   0xD3264DE6, "main_data",        0x400002, WORD32),
    ("mpr-17566.6",   0xFB41EF98, "main_data",        0x800000, WORD32),
    ("mpr-17567.7",   0xC3396922, "main_data",        0x800002, WORD32),
    ("mpr-17564.4",   0xD8062489, "main_data",        0xC00000, WORD32),
    ("mpr-17565.5",   0x0517C6E9, "main_data",        0xC00002, WORD32),
    ("mpr-17554.16",  0x27896D82, "polygons",         0x000000, WORD32),
    ("mpr-17548.20",  0xC95FACC2, "polygons",         0x000002, WORD32),
    ("mpr-17555.17",  0x4DF2810B, "polygons",         0x400000, WORD32),
    ("mpr-17549.21",  0xE0BCE0E6, "polygons",         0x400002, WORD32),
    ("mpr-17556.18",  0x41A47616, "polygons",         0x800000, WORD32),
    ("mpr-17550.22",  0xC36FF3F5, "polygons",         0x800002, WORD32),
    ("mpr-17553.25",  0x5DA1C5D3, "textures",         0x000000, WORD32),
    ("mpr-17552.24",  0xE91E7427, "textures",         0x000002, WORD32),
    ("mpr-17547.27",  0xBE940431, "textures",         0x800000, WORD32),
    ("mpr-17546.26",  0x042A194B, "textures",         0x800002, WORD32),
    ("epr-17574.30",  0x4D4C3A55, "audiocpu",         0x000000, WORDSWAP),
    ("mpr-17573.31",  0xE43557FE, "samples",          0x000000, WORDSWAP),
    ("mpr-17572.32",  0x4FEBECC8, "samples",          0x200000, WORDSWAP),
    ("mpr-17571.36",  0x51CAA584, "samples",          0x400000, WORDSWAP),
    ("mpr-17570.37",  0xBCCD324B, "samples",          0x600000, WORDSWAP),
    ("opr-14742a.45", 0x90C6B117, "copro_tgp_tables", 0x000000, WORD32),
    ("opr-14743a.46", 0xAE7F446B, "copro_tgp_tables", 0x000002, WORD32),
    ("opr-14744.58",  0x730EA9E0, "other_data",       0x000000, WORD32),
    ("opr-14745.59",  0x4C934D96, "other_data",       0x000002, WORD32),
    ("opr-14746.62",  0x2A266CBD, "other_data",       0x040000, WORD32),
    ("opr-14747.63",  0xA4AD5E19, "other_data",       0x040002, WORD32),
    ("mpr-16310.15",  0xC078A780, "video_unk",        0x000000, BYTE32),
    ("mpr-16311.16",  0x452A492B, "video_unk",        0x000001, BYTE32),
    ("mpr-16312.14",  0xA25FEF5B, "video_unk",        0x000002, BYTE32),
]


def place(region: bytearray, offset: int, kind: str, data: bytes) -> None:
    n = len(data)
    if kind == WORD32:
        end = offset + 2 * n
        region[offset:end:4] = data[0::2]
        region[offset + 1:end:4] = data[1::2]
    elif kind == WORDSWAP:
        end = offset + n
        region[offset:end:2] = data[1::2]
        region[offset + 1:end:2] = data[0::2]
    elif kind == BYTE32:
        region[offset:offset + 4 * n:4] = data
    else:
        raise ValueError(kind)


def find_entry(zf: zipfile.ZipFile, name: str, crc: int):
    """By CRC and name first, then by CRC alone (a renamed file); never a same-named file with other data."""
    entries = [i for i in zf.infolist() if not i.is_dir()]
    for info in entries:
        if info.CRC == crc and os.path.basename(info.filename) == name:
            return info
    for info in entries:
        if info.CRC == crc:
            return info
    return None


def main() -> int:
    root = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--rom", default=os.path.join(root, "OriginalROM", "vf2.zip"))
    ap.add_argument("--out", default=os.path.join(root, "build", "regions"))
    args = ap.parse_args()

    try:
        zf = zipfile.ZipFile(args.rom)
    except (OSError, zipfile.BadZipFile) as e:
        print(f"error: can't read {args.rom} as a zip file: {e}", file=sys.stderr)
        return 1

    regions = {name: bytearray([fill]) * size for name, (size, fill) in REGIONS.items()}
    problems = []
    for name, crc, region, offset, kind in ROMS:
        info = find_entry(zf, name, crc)
        if info is None:
            problems.append(f"{name}: missing (CRC32 {crc:08x})")
            continue
        data = zf.read(info)  # zipfile checks the CRC32 as it reads
        if zlib.crc32(data) != crc:
            problems.append(f"{name}: damaged")
            continue
        place(regions[region], offset, kind, data)

    if problems:
        print("error: this isn't a complete Virtua Fighter 2 (Version 2.1) set, MAME's \"vf2\":", file=sys.stderr)
        for p in problems:
            print("  " + p, file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    manifest = {}
    for name, data in regions.items():
        path = os.path.join(args.out, name + ".bin")
        with open(path, "wb") as f:
            f.write(data)
        manifest[name] = {"size": len(data), "crc32": f"{zlib.crc32(data):08x}"}
    with open(os.path.join(args.out, "manifest.json"), "w") as f:
        json.dump(manifest, f, indent=2)
    print(f"{len(ROMS)} ROM files checked; {len(regions)} regions written to {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
