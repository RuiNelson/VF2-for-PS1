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
- the 15-bone skeleton, drawn over the model (`bones`);
- any of the 1359 motions, frame by frame, with playback at the arcade's 60 frames a second;
- the motion's 60 channel values at the frame, for the joints that are mapped.

| Control | |
| --- | --- |
| drag | turn the camera |
| wheel | zoom |
| space | play or pause |
| `,` `.` | previous or next motion |
| ← → | step a frame |
| `r` | reset the camera |

A link can open a given fighter, motion and frame, which is handy for comparing a pose against the game:

```
http://127.0.0.1:8000/?fighter=wolf&motion=12&frame=8&yaw=40&bones=0
```

## The pose is provisional

Read this before trusting a frame. The skeleton, the hierarchy, the geometry and the motion data are exact; the
*pose* is a working approximation, because the arcade hands the shoulders, elbows, hips and knees to TGP
functions that are not decoded yet (0x11, 0x3F and 0x69; see `docs/formats/motions.md`). Three things in
`pose.py` stand in for them, and all three are meant to be replaced:

- **`RIG`** is an invented stance. The parts are modelled with the arms and legs along +X (up) and the head lying
  on its back, so they have to be turned by hand before a figure stands at all. It is not the arcade's rest pose:
  the real one comes out of the TGP.
- **`CHANNELS`** says which motion triple turns which part. Six are known - the two hands, the two feet, the head
  and the pelvis, the block offsets the pose builder reads - and they are the only ones that move by default. The
  other six (chest, torso, the two thighs, the two upper arms) are a guess from the channels' own values; tick
  **guessed joints** to see them too.
- **Motion mode applies the change from the motion's first frame**, not its absolute angles: a joint's absolute
  orientation is what the TGP works out, so the absolute angles would fold the figure in on itself. Use `Pose:
  stance only` to see the stance, and `as modelled` to see the parts straight from the ROM, standing on the
  skeleton.

Fixing the table is the point of the tool: with the pose builder read, `CHANNELS` and `RIG` shrink to what the
arcade actually does, and this note goes away.

## Files

- `serve.py`: the HTTP server. `/api/model` returns a fighter's parts, skeleton and hierarchy; `/api/motion`
  returns every frame's 16 part matrices and the channel values. Reuses `tools/extract/fighters.py`.
- `pose.py`: the motion decoder (table at `0x02120008`, kinds 4-6, linear and Hermite keys), the skeleton, and
  the hierarchical pose. Also runs on its own:

  ```bash
  python3 tools/view/pose.py --fighter akira --motion 1 --frame 20            # joint positions
  python3 tools/view/pose.py --motion 1 --frame 20 --obj build/akira_pose.obj  # a posed model for another tool
  ```

- `viewer.html`: the page. Raw WebGL 2, flat shading from screen-space slopes (the models carry no usable
  normals), an orbit camera, and the motion readout.
