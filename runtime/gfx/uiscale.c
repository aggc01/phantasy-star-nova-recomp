/*
 * UI texture upscaling (settings "ui_filter" = hd, gfx_gpu.c): a 960 x 544 game's HUD, menus and message text are textures
 * made for 1x, magnified 2-6 times at the render scale. Bilinear magnification blurs them, and it reads half a texel past each
 * sprite's edge in its atlas, which at 1x (texel centres on pixel centres) it never does: at 6x a dark three-pixel frame
 * appears round small pieces such as the bar ends of the party panel (docs/psnova/ui-upscale.md). gfx_gpu.c hands a texture
 * its UI draws sample to this file once, decoded to RGBA8; a worker makes a copy 2 or 4 times larger, which those draws then
 * sample instead (the coordinates are normalised: the game sees nothing). Two kinds:
 *
 *  - a mask (every texel with any coverage is white: the message and glyph atlases, whose colour comes from the vertex): the
 *    coverage is enlarged with a cubic (Catmull-Rom) filter, then its edge pulled in with a contrast curve -- letters with
 *    smooth outlines and a one-pixel antialiased edge at the output size, instead of the 1x glyph blurred;
 *  - anything else (art, icons, the game's own bitmap digits): an edge-directed 2x, run twice for 4x, after the rules of
 *    Hyllian's xBR (level 1): each output quarter of a texel takes the neighbour's colour where an edge runs diagonally
 *    across it, otherwise the texel's own. Flat areas and gradients stay as they are, edges stay hard and diagonals smooth,
 *    and a sprite's edge texel no longer blends with its atlas neighbour over half a texel.
 *
 * Written from the published descriptions of the methods; no code copied. The work runs on its own threads (uiscale_poll
 * says when a result is ready), so a texture first shows as it is and changes over to the sharp copy a few frames later.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct UiJob {
	uint64_t key; int w, h, f, state, bc;   /* state 0 queued, 1 working, 2 done; bc 1-3: src holds BC1/2/3 blocks, decoded here */
	uint8_t *src, *out; int ow, oh, mask;
	struct UiJob *next;
} UiJob;
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static UiJob *jobs;   /* every job not yet collected: queued, working and done */
static int nworkers;

/* ---- the mask path */
static int is_mask(const uint8_t *p, int n) {
	int any = 0;
	for (int i = 0; i < n; i++, p += 4) if (p[3]) { if (p[0] < 248 || p[1] < 248 || p[2] < 248) return 0; any = 1; }
	return any;
}
static float cr(float t, float a, float b, float c, float d) {   /* Catmull-Rom between b and c */
	return b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));
}
/* the same, across, for coverage: a texel with coverage (1/5 and up) beside an empty one (under 1/15) has its edge on the
 * texel boundary, not half way into the empty one. Nova's English text is pictures of a few letters each, cut at letter
 * boundaries (often through a letter's antialiased column) and packed 2 px apart: a stroke that runs across a cut ends
 * at its piece's edge. Interpolated into the empty gap, it faded and the contrast curve cut it -- a slit through the
 * letters at every cut ("Next", "Until"). Samples in such a texel's half take its value for the empty taps. Only across:
 * the pieces are never cut down, and the letters' tops and bottoms keep their smooth edges */
