/*
 * Performance metrics for a play session: how fast the game is actually running, where the host's
 * own time goes, and whether the guest clock is keeping pace with real time. Three outputs share
 * one set of numbers, recomputed at most twice a second (everything else is a cheap running total
 * -- see "feeding" below):
 *
 *   - the window title (metrics_title): one line, refreshed ~2 Hz;
 *   - the F1 panel (metrics_panel): off, the frame rate, or the frame rate with the PC's load. overlay.cpp draws it from the
 *     numbers handed over here, into the window's own picture: nothing of the game's frame is read back or waited for.
 *     The PC's numbers (sensors, memory) are read only while the full panel is up, on a thread of their own, and the
 *     GPU's time per frame is measured only then too: off, it costs nothing;
 *   - the same as plain text lines (metrics_osd_lines): RECOMP_OSD=3, a developer's level with scenes, draws, render and
 *     present time and the audio queue. Without ImGui (no window's overlay, or RECOMP_OSD_CPU=1) every level is drawn as text:
 *     metrics_osd_composite blends it into the CPU pixel buffer on its way to the window -- never guest memory, never a
 *     RECOMP_SHOT image -- with the hand-drawn 5x7 font below. On the GPU path that is a download and re-upload of every
 *     frame (window_present_gpu), so it's for checking only;
 *   - RECOMP_METRICS=1: one line to stderr a second, headless-safe (no window needed).
 *
 * Feeding: gfx_dispatch.c times its own four entry points (metrics_add_render) and counts scenes
 * and draws, into running totals metrics_game_frame() harvests once per real game frame
 * (sceDisplaySetFrameBuf, display.c) -- that's also where the frame-time ring buffer and the
 * GPU-vs-software-fallback draw split (gfx_gpu.c's own n_gpu_draws/n_fallback, read through its
 * one getter) are sampled. window.c separately reports its own loop (metrics_window_frame, for
 * window/present fps and blit cost -- a different cadence than game frames, e.g. under vsync) and
 * its audio path (metrics_set_audio). Game-frame delivery and the window loop are two independent
 * clocks on purpose: a hung game thread still leaves the window loop free to report 0 game fps
 * rather than the whole display going silent.
 *
 * The render-time/scene/draw accumulators are plain atomics (cheap on the hot path: thousands of
 * draws a frame on a busy scene, same reasoning as display.c's vblank counter); everything else
 * here runs at most a couple of times a second and sits behind one mutex.
 */
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "metrics.h"
#include "platform.h"

static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

/* whether anything will ever read these numbers: a window (title bar, F1 overlay), RECOMP_METRICS
 * or RECOMP_OSD. Resolved once; while it's 0 (headless runs: the gate, captures, the checker) the
 * hooks below cost one predictable branch and the game's frames see no extra work at all */
int metrics_on(void) {
	static int on = -1;
	if (on < 0) {
		const char *m = getenv("RECOMP_METRICS"), *o = getenv("RECOMP_OSD"), *h = getenv("RECOMP_HEADLESS");
		on = (m && *m && *m != '0') || (o && *o) || !(h && *h && *h != '0');
	}
	return on;
}

/* ---- gfx_dispatch.c's hot-path counters (§ see header): lock-free, harvested (read-and-zero) by
 * metrics_game_frame() once per real game frame */
static uint64_t acc_render_us;
static uint32_t acc_scenes, acc_draws;
static int backend_gpu;   /* 0 soft, 1 gpu; metrics_set_backend's only writer, set once early */
void metrics_add_render(uint64_t us) { __atomic_add_fetch(&acc_render_us, us, __ATOMIC_RELAXED); }
void metrics_add_scene(void) { __atomic_add_fetch(&acc_scenes, 1, __ATOMIC_RELAXED); }
void metrics_add_draw(void) { __atomic_add_fetch(&acc_draws, 1, __ATOMIC_RELAXED); }
void metrics_set_backend(int gpu) { __atomic_store_n(&backend_gpu, gpu, __ATOMIC_RELAXED); }
static int render_scale = 1;
void metrics_set_render_scale(int n) { __atomic_store_n(&render_scale, n, __ATOMIC_RELAXED); }

/* ---- everything below: guarded by mx, touched at most a couple of times a second */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;

/* frame-time ring: the last RING_CAP real game frames' own timestamp and the gap since the one
 * before it; "last second or two" of stats scan back from `now` until a sample falls outside
 * FRAME_WINDOW_US. 512 covers a couple of seconds even at a few hundred fps. */
#define RING_CAP 512
#define FRAME_WINDOW_US 1500000ull
typedef struct { uint64_t t_us; uint32_t dur_us; } FrameSample;
static FrameSample gring[RING_CAP]; static int gring_n, gring_head; static uint64_t last_game_t;
static uint64_t wring[RING_CAP]; static int wring_n, wring_head;   /* window-loop timestamps only: no "duration" stat asked for there, just its own fps */

static void low_push(uint64_t t, uint32_t dur);
static void gring_push(uint64_t t, uint32_t dur) { gring[gring_head] = (FrameSample){t, dur}; gring_head = (gring_head + 1) % RING_CAP; if (gring_n < RING_CAP) gring_n++; low_push(t, dur); }
static void wring_push(uint64_t t) { wring[wring_head] = t; wring_head = (wring_head + 1) % RING_CAP; if (wring_n < RING_CAP) wring_n++; }

