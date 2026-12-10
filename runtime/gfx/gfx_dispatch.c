/*
 * Picks the rendering backend: the SDL_GPU/SPIR-V backend (gfx_gpu.c) by default (since
 * 2026-10-06, when every test frame of the three games matched the interpreter on it; without a GPU
 * device it renders on the software path and says so); RECOMP_GFX=soft is the software backend
 * (gfx_soft.c), the reference the GPU backend is checked against -- the gate's tests set it, so
 * the references stay the interpreter's (see gfx_gpu.c's RECOMP_GFX_CHECK, the README's probes).
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "rt.h"
#include "gfx.h"
#include "gfx_coverage.h"
#include "gfx_capture.h"
#include "metrics.h"
#include "platform.h"
#include "settings.h"

static uint64_t now_us(void) { return plat_now_us(); }   /* metrics.c: each entry point's own wall-clock cost */

/* one renderer lock around every entry point: the game's render thread records draws while Sony's
 * display-queue thread presents (its flip callback lands in sceDisplaySetFrameBuf), and since the
 * GPU backend batches a scene's draws into one command buffer (flushed at present, among other
 * points) the two threads were corrupting that batch -- three crashes in METAL_UploadToBuffer in
 * one play session. Recursive: a capture record inside gfx_draw syncs the GPU targets through
 * gfx_sync_to_guest. Uncontended it costs a few ns a draw. */
static pthread_mutex_t gfx_lock; static pthread_once_t gfx_lock_once = PTHREAD_ONCE_INIT;
static void gfx_lock_init(void) { pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE); pthread_mutex_init(&gfx_lock, &a); }
__thread int gfx_host_depth;   /* inside the lock below: guest memory this thread touches now is the graphics code's own access (gfx_gpu.c's read watch) */
int waitstats_on(void); uint64_t waitstats_now(void); void waitstats_begin(uint64_t t0); void waitstats_lock(uint64_t t0); void waitstats_held(uint64_t t0);
static __thread uint64_t gfx_hold_t0; static __thread int gfx_hold_depth;   /* (RECOMP_WAIT_STATS: this thread's outermost hold of the lock) */   /* (debug/waitstats.c: RECOMP_WAIT_STATS, the time threads queue for this lock) */
static void gfx_lock_take(void) {
	pthread_once(&gfx_lock_once, gfx_lock_init);
	if (!waitstats_on()) { pthread_mutex_lock(&gfx_lock); return; }
	if (pthread_mutex_trylock(&gfx_lock)) { const uint64_t t0 = waitstats_now(); waitstats_begin(t0); pthread_mutex_lock(&gfx_lock); waitstats_lock(t0); }
	if (!gfx_hold_depth++) gfx_hold_t0 = waitstats_now();
}
static void gfx_lock_give(void) { if (waitstats_on() && !--gfx_hold_depth) waitstats_held(gfx_hold_t0); pthread_mutex_unlock(&gfx_lock); }
#define LOCKED(...) do { gfx_lock_take(); gfx_host_depth++; __VA_ARGS__; gfx_host_depth--; gfx_lock_give(); } while (0)
/* the same lock for the window thread's own SDL_GPU calls (window.c's present loop, RECOMP_WINDOW_LOCK) */
void gfx_lock_enter(void) { gfx_lock_take(); }
void gfx_lock_leave(void) { gfx_lock_give(); }

static int gpu_backend(void) {
	static int b = -1;
	if (b < 0) { const char *e = getenv("RECOMP_GFX"); b = (e && !strcmp(e, "soft")) ? 0 : 1; metrics_set_backend(b); }
	return b;
}

/* RECOMP_GFX_READ_CHECK=1: does the renderer read a draw's inputs when the GPU would? The host
 * reads a draw's vertex streams, indices and default uniforms at sceGxmDraw; the console's GPU reads
 * them after sceGxmEndScene kicks the scene, so a game may legally finish writing a buffer between
 * the draw call and the end of the scene (a particle system filling its vertices on another thread,
 * synchronised before EndScene). Every draw's input ranges are hashed at the draw and again at
 * EndScene; a draw whose memory changed in between is reported -- the host drew data the console
 * never saw. */
