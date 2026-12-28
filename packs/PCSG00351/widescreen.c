/*
 * Phantasy Star Nova (PCSG00351): a wider view on a wider screen (the F10 Display page's Widescreen row, settings
 * "aspect_ratio"; hooks.c aspect_widen). Hor+: the same vertical view, more at the sides.
 *
 * A camera (0xee0 bytes) keeps its own copy of the screen's shape, filled when it is set up from its target: +0xe20 the
 * width / height it fills, +0xe24 and +0xe28 its target's size, +0xe2c the main screen's shape. fn_81a4b116 turns it into
 * matrices whenever it is marked changed (+0xe03 bit 1):
 *   focal = cot(horizontal fov / 2) from its lens (+0xd8c);  P[0][0] = focal;  P[1][1] = focal * the shape
 * so a wider shape alone would cut the view from top to bottom. Here the shape is made k times wider as the function
 * starts, and focal k times smaller where it is worked out: P[1][1] stays, P[0][0] shows k times more. Everything that
 * reads the camera's results follows -- the culling volumes and the screen rays (from +0xd74 and the shape), the light and
 * depth passes, a mirror camera, which copies the shape from the main one. Three places work from the lens itself:
 *   0x81a84f08  a culling volume's width from its own focal: the same division
 *   0x81a94df4  the shadow splits' vertical half-angle, taken as fov / 2 / shape: the native shape there
 *   fn_81a66310 the level of detail: left as it is, an object covers as many pixels as before
 * Only a camera of the main screen (+0xdfe 0, a 960 x 544 target) is widened, so shadow maps and square targets stay. The
 * game gives those 16:9 (not 960 / 544), kept here: a wide picture has the very proportions of the 16:9 one. While flat
 * frames are shown at 16:9 (gfx_gpu.c flat_on) the factor is 1, and the game's own shape is put back.
 *
 * 4:3 (hooks.c aspect_heighten) is the other way round: the same view from side to side, more above and below. The shape
 * alone does it: k below 1 makes P[1][1] smaller and leaves P[0][0], and the culling volumes' and the shadow splits' own
 * heights come from the shape, so none of the three places divides then.
 *
 * (The screen object's width / height at +8, the global at 0x8249c230, which this file used to write, is not what the
 * cameras read: until 2026-12-14 a wide screen showed the 16:9 view stretched.)
 *
 * Field of view (F10 Game, settings "fov", RECOMP_FOV; 0.75..1.5, 1 the game's own): in play, the same places make the view
 * m times wider and taller: focal / m in the matrices (screen rays, lock-on marks and name tags follow them) and in the
 * culling volumes, and the shadow splits' half-angle worked out again. The lens itself stays the game's, so its zooms work on
 * top of it. Only while you play (pcplay.c psn_play_camera): story scenes are framed for the game's own view.
 */
#include "hooks.h"

#define PSN_NATIVE_ASPECT (960.0f / 544.0f)   /* the screen's shape, and the picture's that k is measured from */
#define PSN_CAM_ASPECT (16.0f / 9.0f)         /* the shape the game gives its main cameras */
enum { CAM_ASPECT = 0xe20, CAM_W = 0xe24, CAM_H = 0xe28, CAM_SCREEN_ASPECT = 0xe2c, CAM_SCREEN = 0xdfe, CAM_FLAGS = 0xe03 };

int gfx_gpu_frame_flat(void);
static float cam_k = 1.0f;   /* this frame's factor, taken once a frame so a camera and its readers agree */
static float cam_tall = 1.0f;   /* the last factor below 1 (4:3): cameras may still have the shape it gave them */
__attribute__((constructor)) static void psn_aspect_init(void) { aspect_heighten_supported(); }
/* a camera whose shape was made wide here, or copied from one (a mirror's): the very value written, as the shadow cameras'
 * shapes change every frame and can come near it */
static int cam_wide(uint32_t cam) {
	if (cam_k <= 1.0f || !cam) return 0;
	const float a = rdf(cam + CAM_ASPECT);
	return a == PSN_CAM_ASPECT * cam_k || a == PSN_NATIVE_ASPECT * cam_k;
}
static int same_f(float a, float b) { return fabsf(a - b) < 1e-4f; }

