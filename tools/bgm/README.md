# tools/bgm

Renders the game's music (68000 sequences + SCSP), using MAME's SCSP code included in `extern/vf2-recomp`, to
44.1 kHz stereo WAV in `build/bgm/`. `mkpsxiso` writes those WAVs as CD-DA tracks (see `engine/iso.xml`).

Note: data cannot be read from the disc while CD-DA is playing, so each fight must be fully loaded before its
music starts.

To do.
