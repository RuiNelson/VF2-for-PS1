# tools/oracle

The real machine, as a reference to check the PS1 port's understanding against. Not part of the PS1 build.

`extern/vf2-recomp` runs the arcade's own program (the i960's, recompiled) and the TGP geometry processor on the
Model 2A board. These tools use it to *record* what the game does, so that what is documented in `docs/` and
reimplemented in `tools/` and `engine/` can be compared with it, word for word. Everything they write is derived from
your ROM: it goes under `build/`, which git ignores.

```bash
git submodule update --init --recursive
tools/oracle/build.sh                    # build/oracle/pose_probe, against the fork's machine
build/oracle/pose_probe OriginalROM/vf2.zip extern/vf2-recomp/tools/scripts/start_game.txt 2100 2119 build/oracle/probe
python3 tools/oracle/replay_check.py build/oracle/probe/f02*.bin
```

## What is here

- `pose_probe.cpp`: runs a scripted game and, for each frame of a range, saves the TGP's registers and RAM, the
  two FIFOs, buffer RAM, both players' blocks, and every word the i960 sent to the TGP or read back, in order (with
  the writes to the angle ring at 0x90E000 in their places). The file format is described at the top of the source;
  `probe_file.py` reads it.
- `replay_check.py`: starts `tools/analysis/tgp_emu.py` from the machine's own state at the start of a frame, feeds it
  what the i960 sent, and compares every word it answers with what the machine answered, plus the limb tables it
  leaves in buffer RAM. 20 frames of a fight: all the pose functions match to the bit. The exception is function
  0x4A, which reads a model's polygon list from buffer RAM that the i960 writes outside the ring; no pose uses it.
- `build.sh`: builds the probe from the fork's objects (`make` in the fork builds its own first).

The scripts are the fork's (`extern/vf2-recomp/tools/scripts`); more can be written for other fighters and moves.
