#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <psxgpu.h>
#include <inline_c.h>
#include "profile.h"
#include "scratch.h"
#include "vfm.h"

VfmProfile vfm_profile;

/* ---- The file's layout (docs/formats/vfm.md) ------------------------------- */

typedef struct {
	char     magic[4];
	uint16_t batches, verts, faces, reserved0;
	uint16_t palettes, solids, pages, reserved1;
	uint32_t off_pages, off_palettes, off_solids, off_batches, off_verts, off_faces;
} Header;

typedef struct {
	uint8_t  part, verts;
	uint16_t faces, vert_first, face_first;
} Batch;

typedef struct {
	uint8_t v[4];
	int8_t  n[3];
	uint8_t flags;
	uint8_t uv[8];
	uint8_t page, mat;
	uint16_t pad;
} FaceRec;

enum { F_QUAD = 1, F_TEXTURED = 2, F_DOUBLE = 4 };

#define PAGE_BYTES   (256 * 256 / 2)
#define PACKET_WORDS 10   /* the largest packet: a textured quad (POLY_FT4) with its tag */
#define MAX_SOLIDS   8
#define MOD_MAX      128  /* texture modulation: 128 = the texture's own colours */
#define AMBIENT      41

_Static_assert(sizeof(Header) == 44, "VFM header");
_Static_assert(sizeof(Batch) == 8, "VFM batch");
_Static_assert(sizeof(FaceRec) == 20, "VFM face");

/* Each model's packets, one set per frame buffer; and its flat faces' colour ramps (a
 * solid colour by modulation, 0 to MOD_MAX). */
static uint32_t packets[VFM_MODELS][2][VFM_MAX_FACES * PACKET_WORDS];
static uint32_t solid_ramp[VFM_MODELS][MAX_SOLIDS][MOD_MAX + 1];

/* The current batch's screen positions and depths, in the scratchpad (see scratch.h). */
#define SCRATCH_SXY ((uint32_t *) SCRATCHPAD)
#define SCRATCH_SZ  ((uint16_t *) (SCRATCHPAD + 4 * VFM_MAX_BATCH))
_Static_assert(6 * VFM_MAX_BATCH <= SCRATCHPAD_SIZE, "a batch's vertices must fit the scratchpad");

static inline const Header *header(const Vfm *m) { return (const Header *) m->file; }

int vfm_load(Vfm *m, const uint8_t *file, int slot, int vram_x, int vram_y, int clut_y) {
	const Header *h = (const Header *) file;
	if (memcmp(h->magic, "VFM1", 4) != 0 || slot < 0 || slot >= VFM_MODELS ||
		h->faces > VFM_MAX_FACES || h->pages > 4 || h->palettes > 64 || h->solids > MAX_SOLIDS)
		return -1;
	m->file  = file;
	m->slot  = slot;
	m->faces = h->faces;

	/* Pages: 4 bpp, 256 x 256 texels = 64 x 256 VRAM units each. */
	uint16_t tpage[4] = { 0 };
	for (int i = 0; i < h->pages; i++) {
		RECT r = { (int16_t) (vram_x + 64 * i), (int16_t) vram_y, 64, 256 };
		LoadImage(&r, (const uint32_t *) (file + h->off_pages + (uint32_t) i * PAGE_BYTES));
		DrawSync(0);
		tpage[i] = (uint16_t) getTPage(0, 0, vram_x + 64 * i, vram_y);
	}
	for (int i = 0; i < h->palettes; i++) {
		RECT r = { (int16_t) (16 * i), (int16_t) clut_y, 16, 1 };
		LoadImage(&r, (const uint32_t *) (file + h->off_palettes + (uint32_t) i * 32));
		DrawSync(0);
	}

	/* Flat colours by modulation. */
	for (int s = 0; s < h->solids; s++) {
		const uint8_t *c = file + h->off_solids + 4 * s;
		for (int l = 0; l <= MOD_MAX; l++)
			solid_ramp[slot][s][l] = (uint32_t) (c[0] * l >> 7) | (uint32_t) (c[1] * l >> 7) << 8 |
				(uint32_t) (c[2] * l >> 7) << 16;
	}

	/* The packets' fixed words. */
	const FaceRec *faces = (const FaceRec *) (file + h->off_faces);
	for (int buf = 0; buf < 2; buf++) {
		for (int i = 0; i < h->faces; i++) {
			const FaceRec *f = &faces[i];
			uint32_t *pk = &packets[slot][buf][i * PACKET_WORDS];
			if (!(f->flags & F_TEXTURED))
				continue;
			const uint32_t clut = (uint32_t) getClut(16 * f->mat, clut_y) << 16;
			const uint32_t tp = (uint32_t) tpage[f->page] << 16;
			pk[3] = f->uv[0] | (uint32_t) f->uv[1] << 8 | clut;
			pk[5] = f->uv[2] | (uint32_t) f->uv[3] << 8 | tp;
			pk[7] = f->uv[4] | (uint32_t) f->uv[5] << 8;
			pk[9] = f->uv[6] | (uint32_t) f->uv[7] << 8;
		}
	}
	return 0;
}

/* Transforms `n` vertices into the scratchpad, three at a time. */
static void transform_run(const SVECTOR *v, int n, uint32_t *sxy, uint16_t *sz) {
	int i = 0;
	for (; i + 3 <= n; i += 3) {
		gte_ldv3(&v[i], &v[i + 1], &v[i + 2]);
		gte_rtpt();
		gte_stsxy3(&sxy[i], &sxy[i + 1], &sxy[i + 2]);
		gte_stsz3(&sz[i], &sz[i + 1], &sz[i + 2]);
	}
	for (; i < n; i++) {
		gte_ldv0(&v[i]);
		gte_rtps();
		gte_stsxy(&sxy[i]);
		gte_stsz(&sz[i]);
	}
}

