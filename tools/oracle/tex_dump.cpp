// Texture dump: runs a scripted game on vf2-recomp's machine until a fight is on, then writes what the renderer
// colours the fighters' textures from. Everything it writes is ROM-derived: keep it under build/. Not part of the PS1
// build.
//
//   tex_dump <vf2.zip> <script> <fight frame> <out dir> [--free-play] [--secret FIGHTER]
//
// Files written to <out dir> (all little-endian, as the machine holds them):
//   sheet0.bin, sheet1.bin   the two texture sheets: 2048 x 1024 texels of 4 bits, in the layout of
//                            docs/formats/3d-objects.md (1 MiB each)
//   luma.bin                 luma RAM: 0x8000 bytes
//   pal.bin                  palette RAM: 0x2000 u16 (a texture's colour base is entry 0x1000 + n)
//   xlat.bin                 colour translation: 0x6000 u16 (R at 0, G at 0x2000, B at 0x4000; 0x100 a level)
//   gamma.bin                the gamma table: 256 bytes
//   fighters.txt             the two sides' fighter numbers
#include "../../extern/vf2-recomp/src/machine/model2a.h"
#include "../../extern/vf2-recomp/src/host/input_script.h"
#include <cstring>
#include <filesystem>

static constexpr u32 BLOCK[2] = { 0x510980, 0x512980 };

static void write_file(const std::string &dir, const char *name, const void *data, size_t n)
{
	FILE *f = fopen((dir + "/" + name).c_str(), "wb");
	if (!f) { fprintf(stderr, "cannot write %s/%s\n", dir.c_str(), name); exit(1); }
	fwrite(data, 1, n, f);
	fclose(f);
}

int main(int argc, char **argv)
{
	if (argc < 5) { fprintf(stderr, "usage: tex_dump <vf2.zip> <script> <fight frame> <out dir> [--free-play] [--secret FIGHTER]\n"); return 2; }
	const uint64_t fight = strtoull(argv[3], nullptr, 10);
	const std::string out = argv[4];
	bool free_play = false;
	int secret = -1;
	for (int i = 5; i < argc; i++) {
		if (!strcmp(argv[i], "--free-play")) free_play = true;
		else if (!strcmp(argv[i], "--secret") && i + 1 < argc) secret = atoi(argv[++i]);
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
	if (secret >= 0 && !m.set_secret_character(secret)) fprintf(stderr, "--secret: not the program known\n");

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
	uint64_t frame = 0;
	for (; frame < fight; frame++) { m.run_frame(); next_inputs(frame); }
	const uint32_t fighter[2] = { uint8_t(m.peek32(BLOCK[0] + 0x1B0)), uint8_t(m.peek32(BLOCK[1] + 0x1B0)) };

	std::filesystem::create_directories(out);
	model2_video &v = m.video();
	write_file(out, "sheet0.bin", v.m_textureram0, 1 << 20);
	write_file(out, "sheet1.bin", v.m_textureram1, 1 << 20);
	write_file(out, "luma.bin", v.m_lumaram, 0x8000);
	write_file(out, "pal.bin", v.m_palram, 0x2000 * 2);
	write_file(out, "xlat.bin", v.m_colorxlat, 0x6000 * 2);
	write_file(out, "gamma.bin", v.m_gamma_table, 256);
	char line[64];
	const int n = snprintf(line, sizeof line, "%u %u\n", fighter[0], fighter[1]);
	write_file(out, "fighters.txt", line, size_t(n));
	fprintf(stderr, "fight frame %llu: fighters %u and %u; written %s\n", (unsigned long long)frame, fighter[0], fighter[1], out.c_str());
	return 0;
}