/* game frame-time stats over the last ~1.5 s: fps, the average and the worst. The frames' own durations make the fps, so time the
 * game was held for (metrics_frame_gap) isn't in it */
static void game_frame_stats(uint64_t now, double *fps, double *avg_ms, double *max_ms) {
	int n = 0; uint64_t sum = 0; uint32_t worst = 0;
	for (; n < gring_n; n++) {
		const FrameSample *s = &gring[(gring_head - 1 - n + RING_CAP) % RING_CAP];
		if (now - s->t_us > FRAME_WINDOW_US) break;
		sum += s->dur_us; if (s->dur_us > worst) worst = s->dur_us;
	}
	if (n < 2 || !sum) { *fps = *avg_ms = *max_ms = 0; return; }
	*avg_ms = sum / (double)n / 1000.0; *max_ms = worst / 1000.0; *fps = n * 1e6 / (double)sum;
}
/* the 1% low: the rate that 99 frames of every 100 keep up with, over the last 10 s. (Over the 1.5 s above it was one frame, the
 * worst, at any rate below 133 fps.) A count of the frames by their time, 0.1 ms a step, for each of the last ten seconds */
#define LOW_SECONDS 10
#define LOW_BINS 1024   /* the last one holds every frame over 102 ms */
#define LOW_MIN_FRAMES 100
static uint16_t low_count[LOW_SECONDS][LOW_BINS]; static uint32_t low_n[LOW_SECONDS]; static uint64_t low_sec[LOW_SECONDS];
static void low_push(uint64_t t, uint32_t dur) {
	const uint64_t sec = t / 1000000u; const int k = (int)(sec % LOW_SECONDS); uint32_t b = dur / 100u; if (b >= LOW_BINS) b = LOW_BINS - 1;
	if (low_sec[k] != sec) { memset(low_count[k], 0, sizeof low_count[k]); low_n[k] = 0; low_sec[k] = sec; }
	if (low_count[k][b] < 0xffff) { low_count[k][b]++; low_n[k]++; }
}
static double low_fps(uint64_t now) {   /* -1: too few frames yet */
	const uint64_t sec = now / 1000000u; int use[LOW_SECONDS], nu = 0; uint32_t n = 0, slow = 0;
	for (int k = 0; k < LOW_SECONDS; k++) if (low_n[k] && sec - low_sec[k] < LOW_SECONDS) { use[nu++] = k; n += low_n[k]; }
	if (n < LOW_MIN_FRAMES) return -1;
	int b = LOW_BINS;
	while (b > 0 && slow < n / 100) { b--; for (int i = 0; i < nu; i++) slow += low_count[use[i]][b]; }
	return 1000.0 / (0.1 * b + 0.05);
}
static double window_fps_stats(uint64_t now) {
	int n = 0; uint64_t newest = 0, oldest = 0;
	for (int i = 0; i < wring_n; i++) {
		uint64_t t = wring[(wring_head - 1 - i + RING_CAP) % RING_CAP];
		if (now - t > FRAME_WINDOW_US) break;
		if (!n) newest = t;
		oldest = t; n++;
	}
	double span = (newest - oldest) / 1e6;
	return n >= 2 && span > 0 ? (n - 1) / span : 0;
}

/* process CPU% (one core = 100%) between two getrusage samples: one syscall and a subtraction, at most twice a second */
static double cpu_percent(void) {
	static struct timespec pwall; static double pcpu; static int have;
	double cpu = plat_cpu_seconds();
	struct timespec wall; clock_gettime(CLOCK_MONOTONIC, &wall);
	double pct = 0;
	if (have) {
		double dwall = (wall.tv_sec - pwall.tv_sec) + (wall.tv_nsec - pwall.tv_nsec) / 1e9;
		if (dwall > 0) pct = 100.0 * (cpu - pcpu) / dwall;
	}
	pcpu = cpu; pwall = wall; have = 1;
	return pct;
}

/* guest time advanced per real second, sampled here (at most twice a second: nowhere near
 * guest_time_us's own "17 reads in a row with no vblank wait" polling threshold) -- 1.0 under
 * RECOMP_CLOCK=fixed means the host is keeping up with the vblank grid; under the real clock
 * guest_time_us() IS the host's clock, so this is always ~1.0 there, which is correct, just not
 * informative. gfxreplay.c (no display.c) stubs guest_time_us with the host's own real clock, for
 * exactly the same reason: this is still the only symbol metrics.c needs from outside gfx_dispatch.c. */
static uint64_t spd_last_real, spd_last_guest;
static double guest_speed(uint64_t now) {
	extern uint64_t guest_time_us_peek(void);   /* not guest_time_us: under the fixed clock its reads advance the clock */
	uint64_t g = guest_time_us_peek();
	double speed = 1.0;
	if (spd_last_real) { uint64_t dreal = now - spd_last_real, dguest = g - spd_last_guest; if (dreal) speed = (double)dguest / (double)dreal; }
	spd_last_real = now; spd_last_guest = g;
	return speed;
}