void vfm_draw(const Vfm *m, const MATRIX view[VFM_PARTS], DrawContext *ctx) {
	const Header *h = header(m);
	const Batch   *batches = (const Batch *) (m->file + h->off_batches);
	const SVECTOR *verts   = (const SVECTOR *) (m->file + h->off_verts);
	const FaceRec *faces   = (const FaceRec *) (m->file + h->off_faces);
	uint32_t *const packet_set = packets[m->slot][ctx->buffer];
	uint32_t *const solid = &solid_ramp[m->slot][0][0];
	uint32_t *const ot = ctx->ot;
	uint32_t *const sxy = SCRATCH_SXY;
	uint16_t *const sz  = SCRATCH_SZ;
	int drawn = 0;

	/* The light, towards it, in camera space. */
	const MATRIX *cam = &ctx->camera;
	const int Lw[3] = { -ctx->light.vx, -ctx->light.vy, -ctx->light.vz };
	const int Lc[3] = {
		(cam->m[0][0] * Lw[0] + cam->m[0][1] * Lw[1] + cam->m[0][2] * Lw[2]) >> 12,
		(cam->m[1][0] * Lw[0] + cam->m[1][1] * Lw[1] + cam->m[1][2] * Lw[2]) >> 12,
		(cam->m[2][0] * Lw[0] + cam->m[2][1] * Lw[1] + cam->m[2][2] * Lw[2]) >> 12 };

	for (int b = 0; b < h->batches; b++) {
		const Batch *bt = &batches[b];
		const MATRIX *v = &view[bt->part];
		const uint16_t t0 = PROFILE_NOW();

		/* The light in the part's own space (the matrix's transpose), scaled so a
		 * 127-long normal's dot product >> 8 is in modulation units (0 to about 87). */
		#define TO_PART(j) ((v->m[0][j] * Lc[0] + v->m[1][j] * Lc[1] + v->m[2][j] * Lc[2]) >> 12)
		const int lx = TO_PART(0) * 176 >> 12, ly = TO_PART(1) * 176 >> 12, lz = TO_PART(2) * 176 >> 12;
		#undef TO_PART

		gte_SetRotMatrix(v);
		gte_SetTransMatrix(v);
		transform_run(&verts[bt->vert_first], bt->verts, sxy, sz);
		const uint16_t t1 = PROFILE_NOW();

		const FaceRec *f = &faces[bt->face_first];
		uint32_t *pk = &packet_set[bt->face_first * PACKET_WORDS];
		for (int i = 0; i < bt->faces; i++, f++, pk += PACKET_WORDS) {
			const uint32_t w0 = ((const uint32_t *) f)[0], w1 = ((const uint32_t *) f)[1];
			const uint32_t a = sxy[w0 & 0xff], b1 = sxy[(w0 >> 8) & 0xff], c = sxy[(w0 >> 16) & 0xff];
			const int ax = (int16_t) a, ay = (int32_t) a >> 16;
			const int cross = ((int16_t) b1 - ax) * (((int32_t) c >> 16) - ay) - (((int32_t) b1 >> 16) - ay) * ((int16_t) c - ax);
			const uint32_t flags = w1 >> 24;
			if (cross <= 0 && !(flags & F_DOUBLE))
				continue;

			const int quad = flags & F_QUAD;
			uint32_t zsum = (uint32_t) sz[w0 & 0xff] + sz[(w0 >> 8) & 0xff] + sz[(w0 >> 16) & 0xff];
			uint32_t d = 0;
			if (quad) {
				d = sxy[w0 >> 24];
				zsum = (zsum + sz[w0 >> 24]) >> 5;       /* four depths: their average / 8 */
			} else {
				zsum = (zsum * 171) >> 12;               /* three: about the sum / 24 */
			}
			if (zsum - 1 >= OT_LENGTH - 1)
				continue;

			/* One light for the face: its normal (part space) against the light. */
			int light = ((int8_t) w1 * lx + (int8_t) (w1 >> 8) * ly + (int8_t) (w1 >> 16) * lz) >> 8;
			if (light < 0)
				light = (flags & F_DOUBLE) ? -light : 0;
			int mod = AMBIENT + light;
			if (mod > MOD_MAX)
				mod = MOD_MAX;

			if (flags & F_TEXTURED) {
				pk[1] = (0x24000000u | ((uint32_t) quad << 27)) | (uint32_t) mod * 0x010101u;
				pk[2] = a; pk[4] = b1; pk[6] = c;
				if (quad)
					pk[8] = d;
				pk[0] = ((quad ? 9u : 6u) << 24) | (ot[zsum] & 0x00ffffff);
			} else {
				pk[1] = (0x20000000u | ((uint32_t) quad << 27)) | solid[f->mat * (MOD_MAX + 1) + mod];
				pk[2] = a; pk[3] = b1; pk[4] = c;
				if (quad)
					pk[5] = d;
				pk[0] = ((quad ? 5u : 4u) << 24) | (ot[zsum] & 0x00ffffff);
			}
			ot[zsum] = (uint32_t) pk & 0x00ffffff;
			drawn++;
		}
		vfm_profile.transform += (uint16_t) (t1 - t0);
		vfm_profile.faces += (uint16_t) (PROFILE_NOW() - t1);
	}
	ctx->drawn += drawn;
}
