/*
 * Phantasy Star Nova (PCSG00351): the game's button pictures, to match confirm_button and the controller in your hands
 * (packs/PCSG00351/hooks.c psn_action has the confirm swap). Built into this game alone, as hooks.c.
 *
 * The game draws its buttons from two atlases, both 1024 wide, BC2 (DXT3) blocks in the Vita's Morton order:
 * tex_nova_ui_common.aif (1024x1024: the menus' help bar, prompts, the weapon customization guide, the text's button
 * marks) and ui_field.aif (1024x512: the battle HUD's palettes). No game file is changed or shipped: when the game
 * uploads either atlas (gfx_upload_hook, runtime/gfx/gfx_gpu.c), this finds it by the blocks under its Circle, Square,
 * Triangle and Cross, keeps a copy of every block it may change, and from then on writes into the game's own copy:
 *   - the original blocks (a PlayStation controller, or keyboard and mouse, Circle confirming: the game as it is);
 *   - with confirm_button = cross, the menu atlas's Circle and Cross pictures trade places, as the actions do (the HUD's
 *     stay: gameplay keeps its buttons);
 *   - an Xbox controller, or one without a known maker (or button_icons = xbox): A, B, X and Y drawn here in their colours,
 *     LB / RB / LT / RT for the shoulder buttons as the L and R buttons setting maps them, LS / RS for the stick clicks,
 *     the View mark for Select (the game has no picture of Start). Drawn with distance fields at each picture's own size,
 *     then encoded back to BC2;
 *   - a Nintendo controller: the same drawing with its own letters in the same places (A where B is on an Xbox one), L / R
 *     and ZL / ZR, and the minus mark for Select;
 *   - keyboard and mouse: the keys (key_icons.c).
 * The renderer sees the write as any change of the game's memory (guestwatch) and uploads the atlas again.
 * RECOMP_PSN_ICON_TRACE=1: every candidate atlas and what was written.
 */
#include "hooks.h"

extern void (*gfx_upload_hook)(uint32_t data, uint32_t format, int width, int height);
int window_pad_family(void);   /* window.c: -1 no controller, 0 PlayStation, 1 Xbox (or another), 2 Nintendo */
int window_kbm_active(void);
int psn_key_icons_wanted(void);   /* key_icons.c: the PC keyboard layout's key pictures (0: none) */
int psn_key_icon(float (*px)[4], int w, int h, int kind, int menu);

enum { CIRCLE, CROSS, SQUARE, TRIANGLE, PILL_L, PILL_R, PILL_L1, PILL_R1, PILL_L2, PILL_R2, STICK_L3, STICK_R3, KIND_N };
typedef struct { short x, y, w, h; unsigned char kind, menu; } Icon;   /* menu: a menu picture (Circle and Cross trade places) */
typedef struct { const char *name; int w, h; uint32_t sig, sig2; short sx0, sy0, sx1, sy1; const Icon *icons; int n; } Atlas;

