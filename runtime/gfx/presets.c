/* Graphics presets and the first-start auto-pick: presets.h has the why. The table was measured on an RTX 5060 Ti in Phantasy
 * Star Nova's base and field routes at 60 fps (GPU busy ms a frame, field: Low 2.2, Medium 2.7, High 5.4, Very high 10.5):
 * render scale is nearly all of the cost, the other settings together about 1 ms at 6x. */
#include "presets.h"
#include "settings.h"
#include "overlay.h"
#include <SDL3/SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int gfx_gpu_render_scale_max(void);
int gfx_gpu_render_scale(void);
int gfx_gpu_render_scale_wanted(void);
void gfx_gpu_render_scale_request(int n);
int gfx_gpu_ssao_supported(void);
int gfx_gpu_target_scale_supported(void);
void *window_gpu_device(void);   /* window.c */
void gfx_gpu_busy_measure(int on);
int gfx_gpu_busy_read(double *ms);

typedef struct { const char *name, *note, *key; int scale, aa; double sharpen; int aniso, shadow, ssao, full_res; } Preset;
static const Preset P[GFX_PRESET_N] = {
	{"Low", "PS Vita, 960 \xc3\x97 544", "low", 1, 0, 0.0, 1, 0, 0, 0},
	{"Medium", "2\xc3\x97, laptops", "medium", 2, 1, 0.35, 4, 1, 0, 1},
	{"High", "4\xc3\x97, most PCs", "high", 4, 1, 0.5, 16, 1, 1, 1},
	{"Very high", "6\xc3\x97, fast GPUs", "veryhigh", 6, 1, 0.5, 16, 2, 1, 1},
};
/* the consumers' own defaults (post.c, gfx_gpu.c, ssao.c), for a key not in either settings file */
#define DEF_AA 1
#define DEF_SHARPEN 0.35
#define DEF_ANISO 16
#define DEF_SHADOW 1
#define DEF_SSAO 1
#define DEF_FULL_RES 1

int gfx_preset_scale(int p) {
	if (p < 0 || p >= GFX_PRESET_N) return 1;
	int mx = gfx_gpu_render_scale_max();
	return P[p].scale < mx ? P[p].scale : mx;
}
int gfx_preset_current(void) {
	const int rs = gfx_gpu_render_scale_wanted(), aa = settings_int("post_aa", DEF_AA) != 0, an = settings_int("anisotropy", DEF_ANISO),
		sf = settings_int("shadow_filter", DEF_SHADOW), ao = settings_int("ssao", DEF_SSAO) != 0, fr = settings_int("full_res_world", DEF_FULL_RES) != 0;
	const double sh = settings_float("sharpen", DEF_SHARPEN);
	for (int p = 0; p < GFX_PRESET_N; p++) {
		const Preset *q = &P[p];
		if (rs != gfx_preset_scale(p) || aa != q->aa || an != q->aniso || sf != q->shadow || fabs(sh - q->sharpen) > 0.01) continue;
		if (gfx_gpu_ssao_supported() && ao != q->ssao) continue;
		if (gfx_gpu_target_scale_supported() && fr != q->full_res) continue;
		return p;
	}
	return GFX_PRESET_CUSTOM;
}
/* the preset's settings; request: ask for the scale too (not at the first present, where render_scale is about to be read) */
static void write_preset(int p, int request) {
	const Preset *q = &P[p];
	settings_set_int("post_aa", q->aa);
	settings_set_float("sharpen", q->sharpen);
	settings_set_int("anisotropy", q->aniso);
	settings_set_int("shadow_filter", q->shadow);
	if (gfx_gpu_ssao_supported()) settings_set_int("ssao", q->ssao);
	if (gfx_gpu_target_scale_supported()) settings_set_int("full_res_world", q->full_res);
	settings_set_int("render_scale", gfx_preset_scale(p));
	settings_set_str("graphics_preset", q->key);
	settings_save();
	if (request) gfx_gpu_render_scale_request(gfx_preset_scale(p));   /* (applies at the next scene) */
}