/* ---- the harvested "last frame" snapshot: written only by metrics_game_frame, read by maybe_tick */
static uint64_t lf_render_us; static uint32_t lf_scenes, lf_draws, lf_gpu_draws, lf_fallback;
static uint32_t cum_gpu_seen, cum_fb_seen;   /* gfx_gpu.c's n_gpu_draws/n_fallback last time we looked: cumulative counters, we take our own delta */
static uint64_t last_present_us;             /* window.c's most recent blit/upload cost (metrics_window_frame) */
static uint32_t audio_ms, audio_ports, audio_underruns;

void metrics_set_audio(uint32_t queued_ms, uint32_t ports, uint32_t underruns) {
	pthread_mutex_lock(&mx); audio_ms = queued_ms; audio_ports = ports; audio_underruns = underruns; pthread_mutex_unlock(&mx);
}

/* the overlay menu's Performance page ("show fps"): the same number the title bar and the F1 panel show */
double metrics_fps(void) {
	double fps, avg_ms, max_ms;
	pthread_mutex_lock(&mx); game_frame_stats(now_us(), &fps, &avg_ms, &max_ms); pthread_mutex_unlock(&mx);
	return fps;
}

/* ---- the text overlay: a 5x7-dot font, hand-drawn below (upper-case letters, digits, space,
 * and the handful of symbols the stats actually use: . : / - %); unrecognised characters draw
 * blank. Each glyph is 7 row-strings of 5 '#'/'.' characters -- authored as ASCII art so the shape
 * is visible in the source, not as opaque bit masks. */
typedef const char *Rows7[7];
static const Rows7 *glyph_for(char ch) {
	static const Rows7 blank = {".....",".....",".....",".....",".....",".....","....."};
	switch (toupper((unsigned char)ch)) {
	case '0': { static const Rows7 g = {".###.","#...#","#..##","#.#.#","##..#","#...#",".###."}; return &g; }
	case '1': { static const Rows7 g = {"..#..",".##..","..#..","..#..","..#..","..#..",".###."}; return &g; }
	case '2': { static const Rows7 g = {".###.","#...#","....#","..##.",".#...","#...#","#####"}; return &g; }
	case '3': { static const Rows7 g = {".###.","#...#","....#","..##.","....#","#...#",".###."}; return &g; }
	case '4': { static const Rows7 g = {"#...#","#...#","#...#","#####","....#","....#","....#"}; return &g; }
	case '5': { static const Rows7 g = {"#####","#....","####.","....#","....#","#...#",".###."}; return &g; }
	case '6': { static const Rows7 g = {".###.","#...#","#....","####.","#...#","#...#",".###."}; return &g; }
	case '7': { static const Rows7 g = {"#####","....#","...#.","..#..",".#...",".#...",".#..."}; return &g; }
	case '8': { static const Rows7 g = {".###.","#...#","#...#",".###.","#...#","#...#",".###."}; return &g; }
	case '9': { static const Rows7 g = {".###.","#...#","#...#",".####","....#","#...#",".###."}; return &g; }
	case 'A': { static const Rows7 g = {"..#..",".#.#.","#...#","#####","#...#","#...#","#...#"}; return &g; }
	case 'B': { static const Rows7 g = {"####.","#...#","#...#","####.","#...#","#...#","####."}; return &g; }
	case 'C': { static const Rows7 g = {".####","#....","#....","#....","#....","#....",".####"}; return &g; }
	case 'D': { static const Rows7 g = {"####.","#...#","#...#","#...#","#...#","#...#","####."}; return &g; }
	case 'E': { static const Rows7 g = {"#####","#....","#....","####.","#....","#....","#####"}; return &g; }
	case 'F': { static const Rows7 g = {"#####","#....","#....","####.","#....","#....","#...."}; return &g; }
	case 'G': { static const Rows7 g = {".####","#....","#....","#.###","#...#","#...#",".####"}; return &g; }
	case 'H': { static const Rows7 g = {"#...#","#...#","#...#","#####","#...#","#...#","#...#"}; return &g; }
	case 'I': { static const Rows7 g = {".###.","..#..","..#..","..#..","..#..","..#..",".###."}; return &g; }
	case 'J': { static const Rows7 g = {"..###","...#.","...#.","...#.","...#.","#..#.",".##.."}; return &g; }
	case 'K': { static const Rows7 g = {"#...#","#..#.","#.#..","##...","#.#..","#..#.","#...#"}; return &g; }
	case 'L': { static const Rows7 g = {"#....","#....","#....","#....","#....","#....","#####"}; return &g; }
	case 'M': { static const Rows7 g = {"#...#","##.##","#.#.#","#.#.#","#...#","#...#","#...#"}; return &g; }
	case 'N': { static const Rows7 g = {"#...#","##..#","#.#.#","#.#.#","#..##","#...#","#...#"}; return &g; }
	case 'O': { static const Rows7 g = {".###.","#...#","#...#","#...#","#...#","#...#",".###."}; return &g; }
	case 'P': { static const Rows7 g = {"####.","#...#","#...#","####.","#....","#....","#...."}; return &g; }
	case 'Q': { static const Rows7 g = {".###.","#...#","#...#","#...#","#.#.#","#..#.",".##.#"}; return &g; }
	case 'R': { static const Rows7 g = {"####.","#...#","#...#","####.","#.#..","#..#.","#...#"}; return &g; }
	case 'S': { static const Rows7 g = {".####","#....","#....",".###.","....#","....#","####."}; return &g; }
	case 'T': { static const Rows7 g = {"#####","..#..","..#..","..#..","..#..","..#..","..#.."}; return &g; }
	case 'U': { static const Rows7 g = {"#...#","#...#","#...#","#...#","#...#","#...#",".###."}; return &g; }
	case 'V': { static const Rows7 g = {"#...#","#...#","#...#","#...#","#...#",".#.#.","..#.."}; return &g; }
	case 'W': { static const Rows7 g = {"#...#","#...#","#...#","#.#.#","#.#.#","##.##","#...#"}; return &g; }
	case 'X': { static const Rows7 g = {"#...#","#...#",".#.#.","..#..",".#.#.","#...#","#...#"}; return &g; }
	case 'Y': { static const Rows7 g = {"#...#","#...#",".#.#.","..#..","..#..","..#..","..#.."}; return &g; }
	case 'Z': { static const Rows7 g = {"#####","....#","...#.","..#..",".#...","#....","#####"}; return &g; }
	case '.': { static const Rows7 g = {".....",".....",".....",".....",".....",".....","..#.."}; return &g; }
	case ':': { static const Rows7 g = {".....","..#..",".....",".....","..#..",".....","....."}; return &g; }
	case '/': { static const Rows7 g = {"....#","...#.","...#.","..#..",".#...",".#...","#...."}; return &g; }
	case '-': { static const Rows7 g = {".....",".....",".....","#####",".....",".....","....."}; return &g; }
	case '%': { static const Rows7 g = {"##..#","##.#.","...#.","..#..",".#...",".#.##","#..##"}; return &g; }
	default: return &blank;
	}
}
#define GLYPH_W 5
#define GLYPH_H 7
#define OSD_SCALE 2                              /* each dot becomes a 2x2 block: legible at the frame's native 960x544, and it scales up with the rest of the frame at RECOMP_SCALE>1 */
#define CHAR_W (GLYPH_W * OSD_SCALE + 2)         /* +2px gap between characters */
#define CHAR_H (GLYPH_H * OSD_SCALE + 3)         /* +3px between lines */
#define OSD_MARGIN 6
#define OSD_MAX_COLS 34
#define OSD_MAX_ROWS 9                           /* = OSD_LINES below: the buffers are sized for every line at once */
#define OSD_MAX_W (OSD_MARGIN * 2 + OSD_MAX_COLS * CHAR_W)
#define OSD_MAX_H (OSD_MARGIN * 2 + OSD_MAX_ROWS * CHAR_H)