/* where each picture is, read off the atlases (pixel rectangles; alpha > 40) */
static const Icon common_icons[] = {
	{222, 127, 21, 21, CIRCLE, 1}, {222, 151, 21, 21, SQUARE, 1}, {222, 175, 21, 21, TRIANGLE, 1}, {222, 199, 21, 21, CROSS, 1},
	{100, 96, 16, 16, CIRCLE, 1}, {100, 116, 16, 16, TRIANGLE, 1}, {100, 136, 16, 16, SQUARE, 1}, {100, 156, 16, 16, CROSS, 1},
	{100, 177, 24, 14, PILL_L, 1}, {100, 197, 24, 14, PILL_R, 1},
	{646, 658, 21, 21, CIRCLE, 1}, {646, 683, 21, 21, SQUARE, 1}, {646, 708, 21, 21, TRIANGLE, 1}, {646, 733, 21, 21, CROSS, 1},
	{645, 759, 32, 19, PILL_L, 1}, {645, 784, 32, 19, PILL_R, 1},
	{205, 354, 32, 19, PILL_L, 1}, {240, 354, 32, 19, PILL_R, 1},
	{3, 446, 32, 19, PILL_L1, 1}, {38, 446, 32, 19, PILL_R1, 1}, {3, 467, 32, 19, PILL_L2, 1}, {38, 467, 32, 19, PILL_R2, 1},
	{3, 396, 40, 21, STICK_L3, 1}, {3, 422, 40, 21, STICK_R3, 1},
	/* the keyboard set only (key_icons.c): the SELECT pill (KIND_N) and the menus' small L / R tabs (KIND_N + 1..4: L, R, L lit,
	 * R lit), the Items category strip's ends and the pair beside page numbers -- placed as PSNova PC Overhaul found them */
	{307, 456, 62, 23, KIND_N, 1},
	{336, 280, 12, 20, KIND_N + 3, 1}, {350, 280, 12, 20, KIND_N + 4, 1}, {364, 280, 12, 20, KIND_N + 1, 1}, {378, 280, 12, 20, KIND_N + 2, 1},
	{523, 451, 24, 14, KIND_N + 1, 1}, {548, 451, 24, 14, KIND_N + 2, 1}, {574, 451, 24, 14, KIND_N + 1, 1}, {599, 451, 24, 14, KIND_N + 2, 1},
};
static const Icon field_icons[] = {
	{425, 166, 16, 16, CIRCLE, 0}, {444, 166, 16, 16, TRIANGLE, 0}, {464, 166, 24, 14, PILL_L, 0}, {491, 166, 24, 14, PILL_R, 0},
	{425, 186, 16, 14, SQUARE, 0}, {444, 186, 16, 14, CROSS, 0},
	{5, 339, 18, 18, SQUARE, 0}, {32, 339, 18, 18, CROSS, 0}, {59, 339, 18, 18, CIRCLE, 0}, {86, 339, 18, 18, TRIANGLE, 0},
	{221, 339, 24, 14, PILL_L, 0}, {254, 339, 24, 14, PILL_R, 0},
};
/* sig, sig2: FNV-1a of the blocks under (sx0, sy0)-(sx1, sy1) in memory order, as the game's files have them (1.00 and the
 * 1.05 update, which encoded ui_field again: the same pictures; the English build leaves them alone) */
static const Atlas atlases[2] = {
	{"tex_nova_ui_common", 1024, 1024, 0xeca29ef9u, 0xeca29ef9u, 222, 127, 243, 220, common_icons, (int)(sizeof common_icons / sizeof common_icons[0])},
	{"ui_field", 1024, 512, 0x94b2e0aau, 0xad0b4fd8u, 5, 339, 104, 357, field_icons, (int)(sizeof field_icons / sizeof field_icons[0])},
};

