# tools/view

A development viewer: a fighter from your ROM, as it looks in game, with its animations, in a browser.

```bash
python3 tools/extract/romset.py          # once: build/regions from OriginalROM/vf2.zip
python3 tools/view/serve.py --open       # then open http://127.0.0.1:8000/
```

Nothing is written: the server reads `build/regions/` for every request, and the page is drawn with plain
WebGL 2 (no `npm install`, no textures yet).

## What it shows

- the fighter's parts as the ROM models them, at the three distances (`near`, `mid`, `far`), split by body part,
  plus what it wears that swings (headband tails, hair, plaits);
- any of the 1359 motions, frame by frame, **in the pose the arcade itself makes of it**, played at the arcade's 60
  frames a second (`Pose: arcade's pose`), or the parts as modelled on the skeleton (`as modelled`);
- the 15-bone skeleton over the model (`bones`);
- the motion's 20 channel triples at the frame: 0-11 are angles (degrees), 12-19 floats (metres), with the block
  field each one lands in.

| Control | |
| --- | --- |
| drag | turn the camera |
| wheel | zoom |
| space | play or pause |
| `,` `.` | previous or next motion |
| ← → | step a frame |
| `r` | reset the camera |

A link can open a given fighter, motion and frame: `http://127.0.0.1:8000/?fighter=pai&motion=12&frame=8&yaw=40`

## Where the arcade's pose comes from

The arcade builds a pose in two stages (docs/formats/motions.md): the i960 sends the geometry processor (the TGP) a
stream of commands, and the TGP's own program does the matrix work, including a two-bone solve for each arm and leg.
Rather than guess at that, `tools/oracle/pose_bake.py` has the game do it: it runs a fight on `extern/vf2-recomp`'s
machine, writes a motion's sampled channels into a fighter's block, and reads the 16 parts' matrices back from the TGP
once the game's pose builder has finished. The poses are bit-identical from one run to the next.

The viewer reads them from `build/poses/<fighter>.pbk`. Make them once per fighter (about 90,000 frames, a quarter
of an hour of CPU; `--motions 1-100` bakes a few):

```bash
tools/oracle/build.sh                                  # once: the bake tool, against the fork's machine
python3 tools/oracle/pose_bake.py --fighter pai        # or any of the 11 names; --motions 1-100 for a few
```

A fighter or motion that is not baked says so in the readout, with the command that bakes it. `as modelled` needs
nothing baked.

What a baked pose leaves out: what the fight code adds on its own (it aims the body and head at the opponent, leans
the fighter, mirrors it, adjusts the root's height), and the three channel kinds a motion leaves to other code
(kinds 0-2, which read as zero).

## Files

- `serve.py`: the HTTP server. `/api/motions` lists every motion with its length and whether its arcade pose is baked
  (the page's motion drop-down); `/api/model` returns a fighter's parts, skeleton and hierarchy; `/api/motion` returns
  every frame's 16 part matrices and the channel values. Reuses `tools/extract/fighters.py`.
- `pose.py`: the motion decoder (table at `0x02120008`, kinds 4-6, linear and Hermite keys), the skeleton, the rest pose
  and the reader of baked poses. Also runs on its own:

  ```bash
  python3 tools/view/pose.py --fighter pai --motion 1 --frame 20            # joint positions
  python3 tools/view/pose.py --fighter pai --motion 1 --frame 20 --obj build/pai_pose.obj   # a posed model for another tool
  ```

- `viewer.html`: the page. Raw WebGL 2, flat shading from screen-space slopes (the models carry no usable
  normals), an orbit camera, and the channel readout.