static void draw_glyph(uint8_t *buf, int stride_px, char ch, int x, int y) {
	const Rows7 *rows = glyph_for(ch);
	for (int gy = 0; gy < GLYPH_H; gy++) for (int gx = 0; gx < GLYPH_W; gx++) {
		if ((*rows)[gy][gx] != '#') continue;
		for (int sy = 0; sy < OSD_SCALE; sy++) for (int sx = 0; sx < OSD_SCALE; sx++) {
			uint8_t *p = buf + 4 * ((y + gy * OSD_SCALE + sy) * stride_px + (x + gx * OSD_SCALE + sx));
			p[0] = p[1] = p[2] = p[3] = 255;   /* solid white text, full alpha */
		}
	}
}

/* double-buffered so metrics_osd_composite never has to copy the bitmap out to read it safely --
 * both live behind mx anyway (a rebuild and a composite never run concurrently), the second buffer
 * is just so a composite that's mid-read when a tick starts doesn't matter; in practice mx already
 * rules that out, this is belt and suspenders for a buffer that's cheap to keep */
static uint8_t *osd_buf[2]; static int osd_live, osd_w, osd_h;
static int osd_level_v = -1;   /* -1: RECOMP_OSD not read yet */
#define OSD_LINES 9
#define OSD_BASIC 4   /* drawn as text, level 1 is the first four lines: the frame rate, its 1% low, RAM, GPU */
#define OSD_TEXT 3    /* RECOMP_OSD=3: the lines whatever draws them */
static char line_full[OSD_LINES][40]; static int n_full;

int metrics_osd_level(void) {   /* F1 (the window's event thread) writes it, every present reads it: atomic */
	int v = __atomic_load_n(&osd_level_v, __ATOMIC_RELAXED);
	if (v < 0) {
		extern int settings_has(const char *key); extern int settings_int(const char *key, int def);   /* the environment over the game's settings.ini (overlay menu), as render_scale_init (gfx_gpu.c) does */
		const char *e = getenv("RECOMP_OSD");
		v = e ? atoi(e) : settings_has("osd") ? settings_int("osd", 0) : 0;   /* default 0 */
		if (v < 0 || v > OSD_TEXT || (!e && v > 2)) v = 0;   /* (the text level comes from the environment only) */
		__atomic_store_n(&osd_level_v, v, __ATOMIC_RELAXED);
	}
	return v;
}
void metrics_osd_cycle(void) { const int v = metrics_osd_level(); metrics_osd_set(v >= 2 ? 0 : v + 1); }

