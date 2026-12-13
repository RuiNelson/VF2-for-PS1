// Move log: runs a scripted game on vf2-recomp's machine and writes, for every frame from a given one, what each
// fighter is doing: the motion its block says is playing, where it stands and which way it faces. It is how the
// port learns which motion the arcade plays for which input (the move programs choose them; see docs/formats/motions.md).
// Everything it writes is ROM-derived: keep it under build/. Not part of the PS1 build.
//
//   move_log <vf2.zip> <script> <first frame> <last frame> <out.csv> [--free-play] [--cheats]
//
// Output, one line per frame: frame, then per side: fighter, motion, x, y, z (metres), heading (65536 a turn),
// the block's flag word, and the second flag word at +0x04.
#include "../../extern/vf2-recomp/src/machine/model2a.h"
#include "../../extern/vf2-recomp/src/host/input_script.h"
#include <cstring>
#include <filesystem>

static constexpr u32 BLOCK[2] = { 0x510980, 0x512980 };

int main(int argc, char **argv)
{
	if (argc < 6) { fprintf(stderr, "usage: move_log <vf2.zip> <script> <first frame> <last frame> <out.csv> [--free-play] [--cheats]\n"); return 2; }
	const uint64_t first = strtoull(argv[3], nullptr, 10), last = strtoull(argv[4], nullptr, 10);
	bool free_play = false, cheats = false;
	for (int i = 6; i < argc; i++) {
		if (!strcmp(argv[i], "--free-play")) free_play = true;
		else if (!strcmp(argv[i], "--cheats")) cheats = true;
	}
	input_script script;
	std::string err;
	if (!script.load(argv[2], err)) { fprintf(stderr, "%s\n", err.c_str()); return 2; }
	romset::result roms = romset::load(argv[1]);
	if (!roms.ok) { fprintf(stderr, "%s\n", roms.error.c_str()); return 1; }
	model2a m(std::move(roms));
	m.set_sound(false);
	m.set_render_scale(1);
	m.set_aspect(4.0f / 3.0f);
	if (free_play) {
		for (int i = 0; i < 120 && !m.force_free_play() && !m.free_play(); i++) m.run_frame();
		m.reset();
	} else m.reset();

	auto next_inputs = [&](uint64_t frame) {
		uint8_t ports[input_script::N_PORTS];
		script.apply(frame, ports);
		m.m_in0 = ports[input_script::IN0]; m.m_in1 = ports[input_script::IN1];
		m.m_in2 = ports[input_script::IN2]; m.m_sw = ports[input_script::SW];
	};
	auto f32 = [&](u32 a) { u32 w = m.peek32(a & ~3u); float f; memcpy(&f, &w, 4); return f; };
	auto half = [&](u32 a) { return int(uint16_t(m.peek32(a & ~3u) >> ((a & 2) * 8))); };

	std::filesystem::create_directories(std::filesystem::path(argv[5]).parent_path());
	FILE *out = fopen(argv[5], "w");
	if (!out) { fprintf(stderr, "cannot write %s\n", argv[5]); return 1; }
	fprintf(out, "frame,mode,f0,motion0,x0,y0,z0,head0,flags0,state0,f1,motion1,x1,y1,z1,head1,flags1,state1\n");
	for (uint64_t frame = 0; frame <= last; frame++) {
		m.run_frame();
		next_inputs(frame);
		if (cheats) m.fight_cheats(3, false, true, 2);
		if (frame < first) continue;
		fprintf(out, "%llu,%d", (unsigned long long)frame, int(m.game_mode()));
		for (int s = 0; s < 2; s++) {
			const u32 b = BLOCK[s];
			fprintf(out, ",%u,%d,%.4f,%.4f,%.4f,%d,%08x,%08x", uint8_t(m.peek32(b + 0x1B0)), half(b + 0x1A8),
				f32(b + 0x18), f32(b + 0x1C), f32(b + 0x20), int16_t(half(b + 0x26)), m.peek32(b), m.peek32(b + 4));
		}
		fprintf(out, "\n");
	}
	fclose(out);
	return 0;
}
