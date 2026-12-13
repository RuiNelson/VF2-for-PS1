// Pose bake: has the arcade pose a fighter for any motion data, and returns what the TGP made of it.
// Everything it writes is ROM-derived: keep it under build/. Not part of the PS1 build.
//
//   pose_bake <vf2.zip> <script> <fight frame> <requests> <out> [--free-play] [--secret FIGHTER]
//
// It runs a scripted game on vf2-recomp's machine (the i960 program on its interpreter, the TGP and the rest as
// the board has them) until a fight is on. A request gives, for each of the two sides, what the motion evaluator
// would have placed in the fighter's block (the 36 angles and 24 floats of the motion's 20 channel triples,
// docs/formats/motions.md), where the fighter stands and which way it faces. Each side takes its requests in
// order, one for each pose the game builds: the values go into the block right after the evaluator has placed its
// own (pc 0x28634), together with the position, the heading and no adjustments by the fight code (+0xBE6..+0xC22:
// the pose builder's limb pass reads them); they are written again as the main pass starts (pc 0x16504); and when it has finished (pc 0x175F4, once the TGP has answered for
// the last part) the 16 parts' matrices are read from the TGP's memory. The arcade's own pose builder and TGP do
// all the work in between.
//
// Requests file ("PBQ1"): u32 count, then per request, per side (0, 1):
//     i16 angle[36]      channels 0-35, each an s16 (65536 a turn)
//     f32 value[24]      channels 36-59
//     f32 position[3]    the block's +0x18 (x, y, z in metres, y up)
//     i16 heading, i16 pad
// Output ("PBR2"): u32 count, u32 fighter of side 0, u32 fighter of side 1, then per request, per side:
//     u32 done           1 once the pose was built
//     f32 matrix[16][12] each part: 3 x 3 rotation (column by column), then position, as the TGP holds them
//     f32 joint[16][3]   the positions the pose builder read back (block +0x1F4), a cross-check
//     i16 adjust[32]     the block's +0xBE6..+0xC24 when the pose was built: the fight code's own, zero if it stayed out
//                        (a pose with them on is built again, up to 300 times, so a non-zero one is a request that never got clean)
//     i16 slots[48]      the block's +0x140..+0x19F (what the evaluator and the fight code left in the angle slots)
#include "../../extern/vf2-recomp/src/machine/model2a.h"
#include "../../extern/vf2-recomp/src/host/input_script.h"
#include <cstring>
#include <filesystem>

static constexpr u32 BLOCK[2] = { 0x510980, 0x512980 };
// where the evaluator's triples go in the block (0x29714, and the code that follows it at 0x2859C)
static constexpr u32 ANGLE_SLOT[12] = { 0x15A, 0x168, 0x17C, 0x18A, 0x140, 0xBA8, 0xBAE, 0xBB4, 0xBBA, 0xBC0, 0xBC6, 0xBCC };
static constexpr u32 PLACED = 0x28634, BUILD_START = 0x16504, BUILD_END = 0x175F4;
// the TGP's save-state section: 87 bytes of registers, the program (0x4000), data RAM 0 (0x400), data RAM 1 (0x800);
// a side's 16 matrices are in RAM 1 from word 0x20 (side 0) or 0xE0 (side 1)
static constexpr size_t RAM1_AT = 87 + 0x4000 + 0x400;

struct request
{
	int16_t angle[36];
	float value[24];
	float position[3];
	int16_t heading, pad;
};

struct result
{
	uint32_t done = 0;
	float matrix[16][12] = {};
	float joint[16][3] = {};
	int16_t adjust[32] = {};
	int16_t slots[48] = {};   // the block's +0x140..+0x19F, the angle slots the pose builder reads
};