static float crc(float t, float a, float b, float c, float d) {
	const float own = t < 0.5f ? b : c, seen = 0.2f * 255.0f, empty = 17.0f;
	if (own >= seen) { if (a < empty) a = own; if (b < empty) b = own; if (c < empty) c = own; if (d < empty) d = own; }
	return cr(t, a, b, c, d);
}
static uint8_t *mask_up(const uint8_t *src, int w, int h, int f) {
	const int ow = w * f, oh = h * f;
	float *tmp = malloc(sizeof(float) * (size_t)ow * h); uint8_t *out = malloc((size_t)ow * oh * 4);
	if (!tmp || !out) { free(tmp); free(out); return 0; }
	#define A(x, y) ((float)src[4 * ((size_t)(y) * w + ((x) < 0 ? 0 : (x) >= w ? w - 1 : (x))) + 3])
	for (int y = 0; y < h; y++) for (int X = 0; X < ow; X++) {   /* across: output texel centres back in source texels */
		float s = (X + 0.5f) / f - 0.5f; int i = (int)floorf(s); float t = s - i;
		tmp[(size_t)y * ow + X] = crc(t, A(i - 1, y), A(i, y), A(i + 1, y), A(i + 2, y));
	}
	#undef A
	/* down, then the contrast curve: coverage 0.28 and below clear, 0.62 and above solid, smooth between (a slightly heavier
	 * weight than a plain 0.5 threshold keeps thin strokes of a 4-bit, 17-pixel glyph) */
	const float lo = 0.28f * 255.0f, hi = 0.62f * 255.0f;
	for (int Y = 0; Y < oh; Y++) {
		float s = (Y + 0.5f) / f - 0.5f; int i = (int)floorf(s); float t = s - i;
		int r0 = i - 1 < 0 ? 0 : i - 1, r1 = i < 0 ? 0 : i, r2 = i + 1 >= h ? h - 1 : i + 1, r3 = i + 2 >= h ? h - 1 : i + 2;
		if (r1 >= h) r1 = h - 1; if (r0 >= h) r0 = h - 1;
		for (int X = 0; X < ow; X++) {
			float a = cr(t, tmp[(size_t)r0 * ow + X], tmp[(size_t)r1 * ow + X], tmp[(size_t)r2 * ow + X], tmp[(size_t)r3 * ow + X]);
			float k = (a - lo) / (hi - lo); k = k < 0 ? 0 : k > 1 ? 1 : k; k = k * k * (3.0f - 2.0f * k);
			uint8_t *o = out + 4 * ((size_t)Y * ow + X); o[0] = o[1] = o[2] = 255; o[3] = (uint8_t)(k * 255.0f + 0.5f);
		}
	}
	free(tmp);
	return out;
}

/* ---- the edge-directed 2x. Every distance the rules compare is between two neighbouring texels, so four per-texel tables
 * (to the right, below, below-right, below-left) answer all of them: dist(a, b) of YUV and alpha, weighted 48/7/6/40. */
static uint8_t *xbr2x(const uint8_t *src, int w, int h) {
	const size_t n = (size_t)w * h;
	float *yuva = malloc(sizeof(float) * 4 * n), *dR = malloc(sizeof(float) * n), *dD = malloc(sizeof(float) * n), *dDR = malloc(sizeof(float) * n), *dDL = malloc(sizeof(float) * n);
	uint8_t *out = malloc(n * 16);
	if (!yuva || !dR || !dD || !dDR || !dDL || !out) { free(yuva); free(dR); free(dD); free(dDR); free(dDL); free(out); return 0; }
	for (size_t i = 0; i < n; i++) {
		const float r = src[4 * i], g = src[4 * i + 1], b = src[4 * i + 2];
		yuva[4 * i] = 48.0f * (0.299f * r + 0.587f * g + 0.114f * b); yuva[4 * i + 1] = 7.0f * (-0.169f * r - 0.331f * g + 0.5f * b);
		yuva[4 * i + 2] = 6.0f * (0.5f * r - 0.419f * g - 0.081f * b); yuva[4 * i + 3] = 40.0f * src[4 * i + 3];
	}
	#define CX(x) ((x) < 0 ? 0 : (x) >= w ? w - 1 : (x))
	#define CY(y) ((y) < 0 ? 0 : (y) >= h ? h - 1 : (y))
	#define D4(i, j) (fabsf(yuva[4 * (i)] - yuva[4 * (j)]) + fabsf(yuva[4 * (i) + 1] - yuva[4 * (j) + 1]) + fabsf(yuva[4 * (i) + 2] - yuva[4 * (j) + 2]) + fabsf(yuva[4 * (i) + 3] - yuva[4 * (j) + 3]))
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		const size_t i = (size_t)y * w + x;
		dR[i] = D4(i, (size_t)y * w + CX(x + 1)); dD[i] = D4(i, (size_t)CY(y + 1) * w + x);
		dDR[i] = D4(i, (size_t)CY(y + 1) * w + CX(x + 1)); dDL[i] = D4(i, (size_t)CY(y + 1) * w + CX(x - 1));
	}
	/* distance between (y, x) and (y + dy, x + dx), |dy|, |dx| <= 1, from the tables (texels clamped to the edge) */
	#define IX(y, x) ((size_t)CY(y) * w + CX(x))
	#define DIST(y, x, dy, dx) ((dy) == 0 ? ((dx) > 0 ? dR[IX(y, x)] : dR[IX(y, (x) - 1)]) \
	                          : (dx) == 0 ? ((dy) > 0 ? dD[IX(y, x)] : dD[IX((y) - 1, x)]) \
	                          : (dy) > 0 ? ((dx) > 0 ? dDR[IX(y, x)] : dDL[IX(y, x)]) \
	                          : ((dx) > 0 ? dDL[IX((y) - 1, (x) + 1)] : dDR[IX((y) - 1, (x) - 1)]))
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		const uint8_t *E = src + 4 * IX(y, x);
		for (int oy = 0; oy < 2; oy++) for (int ox = 0; ox < 2; ox++) {
			const int sy = oy ? 1 : -1, sx = ox ? 1 : -1;
			/* E's corner towards F (across), H (down) and I (diagonal); C, G the other diagonals; F4, H5, I4, I5 one further out */
			const float wd1 = DIST(y, x, -sy, sx) /* E,C */ + DIST(y, x, sy, -sx) /* E,G */ + DIST(y + sy, x + sx, -sy, sx) /* I,F4 */
			                + DIST(y + sy, x + sx, sy, -sx) /* I,H5 */ + 4.0f * DIST(y + sy, x, -sy, sx) /* H,F */;
			const float wd2 = DIST(y + sy, x, -sy, -sx) /* H,D */ + DIST(y + sy, x, sy, sx) /* H,I5 */ + DIST(y, x + sx, sy, sx) /* F,I4 */
			                + DIST(y, x + sx, -sy, -sx) /* F,B */ + 4.0f * DIST(y, x, sy, sx) /* E,I */;
			uint8_t *o = out + 4 * ((size_t)(2 * y + oy) * (2 * w) + 2 * x + ox);
			if (wd1 < wd2) {
				const uint8_t *nw = DIST(y, x, 0, sx) <= DIST(y, x, sy, 0) ? src + 4 * IX(y, x + sx) : src + 4 * IX(y + sy, x);
				for (int c = 0; c < 4; c++) o[c] = (uint8_t)((E[c] + nw[c] + 1) >> 1);
			} else memcpy(o, E, 4);
		}
	}
	#undef DIST
	#undef IX
	#undef D4
	#undef CX
	#undef CY
	free(yuva); free(dR); free(dD); free(dDR); free(dDL);
	return out;
}

