/*
 * Phantasy Star Nova (PCSG00351): a wider view on a wider screen (the F10 Display page's Widescreen row, settings
 * "aspect_ratio"; hooks.c aspect_widen). Hor+: the same vertical view, more at the sides.
 *
 * The game keeps its screen in one object, the global at 0x8249c230: +0 width, +4 height, +8 width / height, set once
 * by fn_81a02d3e (from 0x8191a076, with 960 and 544). Its cameras read the aspect at +8 each time they build their
 * projection, and nothing else in the 3D path takes the 960:544 shape: no 960/544 constant is built anywhere in the
 * code, and the shaders get a combined matrix (no projection the renderer could widen on its own). So the aspect is
 * written here once a frame, from the per-frame task (hooks.c psn_frame_rate): 960/544 times k. The width and height
 * stay 960 x 544, as the 2D layout expects; the renderer draws every target k times wider (gfx_gpu.c want_rscale_x)
 * and lays the HUD out at its own shape (RECOMP_HUD_DRAWS=2d). Back at k = 1 the game's own value is put back once,
 * and from then on nothing is written: a 16:9 screen runs the game untouched.
 */
#include "hooks.h"

#define PSN_SCREEN 0x8249c230u
#define PSN_NATIVE_ASPECT (960.0f / 544.0f)

void psn_aspect_frame(void) {
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_ASPECT_TRACE") != 0;
	static int wrote;
	const uint32_t s = RD32(PSN_SCREEN);
	if (!s) return;
	const double k = aspect_widen();
	if (k > 1.0) { wrf(s + 8, (float)(PSN_NATIVE_ASPECT * k)); wrote = 1; }
	else if (wrote) { wrf(s + 8, PSN_NATIVE_ASPECT); wrote = 0; }
	if (tr) { static unsigned n; if (n++ % 300 == 0) fprintf(stderr, "    psn aspect: screen %#x %g x %g aspect %g (k %.3f, frame %llu)\n", s, rdf(s), rdf(s + 4), rdf(s + 8), k, (unsigned long long)display_frames()); }
}
