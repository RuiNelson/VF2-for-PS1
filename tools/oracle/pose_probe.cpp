// Pose probe: runs the arcade (vf2-recomp's machine) through an input script and, for each frame in a range,
// saves what the TGP started the frame with, what the i960 sent it and what came back, and the players' blocks.
// Everything it writes is ROM-derived: keep it under build/. Not part of the PS1 build.
//
//   pose_probe <vf2.zip> <script> <first frame> <last frame> <out dir>
//
// The file for frame N is <out>/fNNNNN.bin, all little-endian u32 words unless said:
//   "PRB3"
//   u32 n, n bytes     the TGP's state at the start of the frame (the machine's save-state "tgp" section)
//   u32 n, n bytes     the two FIFOs at the start of the frame (the "fifos" section: what the i960 had sent that the
//                      TGP had not taken yet, and what the TGP had answered that the i960 had not read yet)
//   u32 n, n words     buffer RAM (0x900000, 128 KB) at the start of the frame
//   u32 n, n bytes     player 1's block (0x510980) at the end of the frame
//   u32 n, n bytes     player 2's block (0x512980)
//   u32 n, n words     buffer RAM words 0x3800-0x3BFF at the end of the frame (the angle ring, the limb tables)
//   u32 n, n pairs     the frame's events in order: kind, value
//                        kind 0  a word the i960 wrote to the TGP's FIFO
//                        kind 1  a word the i960 read back
//                        kind 3 | index << 8  the i960 changed word `index` of the angle ring (0x90E000..) to value
#include "../../extern/vf2-recomp/src/machine/model2a.h"
#include "../../extern/vf2-recomp/src/host/input_script.h"
#include <filesystem>

int main(int argc, char **argv)
{
	if (argc < 6) { fprintf(stderr, "usage: pose_probe <vf2.zip> <script> <first> <last> <out dir>\n"); return 2; }
	const uint64_t first = strtoull(argv[3], nullptr, 10), last = strtoull(argv[4], nullptr, 10);
	const std::string out = argv[5];
	input_script script;
	std::string err;
	if (!script.load(argv[2], err)) { fprintf(stderr, "%s\n", err.c_str()); return 2; }
	romset::result roms = romset::load(argv[1]);
	if (!roms.ok) { fprintf(stderr, "%s\n", roms.error.c_str()); return 1; }
	model2a m(std::move(roms));
	std::filesystem::create_directories(out);

	constexpr u32 RING = 0x0090E000, RING_WORDS = 64;
	std::vector<uint32_t> events, ring(RING_WORDS);
	auto sync_ring = [&]() {   // what the i960 wrote to the ring since the last event
		for (u32 i = 0; i < RING_WORDS; i++) {
			const uint32_t v = m.peek32(RING + 4 * i);
			if (v != ring[i]) { ring[i] = v; events.push_back(3 | (i << 8)); events.push_back(v); }
		}
	};
	m.on_copro = [&](char kind, u32 offset, u32 v) {
		if (kind == 'w') sync_ring();
		events.push_back(kind == 'w' ? 0 : 1);
		events.push_back(v);
	};
	m.set_sound(false);   // as vf2run's default: the sound board's 68000 held
	m.set_render_scale(1);
	m.set_aspect(4.0f / 3.0f);
	m.reset();
	std::vector<uint8_t> state;
	std::vector<m2::StateSection> sections;
	for (uint64_t f = 0; f <= last; f++) {
		std::vector<uint8_t> tgp, fifos;
		std::vector<uint32_t> buf0;
		if (f >= first) {
			m.save_state(state, &sections);
			for (size_t i = 0; i < sections.size(); i++) {
				const size_t end = i + 1 < sections.size() ? sections[i + 1].offset : state.size();
				if (!strcmp(sections[i].name, "tgp")) tgp.assign(state.begin() + sections[i].offset, state.begin() + end);
				if (!strcmp(sections[i].name, "fifos")) fifos.assign(state.begin() + sections[i].offset, state.begin() + end);
			}
			for (u32 i = 0; i < 0x8000; i++) buf0.push_back(m.peek32(0x00900000 + 4 * i));
			for (u32 i = 0; i < RING_WORDS; i++) ring[i] = buf0[0x3800 + i];
		}
		events.clear();
		m.run_frame();
		if (f >= first) {
			sync_ring();
			char path[512];
			snprintf(path, sizeof path, "%s/f%05d.bin", out.c_str(), int(f));
			FILE *o = fopen(path, "wb");
			auto w32 = [&](uint32_t x) { fwrite(&x, 4, 1, o); };
			fwrite("PRB3", 1, 4, o);
			w32(uint32_t(tgp.size())); fwrite(tgp.data(), 1, tgp.size(), o);
			w32(uint32_t(fifos.size())); fwrite(fifos.data(), 1, fifos.size(), o);
			w32(uint32_t(buf0.size())); fwrite(buf0.data(), 4, buf0.size(), o);
			for (u32 base : { 0x510980u, 0x512980u }) {
				w32(0x1000);
				for (u32 i = 0; i < 0x1000; i += 4) w32(m.peek32(base + i));
			}
			w32(0x400);
			for (u32 i = 0; i < 0x400; i++) w32(m.peek32(0x00900000 + (0x3800 + i) * 4));
			w32(uint32_t(events.size() / 2));
			fwrite(events.data(), 4, events.size(), o);
			fclose(o);
		}
		uint8_t ports[input_script::N_PORTS];
		script.apply(f, ports);
		m.m_in0 = ports[input_script::IN0]; m.m_in1 = ports[input_script::IN1];
		m.m_in2 = ports[input_script::IN2]; m.m_sw = ports[input_script::SW];
	}
	return 0;
}