/* the text level's lines, for overlay.cpp to draw; none at the panel's levels. Returns how many, each NUL-terminated in 40 bytes */
int metrics_osd_lines(char (*out)[40], int max) {
	int n = 0; if (metrics_osd_level() != OSD_TEXT) return 0;
	pthread_mutex_lock(&mx);
	for (; n < n_full && n < max; n++) snprintf(out[n], 40, "%s", line_full[n]);
	pthread_mutex_unlock(&mx);
	return n;
}
/* rebuilds the overlay bitmap for `level` (0 clears it, 1 the first OSD_BASIC lines, 2 and 3 all of
 * line_full) into the off-screen buffer and publishes it; caller holds mx */
static void rebuild_osd(int level) {
	int nlines = level >= 2 ? n_full : (level == 1 ? (n_full < OSD_BASIC ? n_full : OSD_BASIC) : 0);
	if (!nlines) { osd_w = osd_h = 0; return; }
	int maxlen = 0;
	for (int i = 0; i < nlines; i++) { int l = (int)strlen(line_full[i]); if (l > maxlen) maxlen = l; }
	if (maxlen > OSD_MAX_COLS) maxlen = OSD_MAX_COLS;
	int w = OSD_MARGIN * 2 + maxlen * CHAR_W, h = OSD_MARGIN * 2 + nlines * CHAR_H;
	if (!osd_buf[0]) { osd_buf[0] = malloc((size_t)4 * OSD_MAX_W * OSD_MAX_H); osd_buf[1] = malloc((size_t)4 * OSD_MAX_W * OSD_MAX_H); }
	if (!osd_buf[0] || !osd_buf[1]) { osd_w = osd_h = 0; return; }
	uint8_t *b = osd_buf[1 - osd_live];
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint8_t *p = b + 4 * (y * w + x); p[0] = p[1] = p[2] = 0; p[3] = 170; }   /* translucent dark panel */
	for (int i = 0; i < nlines; i++) {
		const char *s = line_full[i];
		for (int c = 0; s[c] && c < OSD_MAX_COLS; c++) draw_glyph(b, w, s[c], OSD_MARGIN + c * CHAR_W, OSD_MARGIN + i * CHAR_H);
	}
	osd_w = w; osd_h = h; osd_live = 1 - osd_live;
}

static int osd_composited;   /* something draws the text into pixels: its bitmap is kept up to date from the next tick on */
void metrics_osd_composite(uint8_t *rgba, uint32_t stride_px, uint32_t w, uint32_t h) {
	pthread_mutex_lock(&mx); osd_composited = 1;
	int ow = osd_w, oh = osd_h; uint8_t *ov = ow && oh ? osd_buf[osd_live] : 0;
	if (ov) {
		const int ox = 8, oy = 8;
		for (int y = 0; y < oh && oy + y < (int)h; y++) {
			uint8_t *drow = rgba + 4 * ((oy + y) * stride_px + ox);
			const uint8_t *srow = ov + 4 * y * ow;
			for (int x = 0; x < ow && ox + x < (int)w; x++, drow += 4, srow += 4) {
				uint8_t a = srow[3]; if (!a) continue;
				if (a == 255) { drow[0] = srow[0]; drow[1] = srow[1]; drow[2] = srow[2]; continue; }
				drow[0] = (uint8_t)((srow[0] * a + drow[0] * (255 - a)) / 255);
				drow[1] = (uint8_t)((srow[1] * a + drow[1] * (255 - a)) / 255);
				drow[2] = (uint8_t)((srow[2] * a + drow[2] * (255 - a)) / 255);
			}
		}
	}
	pthread_mutex_unlock(&mx);
}

/* RECOMP_OSD_DUMP=path.ppm: writes the overlay bitmap once (forcing a full-level rebuild if the
 * overlay itself is off or basic, so the dump always shows the whole font), composited onto a
 * mid-grey backdrop so translucency is visible, for `magick` + a look rather than guessing at
 * legibility. Caller holds mx. */
static void maybe_dump_osd(void) {
	static int done = -1;
	if (done < 0) { const char *e = getenv("RECOMP_OSD_DUMP"); done = e ? 0 : 1; }
	if (done) return;
	done = 1;
	const char *path = getenv("RECOMP_OSD_DUMP");
	int level = metrics_osd_level();
	if (level < 2) rebuild_osd(2);
	int w = osd_w, h = osd_h;
	if (w && h) {
		uint8_t *canvas = malloc((size_t)3 * w * h);
		if (canvas) {
			memset(canvas, 128, (size_t)3 * w * h);   /* mid-grey backdrop */
			const uint8_t *ov = osd_buf[osd_live];
			for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
				const uint8_t *s = ov + 4 * (y * w + x); uint8_t a = s[3]; uint8_t *d = canvas + 3 * (y * w + x);
				if (!a) continue;
				if (a == 255) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; continue; }
				d[0] = (uint8_t)((s[0] * a + d[0] * (255 - a)) / 255); d[1] = (uint8_t)((s[1] * a + d[1] * (255 - a)) / 255); d[2] = (uint8_t)((s[2] * a + d[2] * (255 - a)) / 255);
			}
			FILE *f = fopen(path, "wb");
			if (f) { fprintf(f, "P6\n%d %d\n255\n", w, h); fwrite(canvas, 1, (size_t)3 * w * h, f); fclose(f); fprintf(stderr, "    osd: wrote the %dx%d overlay bitmap to %s\n", w, h, path); }
			else fprintf(stderr, "RECOMP_OSD_DUMP: cannot write %s\n", path);
			free(canvas);
		}
	}
	if (level < 2) rebuild_osd(level);   /* restore what's actually meant to be on screen */
}