/* ---- BC1/2/3 blocks (row-major, gfx_texture_blocks) to RGBA8, as the GPU decodes them: the game thread only copies the
 * blocks out (a 1024 x 1024 texture's software decode there took 55 ms) */
static void rgb565(unsigned v, int c[3]) { c[0] = (int)((v >> 11) & 31) * 255 / 31; c[1] = (int)((v >> 5) & 63) * 255 / 63; c[2] = (int)(v & 31) * 255 / 31; }
static uint8_t *bc_decode(const uint8_t *b, int bcn, int w, int h) {
	uint8_t *out = malloc((size_t)w * h * 4);
	if (!out) return 0;
	const int nbx = (w + 3) / 4, nby = (h + 3) / 4, bsz = bcn == 1 ? 8 : 16;
	for (int by = 0; by < nby; by++) for (int bx = 0; bx < nbx; bx++) {
		const uint8_t *k = b + (size_t)bsz * ((size_t)by * nbx + bx), *cb = bcn == 1 ? k : k + 8;
		const unsigned c0 = cb[0] | cb[1] << 8, c1 = cb[2] | cb[3] << 8; const uint32_t idx = cb[4] | cb[5] << 8 | cb[6] << 16 | (uint32_t)cb[7] << 24;
		int pal[4][4]; rgb565(c0, pal[0]); rgb565(c1, pal[1]); pal[0][3] = pal[1][3] = 255;
		if (bcn != 1 || c0 > c1) for (int c = 0; c < 3; c++) { pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3; pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3; }
		else for (int c = 0; c < 3; c++) { pal[2][c] = (pal[0][c] + pal[1][c]) / 2; pal[3][c] = 0; }
		pal[2][3] = 255; pal[3][3] = bcn == 1 && c0 <= c1 ? 0 : 255;
		int al[8] = {0};
		if (bcn == 3) {
			const int a0 = k[0], a1 = k[1]; al[0] = a0; al[1] = a1;
			if (a0 > a1) for (int i = 1; i < 7; i++) al[i + 1] = ((7 - i) * a0 + i * a1) / 7;
			else { for (int i = 1; i < 5; i++) al[i + 1] = ((5 - i) * a0 + i * a1) / 5; al[6] = 0; al[7] = 255; }
		}
		uint64_t abits = 0; for (int i = 0; i < 6; i++) abits |= (uint64_t)k[2 + i] << (8 * i);
		for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
			const int x = bx * 4 + px, y = by * 4 + py, i = py * 4 + px;
			if (x >= w || y >= h) continue;
			uint8_t *o = out + 4 * ((size_t)y * w + x); const int *c = pal[(idx >> (2 * i)) & 3];
			o[0] = (uint8_t)c[0]; o[1] = (uint8_t)c[1]; o[2] = (uint8_t)c[2];
			o[3] = bcn == 1 ? (uint8_t)c[3] : bcn == 2 ? (uint8_t)(((k[i >> 1] >> (4 * (i & 1))) & 15) * 17) : (uint8_t)al[(abits >> (3 * i)) & 7];
		}
	}
	return out;
}