/* ---- the Vita's block order and BC2 blocks */
static uint32_t block_index(int bx, int by, int bw, int bh) {
	const int m = bw < bh ? bw : bh; uint32_t i = 0;
	for (int b = 0; (1 << b) < m; b++) i |= (uint32_t)(((by % m) >> b) & 1) << (2 * b) | (uint32_t)(((bx % m) >> b) & 1) << (2 * b + 1);
	return i + (uint32_t)((bw > bh ? bx / m : by / m) * m * m);
}
static uint32_t fnv(uint32_t h, const uint8_t *p, size_t n) { while (n--) h = (h ^ *p++) * 0x01000193u; return h; }
static void c565(uint16_t c, int o[3]) { o[0] = (c >> 11 & 31) * 255 / 31; o[1] = (c >> 5 & 63) * 255 / 63; o[2] = (c & 31) * 255 / 31; }
static void bc2_decode(const uint8_t *b, uint8_t px[16][4]) {
	int p[4][3]; const uint16_t c0 = (uint16_t)(b[8] | b[9] << 8), c1 = (uint16_t)(b[10] | b[11] << 8);
	c565(c0, p[0]); c565(c1, p[1]);
	for (int k = 0; k < 3; k++) { p[2][k] = (2 * p[0][k] + p[1][k]) / 3; p[3][k] = (p[0][k] + 2 * p[1][k]) / 3; }
	const uint32_t sel = (uint32_t)b[12] | (uint32_t)b[13] << 8 | (uint32_t)b[14] << 16 | (uint32_t)b[15] << 24;
	for (int i = 0; i < 16; i++) {
		const int s = sel >> (2 * i) & 3;
		for (int k = 0; k < 3; k++) px[i][k] = (uint8_t)p[s][k];
		px[i][3] = (uint8_t)(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
	}
}
static uint16_t to565(const float c[3]) {
	int r = (int)lroundf(c[0] * 31 / 255.f), g = (int)lroundf(c[1] * 63 / 255.f), b = (int)lroundf(c[2] * 31 / 255.f);
	r = r < 0 ? 0 : r > 31 ? 31 : r; g = g < 0 ? 0 : g > 63 ? 63 : g; b = b < 0 ? 0 : b > 31 ? 31 : b;
	return (uint16_t)(r << 11 | g << 5 | b);
}
static void bc2_encode(const uint8_t px[16][4], uint8_t *b) {
	memset(b, 0, 16);
	for (int i = 0; i < 16; i++) b[i / 2] |= (uint8_t)(((px[i][3] * 15 + 127) / 255) << (4 * (i & 1)));
	/* colour: the line through the visible pixels' extremes along their widest spread (the colours that show) */
	float lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0}, mean[3] = {0, 0, 0}, wsum = 0;
	for (int i = 0; i < 16; i++) { const float w = px[i][3] / 255.f + 1e-3f; wsum += w; for (int k = 0; k < 3; k++) mean[k] += w * px[i][k]; }
	for (int k = 0; k < 3; k++) mean[k] /= wsum;
	float axis[3] = {0, 0, 0};
	for (int i = 0; i < 16; i++) { if (px[i][3] < 8) continue; float d[3]; for (int k = 0; k < 3; k++) d[k] = px[i][k] - mean[k];
		const int s = (d[0] + d[1] + d[2]) >= 0 ? 1 : -1; for (int k = 0; k < 3; k++) axis[k] += s * d[k]; }
	float al = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (al < 1e-3f) { axis[0] = axis[1] = axis[2] = 0.57735f; } else for (int k = 0; k < 3; k++) axis[k] /= al;
	float tmin = 1e9f, tmax = -1e9f;
	for (int i = 0; i < 16; i++) { if (px[i][3] < 8) continue; float t = 0; for (int k = 0; k < 3; k++) t += (px[i][k] - mean[k]) * axis[k];
		if (t < tmin) tmin = t; if (t > tmax) tmax = t; }
	if (tmin > tmax) tmin = tmax = 0;
	for (int k = 0; k < 3; k++) { hi[k] = mean[k] + axis[k] * tmax; lo[k] = mean[k] + axis[k] * tmin; }
	uint16_t c0 = to565(hi), c1 = to565(lo);
	if (c0 < c1) { uint16_t t = c0; c0 = c1; c1 = t; }
	b[8] = (uint8_t)c0; b[9] = (uint8_t)(c0 >> 8); b[10] = (uint8_t)c1; b[11] = (uint8_t)(c1 >> 8);
	int p[4][3]; c565(c0, p[0]); c565(c1, p[1]);
	for (int k = 0; k < 3; k++) { p[2][k] = (2 * p[0][k] + p[1][k]) / 3; p[3][k] = (p[0][k] + 2 * p[1][k]) / 3; }
	uint32_t sel = 0;
	for (int i = 0; i < 16; i++) {
		int best = 0, bd = 1 << 30;
		for (int s = 0; s < 4; s++) { int d = 0; for (int k = 0; k < 3; k++) { const int e = px[i][k] - p[s][k]; d += e * e; } if (d < bd) { bd = d; best = s; } }
		sel |= (uint32_t)best << (2 * i);
	}
	b[12] = (uint8_t)sel; b[13] = (uint8_t)(sel >> 8); b[14] = (uint8_t)(sel >> 16); b[15] = (uint8_t)(sel >> 24);
}