/* ---- the PC's numbers (platform.h), read about once a second on a thread of their own, because some of them take tens of ms:
 * SMP_GAME this process's memory, GPU load and threads, for the text and the stderr line; SMP_PC the whole machine's, for the full
 * panel. The thread lives while something shows them and ends when nothing does. -1: not known. (Everything here under mx.) */
enum { SMP_GAME = 1, SMP_PC = 2 };
static int smp_want, smp_alive;
static double sys_ram_mb = -1, sys_ram_total = -1, sys_gpu_pct = -1, sys_vram_mb = -1, sys_vram_total = -1; static int sys_threads;
static PlatLoad pc_load; static int pc_known; static uint64_t pc_at;   /* pc_known: how many times pc_load was read since the panel came up (the first has no loads yet); pc_at: when last */
static void *sys_sampler(void *arg) {
	(void)arg; int threads = 0; unsigned turn = 0;
	extern const char *gfx_gpu_name(void);   /* gfx_gpu.c */
	pthread_mutex_lock(&mx);
	while (smp_want) {
		const int want = smp_want, first = !pc_known; pthread_mutex_unlock(&mx);
		double ram = -1, ram_t = -1, gpu = -1, vram = -1, vram_t = -1; PlatLoad pc;
		if (want & SMP_GAME) {
			if (!plat_mem_stats(&ram, &ram_t)) ram = ram_t = -1;
			if (!plat_gpu_stats(&gpu, &vram, &vram_t)) gpu = vram = vram_t = -1;
			if (!(turn++ % 30)) threads = plat_thread_count();   /* (Windows lists every program to answer: about 10 ms) */
		}
		if (want & SMP_PC) plat_machine_load(gfx_gpu_name(), &pc);
		pthread_mutex_lock(&mx);
		if (want & SMP_GAME) { sys_ram_mb = ram; sys_ram_total = ram_t; sys_gpu_pct = gpu; sys_vram_mb = vram; sys_vram_total = vram_t; sys_threads = threads; }
		if (want & SMP_PC) { pc_load = pc; pc_known++; pc_at = now_us(); }
		pthread_mutex_unlock(&mx);
		plat_sleep_ns((want & SMP_PC) && first ? 250000000ull : 1000000000ull);   /* (loads are measured from one read to the next: the panel's first ones soon) */
		pthread_mutex_lock(&mx);
	}
	smp_alive = 0;
	pthread_mutex_unlock(&mx);
	return 0;
}
static void sampler_follow(int want) {   /* caller holds mx */
	if ((want & SMP_PC) && !(smp_want & SMP_PC) && now_us() - pc_at > 3000000u) pc_known = 0;   /* the panel just came up: not the numbers of the last time */
	smp_want = want;
	if (want && !smp_alive) { pthread_t th; if (!pthread_create(&th, 0, sys_sampler, 0)) { pthread_detach(th); smp_alive = 1; } }
}
static void fmt_pct(char *out, size_t n, double part, double whole) {   /* " 12.3%" of the whole, or "" when unknown */
	if (part >= 0 && whole > 0) snprintf(out, n, " %.0f%%", 100.0 * part / whole); else out[0] = 0;
}

/* ---- the GPU's time per frame (gfx_gpu.c's marks), over about a second; measured while the full panel is up. Caller holds mx */
static double gpu_ms = -1; static int gpu_watched;
static void gpu_time_follow(uint64_t now, int on) {
	extern void gfx_gpu_busy_watch(int on); extern void gfx_gpu_busy_total(uint64_t *us, uint32_t *frames);
	static uint64_t at, us0; static uint32_t fr0;
	if (on != gpu_watched) { gpu_watched = on; gfx_gpu_busy_watch(on); gpu_ms = -1; gfx_gpu_busy_total(&us0, &fr0); at = now; return; }
	if (!on || now - at < 900000ull) return;
	uint64_t us; uint32_t fr; gfx_gpu_busy_total(&us, &fr);
	gpu_ms = fr != fr0 ? (double)(us - us0) / 1000.0 / (double)(fr - fr0) : -1;
	at = now; us0 = us; fr0 = fr;
}

static uint32_t picture_wh;   /* the game's picture as the window gets it, w << 16 | h; the top bit: drawn at the render scale */
void metrics_set_picture(uint32_t w, uint32_t h, int scaled) { __atomic_store_n(&picture_wh, (scaled ? 1u << 31 : 0) | (w & 0x7fff) << 16 | (h & 0xffff), __ATOMIC_RELAXED); }