int main(int argc, char **argv)
{
	if (argc < 6) { fprintf(stderr, "usage: pose_bake <vf2.zip> <script> <fight frame> <requests> <out> [--free-play] [--secret FIGHTER]\n"); return 2; }
	const uint64_t fight = strtoull(argv[3], nullptr, 10);
	bool free_play = false;
	int secret = -1;
	for (int i = 6; i < argc; i++) {
		if (!strcmp(argv[i], "--free-play")) free_play = true;
		else if (!strcmp(argv[i], "--secret") && i + 1 < argc) secret = atoi(argv[++i]);
	}

	uint32_t count = 0;
	std::vector<request> req;   // [request][side]
	{
		FILE *f = fopen(argv[4], "rb");
		char magic[4];
		if (!f || fread(magic, 1, 4, f) != 4 || memcmp(magic, "PBQ1", 4) || fread(&count, 4, 1, f) != 1) { fprintf(stderr, "%s: not a request file\n", argv[4]); return 2; }
		req.resize(size_t(count) * 2);
		if (fread(req.data(), sizeof(request), req.size(), f) != req.size()) { fprintf(stderr, "%s: short\n", argv[4]); return 2; }
		fclose(f);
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
	m.use_interpreter();   // the hooks need it
	if (secret >= 0 && !m.set_secret_character(secret)) fprintf(stderr, "--secret: not the program known\n");

	std::vector<result> res(size_t(count) * 2);   // [request][side]
	uint32_t next[2] = { 0, 0 };                  // the next request each side takes
	std::vector<uint16_t> tries(size_t(count) * 2, 0);   // how often each was built with the fight code's adjustments on
	int32_t building[2] = { -1, -1 };             // the request whose pose the side's builder is working on
	bool baking = false;
	uint32_t finished = 0;
	std::vector<uint8_t> state;
	std::vector<m2::StateSection> sections;
	auto half = [&](u32 a) { return int16_t(m.peek32(a & ~3u) >> ((a & 2) * 8)); };   // (peek32 reads whole aligned dwords)
	auto side_of = [&](u32 g7) { return g7 == BLOCK[0] ? 0 : g7 == BLOCK[1] ? 1 : -1; };
	auto clear_adjustments = [&](u32 b) { for (u32 off = 0xBE6; off <= 0xC22; off += 2) m.write_word(b + off, 0); };
	// where the fighter stands and faces, and no adjustments by the fight code: the prepass (limbs) and the main pass
	// both read them, so both hooks write them
	auto place = [&](u32 b, const request &r) {
		// The fight code leaves its own marks in the block, and a motion's pose is without them: the flag word's bit 2
		// (the root's height comes from elsewhere) and bit 6 (mirrored), the slots it aims the body and head at the
		// opponent with (+0x146..+0x157) and +0x19A..+0x19F.
		m.write_dword(b, m.peek32(b) & ~0x44u);
		for (u32 off = 0x146; off < 0x158; off += 2) m.write_word(b + off, 0);
		for (u32 off = 0x19A; off < 0x1A0; off += 2) m.write_word(b + off, 0);
		uint32_t w[3];
		memcpy(w, r.position, 12);
		for (int k = 0; k < 3; k++) m.write_dword(b + 0x18 + 4 * k, w[k]);
		m.write_word(b + 0x26, uint16_t(r.heading));
		clear_adjustments(b);
	};
	m.on_instruction = [&](u32 pc) {
		if (!baking || (pc != PLACED && pc != BUILD_START && pc != BUILD_END)) return;
		const int s = side_of(m.cpu().reg(16 + 7));
		if (s < 0) return;
		const u32 b = BLOCK[s];
		if (pc == PLACED) {
			if (next[s] >= count) { building[s] = -1; return; }
			building[s] = int32_t(next[s]++);
			const request &r = req[size_t(building[s]) * 2 + s];
			for (int t = 0; t < 12; t++)
				for (int k = 0; k < 3; k++) m.write_word(b + ANGLE_SLOT[t] + 2 * k, uint16_t(r.angle[3 * t + k]));
			auto put = [&](u32 off, const float *v, int n) { for (int k = 0; k < n; k++) { u32 w; memcpy(&w, &v[k], 4); m.write_dword(off + 4 * k, w); } };
			put(b + 0x80, r.value, 3);                                                                 // triple 12
			for (int t = 13; t < 20; t++) put(b + 0xB00 + 12 * (t - 13), r.value + 3 * (t - 12), 3);   // triples 13-19
			place(b, r);
		} else if (pc == BUILD_START) {
			if (building[s] < 0) return;
			place(b, req[size_t(building[s]) * 2 + s]);
		} else {
			if (building[s] < 0) return;
			result &o = res[size_t(building[s]) * 2 + s];
			m.save_state(state, &sections);
			const uint8_t *tgp = nullptr;
			for (size_t i = 0; i < sections.size(); i++) if (!strcmp(sections[i].name, "tgp")) tgp = state.data() + sections[i].offset;
			memcpy(o.matrix, tgp + RAM1_AT + 4 * (s ? 0xE0 : 0x20), sizeof o.matrix);
			for (int p = 0; p < 16; p++)
				for (int c = 0; c < 3; c++) { u32 w = m.peek32(b + 0x1F4 + 12 * p + 4 * c); memcpy(&o.joint[p][c], &w, 4); }
			for (int k = 0; k < 32; k++) o.adjust[k] = half(b + 0xBE6 + 2 * k);
			// The fight code aims and leans a fighter by its state (hit, guard, down...): a pose built with those
			// adjustments on is not the motion's. The same request is built again, a few hundred times at most.
			for (int k = 0; k < 48; k++) o.slots[k] = half(b + 0x140 + 2 * k);
			bool adjusted = false;
			for (int k = 0; k < 32; k++) adjusted |= o.adjust[k] != 0;
			if (adjusted && ++tries[size_t(building[s]) * 2 + s] < 300) next[s] = uint32_t(building[s]);
			else { o.done = 1; finished++; }
			building[s] = -1;
		}
	};

	if (free_play) {   // as vf2run does: boot, switch the coin setting to free play, boot again
		for (int i = 0; i < 120 && !m.force_free_play() && !m.free_play(); i++) m.run_frame();
		m.reset();
	} else m.reset();

	auto next_inputs = [&](uint64_t frame) {
		uint8_t ports[input_script::N_PORTS];
		script.apply(frame, ports);
		m.m_in0 = ports[input_script::IN0]; m.m_in1 = ports[input_script::IN1];
		m.m_in2 = ports[input_script::IN2]; m.m_sw = ports[input_script::SW];
	};
	uint64_t frame = 0;
	for (; frame < fight; frame++) { m.run_frame(); next_inputs(frame); }
	const uint32_t fighter[2] = { uint8_t(m.peek32(BLOCK[0] + 0x1B0)), uint8_t(m.peek32(BLOCK[1] + 0x1B0)) };
	fprintf(stderr, "fight frame %llu: fighters %u and %u\n", (unsigned long long)frame, fighter[0], fighter[1]);

	m.fight_cheats(3, false, true, 2);   // both energies full, the clock held, no ring-outs: the round goes on
	baking = true;
	uint64_t idle = 0;
	while (finished < count * 2 && idle < 600) {   // (a side that stops building poses ends the bake after 600 frames)
		const uint32_t before = finished;
		m.run_frame();
		next_inputs(frame++);
		idle = finished == before ? idle + 1 : 0;
	}

	std::filesystem::create_directories(std::filesystem::path(argv[5]).parent_path());
	FILE *out = fopen(argv[5], "wb");
	fwrite("PBR2", 1, 4, out);
	fwrite(&count, 4, 1, out);
	fwrite(fighter, 4, 2, out);
	fwrite(res.data(), sizeof(result), res.size(), out);
	fclose(out);
	uint32_t missing = 0;
	for (const result &r : res) missing += !r.done;
	fprintf(stderr, "%u requests, %u poses missing, %llu frames\n", count, missing, (unsigned long long)(frame - fight));
	return missing ? 1 : 0;
}
