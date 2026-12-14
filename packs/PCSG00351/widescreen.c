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
 * (The screen object's width / height at +8, the global at 0x8249c230, which this file used to write, is not what the
 * cameras read: until 2026-12-14 a wide screen showed the 16:9 view stretched.)
 */
#include "hooks.h"

#define PSN_NATIVE_ASPECT (960.0f / 544.0f)   /* the screen's shape, and the picture's that k is measured from */
#define PSN_CAM_ASPECT (16.0f / 9.0f)         /* the shape the game gives its main cameras */
enum { CAM_ASPECT = 0xe20, CAM_W = 0xe24, CAM_H = 0xe28, CAM_SCREEN_ASPECT = 0xe2c, CAM_SCREEN = 0xdfe, CAM_FLAGS = 0xe03 };

int gfx_gpu_frame_flat(void);
static float cam_k = 1.0f;   /* this frame's factor, taken once a frame so a camera and its readers agree */
/* a camera whose shape was made wide here, or copied from one (a mirror's): the very value written, as the shadow cameras'
 * shapes change every frame and can come near it */
static int cam_wide(uint32_t cam) {
	if (cam_k <= 1.0f || !cam) return 0;
	const float a = rdf(cam + CAM_ASPECT);
	return a == PSN_CAM_ASPECT * cam_k || a == PSN_NATIVE_ASPECT * cam_k;
}
static int same_f(float a, float b) { return fabsf(a - b) < 1e-4f; }

void psn_aspect_frame(void) { cam_k = gfx_gpu_frame_flat() ? 1.0f : (float)aspect_widen(); }

/* fn_81a4b116(camera), before it looks whether anything changed: the main screen's cameras get this frame's shape */
void recomp_hook_psn_cam_update(Cpu *c) {
	const uint32_t cam = c->r[0];
	static int widened;   /* before the first wide frame nothing is written: a 16:9 screen runs the game untouched */
	if (cam_k > 1.0f) widened = 1; else if (!widened) return;
	if (!cam || RD8(cam + CAM_SCREEN) != 0 || rdf(cam + CAM_W) != 960.0f || rdf(cam + CAM_H) != 544.0f) return;
	const float have = rdf(cam + CAM_ASPECT), screen = PSN_NATIVE_ASPECT * cam_k; float want;
	if (have == PSN_CAM_ASPECT * cam_k || have == screen) want = have;
	else if (same_f(have, PSN_NATIVE_ASPECT)) want = screen;
	else if (same_f(have, PSN_CAM_ASPECT) || have > PSN_CAM_ASPECT) want = PSN_CAM_ASPECT * cam_k;   /* (wider: written here for an earlier factor) */
	else return;
	if (have == want && rdf(cam + CAM_SCREEN_ASPECT) == screen) return;
	wrf(cam + CAM_ASPECT, want);
	wrf(cam + CAM_SCREEN_ASPECT, screen);
	WR8(cam + CAM_FLAGS, RD8(cam + CAM_FLAGS) | 2);
}
/* 0x81a4b664: focal in s1, the camera in r0 */
void recomp_ihook_psn_cam_focal(Cpu *c, int reg) { (void)reg; if (cam_wide(c->r[0])) c->vfp.f[1] /= cam_k; }
/* 0x81a84f08: focal in s0, the camera in lr */
void recomp_ihook_psn_cam_volume(Cpu *c, int reg) { (void)reg; if (cam_wide(c->r[14])) c->vfp.f[0] /= cam_k; }
/* 0x81a94df4: the camera's shape in s1, the camera in r4 */
void recomp_ihook_psn_cam_shadow(Cpu *c, int reg) { (void)reg; if (cam_wide(c->r[4])) c->vfp.f[1] /= cam_k; }
