#include <stddef.h>
#include <stdint.h>
#include <psxgpu.h>
#include <inline_c.h>
#include "fighter_internal.h"
#include "profile.h"
#include "vfm.h"

/* Where a fighter's time goes (timer 2 ticks), summed until the overlay reads it. */
FighterProfile fighter_profile;

/* The skeleton: each part's parent and where its joint is in the parent's space (the models'
 * parts, in vfm files, are each in their own space, from their joint on). Millimetres; Y down. */
typedef struct {
	int8_t  parent;
	int16_t ox, oy, oz;
} PartDef;

static const PartDef parts[FIGHTER_PARTS] = {
	[P_HIPS]   = { -1,        0,    0, 0 },
	[P_WAIST]  = { P_HIPS,    0,    0, 0 },
	[P_CHEST]  = { P_WAIST,   0, -180, 0 },
	[P_HEAD]   = { P_CHEST,   0, -330, 0 },
	[P_RUARM]  = { P_CHEST, -235, -285, 0 },
	[P_RFARM]  = { P_RUARM,   0,  300, 0 },
	[P_RHAND]  = { P_RFARM,   0,  270, 0 },
	[P_LUARM]  = { P_CHEST,  235, -285, 0 },
	[P_LFARM]  = { P_LUARM,   0,  300, 0 },
	[P_LHAND]  = { P_LFARM,   0,  270, 0 },
	[P_RTHIGH] = { P_HIPS,  -95,  140, 0 },
	[P_RSHIN]  = { P_RTHIGH,  0,  440, 0 },
	[P_RFOOT]  = { P_RSHIN,   0,  440, 0 },
	[P_LTHIGH] = { P_HIPS,   95,  140, 0 },
	[P_LSHIN]  = { P_LTHIGH,  0,  440, 0 },
	[P_LFOOT]  = { P_LSHIN,   0,  440, 0 },
};

/* Joint matrices, per fighter, kept while the joint's angles stay the same. */
static SVECTOR joint_angles[VFM_MODELS][FIGHTER_PARTS];
static MATRIX  joint_matrix[VFM_MODELS][FIGHTER_PARTS];
static uint8_t joint_valid[VFM_MODELS][FIGHTER_PARTS];

/* The rotation Rx * Ry * Rz, as PSn00bSDK's RotMatrix makes it, but in closed
 * form (RotMatrix multiplies three matrices on the GTE, saving and restoring
 * its matrix around it), with a shortcut for turns about one axis. */
static void rotation(const SVECTOR *a, MATRIX *m) {
	if (a->vy == 0 && a->vz == 0) {
		const int s = isin(a->vx), c = icos(a->vx);
		*m = (MATRIX) { { { 4096, 0, 0 }, { 0, (int16_t) c, (int16_t) -s }, { 0, (int16_t) s, (int16_t) c } }, { 0, 0, 0 } };
		return;
	}
	if (a->vx == 0 && a->vz == 0) {
		const int s = isin(a->vy), c = icos(a->vy);
		*m = (MATRIX) { { { (int16_t) c, 0, (int16_t) s }, { 0, 4096, 0 }, { (int16_t) -s, 0, (int16_t) c } }, { 0, 0, 0 } };
		return;
	}
	const int sx = isin(a->vx), cx = icos(a->vx), sy = isin(a->vy), cy = icos(a->vy);
	const int sz = isin(a->vz), cz = icos(a->vz);
	const int sxsy = sx * sy >> 12, cxsy = cx * sy >> 12;
	m->m[0][0] = (int16_t) (cy * cz >> 12);
	m->m[0][1] = (int16_t) (-cy * sz >> 12);
	m->m[0][2] = (int16_t) sy;
	m->m[1][0] = (int16_t) ((cx * sz + sxsy * cz) >> 12);
	m->m[1][1] = (int16_t) ((cx * cz - sxsy * sz) >> 12);
	m->m[1][2] = (int16_t) (-sx * cy >> 12);
	m->m[2][0] = (int16_t) ((sx * sz - cxsy * cz) >> 12);
	m->m[2][1] = (int16_t) ((sx * cz + cxsy * sz) >> 12);
	m->m[2][2] = (int16_t) (cx * cy >> 12);
}

void fighter_model_init(Fighter *f, const uint8_t *vfm_file, int slot, int vram_x, int vram_y, int clut_y) {
	vfm_load(&f->model, vfm_file, slot, vram_x, vram_y, clut_y);
	f->slot = (uint8_t) slot;
}

void fighter_draw(const Fighter *f, DrawContext *ctx) {
	MATRIX view[FIGHTER_PARTS];
	const MATRIX *cam = &ctx->camera;
	const uint16_t t0 = PROFILE_NOW();

	for (int p = 0; p < FIGHTER_PARTS; p++) {
		const PartDef *d = &parts[p];
		/* The joint's matrix: worked out again only when its angles change. */
		MATRIX *local = &joint_matrix[f->slot][p];
		const SVECTOR *a = &f->joint[p];
		SVECTOR *was = &joint_angles[f->slot][p];
		if (!joint_valid[f->slot][p] || a->vx != was->vx || a->vy != was->vy || a->vz != was->vz) {
			rotation(a, local);
			local->t[0] = d->ox;
			local->t[1] = d->oy;
			local->t[2] = d->oz;
			*was = *a;
			joint_valid[f->slot][p] = 1;
		}
		/* Straight into camera space: the parent's matrix times the joint's (the
		 * root: the camera's times the fighter's placing). */
		if (d->parent < 0) {
			MATRIX root, root_view;
			rotation(&f->facing, &root);
			root.t[0] = f->pos.vx;
			root.t[1] = f->pos.vy;
			root.t[2] = f->pos.vz;
			CompMatrixLV((MATRIX *) cam, &root, &root_view);
			CompMatrixLV(&root_view, local, &view[p]);
		} else {
			CompMatrixLV(&view[d->parent], local, &view[p]);
		}
	}
	fighter_profile.matrix += (uint16_t) (PROFILE_NOW() - t0);

	vfm_profile.transform = vfm_profile.faces = 0;
	vfm_draw(&f->model, view, ctx);
	fighter_profile.transform += vfm_profile.transform;
	fighter_profile.faces += vfm_profile.faces;
}
