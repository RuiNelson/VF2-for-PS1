# VF2-for-PS1: PS1 engine (PSn00bSDK)
cmake_minimum_required(VERSION 3.21)

project(
	VF2PS1
	LANGUAGES   C ASM
	VERSION     0.0.1
	DESCRIPTION "Virtua Fighter 2 PS1 port (PoC, BYO-ROM)"
)

set(VF2_SOURCES
	src/main.c
	src/gfx.c
	src/input.c
	src/camera.c
	src/ring.c
	src/stage.c
	src/panorama.c
	src/backdrop.c
	src/fighter_model.c
	src/fighter_moves.c
	src/match.c
	src/hud.c
	src/stats.c
)

psn00bsdk_add_executable(vf2ps1 GPREL ${VF2_SOURCES})

# Our own code at -O3 in release builds. The SDK adds -O2 to every target's options; options set on the
# sources come after those, so these win.
set_source_files_properties(${VF2_SOURCES} PROPERTIES COMPILE_OPTIONS "$<$<CONFIG:Release>:-O3>")
set_target_properties(vf2ps1 PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(vf2ps1 PRIVATE -Wall -Wextra)

# CD image (.bin/.cue). Assets and CD-DA tracks generated from the user's ROM
# are added here later (see iso.xml).
psn00bsdk_add_cd_image(
	iso
	vf2ps1
	iso.xml
	DEPENDS vf2ps1 system.cnf
)