typedef struct { uint32_t addr, len; uint64_t h; int draw, what; } ReadRange;
static ReadRange rc_r[8192]; static int rc_n, rc_draw, rc_on = -1; static uint64_t rc_scene, rc_reported;
static uint64_t rc_hash(uint32_t a, uint32_t n) { uint64_t h = 1469598103934665603ull; const uint8_t *p = G(a); for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
static void rc_add(uint32_t a, uint32_t n, int what) {
	if (!a || !n || n > (8u << 20) || rc_n >= 8192) return;
	ReadRange *r = &rc_r[rc_n++]; r->addr = a; r->len = n; r->h = rc_hash(a, n); r->draw = rc_draw; r->what = what;
}
static void rc_on_draw(const GfxDraw *d) {
	if (rc_on < 0) rc_on = getenv("RECOMP_GFX_READ_CHECK") != 0;
	if (!rc_on) return;
	uint32_t nv = d->count, isz = d->index_format ? 4 : 2;
	if (d->indices && d->count) {   /* indexed: the vertices it reaches */
		uint32_t mx = 0;
		for (uint32_t i = 0; i < d->count; i++) { uint32_t v = d->index_format ? RD32(d->indices + 4 * i) : RD16(d->indices + 2 * i); if (v > mx && v < 0x100000) mx = v; }
		nv = mx + 1;
		rc_add(d->indices, d->count * isz, 16);
	}
	for (int s = 0; s < d->nstream && s < 16; s++) if (d->stream[s]) rc_add(d->stream[s], nv * (d->stride[s] ? d->stride[s] : 16), s);
	/* (default uniform buffers are left out: their size isn't in the draw, and the next draw's
	 * reservation follows in the same ring, so a fixed window reports every draw) */
	rc_draw++;
}
static void rc_on_end_scene(void) {
	if (rc_on <= 0) return;
	static const char *what[] = { "stream", "indices", "vertex uniforms", "fragment uniforms" };
	int bad = 0;
	for (int i = 0; i < rc_n; i++) if (rc_hash(rc_r[i].addr, rc_r[i].len) != rc_r[i].h) {
		bad++;
		if (rc_reported < 400) {
			rc_reported++;
			int w = rc_r[i].what; const char *k = w < 16 ? what[0] : what[w - 15];
			fprintf(stderr, "gfx read check: scene %llu draw %d: %s%s%.0d %#x+%#x changed between the draw and EndScene\n", (unsigned long long)rc_scene,
			        rc_r[i].draw, k, w < 16 ? " " : "", w < 16 ? w : 0, rc_r[i].addr, rc_r[i].len);
		}
	}
	if (bad && rc_reported >= 400 && rc_reported++ == 400) fprintf(stderr, "gfx read check: (further reports suppressed)\n");
	rc_n = 0; rc_draw = 0; rc_scene++;
}
/* the scene's target, for gfx_sample_space: captures record the game's own draw state (viewport and
 * region clip in render-target pixels); the backends get each draw in the surface's pixels */
static GfxTarget scene_target;
static const GfxDraw *backend_draw(const GfxDraw *d, GfxDraw *tmp) {
	*tmp = *d;
	return gfx_sample_space(&scene_target, tmp) ? tmp : d;
}
/* a depth-only scene (no colour surface, a depth/stencil surface bound: Unit 13's cascaded shadow
 * atlas) carries no colour size, and the backends sized everything -- the depth buffer included --
 * from the colour surface: such a scene drew nothing and its shadow map stayed empty, so nothing
 * beyond the character's own shadow was ever shadowed. Its size is the render target's, in
 * samples, rows as the depth surface declares them; an old capture (no render target size)
 * takes the depth stride for both, its rows being whole */
static const GfxTarget *scene_dims(const GfxTarget *t, GfxTarget *tmp) {
	if (t->data || !t->depth || !t->ds_data || t->width) return t;
	*tmp = *t;
	uint32_t sx = t->ms_x && !t->scale_mode ? t->ms_x : 1, sy = t->ms_y && !t->scale_mode ? t->ms_y : 1;
	tmp->width = t->rt_width ? t->rt_width * sx : t->ds_stride;
	tmp->height = t->rt_height ? t->rt_height * sy : t->ds_stride;
	tmp->stride = t->ds_stride ? t->ds_stride : tmp->width;
	return tmp;
}
/* every entry point below times its own LOCKED section (metrics_add_render: metrics.c's "renderer
 * time per frame", harvested once per presented game frame) -- uncontended that's the real cost of
 * being here, lock wait included, same as the comment above says about the mutex itself. Only when
 * something reads the numbers (metrics_on: a window, RECOMP_METRICS, RECOMP_OSD) -- headless runs
 * don't pay two clock reads a draw */
/* a scene with no depth/stencil surface still depth-tests: the PowerVR keeps depth and stencil in tile
 * memory whichever way, and the surface only says whether that is loaded from / stored to memory (Vita3K
 * attaches a transient depth buffer the same way). So such a scene gets a depth/stencil buffer of its own
 * (keyed by its colour address, both backends' depth tables' fallback), cleared to far and never stored.
 * (Found on Killzone: Mercenary's world pass, which came without a surface and composited its 334
 * depth-tested draws in submission order -- but that surface was missing only because of the host's
 * FindMemBlockByAddr bug, 0ab6883; no game seen so far begins a depth-tested scene without one.)
 * RECOMP_NO_TRANSIENT_DEPTH=1: as before. */
static const GfxTarget *transient_depth(const GfxTarget *t, GfxTarget *out) {
	static int off = -1; if (off < 0) off = getenv("RECOMP_NO_TRANSIENT_DEPTH") != 0;
	if (off || t->depth || !t->data) return t;
	*out = *t;
	out->depth = 1; out->ds_data = out->ds_stencil_data = 0; out->ds_format = 0;
	out->ds_background_depth = 1.0f; out->ds_background_stencil = 0; out->ds_force_load = out->ds_force_store = 0;
	return out;
}
/* ---- the game's bloom, off (settings "bloom" 0; the F10 Graphics page's "Bloom" row). RECOMP_BLOOM_TARGETS="<w>x<h>[,...]"
 * (a game's RUN_ENV) names the colour targets its glow is built in: Phantasy Star Nova draws a bright pass at 240x136 and a
 * blur at 120x68, and its final composite (fragment program 0x110fbee0) reads both with the scene and applies its tone
 * curve. With the setting off, every draw into those targets is blended ZERO/ZERO: it writes black over what it covers, so
 * the targets hold nothing and the composite adds nothing, while the composite itself (and its curve) runs as before.
 * The draws still run, so the change is a blend state and nothing else: no draw skipped, no target freed, no pass moved.
 * Read at each scene: a change applies at the next frame. Captures record the game's own draws (gfxcap_draw comes first). */
static struct { uint32_t w, h; } bloom_t[8]; static int nbloom_t = -1;
static void bloom_targets_init(void) {
	if (nbloom_t >= 0) return;
	nbloom_t = 0; const char *e = getenv("RECOMP_BLOOM_TARGETS");
	while (e && *e && nbloom_t < 8) {
		unsigned w, h; int used = 0;
		if (sscanf(e, "%ux%u%n", &w, &h, &used) == 2 && used > 0) { bloom_t[nbloom_t].w = w; bloom_t[nbloom_t].h = h; nbloom_t++; }
		else break;
		e += used; if (*e == ',') e++;
	}
}
int gfx_bloom_supported(void) { bloom_targets_init(); return nbloom_t > 0; }   /* the overlay's "Bloom" row shows only for such a game */
/* settings "bloom_strength" 0..1 (the F10 Bloom slider). Without it, the older switch "bloom" 0/1 gives 0 or 1. */
double gfx_bloom_strength(void) {
	double s = settings_float("bloom_strength", settings_int("bloom", 1) ? 1.0 : 0.0);
	return s < 0 ? 0 : s > 1 ? 1 : s;
}
static int scene_bloom_off;   /* this scene draws into a bloom target and the setting is off (draw_now) */
static int bloom_off_scene(const GfxTarget *t) {
	bloom_targets_init();
	if (!nbloom_t || !t->data) return 0;
	int hit = 0; for (int k = 0; k < nbloom_t; k++) if (bloom_t[k].w == t->width && bloom_t[k].h == t->height) hit = 1;
	return hit && gfx_bloom_strength() <= 0.0;
}
/* ---- bloom strength and brightness through the game's own composite. RECOMP_BLOOM_COMPOSITE="<fprog hex>/<gxp size>:
 * <exposure half>:<first bloom weight half>:<bloom weights>" (a game's RUN_ENV) names the draw that adds the glow to the
 * scene and applies the tone curve, and where in its default uniform buffer (F16 halves, counted from 0) its exposure
 * and its bloom weights sit. Phantasy Star Nova: fragment program 0x110fbee0 (440 bytes) computes
 * out = 1 - exp(-K * (csvConst_0.z) * (csvConst_1.a * scene + csvConst_1.rgb * bloom)) -- csvConst_0 = (0, 0, 2.682, 0),
 * csvConst_1 = (0.286, 0.271, 0.257, 0.714) -- so "110fbee0/440:2:4:3" (notes in docs/psnova/bloom.md).
 * settings "bloom_strength" (0..1) scales the bloom weights; "brightness" (0.5..2, default 1) scales the exposure, so
 * the game's curve does the brightening: black stays black, white doesn't clip, and the 2D UI drawn after the composite
 * is not touched. For that one draw the scaled halves are written over the game's own in guest memory and put back
 * right after it: the backends read uniforms when the draw is issued (usse_setup_registers), and the game doesn't
 * write that part of its uniform ring again until the frame is done. A value, not a pass: it costs nothing. */
static struct { uint32_t fprog, size; int exp_h, w_h, nw; } comp; static int comp_init = -1;
static void bloom_composite_init(void) {
	if (comp_init >= 0) return;
	comp_init = 0; const char *e = getenv("RECOMP_BLOOM_COMPOSITE");
	if (e && sscanf(e, "%x/%u:%d:%d:%d", &comp.fprog, &comp.size, &comp.exp_h, &comp.w_h, &comp.nw) == 5 && comp.fprog
	    && comp.exp_h >= 0 && comp.exp_h < 64 && comp.w_h >= 0 && comp.nw > 0 && comp.w_h + comp.nw <= 64) comp_init = 1;
}
int gfx_bloom_composite_supported(void) { bloom_composite_init(); return comp_init == 1; }   /* the overlay's Brightness row, and the Bloom row as a slider */
double gfx_brightness(void) { double b = settings_float("brightness", 1.0); return b < 0.5 ? 0.5 : b > 2.0 ? 2.0 : b; }
static float h2f(uint16_t h) {
	uint32_t s = (uint32_t)(h >> 15) << 31, e = (h >> 10) & 31, m = h & 1023u, u;
	if (e == 0) { float f = (float)m / 16777216.0f; return s ? -f : f; }   /* (subnormal: m * 2^-24) */
	u = e == 31 ? s | 0x7f800000u | (m << 13) : s | ((e + 112) << 23) | (m << 13);
	float f; memcpy(&f, &u, 4); return f;
}
static uint16_t f2h(float f) {
	uint32_t u; memcpy(&u, &f, 4);
	uint16_t s = (uint16_t)((u >> 16) & 0x8000u); int e = (int)((u >> 23) & 255) - 112; uint32_t m = u & 0x7fffffu;
	if (e <= 0) return s;   /* (too small for a normal half: 0) */
	if (e >= 31) return (uint16_t)(s | 0x7bffu);   /* (the largest half) */
	m += 0x1000u; if (m & 0x800000u) { m = 0; if (++e >= 31) return (uint16_t)(s | 0x7bffu); }   /* round to nearest */
	return (uint16_t)(s | (e << 10) | (m >> 13));
}
static int composite_patch(const GfxDraw *d, uint16_t saved[64], int *lo, int *n) {   /* (under the lock) 1: halves [lo, lo+n) were changed and saved */
	if (comp_init != 1 || d->fprog != comp.fprog || !d->funiforms) return 0;
	{ static int ok = -1; if (ok < 0) { ok = !memcmp(G(comp.fprog), "GXP", 3) && RD32(comp.fprog + 8) == comp.size; if (!ok) fprintf(stderr, "    gfx: RECOMP_BLOOM_COMPOSITE: %#x is not a %u-byte program; bloom strength and brightness stay off\n", comp.fprog, comp.size); } if (!ok) return 0; }
	const double k = gfx_bloom_strength(), g = gfx_brightness();
	if (k >= 1.0 && g == 1.0) return 0;   /* (the game's own values: nothing written) */
	*lo = comp.exp_h < comp.w_h ? comp.exp_h : comp.w_h;
	const int hi = comp.exp_h + 1 > comp.w_h + comp.nw ? comp.exp_h + 1 : comp.w_h + comp.nw; *n = hi - *lo;
	const uint32_t a = d->funiforms + 2u * (uint32_t)*lo;
	memcpy(saved, G(a), 2u * (uint32_t)*n);
	uint16_t v[64]; memcpy(v, saved, 2u * (uint32_t)*n);
	if (g != 1.0) v[comp.exp_h - *lo] = f2h((float)(h2f(v[comp.exp_h - *lo]) * g));
	for (int i = 0; i < comp.nw; i++) v[comp.w_h - *lo + i] = f2h((float)(h2f(v[comp.w_h - *lo + i]) * k));
	memcpy(G(a), v, 2u * (uint32_t)*n);
	return 1;
}
static void draws_flush(void);
void gfx_begin_scene(const GfxTarget *t) {
	int m = metrics_on(); uint64_t t0 = m ? now_us() : 0;
	GfxTarget dims, tdepth;
	LOCKED(draws_flush(); gfxcap_scene(t); gfxcov_scene(t); t = scene_dims(t, &dims); t = transient_depth(t, &tdepth); scene_target = *t; scene_bloom_off = bloom_off_scene(t); if (gpu_backend()) gfx_gpu_begin_scene(t); else gfx_soft_begin_scene(t));
	if (m) { metrics_add_render(now_us() - t0); metrics_add_scene(); }
}
static uint64_t presented;   /* frames presented so far (point_draw_seen's log line) */
/* SCE_GXM_PRIMITIVE_POINTS draws are rare -- Uncharted's swipe prompts, see gfx_soft.c's
 * render_points_interp -- so the first few of a run go to the log with their frame, and
 * RECOMP_CAPTURE_ON_POINTS=1 captures the frames after the first one (gfxcap_request, as F12 does):
 * the way to get a capture of a prompt no scripted run can be steered to on purpose */
static void point_draw_seen(const GfxDraw *d) {
	static int n, cap = -1;
	if (cap < 0) cap = getenv("RECOMP_CAPTURE_ON_POINTS") != 0;
	if (n < 8) { n++; fprintf(stderr, "    gfx: frame %llu: point sprite draw, %u points, polygon mode %u, width %u, vprog %#x fprog %#x\n", (unsigned long long)presented, d->count, d->polygon_mode, d->point_line_width, d->vprog, d->fprog); }
	if (cap == 1) { cap = 2; gfxcap_request(); fprintf(stderr, "capture requested (RECOMP_CAPTURE_ON_POINTS)\n"); }
}
static void draw_now(const GfxDraw *d) {   /* (under the lock) */
	GfxDraw tmp;
	{	/* RECOMP_LOG_FPROG=<hex fprog>: each draw with that fragment program logs the time and its default fragment uniforms'
		 * first 8 words -- a diagnostic (Phantasy Star Nova's cutscene composite 0x11109e00: its colour matrix, the fade) */
		static uint32_t want = 1; if (want == 1) { const char *e = getenv("RECOMP_LOG_FPROG"); want = e && *e ? (uint32_t)strtoul(e, 0, 16) : 0; }
		if (want && (d->fprog == want || d->vprog == want) && d->funiforms) {   /* (a vertex program's address matches too) */
			fprintf(stderr, "    fprog %#x at %.3f s:", d->fprog, plat_now_us() / 1e6);
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", RD32(d->funiforms + 4u * (uint32_t)k));
			fprintf(stderr, "\n");
		}
	}
	rc_on_draw(d); gfxcap_draw(d); gfxcov_draw(d); d = backend_draw(d, &tmp);
	if (scene_bloom_off) {   /* (the bloom, off: black over whatever this draw covers -- SceGxmBlendFunc ADD, both factors ZERO, every channel) */
		if (d != &tmp) { tmp = *d; d = &tmp; }
		tmp.blend.present = 1; tmp.blend.mask = 0xf;
		tmp.blend.color_func = tmp.blend.alpha_func = 1;
		tmp.blend.color_src = tmp.blend.color_dst = tmp.blend.alpha_src = tmp.blend.alpha_dst = 0;
	}
	bloom_composite_init();
	uint16_t saved[64]; int lo = 0, n = 0; const int patched = composite_patch(d, saved, &lo, &n);   /* (bloom strength, brightness) */
	if (gpu_backend()) gfx_gpu_draw(d); else gfx_soft_draw(d);
	if (patched) memcpy(G(d->funiforms + 2u * (uint32_t)lo), saved, 2u * (uint32_t)n);   /* the game's own values back */
}
/* RECOMP_DEFER_DRAWS=1: a scene's draws are held until the scene ends (or anything that needs its picture: a read of guest
 * memory a target may hold, a present, the next scene) and drawn then, reading their vertices, indices, uniforms and
 * textures from guest memory at that point -- as the console's GPU does, which reads them only after the scene is kicked.
 * A game may write a draw's vertices AFTER its sceGxmDraw call: Phantasy Star Nova's weapon trails (ribbons) do, and drawn
 * at the call they took the buffer's stale contents of another layout -- huge red/green/black wedges across the screen in
 * fights (frame_27118 draw 572, 2026-11-20). GfxDraw holds values and guest addresses only, so a copy is the whole draw.
 * Off by default (the pack's RUN_ENV turns it on); 0: drawn at the call, as before. */
static int defer_draws(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_DEFER_DRAWS"); v = e && *e && atoi(e) != 0; if (v) fprintf(stderr, "    gfx: draws held until their scene ends (RECOMP_DEFER_DRAWS)\n"); } return v; }
static GfxDraw *dq; static uint32_t dq_n, dq_cap;
static void draws_flush(void) {   /* (under the lock: the queue is the lock's) */
	if (!dq_n) return;
	const uint32_t n = dq_n; dq_n = 0;   /* (a draw that ends up here again -- none should -- starts a new queue) */
	for (uint32_t i = 0; i < n; i++) draw_now(&dq[i]);
}
void gfx_draw(const GfxDraw *d) {
	int m = metrics_on(); uint64_t t0 = m ? now_us() : 0;
	if (gfx_prim_kind(d->prim) == GFX_PRIM_POINTS) point_draw_seen(d);
	if (defer_draws()) {
		LOCKED(
			if (dq_n == dq_cap) { uint32_t nc = dq_cap ? 2 * dq_cap : 1024; GfxDraw *q = realloc(dq, (size_t)nc * sizeof *dq); if (q) { dq = q; dq_cap = nc; } }
			if (dq_n < dq_cap) dq[dq_n++] = *d; else draw_now(d));   /* (no memory for the queue: drawn now) */
	} else LOCKED(draw_now(d));
	if (m) { metrics_add_render(now_us() - t0); metrics_add_draw(); }
}
void gfx_sync_to_guest(void) { LOCKED(draws_flush(); if (gpu_backend()) gfx_gpu_sync_all()); }
void gfx_guest_writing(uint32_t addr, uint32_t len) { LOCKED(if (gpu_backend()) gfx_gpu_guest_writing(addr, len)); }   /* a CPU write into guest memory: before and after (the software path reads memory directly: nothing to do) */
void gfx_guest_written(uint32_t addr, uint32_t len) { LOCKED(if (gpu_backend()) gfx_gpu_guest_written(addr, len)); }
void gfx_vis_write(uint32_t addr, uint32_t count) {   /* (inside a renderer entry point: the lock is recursive) */
	static int log = -1; if (log < 0) log = getenv("RECOMP_LOG_VIS") != 0;   /* RECOMP_LOG_VIS=1: every visibility result written */
	if (log) { static int n; if (n++ < 2000) fprintf(stderr, "    vis: %#x = %u\n", addr, count); }
	gfx_guest_writing(addr, 4); WR32(addr, count); gfx_guest_written(addr, 4);
}
void gfx_guest_reading(uint32_t addr, uint32_t len) { LOCKED(draws_flush(); if (gpu_backend()) gfx_gpu_guest_reading(addr, len)); }
void gfx_guest_replacing(uint32_t addr, uint32_t len) { LOCKED(if (gpu_backend()) gfx_gpu_guest_replacing(addr, len)); }   /* a file read into guest memory (gfx.h) */
void gfx_guest_replaced(uint32_t addr, uint32_t len) { LOCKED(if (gpu_backend()) gfx_gpu_guest_replaced(addr, len)); }
/* a scene's notification held back until its visibility counts land (gfx_gpu.c gfx_gpu_vis_defer): the kick hands its
 * fragment-phase writes here; the poller writes them once the GPU is done even if nothing on the game's side asks, and
 * gfx_vis_settle (sceGpuSignalWait, gpu.c) waits for them when the game waits for its notification */
void (*gfx_kick_done_hook)(void);   /* gpu.c's completion counter bump, after held-back writes land */
int gfx_gpu_vis_defer(const uint32_t *addr, const uint32_t *val, int n); int gfx_gpu_vis_deferred(void); void gfx_gpu_vis_flush(int wait);
static void *vis_poller(void *arg) {
	(void)arg;
	for (;;) { plat_sleep_ns(250000); if (gfx_gpu_vis_deferred()) LOCKED(gfx_gpu_vis_flush(0)); }
	return 0;
}
int gfx_kick_defer(const uint32_t *addr, const uint32_t *val, int n) {
	int r = 0; LOCKED(if (gpu_backend()) r = gfx_gpu_vis_defer(addr, val, n));
	static int started; if (r && !started) { started = 1; pthread_t t; if (!pthread_create(&t, 0, vis_poller, 0)) pthread_detach(t); }
	return r;
}
void gfx_vis_settle(void) { if (gfx_gpu_vis_deferred()) LOCKED(gfx_gpu_vis_flush(1)); }
int gfx_transfer_downscale(uint32_t src, uint32_t sw, uint32_t sh, uint32_t sstride, uint32_t dst, uint32_t dstride) { int r = 0; LOCKED(draws_flush(); if (gpu_backend()) r = gfx_gpu_transfer_downscale(src, sw, sh, sstride, dst, dstride)); return r; }   /* a CPU read of guest memory a GPU target may hold newer: the download only */
void gfx_end_scene(void) {
	int m = metrics_on(); uint64_t t0 = m ? now_us() : 0;
	LOCKED(draws_flush(); rc_on_end_scene(); gfxcap_end_scene(); if (gpu_backend()) gfx_gpu_end_scene(); else gfx_soft_end_scene());
	if (m) metrics_add_render(now_us() - t0);
}
void gfx_frame_queued(void) {   /* (the game's thread: under the lock, as its draws; only the motion vectors use it: RECOMP_MV, RECOMP_FSR) */
	if (gpu_backend() && gfx_gpu_mv_on()) LOCKED(gfx_gpu_frame_queued());
}
void gfx_shader_prep_tick(void) {   /* (the window's loop while the game is paused: gfx_gpu.c's shader prep) */
	if (gpu_backend()) LOCKED(gfx_gpu_shader_prep_tick());
}
/* present: a readback the GPU has not finished and that present would wait for (gfx_gpu.c readbacks_complete_at_present:
 * RECOMP_GPU_READBACK_AGE presents old) is waited for BEFORE the lock is taken, so the render thread keeps recording the
 * next frame; under the lock the wait held it for as long as the GPU was behind (10-15 ms a frame at render scale 3) and
 * the "render" metric counted that time on both threads. The wait is the display thread pacing itself to the GPU, not
 * renderer work, so it stays outside the metric too. RECOMP_GPU_READBACK_PREWAIT=0: wait under the lock, as before. */
static int readback_prewait(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_GPU_READBACK_PREWAIT"); v = !(e && *e) || atoi(e) != 0; } return v; }
/* a scene into the buffer being shown still being drawn by another thread: present waits for its end, as the console's flip
 * waits on the buffer's sync object (this host's flips complete at once: gpu.c). Killzone draws a frame's scene on a job
 * thread, the composite first, then its ~47 HUD draws; at 60 fps the display thread's flip sometimes came after the composite,
 * and that frame showed without its HUD, the rest of its draws counted into the buffer's next one (F5, 2026-11-01: "1 draws
 * into it", then 95). Up to RECOMP_PRESENT_SCENE_WAIT_MS (default 50, 0 off) */
int gfx_gpu_scene_open_on(uint32_t base);
static void present_scene_wait(uint32_t base) {
	static int lim = -1; if (lim < 0) { const char *e = getenv("RECOMP_PRESENT_SCENE_WAIT_MS"); lim = e && *e ? atoi(e) : 50; }
	if (lim <= 0) return;
	const uint64_t t0 = now_us(); static unsigned waits, timeouts;
	for (int first = 1;; first = 0) {
		int open; LOCKED(open = gfx_gpu_scene_open_on(base));
		if (!open) { if (!first && !waits++) fprintf(stderr, "    present: waited for a scene still drawing into the buffer shown (%#x, %.2f ms): the first such\n", base, (now_us() - t0) / 1e3); return; }
		if (now_us() - t0 > (uint64_t)lim * 1000) { if (!timeouts++) fprintf(stderr, "    present: a scene into the buffer shown (%#x) still open after %d ms: shown as it is\n", base, lim); return; }
		plat_sleep_ns(100000);
	}
}
void gfx_present(uint32_t base, uint32_t width, uint32_t height, uint32_t pitch, uint32_t format) {
	if (gpu_backend()) present_scene_wait(base);
	if (gpu_backend() && readback_prewait()) {
		void *due[16]; int n = 0;
		LOCKED(n = gfx_gpu_readbacks_due(due, 16));
		if (n) gfx_gpu_readbacks_wait(due, n);
	}
	int m = metrics_on(); uint64_t t0 = m ? now_us() : 0;
	presented++;
	LOCKED(
		draws_flush();
		gfxcap_present(base, width, height, pitch, format);
		gfxcov_present(format);
		if (gpu_backend()) gfx_gpu_present(base, width, height, pitch, format);
		else gfx_soft_present(base, width, height, pitch, format));
	if (m) metrics_add_render(now_us() - t0);
}
