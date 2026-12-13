# tools/extract

PC tools that read `OriginalROM/vf2.zip` and write PS1-format assets to `build/assets/`:

- fighter and stage models (with reduced LOD for the PS1);
- textures → 4/8 bpp TIM with CLUT;
- animations, move tables and hitboxes;
- sound samples → SPU ADPCM (via `psxavenc`).

Written so far:

- `romset.py`: rebuilds the board's memory regions into `build/regions/` (see `docs/rom-map.md`).
- `fighters.py`: extracts each fighter's models (body parts at three distances, face frames, hand poses, what
  swings) as OBJ into `build/models/fighters/`, and counts their polygons (see `docs/formats/fighters.md`).
  Pass `--costume 2` for the second costumes.

- `fighter_pack.py`: packs a fighter's close-up models and textures into a VFM1 file (`docs/formats/vfm.md`), from the
  texture dump `tools/oracle/tex_dump.py` makes.
- `mannequin_vfm.py`: the demo's two original mannequins as VFM1 files, the engine's test models.

The rest is to do.