static void work(UiJob *j) {
	if (j->bc) { uint8_t *d = bc_decode(j->src, j->bc, j->w, j->h); free(j->src); j->src = d; if (!d) { j->out = 0; return; } }
	const size_t n = (size_t)j->w * j->h;
	j->mask = is_mask(j->src, (int)n);
	if (j->mask) j->out = mask_up(j->src, j->w, j->h, j->f);
	else {
		uint8_t *a = xbr2x(j->src, j->w, j->h);
		if (a && j->f == 4) { uint8_t *b = xbr2x(a, 2 * j->w, 2 * j->h); free(a); a = b; }
		j->out = a;
	}
	j->ow = j->w * j->f; j->oh = j->h * j->f;
	free(j->src); j->src = 0;
}
static void *worker(void *arg) {
	(void)arg;
	pthread_mutex_lock(&mx);
	for (;;) {
		UiJob *j = 0;
		for (UiJob *x = jobs; x; x = x->next) if (x->state == 0) { j = x; break; }
		if (!j) { pthread_cond_wait(&cv, &mx); continue; }
		j->state = 1;
		pthread_mutex_unlock(&mx);
		work(j);
		pthread_mutex_lock(&mx);
		j->state = 2;
	}
	return 0;
}

/* a job for this key exists (queued, working or done and not collected) */
int uiscale_pending(uint64_t key) {
	pthread_mutex_lock(&mx); int r = 0;
	for (UiJob *x = jobs; x; x = x->next) if (x->key == key) { r = 1; break; }
	pthread_mutex_unlock(&mx);
	return r;
}
/* hands over rgba (w x h, malloc'd: this file frees it; or BC blocks, bc) to be made f (2 or 4) times larger; 0 when it can't be queued */
int uiscale_submit(uint64_t key, uint8_t *rgba, int w, int h, int f, int bc) {   /* bc 1-3: rgba holds that BC format's blocks instead */
	UiJob *j = calloc(1, sizeof *j);
	if (!j) { free(rgba); return 0; }
	j->key = key; j->src = rgba; j->w = w; j->h = h; j->f = f; j->bc = bc;
	pthread_mutex_lock(&mx);
	if (!nworkers) {
		for (int i = 0; i < 2; i++) { pthread_t t; if (!pthread_create(&t, 0, worker, 0)) { pthread_detach(t); nworkers++; } }
		if (!nworkers) { pthread_mutex_unlock(&mx); free(rgba); free(j); return 0; }
	}
	UiJob **p = &jobs; while (*p) p = &(*p)->next; *p = j;   /* (in order: the first texture asked for is the first made) */
	pthread_cond_signal(&cv);
	pthread_mutex_unlock(&mx);
	return 1;
}
/* a finished job's result, taken over by the caller (free it): 1 with *px (0 when the work failed: out of memory), 0 none yet */
int uiscale_take(uint64_t *key, uint8_t **px, int *w, int *h, int *mask) {
	pthread_mutex_lock(&mx);
	for (UiJob **p = &jobs; *p; p = &(*p)->next) if ((*p)->state == 2) {
		UiJob *j = *p; *p = j->next;
		pthread_mutex_unlock(&mx);
		*key = j->key; *px = j->out; *w = j->ow; *h = j->oh; *mask = j->mask; free(j);
		return 1;
	}
	pthread_mutex_unlock(&mx);
	return 0;
}