int psn_play_camera(void);   /* pcplay.c */
static float fov_m = 1.0f;   /* this frame's factor, as cam_k */
/* the cameras whose matrices have a factor in them now: psn_cam_update marks one changed when its factor is another */
static struct { uint32_t cam; float m; } fov_cams[16]; static int fov_used;
static float fov_of(uint32_t cam) {
	if (fov_used && cam) for (int i = 0; i < 16; i++) if (fov_cams[i].cam == cam) return fov_cams[i].m;
	return 1.0f;
}
static void fov_update(uint32_t cam, int main_cam) {
	const float m = main_cam ? fov_m : 1.0f;
	if (m != 1.0f) fov_used = 1; else if (!fov_used) return;   /* the game's own view: nothing is written */
	static int next; int i = 0;
	while (i < 16 && fov_cams[i].cam != cam) i++;
	if (i == 16) {
		if (m == 1.0f) return;
		for (i = 0; i < 16 && fov_cams[i].cam && fov_cams[i].m != 1.0f; i++) {}
		if (i == 16) { i = next; next = (next + 1) % 16; }
		fov_cams[i].m = 1.0f; fov_cams[i].cam = cam;
	}
	if (fov_cams[i].m == m) return;
	fov_cams[i].m = m;
	WR8(cam + CAM_FLAGS, RD8(cam + CAM_FLAGS) | 2);
}
static float fov_setting(void) {
	const char *e = getenv("RECOMP_FOV"); const float m = e && *e ? (float)atof(e) : (float)settings_float("fov", 1.0);
	return !(m > 0) || fabsf(m - 1.0f) < 0.005f ? 1.0f : m < 0.75f ? 0.75f : m > 1.5f ? 1.5f : m;
}
void psn_aspect_frame(void) {
	cam_k = gfx_gpu_frame_flat() ? 1.0f : (float)(aspect_widen() / aspect_heighten()); if (cam_k < 1.0f) cam_tall = cam_k;
	fov_m = psn_play_camera() ? fov_setting() : 1.0f;
}

/* fn_81a4b116(camera), before it looks whether anything changed: the main screen's cameras get this frame's shape */
void recomp_hook_psn_cam_update(Cpu *c) {
	const uint32_t cam = c->r[0];
	const int main_cam = cam && RD8(cam + CAM_SCREEN) == 0 && rdf(cam + CAM_W) == 960.0f && rdf(cam + CAM_H) == 544.0f;
	if (cam) fov_update(cam, main_cam);
	static int widened;   /* before the first wide frame nothing is written: a 16:9 screen runs the game untouched */
	if (cam_k != 1.0f) widened = 1; else if (!widened) return;
	if (!main_cam) return;
	const float have = rdf(cam + CAM_ASPECT), screen = PSN_NATIVE_ASPECT * cam_k; float want;
	if (have == PSN_CAM_ASPECT * cam_k || have == screen) want = have;
	else if (same_f(have, PSN_NATIVE_ASPECT) || (cam_tall < 1.0f && have == PSN_NATIVE_ASPECT * cam_tall)) want = screen;
	else if (same_f(have, PSN_CAM_ASPECT) || have > PSN_CAM_ASPECT || (cam_tall < 1.0f && have == PSN_CAM_ASPECT * cam_tall)) want = PSN_CAM_ASPECT * cam_k;   /* (wider: written here for an earlier factor) */
	else return;
	if (have == want && rdf(cam + CAM_SCREEN_ASPECT) == screen) return;
	wrf(cam + CAM_ASPECT, want);
	wrf(cam + CAM_SCREEN_ASPECT, screen);
	WR8(cam + CAM_FLAGS, RD8(cam + CAM_FLAGS) | 2);
}
/* 0x81a4b664: focal in s1, the camera in r0 */
void recomp_ihook_psn_cam_focal(Cpu *c, int reg) { (void)reg; if (cam_wide(c->r[0])) c->vfp.f[1] /= cam_k; c->vfp.f[1] /= fov_of(c->r[0]); }
/* 0x81a84f08: focal in s0, the camera in lr */
void recomp_ihook_psn_cam_volume(Cpu *c, int reg) { (void)reg; if (cam_wide(c->r[14])) c->vfp.f[0] /= cam_k; c->vfp.f[0] /= fov_of(c->r[14]); }
/* 0x81a94df4: the camera's shape in s1, the camera in r4. The game takes the vertical half-angle as fov / 2 / shape (the
 * lens's +8): with a factor, the shape that gives atan(tan(that) * m) */
void recomp_ihook_psn_cam_shadow(Cpu *c, int reg) {
	(void)reg; const uint32_t cam = c->r[4];
	if (cam_wide(cam)) c->vfp.f[1] /= cam_k;
	const float m = fov_of(cam); const uint32_t lens = m != 1.0f ? RD32(cam + 0xd8c) : 0;
	if (!lens) return;
	const float half = 0.5f * rdf(lens + 8);
	if (half > 0.01f && half < 1.5f && c->vfp.f[1] > 1.0f) c->vfp.f[1] = half / atanf(tanf(half / c->vfp.f[1]) * m);
}
/* 0x8195eea4: the end of the game's function that places a label over a point of the world (a place's name, an enemy's
 * level, the mark on a target): r4, where it lies on the 960 x 544 screen; s0, its depth, below 0 behind the camera. For
 * the HUD's layout on another shape of screen: such a label stays on its point (gfx_gpu.c hud_label) */
void recomp_ihook_psn_label_point(Cpu *c, int reg) {
	(void)reg; extern void gfx_gpu_hud_point(float x, float y);
	if (c->vfp.f[0] > 0) gfx_gpu_hud_point(rdf(c->r[4]) / 480.0f - 1.0f, 1.0f - rdf(c->r[4] + 4) / 272.0f);
}
