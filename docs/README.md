# docs

The arcade game's behaviour, documented so it can be reimplemented by hand in the PS1 engine (not translated
from the i960):

- move frame data, fighter state machine, hitboxes;
- camera, ring and ring-out;
- computer AI;
- data formats in the ROM (models, textures, animations, sound).

References: `extern/vf2-recomp` (`src/rec/vf2_map.cpp`, `tools/vf2dis.cpp`) and MAME's `model2` driver.