/* ---- drawing: shapes as signed distances (pixels), coverage 0.5 - d */
typedef struct { float x, y; } V2;
static float seg_d(V2 p, V2 a, V2 b) {
	const float bx = b.x - a.x, by = b.y - a.y, px = p.x - a.x, py = p.y - a.y;
	float t = (px * bx + py * by) / (bx * bx + by * by + 1e-9f); t = t < 0 ? 0 : t > 1 ? 1 : t;
	const float dx = px - bx * t, dy = py - by * t; return sqrtf(dx * dx + dy * dy);
}
static float arc_d(V2 p, V2 c, float r, float a0, float a1) {   /* the arc from angle a0 to a1 (radians, y down, a0 < a1) */
	float a = atan2f(p.y - c.y, p.x - c.x);
	while (a < a0) a += 6.2831853f;
	if (a <= a1) return fabsf(sqrtf((p.x - c.x) * (p.x - c.x) + (p.y - c.y) * (p.y - c.y)) - r);
	const V2 e0 = {c.x + r * cosf(a0), c.y + r * sinf(a0)}, e1 = {c.x + r * cosf(a1), c.y + r * sinf(a1)};
	const float d0 = hypotf(p.x - e0.x, p.y - e0.y), d1 = hypotf(p.x - e1.x, p.y - e1.y); return d0 < d1 ? d0 : d1;
}
/* a letter's strokes in a 0..1 box (y down): segments (kind 0: x0 y0 x1 y1) and arcs (kind 1: cx cy r a0 a1, degrees) */
typedef struct { char kind; float a, b, c, d, e; } Stroke;
#define S(x0, y0, x1, y1) {0, x0, y0, x1, y1, 0}
#define A(cx, cy, r, a0, a1) {1, cx, cy, r, a0, a1}
static const Stroke G_A[] = {S(.08f, 1, .5f, 0), S(.5f, 0, .92f, 1), S(.25f, .64f, .75f, .64f)};
static const Stroke G_B[] = {S(.18f, 0, .18f, 1), S(.18f, 0, .52f, 0), A(.52f, .245f, .245f, -90, 90), S(.18f, .49f, .56f, .49f), A(.56f, .745f, .255f, -90, 90), S(.56f, 1, .18f, 1)};
static const Stroke G_X[] = {S(.1f, 0, .9f, 1), S(.9f, 0, .1f, 1)};
static const Stroke G_Y[] = {S(.08f, 0, .5f, .52f), S(.92f, 0, .5f, .52f), S(.5f, .52f, .5f, 1)};
static const Stroke G_L[] = {S(.2f, 0, .2f, 1), S(.2f, 1, .85f, 1)};
static const Stroke G_R[] = {S(.18f, 0, .18f, 1), S(.18f, 0, .52f, 0), A(.52f, .26f, .26f, -90, 90), S(.52f, .52f, .18f, .52f), S(.45f, .52f, .88f, 1)};
static const Stroke G_T[] = {S(.06f, 0, .94f, 0), S(.5f, 0, .5f, 1)};
static const Stroke G_S[] = {A(.5f, .26f, .26f, 150, 270), A(.5f, .26f, .26f, -90, 25), A(.5f, .74f, .26f, -30, 90), A(.5f, .74f, .26f, 90, 210),
	S(.29f, .38f, .71f, .62f)};
static const Stroke G_Z[] = {S(.1f, 0, .9f, 0), S(.9f, 0, .1f, 1), S(.1f, 1, .9f, 1)};
/* two windows, one behind the other: an Xbox controller's View button */
static const Stroke G_VIEW[] = {S(.34f, .3f, 1, .3f), S(1, .3f, 1, .95f), S(1, .95f, .34f, .95f), S(.34f, .95f, .34f, .3f),
	S(.18f, .68f, 0, .68f), S(0, .68f, 0, .02f), S(0, .02f, .68f, .02f), S(.68f, .02f, .68f, .14f)};
static const Stroke G_MINUS[] = {S(.05f, .5f, .95f, .5f)};
#undef S
#undef A
typedef struct { const Stroke *s; int n; float aspect; } Glyph;   /* aspect: the box's width / height */
#define GL(g, asp) {g, (int)(sizeof g / sizeof g[0]), asp}
static const Glyph glyph_A = GL(G_A, .86f), glyph_B = GL(G_B, .72f), glyph_X = GL(G_X, .8f), glyph_Y = GL(G_Y, .84f),
                   glyph_L = GL(G_L, .66f), glyph_R = GL(G_R, .74f), glyph_T = GL(G_T, .78f), glyph_S = GL(G_S, .7f), glyph_Z = GL(G_Z, .74f), glyph_VIEW = GL(G_VIEW, 1.15f), glyph_MINUS = GL(G_MINUS, .9f);