/* ---- the auto-pick */
enum { AP_OFF, AP_WAIT, AP_MEASURE };
#define AP_DRAWS 60         /* a frame with this many draws is a 3D scene (Nova: the base 110-150, the title and loads about 20) */
#define AP_SETTLE 300       /* frames of 3D first (5 s at 60): shaders and streaming settle */
#define AP_FRAMES 300       /* then frames measured (5 s) */
static int ap_state, ap_good, ap_scale, ap_preset, ap_again;
static void ap_done(void) { ap_state = AP_OFF; gfx_gpu_busy_measure(0); settings_set_str("graphics_autopick", "done"); settings_save(); }

void gfx_preset_apply(int p) {   /* (the menu: the player's own pick ends a pending auto-pick) */
	if (p < 0 || p >= GFX_PRESET_N) return;
	if (ap_state != AP_OFF || settings_has("graphics_autopick")) { ap_state = AP_OFF; gfx_gpu_busy_measure(0); settings_set_str("graphics_autopick", "done"); }
	write_preset(p, 1);
}

static int integrated_name(const char *name) {   /* GPUs that share the system's memory and power: start at Medium */
	char s[256]; size_t n = 0; for (; name[n] && n < sizeof s - 1; n++) s[n] = (char)tolower((unsigned char)name[n]); s[n] = 0;
	static const char *const igpu[] = {"radeon(tm) graphics", "radeon graphics", "vega", "610m", "660m", "680m", "740m", "760m", "780m", "880m", "890m",
		"apple", "llvmpipe", "swiftshader", "microsoft basic", "adreno", "mali", 0};
	for (int i = 0; igpu[i]; i++) if (strstr(s, igpu[i])) return 1;
	if (strstr(s, "intel")) return !(strstr(s, "arc(tm) a") || strstr(s, "arc a") || strstr(s, "arc(tm) b") || strstr(s, "arc b"));   /* (Arc A/B cards are discrete; "Arc Graphics" is a laptop's) */
	return 0;
}
static int auto_env(void) { const char *e = getenv("RECOMP_PRESET_AUTO"); return e && *e ? *e != '0' : -1; }   /* 1 forced, 0 off, -1 the settings decide */

void gfx_preset_autopick_start(void) {
	const int env = auto_env();
	if (env == 0 || getenv("RECOMP_HEADLESS") || getenv("RECOMP_RENDER_SCALE")) return;
	char st[16]; settings_str("graphics_autopick", "", st, sizeof st);
	const int pending = !strcmp(st, "pending");
	if (env < 0 && !pending && (st[0] || settings_has("render_scale") || settings_has("graphics_preset"))) return;   /* (a player who has settings: theirs stand) */
	SDL_GPUDevice *d = (SDL_GPUDevice *)window_gpu_device();
	const char *name = d ? SDL_GetStringProperty(SDL_GetGPUDeviceProperties(d), SDL_PROP_GPU_DEVICE_NAME_STRING, "") : "";
	if (!pending) {
		ap_preset = integrated_name(name ? name : "") ? GFX_PRESET_MEDIUM : GFX_PRESET_HIGH;
		write_preset(ap_preset, 0);
		settings_set_str("graphics_autopick", "pending"); settings_save();
	} else ap_preset = gfx_preset_current();
	ap_scale = settings_int("render_scale", 1); ap_good = 0; ap_again = 0; ap_state = AP_WAIT;
	fprintf(stderr, "presets: auto-pick: %s %s (%s), %dx; measures once a 3D scene has run %d frames\n", pending ? "still pending at" : "first guess",
	        gfx_preset_name(ap_preset), name && *name ? name : "unknown GPU", ap_scale, AP_SETTLE);
}
void gfx_preset_autopick_again(void) {
	ap_preset = gfx_preset_current(); ap_scale = gfx_gpu_render_scale_wanted(); ap_good = 0; ap_again = 1; ap_state = AP_WAIT;
	gfx_gpu_busy_measure(0);
	fprintf(stderr, "presets: auto-pick: measuring again at %dx\n", ap_scale);
}
int gfx_preset_autopick_busy(void) { return ap_state != AP_OFF; }
double gfx_preset_gpu_ms(int k) {
	if (!settings_has("graphics_gpu_ms") || !settings_has("graphics_gpu_scale")) return -1;
	const double b = settings_float("graphics_gpu_ms", 0), k0 = settings_int("graphics_gpu_scale", 1);
	return b > 0 && k0 >= 1 ? b * (2.0 + 0.23 * k * k) / (2.0 + 0.23 * k0 * k0) : -1;
}