/* ---- the F1 panel's frame numbers, as of the last tick */
static double pn_fps, pn_ms, pn_low = -1; static uint64_t gap_us;
void metrics_osd_set(int level) {   /* (at once, not at the next tick: F1 answers) */
	if (level < 0) level = 0; if (level > 2) level = 2;
	(void)metrics_osd_level();
	pthread_mutex_lock(&mx);
	__atomic_store_n(&osd_level_v, level, __ATOMIC_RELAXED);
	if (metrics_on()) { sampler_follow((smp_want & ~SMP_PC) | (level == 2 ? SMP_PC : 0)); gpu_time_follow(now_us(), level == 2); }
	pthread_mutex_unlock(&mx);
}
int metrics_panel(MetricsPanel *p) {
	const int level = metrics_osd_level(); if (level != 1 && level != 2) return 0;
	const uint32_t wh = __atomic_load_n(&picture_wh, __ATOMIC_RELAXED);
	pthread_mutex_lock(&mx);
	p->fps = pn_fps; p->frame_ms = pn_ms; p->low_fps = pn_low;
	p->pc_known = pc_known > 1; p->pc = pc_load; p->gpu_ms = gpu_ms;
	pthread_mutex_unlock(&mx);
	p->render_scale = wh >> 31 ? __atomic_load_n(&render_scale, __ATOMIC_RELAXED) : 0; p->picture_w = (int)(wh >> 16 & 0x7fff); p->picture_h = (int)(wh & 0xffff);
	return level;
}

/* ---- the shared ~2 Hz recompute (title + overlay content) and ~1 Hz stderr report; either driver
 * (a game frame or a window-loop iteration) can trigger it, whichever crosses the gate first --
 * see this file's header comment for why there are two drivers */
#define TICK_US 500000ull
#define REPORT_US 1000000ull
static uint64_t last_tick_us, last_report_us;
static char line_title[160];
static uint64_t last_title_emit_us;

static void maybe_tick(uint64_t now) {
	pthread_mutex_lock(&mx);
	if (last_tick_us && now - last_tick_us < TICK_US) { pthread_mutex_unlock(&mx); return; }
	last_tick_us = now;

	static int metrics_env = -1, title_env, dump_env;
	if (metrics_env < 0) {
		const char *e = getenv("RECOMP_METRICS"), *t = getenv("RECOMP_TITLE_METRICS");
		metrics_env = e && *e && *e != '0'; title_env = t && *t && *t != '0'; dump_env = getenv("RECOMP_OSD_DUMP") != 0;
	}
	const int level = metrics_osd_level(), text = level == OSD_TEXT || (level && osd_composited) || dump_env;
	sampler_follow((text || metrics_env ? SMP_GAME : 0) | (level == 2 && !osd_composited ? SMP_PC : 0));
	gpu_time_follow(now, level == 2 && !osd_composited);

	double fps, avg_ms, max_ms; game_frame_stats(now, &fps, &avg_ms, &max_ms);
	double low = low_fps(now); if (low > fps) low = fps;
	const double low1_ms = low > 0 ? 1000.0 / low : max_ms;
	if (fps > 0 || now - gap_us > FRAME_WINDOW_US) { pn_fps = fps; pn_ms = avg_ms; pn_low = low; }   /* (just after a pause: the numbers from before it, not a 0) */
	if (!text && !metrics_env && !title_env) { if (osd_composited) rebuild_osd(0); pthread_mutex_unlock(&mx); return; }

	double wfps = window_fps_stats(now);
	double speed = guest_speed(now);
	double cpu = cpu_percent();
	int threads = sys_threads;
	int gpu = __atomic_load_n(&backend_gpu, __ATOMIC_RELAXED);
	int rs = __atomic_load_n(&render_scale, __ATOMIC_RELAXED);
	char backend[16]; if (gpu && rs > 1) snprintf(backend, sizeof backend, "gpu %dx", rs); else snprintf(backend, sizeof backend, "%s", gpu ? "gpu" : "soft");
	uint32_t scenes = lf_scenes, draws = lf_draws, gd = lf_gpu_draws, fd = lf_fallback;
	double render_ms = lf_render_us / 1000.0, present_ms = last_present_us / 1000.0;
	uint32_t am = audio_ms, ap = audio_ports, au = audio_underruns;

	snprintf(line_title, sizeof line_title,
	        "vitarecomp - %.1f fps  frame %.1f/%.1f/%.1f ms  speed %.2fx  %s %u scn %u dr%s  cpu %.0f%%  win %.1f fps",
	        fps, avg_ms, max_ms, low1_ms, speed, backend, scenes, draws, (gpu && fd) ? " (sw fallback)" : "", cpu, wfps);

	double ram = sys_ram_mb, ram_t = sys_ram_total, gpct = sys_gpu_pct, vram = sys_vram_mb, vram_t = sys_vram_total;
	char ram_pct[12], vram_pct[12]; fmt_pct(ram_pct, sizeof ram_pct, ram, ram_t); fmt_pct(vram_pct, sizeof vram_pct, vram, vram_t);

	/* the overlay's own lines, in its font's upper-case + digits + ". : / - %" charset only */
	snprintf(line_full[0], sizeof line_full[0], "FPS %.1f FRAME %.1f MAX %.1f MS", fps, avg_ms, max_ms);
	if (low > 0) snprintf(line_full[1], sizeof line_full[1], "1%% LOW %.1f FPS IN 10 S", low); else snprintf(line_full[1], sizeof line_full[1], "1%% LOW -");
	if (ram >= 0) snprintf(line_full[2], sizeof line_full[2], "RAM %.0f MB%s OF %.1f GB", ram, ram_pct, ram_t / 1024.0);
	else snprintf(line_full[2], sizeof line_full[2], "RAM -");
	if (gpct >= 0 || vram >= 0) {
		char g[16] = "-", v[32] = "-";
		if (gpct >= 0) snprintf(g, sizeof g, "%.0f%%", gpct);
		if (vram >= 0) snprintf(v, sizeof v, "%.0f MB%s", vram, vram_pct);
		snprintf(line_full[3], sizeof line_full[3], "GPU %s VRAM %s", g, v);
	} else snprintf(line_full[3], sizeof line_full[3], "GPU -");
	snprintf(line_full[4], sizeof line_full[4], "SPEED %.2fX WINDOW %.1f FPS", speed, wfps);
	{ char b[16]; if (gpu) snprintf(b, sizeof b, "%dX", rs); else snprintf(b, sizeof b, "SOFTWARE");
	  snprintf(line_full[5], sizeof line_full[5], "%s %u SCENES %u DRAWS %u SW", b, scenes, draws, fd); }
	snprintf(line_full[6], sizeof line_full[6], "RENDER %.1fMS PRESENT %.1fMS", render_ms, present_ms);
	snprintf(line_full[7], sizeof line_full[7], "CPU %.0f%% OF A CORE %d THREADS", cpu, threads);
	snprintf(line_full[8], sizeof line_full[8], "AUDIO %uMS Q %u UNDERRUN", am, au);
	n_full = OSD_LINES;

	if (osd_composited) rebuild_osd(level);
	maybe_dump_osd();

	if (metrics_env && (!last_report_us || now - last_report_us >= REPORT_US)) {
		last_report_us = now;
		fprintf(stderr, "    metrics: %.1f fps (frame %.1f/%.1f/%.1f ms avg/max/1%%low)  speed %.2fx  window %.1f fps  %s: %u scenes %u draws (%u gpu %u sw)  render %.1f ms present %.1f ms  cpu %.0f%% (%d threads)  audio %u ms queued (%u ports), %u underruns  ram %.0f/%.0f MB  gpu %.0f%%  vram %.0f/%.0f MB\n",
		        fps, avg_ms, max_ms, low1_ms, speed, wfps, backend, scenes, draws, gd, fd, render_ms, present_ms, cpu, threads, am, ap, au, ram, ram_t, gpct, vram, vram_t);
	}
	pthread_mutex_unlock(&mx);
}