#undef GL
static float glyph_d(const Glyph *g, V2 p, float x, float y, float h) {   /* distance to the glyph's strokes, the box at (x, y), h high */
	const float w = h * g->aspect; float d = 1e9f;
	for (int i = 0; i < g->n; i++) {
		const Stroke *s = &g->s[i]; float e;
		if (s->kind == 0) e = seg_d(p, (V2){x + s->a * w, y + s->b * h}, (V2){x + s->c * w, y + s->d * h});
		else e = arc_d(p, (V2){x + s->a * w, y + s->b * h}, s->c * (w + h) * .5f, s->d * 0.0174533f, s->e * 0.0174533f);
		if (e < d) d = e;
	}
	return d;
}
static void over(float dst[4], const float c[3], float a) {   /* c with coverage a, over dst (straight alpha) */
	if (a <= 0) return; if (a > 1) a = 1;
	const float oa = a + dst[3] * (1 - a);
	for (int k = 0; k < 3; k++) dst[k] = oa > 0 ? (c[k] * a + dst[k] * dst[3] * (1 - a)) / oa : 0;
	dst[3] = oa;
}
static float cov(float d) { return d < -.5f ? 1 : d > .5f ? 0 : .5f - d; }

static const float DISC[3] = {38, 38, 40}, RIM[3] = {200, 200, 204}, WHITE[3] = {245, 245, 245};
static const float XCOL[4][3] = {{232, 64, 52}, {108, 196, 40}, {52, 132, 255}, {246, 196, 18}};   /* B (Circle's place), A, X, Y */

enum { XBOX = 1, KEYS, NINTENDO };   /* whose pictures (0: the game's own, a PlayStation controller's) */
/* one picture, drawn into px (w x h, RGBA floats, straight alpha), for an Xbox or a Nintendo controller */
static void draw_pad(float (*px)[4], int w, int h, int kind, int bumpers, int whose) {
	for (int i = 0; i < w * h; i++) px[i][0] = px[i][1] = px[i][2] = px[i][3] = 0;
	const float cx = w * .5f, cy = h * .5f;
	if (kind <= TRIANGLE) {   /* a round face button: dark disc, light rim, the letter in its colour */
		const float r = (w < h ? w : h) * .5f - .4f, sw = r > 9 ? 1.6f : 1.25f;
		const Glyph *g = whose == NINTENDO ? (kind == CIRCLE ? &glyph_A : kind == CROSS ? &glyph_B : kind == SQUARE ? &glyph_Y : &glyph_X)
		                                   : (kind == CIRCLE ? &glyph_B : kind == CROSS ? &glyph_A : kind == SQUARE ? &glyph_X : &glyph_Y);
		const int ci = kind == CIRCLE ? 0 : kind == CROSS ? 1 : kind == SQUARE ? 2 : 3;
		const float gh = r * 1.05f, gx = cx - gh * g->aspect * .5f, gy = cy - gh * .5f;
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
			const V2 p = {x + .5f, y + .5f}; float *o = px[y * w + x];
			const float dc = hypotf(p.x - cx, p.y - cy);
			over(o, DISC, cov(dc - r));
			over(o, RIM, cov(fabsf(dc - (r - .7f)) - .6f));
			over(o, whose == NINTENDO ? WHITE : XCOL[ci], cov(glyph_d(g, p, gx, gy, gh) - sw * .5f));
		}
		return;
	}
	/* a pill: the name of the Xbox button in the place of L / R (LT RT, or LB RB with the bumpers as L and R), L1 R1 (LB RB),
	 * L2 R2 (LT RT), the stick clicks (LS RS) */
	const Glyph *g1 = (kind == PILL_L || kind == PILL_L1 || kind == PILL_L2 || kind == STICK_L3) ? &glyph_L : &glyph_R, *g2;
	if (kind == PILL_L || kind == PILL_R) g2 = bumpers ? &glyph_B : &glyph_T;
	else if (kind == PILL_L1 || kind == PILL_R1) g2 = &glyph_B;
	else if (kind == PILL_L2 || kind == PILL_R2) g2 = &glyph_T;
	else g2 = &glyph_S;
	if (whose == NINTENDO && kind < STICK_L3) {   /* L and R alone, ZL and ZR */
		if (g2 == &glyph_B) g2 = NULL; else { g2 = g1; g1 = &glyph_Z; }
	}
	if (kind == KIND_N) { g1 = whose == NINTENDO ? &glyph_MINUS : &glyph_VIEW; g2 = NULL; }
	const float rr = h * .5f - .5f, sw = h > 16 ? 1.5f : 1.2f, gh = h * .52f, gap = gh * .12f;
	const float tw = g2 ? gh * (g1->aspect + g2->aspect) + gap : gh * g1->aspect, gx = cx - tw * .5f, gy = cy - gh * .5f;
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		const V2 p = {x + .5f, y + .5f}; float *o = px[y * w + x];
		const float qx = fabsf(p.x - cx) - (w * .5f - .5f - rr), qy = fabsf(p.y - cy) - (h * .5f - .5f - rr);
		const float db = (qx > 0 && qy > 0 ? hypotf(qx, qy) : (qx > qy ? qx : qy)) - rr;   /* the rounded box */
		over(o, DISC, cov(db));
		over(o, RIM, cov(fabsf(db + .7f) - .6f));
		float d = glyph_d(g1, p, gx, gy, gh); const float d2 = g2 ? glyph_d(g2, p, gx + gh * g1->aspect + gap, gy, gh) : d; if (d2 < d) d = d2;
		over(o, WHITE, cov(d - sw * .5f));
	}
}