static void ap_pick(double busy) {
	const char *slow = getenv("RECOMP_PRESET_AUTO_SLOW"); if (slow && atof(slow) > 0) busy *= atof(slow);
	const int fr = settings_int("frame_rate", 30) >= 60 ? 60 : 30;
	const double budget = 1000.0 / fr, limit = 0.6 * budget, k0 = ap_scale;
	/* the desktop's pixel height decides how much resolution can show: twice it at most */
	int cap = 6; { SDL_DisplayID dp = SDL_GetPrimaryDisplay(); const SDL_DisplayMode *m = dp ? SDL_GetDesktopDisplayMode(dp) : 0;
		if (m && m->h > 0) { const double h = m->h * (m->pixel_density > 0 ? m->pixel_density : 1.0); cap = 2 * (int)ceil(h / 544.0); if (cap < 1) cap = 1; } }
	int pick = GFX_PRESET_LOW; double cost[GFX_PRESET_N];
	for (int p = 0; p < GFX_PRESET_N; p++) {
		const double k = gfx_preset_scale(p);
		cost[p] = busy * (2.0 + 0.23 * k * k) / (2.0 + 0.23 * k0 * k0);
		if (cost[p] <= limit && gfx_preset_scale(p) <= cap) pick = p;
	}
	fprintf(stderr, "presets: auto-pick: GPU busy %.2f ms a frame at %dx over %d frames; projected Low %.1f, Medium %.1f, High %.1f, Very high %.1f ms (limit %.1f, scale cap %dx) -> %s\n",
	        busy, ap_scale, AP_FRAMES, cost[0], cost[1], cost[2], cost[3], limit, cap, gfx_preset_name(pick));
	settings_set_float("graphics_gpu_ms", busy); settings_set_int("graphics_gpu_scale", ap_scale);   /* (the menu's GPU line) */
	const int before = gfx_preset_current();
	if (pick != before) write_preset(pick, 1);
	ap_done();
	char title[64], body[224];
	snprintf(title, sizeof title, "Graphics: %s", gfx_preset_name(pick));
	if (cost[GFX_PRESET_LOW] > 0.85 * budget && fr == 60)
		snprintf(body, sizeof body, "This PC's GPU is busy %.0f ms of every 16.7 ms frame even at Low. A Frame rate of 30 (F10 > Game) gives it twice the time.", cost[GFX_PRESET_LOW]);
	else snprintf(body, sizeof body, "Picked for this PC from its first minutes of play (GPU about %.1f ms a frame). Change it in F10 > Display.", cost[pick]);
	overlay_toast_titled(title, body, 9.0);
}
void gfx_preset_frame(int draws) {
	if (ap_state == AP_OFF) return;
	if (!ap_again && gfx_preset_current() != ap_preset) {   /* the player changed something while it waited: theirs stands */
		fprintf(stderr, "presets: auto-pick: the settings changed by hand, nothing picked\n"); ap_done(); return;
	}
	if (gfx_gpu_render_scale() != ap_scale) { ap_good = 0; if (ap_state == AP_MEASURE) { ap_state = AP_WAIT; gfx_gpu_busy_measure(0); } return; }   /* (not yet at its scale) */
	if (draws < AP_DRAWS) { ap_good = 0; if (ap_state == AP_MEASURE) { ap_state = AP_WAIT; gfx_gpu_busy_measure(0); } return; }   /* a load, a menu: start over */
	if (ap_state == AP_WAIT) { if (++ap_good >= AP_SETTLE) { ap_state = AP_MEASURE; gfx_gpu_busy_measure(1); } return; }
	double ms; if (gfx_gpu_busy_read(&ms) >= AP_FRAMES) ap_pick(ms);
}

const char *gfx_preset_name(int p) { return p >= 0 && p < GFX_PRESET_N ? P[p].name : "Custom"; }
const char *gfx_preset_note(int p) { return p >= 0 && p < GFX_PRESET_N ? P[p].note : "your own mix"; }