int metrics_frame_times(float *ms, int max) {   /* the newest game frame times, oldest first (the menu's graph); how many */
	pthread_mutex_lock(&mx); int n = gring_n < max ? gring_n : max;
	for (int i = 0; i < n; i++) ms[i] = gring[(gring_head - n + i + RING_CAP) % RING_CAP].dur_us / 1000.0f;
	pthread_mutex_unlock(&mx); return n;
}
unsigned metrics_frame_draws(void) { pthread_mutex_lock(&mx); unsigned d = lf_draws; pthread_mutex_unlock(&mx); return d; }
void metrics_game_frame(void) {
	if (!metrics_on()) return;
	uint64_t now = now_us();
	uint64_t render_us = __atomic_exchange_n(&acc_render_us, 0, __ATOMIC_RELAXED);
	uint32_t scenes = __atomic_exchange_n(&acc_scenes, 0, __ATOMIC_RELAXED);
	uint32_t draws = __atomic_exchange_n(&acc_draws, 0, __ATOMIC_RELAXED);
	uint32_t cum_gpu = 0, cum_fb = 0;
	extern void gfx_gpu_get_counts(uint32_t *gpu_draws, uint32_t *fallback_draws);
	gfx_gpu_get_counts(&cum_gpu, &cum_fb);

	pthread_mutex_lock(&mx);
	lf_render_us = render_us; lf_scenes = scenes; lf_draws = draws;
	lf_gpu_draws = cum_gpu >= cum_gpu_seen ? cum_gpu - cum_gpu_seen : cum_gpu;       /* RECOMP_GPU_STATS resets these to 0 once a second when it's on; a drop means that happened */
	lf_fallback  = cum_fb  >= cum_fb_seen  ? cum_fb  - cum_fb_seen  : cum_fb;
	cum_gpu_seen = cum_gpu; cum_fb_seen = cum_fb;
	if (last_game_t) gring_push(now, now - last_game_t > 0xffffffffull ? 0xffffffffu : (uint32_t)(now - last_game_t));
	last_game_t = now;
	pthread_mutex_unlock(&mx);

	maybe_tick(now);
}

void metrics_frame_gap(void) { pthread_mutex_lock(&mx); last_game_t = 0; gap_us = now_us(); pthread_mutex_unlock(&mx); }

void metrics_window_frame(uint64_t blit_us) {
	if (!metrics_on()) return;
	uint64_t now = now_us();
	pthread_mutex_lock(&mx);
	wring_push(now);
	last_present_us = blit_us;
	pthread_mutex_unlock(&mx);
	maybe_tick(now);
}

int metrics_title(char *buf, int bufsz) {
	/* the window keeps the game's name as its title; RECOMP_TITLE_METRICS=1 puts the stats line there instead (F1 shows
	 * the same numbers in the window) */
	static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_TITLE_METRICS"); on = e && *e && *e != '0'; }
	if (!on) return 0;
	uint64_t now = now_us();
	pthread_mutex_lock(&mx);
	int due = !last_title_emit_us || now - last_title_emit_us >= 500000ull;
	if (due) { last_title_emit_us = now; snprintf(buf, (size_t)bufsz, "%s", line_title); }
	pthread_mutex_unlock(&mx);
	return due;
}