/* ---- the atlases the game uploaded, and what is in them now */
typedef struct {
	uint32_t addr; int bx0, by0, bx1, by1;   /* the blocks any picture touches */
	uint8_t *orig;                            /* their original contents (bx1-bx0) x (by1-by0) blocks, row order */
	int state;                                /* what is written: -1 nothing yet (the originals), else wanted_state's */
	uint32_t written;                         /* the signature blocks' hash after our last write */
} Found;
static Found found[2];
static pthread_mutex_t icon_lock = PTHREAD_MUTEX_INITIALIZER;
static int icon_trace(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_PSN_ICON_TRACE") != 0; return v; }

static int is_sig(const Atlas *a, uint32_t s) { return s == a->sig || s == a->sig2; }
static uint32_t sig_of(const Atlas *a, uint32_t addr) {
	const int bw = a->w / 4, bh = a->h / 4; uint32_t h = 0x811c9dc5u;
	for (int by = a->sy0 / 4; by <= (a->sy1 - 1) / 4; by++) for (int bx = a->sx0 / 4; bx <= (a->sx1 - 1) / 4; bx++)
		h = fnv(h, G(addr + 16 * block_index(bx, by, bw, bh)), 16);
	return h;
}
static int wanted_state(void) {
	char s[16]; const char *m = settings_str("button_icons", "auto", s, sizeof s);
	const int pad = window_pad_family();
	int fam = !strcmp(m, "xbox") ? XBOX : !strcmp(m, "ps") ? 0 : window_kbm_active() ? (psn_key_icons_wanted() ? KEYS : 0) : pad == 1 ? XBOX : pad == 2 ? NINTENDO : 0;
	char c[16]; const int swap = !strcmp(settings_str("confirm_button", "circle", c, sizeof c), "cross");
	return fam * 2 + swap + (fam == KEYS ? 8 * psn_key_icons_wanted() : 0);   /* (8 and up: keys) */
}
/* the atlas's pictures as `state` wants them, written into the game's copy */
static void apply(int ai, int state) {
	const Atlas *a = &atlases[ai]; Found *f = &found[ai];
	const int bw = a->w / 4, bh = a->h / 4, nbx = f->bx1 - f->bx0, nby = f->by1 - f->by0, W = nbx * 4, H = nby * 4;
	uint8_t (*img)[4] = malloc((size_t)W * H * 4); float (*pic)[4] = malloc(sizeof(float[4]) * 64 * 64);
	if (!img || !pic) { free(img); free(pic); return; }
	for (int by = 0; by < nby; by++) for (int bx = 0; bx < nbx; bx++) {   /* the originals, decoded */
		uint8_t px[16][4]; bc2_decode(f->orig + 16 * (by * nbx + bx), px);
		for (int i = 0; i < 16; i++) memcpy(img[(by * 4 + i / 4) * W + bx * 4 + i % 4], px[i], 4);
	}
	const int fam = state >= 8 ? KEYS : state / 2, swap = state & 1;
	char sb[16]; const int bump = !strcmp(settings_str("shoulder_buttons", "triggers", sb, sizeof sb), "bumpers");
	uint8_t (*src)[4] = malloc((size_t)W * H * 4); if (src) memcpy(src, img, (size_t)W * H * 4);
	for (int i = 0; i < a->n; i++) {
		const Icon *ic = &a->icons[i]; int kind = ic->kind;
		if (swap && ic->menu && (kind == CIRCLE || kind == CROSS)) kind = kind == CIRCLE ? CROSS : CIRCLE;
		const int ox = ic->x - f->bx0 * 4, oy = ic->y - f->by0 * 4;
		const int drawn = fam == XBOX || fam == NINTENDO;
		if (drawn && kind > KIND_N && ic->w >= 24) kind = kind == KIND_N + 1 ? PILL_L : PILL_R;   /* (the pair beside page numbers; the strip's narrow ends keep the game's L and R) */
		if (ic->w <= 64 && ic->h <= 64 && ((drawn && kind <= KIND_N) || (fam == KEYS && psn_key_icon(pic, ic->w, ic->h, kind, ic->menu)))) {
			if (drawn) draw_pad(pic, ic->w, ic->h, kind, bump, fam);
			for (int y = 0; y < ic->h; y++) for (int x = 0; x < ic->w; x++) {
				uint8_t *o = img[(oy + y) * W + ox + x]; const float *p = pic[y * ic->w + x];
				for (int k = 0; k < 3; k++) o[k] = (uint8_t)lroundf(p[k]); o[3] = (uint8_t)lroundf(p[3] * 255);
			}
		} else if (kind != ic->kind && src) {   /* PlayStation pictures, Circle and Cross traded: the partner's original pixels */
			for (int j = 0; j < a->n; j++) {
				const Icon *pa = &a->icons[j];
				if (pa->kind != kind || pa->w != ic->w || pa->h != ic->h || abs(pa->x - ic->x) > 2) continue;   /* (the same column: the same set) */
				const int px0 = pa->x - f->bx0 * 4, py0 = pa->y - f->by0 * 4;
				for (int y = 0; y < ic->h; y++) memcpy(img[(oy + y) * W + ox], src[(py0 + y) * W + px0], (size_t)ic->w * 4);
				break;
			}
		}
	}
	free(src);
	for (int by = 0; by < nby; by++) for (int bx = 0; bx < nbx; bx++) {   /* encoded back; untouched blocks keep their exact bytes */
		const uint8_t *ob = f->orig + 16 * (by * nbx + bx); uint8_t px[16][4], blk[16], dec[16][4];
		for (int i = 0; i < 16; i++) memcpy(px[i], img[(by * 4 + i / 4) * W + bx * 4 + i % 4], 4);
		bc2_decode(ob, dec);
		if (!memcmp(dec, px, sizeof px)) memcpy(blk, ob, 16); else bc2_encode(px, blk);
		memcpy(G(f->addr + 16 * block_index(f->bx0 + bx, f->by0 + by, bw, bh)), blk, 16);
	}
	free(img); free(pic);
	f->state = state; f->written = sig_of(a, f->addr);
	{	const char *dir = getenv("RECOMP_PSN_ICON_DUMP");   /* (as below: what this wrote) */
		if (dir) { char path[600]; snprintf(path, sizeof path, "%s/%s_state%d.bc2", dir, a->name, state);
			FILE *o = fopen(path, "wb"); if (o) { fwrite(G(f->addr), 1, (size_t)a->w * a->h, o); fclose(o); } } }
	if (icon_trace()) fprintf(stderr, "    psn icons: %s at %#x: %s pictures%s (frame %llu)\n", a->name, f->addr, fam == KEYS ? "key" : fam == NINTENDO ? "Nintendo" : fam ? "Xbox" : "PlayStation",
	                          swap ? ", Circle and Cross traded in the menus" : "", (unsigned long long)display_frames());
}
static void psn_icons_upload(uint32_t data, uint32_t format, int w, int h) {
	if ((format >> 24) != 0x86 || w != 1024 || (h != 1024 && h != 512)) return;   /* UBC2 1024x1024 / 1024x512 */
	const int ai = h == 1024 ? 0 : 1; const Atlas *a = &atlases[ai];
	pthread_mutex_lock(&icon_lock);
	Found *f = &found[ai];
	if (f->addr != data) {
		const uint32_t s = sig_of(a, data);
		if (icon_trace()) fprintf(stderr, "    psn icons: a %dx%d BC2 texture at %#x, signature %#x (%s's is %#x)\n", w, h, data, s, a->name, a->sig);
		{	/* RECOMP_PSN_ICON_DUMP=<folder>: each candidate's blocks as the game has them, once (finding a picture's place) */
			const char *dir = getenv("RECOMP_PSN_ICON_DUMP"); static uint32_t dumped[16]; static int nd;
			int seen = 0; for (int i = 0; i < nd; i++) seen |= dumped[i] == data;
			if (dir && !seen && nd < 16) { dumped[nd++] = data; char path[600]; snprintf(path, sizeof path, "%s/tex_%08x_%dx%d.bc2", dir, data, w, h);
				FILE *o = fopen(path, "wb"); if (o) { fwrite(G(data), 1, (size_t)w * h, o); fclose(o); } }
		}
		if (is_sig(a, s)) {
			int x0 = 4096, y0 = 4096, x1 = 0, y1 = 0;
			for (int i = 0; i < a->n; i++) { const Icon *ic = &a->icons[i];
				if (ic->x < x0) x0 = ic->x; if (ic->y < y0) y0 = ic->y; if (ic->x + ic->w > x1) x1 = ic->x + ic->w; if (ic->y + ic->h > y1) y1 = ic->y + ic->h; }
			free(f->orig); memset(f, 0, sizeof *f);
			f->addr = data; f->bx0 = x0 / 4; f->by0 = y0 / 4; f->bx1 = (x1 + 3) / 4; f->by1 = (y1 + 3) / 4; f->state = -1;
			const int nbx = f->bx1 - f->bx0, nby = f->by1 - f->by0, bw = a->w / 4, bh = a->h / 4;
			f->orig = malloc((size_t)16 * nbx * nby);
			if (f->orig) for (int by = 0; by < nby; by++) for (int bx = 0; bx < nbx; bx++)
				memcpy(f->orig + 16 * (by * nbx + bx), G(data + 16 * block_index(f->bx0 + bx, f->by0 + by, bw, bh)), 16);
			else f->addr = 0;
		}
	} else if (f->state > 0 && is_sig(a, sig_of(a, data))) f->state = -1;   /* the game loaded the atlas again over ours */
	else if (f->state > 0 && sig_of(a, data) != f->written) { free(f->orig); memset(f, 0, sizeof *f); }   /* something else lives there now */
	if (f->addr == data && f->orig) { const int want = wanted_state(); if (want != (f->state < 0 ? 0 : f->state)) apply(ai, want); }
	pthread_mutex_unlock(&icon_lock);
}
/* each frame (hooks.c's per-frame hook): a changed setting or controller rewrites the pictures; the renderer uploads them */
void psn_icons_frame(void) {
	if (!gfx_upload_hook) gfx_upload_hook = psn_icons_upload;
	const int want = wanted_state();
	pthread_mutex_lock(&icon_lock);
	for (int ai = 0; ai < 2; ai++) {
		Found *f = &found[ai];
		if (!f->addr || !f->orig || want == (f->state < 0 ? 0 : f->state)) continue;
		const uint32_t s = sig_of(&atlases[ai], f->addr);   /* still the atlas (ours or the game's): never write into memory the game reused */
		if (!is_sig(&atlases[ai], s) && !(f->state > 0 && s == f->written)) { if (icon_trace()) fprintf(stderr, "    psn icons: %s at %#x is gone\n", atlases[ai].name, f->addr); free(f->orig); memset(f, 0, sizeof *f); continue; }
		apply(ai, want);
	}
	pthread_mutex_unlock(&icon_lock);
}
