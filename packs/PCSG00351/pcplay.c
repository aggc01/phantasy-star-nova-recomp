/*
 * Phantasy Star Nova with a keyboard and mouse as a PC game plays (controls phase 5, 2026-12-13; notes/controls-upgrade.md):
 * the game side of window.c's PC keyboard layout. Adapted from PSNova PC Overhaul by caesarnothere (GPL-2.0; its
 * src/PCSG00351/nova_camera.c and nova_player.c), rebuilt as this pack's hooks. With the PC layout (setting kb_layout,
 * "pc" the default; "classic" the pad-style keys of Beta 4) and the keyboard and mouse in use:
 *
 * The four weapon actions without the R toggle (left / right mouse button: the front palette's Square / Triangle, Q / E
 * and mouse buttons 4 / 5: the back palette's). psn_pc_tick, HOOK at the entry of the player controller's update
 * fn_81896392 (vtable 0x82417894), hands the player's input handler fn_818939e2 the samples the pad would (action 3 or 4,
 * press 1 / held 2 / release 4), one channel per attack button, the side held until the release so a charge works;
 * psn_pc_side (IHOOK after 0x81894e08, before the `bl` that resolves the palette) reads the channel (+0x5a0) and
 * psn_pc_side_r1 / _r2 (IHOOKs after the loads at 0x818f60fa and 0x818f62aa) give the palette resolver that side;
 * psn_pc_side_clear (after that `bl`, 0x81894e0a) ends it. The game asks for the side again in three places, each its own load
 * of the manager's +0x568: psn_pc_side_order (after 0x81895106) is the order the player's action goes on with, and Quick Weapon
 * Switch takes the attack of the weapon it changes to from the side in it; psn_pc_side_used (after 0x818f9276) counts the action
 * in a row; psn_pc_side_cancel (after 0x818f5b3a) looks at the button pressed during another action, for a guard or a sway
 * (issue 37). Dodge (Left Shift) is the "Dodge + left stick" sample (6, 1).
 *
 * The camera follows the mouse exactly: psn_pc_cam_normal / psn_pc_cam_tps (HOOKs at the entries of the Normal and
 * over-the-shoulder input stages, 0x8188385e / 0x816c5580, return addresses 0x81883c15 / 0x816c5925) note the camera, and
 * psn_pc_delta_normal / psn_pc_delta_tps (IHOOKs after the vdivs at 0x81883a66 / 0x816c579c) put the mouse's counts in
 * s0 / s1, the angle steps the stage adds to its yaw (s9) and pitch (s10); the game keeps its own pitch clamp. Centre the
 * camera (V): psn_pc_center_normal (after 0x81882c22) / _tps (after the call at 0x816c5314). Locked on, the lock camera
 * (vtable 0x82416de4, its update fn_81880e76: psn_pc_lock) follows the target: the mouse motion is dropped and the
 * wheel steps to the next or previous target (window.c pulses the right stick).
 * RECOMP_PSN_PC_TRACE=1 logs the samples, sides, centres and lock changes.
 */
#include "hooks.h"
#include <math.h>
#include <pthread.h>

int window_mouse_delta(float *dx, float *dy); float window_mouse_sens(void); int window_mouse_invert(void); int window_raw_look(void);
int window_kbm_active(void); int window_pc_layout(void); int overlay_game_paused(void); int overlay_dialog_active(void); int overlay_is_open(void);
extern int (*window_game_target_locked)(void);
extern int (*window_game_weapons)(unsigned held);   /* window.c: the four weapon actions held (bits 0-3), 1 if the game takes them now */
extern int (*window_game_dodge)(void);
extern int (*window_game_center)(void);
static int tr(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_PSN_PC_TRACE") != 0; return v; }
static int pc_on(void) { return window_pc_layout() && window_kbm_active(); }

/* ---- the four weapon actions and dodge ---- */
static pthread_mutex_t pl = PTHREAD_MUTEX_INITIALIZER;
static struct { uint32_t controller; uint64_t seen, dodge_frame; int dodge; unsigned keys, pressed; int weapon[2]; uint64_t wframe[4]; } P = {.weapon = {-1, -1}};
static _Thread_local int attack_side[2] = {-1, -1}, palette_side = -1;
static int ready_locked(uint64_t f) { return P.controller && f - P.seen <= 2; }
static int pc_weapons(unsigned mask) {   /* (window thread) */
	const uint64_t f = display_frames();
	pthread_mutex_lock(&pl);
	const int ok = ready_locked(f) && pc_on();
	const unsigned pressed = ok ? mask & ~P.keys : 0;
	for (int s = 0; s < 4; s++) if (pressed >> s & 1) P.wframe[s] = f;
	P.pressed |= pressed; P.keys = ok ? mask : 0;
	pthread_mutex_unlock(&pl);
	return ok;
}
static int pc_dodge(void) {
	const uint64_t f = display_frames();
	pthread_mutex_lock(&pl);
	const int ok = ready_locked(f) && pc_on();
	if (ok) { P.dodge = 1; P.dodge_frame = f; }
	pthread_mutex_unlock(&pl);
	return ok;
}
static void receive(Cpu *c, unsigned action, unsigned phase) {   /* one input sample to the player's handler, below this thread's guest stack */
	const GuestFn fn = recomp_lookup(0x818939e2u);
	if (!fn || c->stop) return;
	const uint32_t in = (c->r[13] - 24u) & ~7u, ctl = c->r[0];
	memset(G(in), 0, 24); WR32(in + 0x10u, action); WR32(in + 0x14u, phase);
	/* The handler clears the direction you move in (controller +0x20, 16 bytes) at every attack sample. From a pad the move's
	 * sample comes after the attack's and sets it again; these samples come after both, so it is put back here: without it
	 * you could neither walk nor turn while a weapon action was held (issue 37). */
	uint8_t move[16]; memcpy(move, G(ctl + 0x20u), sizeof move);
	Cpu call = *c; call.r[13] = in; call.r[1] = in;
	fn(&call);
	if (action == 3 || action == 4) memcpy(G(ctl + 0x20u), move, sizeof move);
	if (call.stop) c->stop = call.stop;
	if (tr()) fprintf(stderr, "    psn pc: sample action %u phase %u (frame %llu)\n", action, phase, (unsigned long long)display_frames());
}
void recomp_hook_psn_pc_tick(Cpu *c) {
	attack_side[0] = attack_side[1] = palette_side = -1;
	const uint32_t ctl = c->r[0];
	if (!ctl || RD32(ctl) != 0x82417894u) return;
	window_game_weapons = pc_weapons; window_game_dodge = pc_dodge;
	const uint32_t layer = RD32(ctl + 0x44u);
	if (!layer || !RD8(layer + 0x2du)) return;
	const uint64_t f = display_frames();
	const int active = pc_on() && !overlay_game_paused() && !overlay_dialog_active();
	unsigned phase[2] = {0, 0};
	pthread_mutex_lock(&pl);
	const int same = P.controller == ctl, dodge = active && P.dodge && same && f - P.dodge_frame <= 3;
	P.controller = ctl; P.seen = f; P.dodge = 0;
	if (!active || !same) { P.weapon[0] = P.weapon[1] = -1; P.keys = P.pressed = 0; }
	else for (int ch = 0; ch < 2; ch++) {   /* channel 0: Square (slots 1 and 3), 1: Triangle (2 and 4) */
		int slot = P.weapon[ch];
		if (slot >= 0) {
			phase[ch] = P.keys >> slot & 1 ? 2u : 4u;
			if (phase[ch] == 4) P.weapon[ch] = -1;
			P.pressed &= ~(5u << ch);
		} else {
			const unsigned pr = P.pressed & (5u << ch);
			if (!pr) continue;
			slot = pr >> ch & 1 ? ch : ch + 2;
			if (pr == (5u << ch) && P.wframe[ch + 2] < P.wframe[ch]) slot = ch + 2;
			P.pressed &= ~(5u << ch);
			if (f - P.wframe[slot] <= 3) { P.weapon[ch] = slot; phase[ch] = 1; }
		}
		if (phase[ch]) attack_side[ch] = slot >= 2;
	}
	pthread_mutex_unlock(&pl);
	for (int ch = 0; ch < 2; ch++) if (phase[ch]) receive(c, 3u + (unsigned)ch, phase[ch]);
	if (dodge) receive(c, 6, 1);
}
void recomp_ihook_psn_pc_side(Cpu *c, int reg) {
	(void)reg;
	const uint32_t ch = RD32(c->r[11] + 0x5a0u);
	palette_side = ch < 2 ? attack_side[ch] : -1;
	if (palette_side >= 0 && tr()) fprintf(stderr, "    psn pc: weapon action %u (frame %llu)\n", 1u + ch + 2u * (unsigned)palette_side, (unsigned long long)display_frames());
}
void recomp_ihook_psn_pc_side_clear(Cpu *c, int reg) { (void)c; (void)reg; palette_side = -1; }
void recomp_ihook_psn_pc_side_r1(Cpu *c, int reg) { (void)reg; if (palette_side >= 0) c->r[1] = (uint32_t)palette_side; }
void recomp_ihook_psn_pc_side_r2(Cpu *c, int reg) { (void)reg; if (palette_side >= 0) c->r[2] = (uint32_t)palette_side; }
static void side_of(Cpu *c, int reg, uint32_t ch) { if (ch < 2 && attack_side[ch] >= 0) c->r[reg] = (uint32_t)attack_side[ch]; }
void recomp_ihook_psn_pc_side_order(Cpu *c, int reg) { side_of(c, reg, RD32(c->r[11] + 0x5a0u)); }   /* (r11: fn_81894d8a's frame, its channel) */
void recomp_ihook_psn_pc_side_used(Cpu *c, int reg) { side_of(c, reg, c->r[1]); }
void recomp_ihook_psn_pc_side_cancel(Cpu *c, int reg) { side_of(c, reg, c->r[4]); }

/* ---- the camera ---- */
static _Thread_local uint32_t active_camera;
static pthread_mutex_t cl = PTHREAD_MUTEX_INITIALIZER;
static int locked; static uint64_t lock_frame, center_frame; static int center_pending;
static int target_locked(void) { pthread_mutex_lock(&cl); const int v = locked && display_frames() - lock_frame <= 2; pthread_mutex_unlock(&cl); return v; }
static int pc_center(void) {
	if (target_locked()) return 0;
	pthread_mutex_lock(&cl); center_pending = 1; center_frame = display_frames(); pthread_mutex_unlock(&cl);
	return 1;
}
/* you are playing, not in a story scene (widescreen.c, the field of view; asked once a frame). The play camera's stages run in
 * talk scenes too, so they alone don't tell: it starts once the field takes the buttons, and ends when they stop with an event
 * script running, or when the camera's stages stop. A menu opened in play has no event: the view behind it stays. */
extern volatile uint64_t psn_event_frame; int psn_field_up(void);
static volatile uint64_t play_cam_frame;
int psn_play_camera(void) {
	static int playing; const uint64_t f = display_frames();
	if (!play_cam_frame || f - play_cam_frame > 3) playing = 0;
	else if (psn_field_up()) playing = 1;
	else if (psn_event_frame && f - psn_event_frame <= 4) playing = 0;
	return playing;
}
/* The game hands the right stick to the play camera: its input manager (fn_81877338) goes through the input layers from the
 * top one down, asks each that is on (+0x2e), and stops at one that keeps the rest for itself (+0x2c: a menu's, a talk's). That
 * is also so where you don't play, sitting on furniture for one: the field takes no input there, but the stick looks around,
 * and so must the mouse (issue 37). The layers: a tree by priority (the manager's +0x1c; a node: left, parent, right, the
 * layer at +0x10, "end" at +0x15). */
static volatile uint64_t cam_stick_frame;
static int cam_has_stick(uint32_t cam) {
	const uint32_t own = RD32(cam + 0x1b0u), mgr = own ? RD32(own + 0x30u) : 0, head = mgr ? RD32(mgr + 0x1cu) : 0;
	if (!head || !RD8(head + 0x15u)) return 0;
	uint32_t n = RD32(head + 8u);   /* (the highest) */
	for (int left = 64; n && !RD8(n + 0x15u) && left > 0; left--) {
		const uint32_t layer = RD32(n + 0x10u);
		if (layer == own) return RD8(own + 0x2eu) != 0;
		if (layer && RD8(layer + 0x2eu) && RD8(layer + 0x2cu)) return 0;
		uint32_t m = RD32(n);   /* the next one down */
		if (m && !RD8(m + 0x15u)) { for (int k = 0; k < 64 && !RD8(RD32(m + 8u) + 0x15u); k++) m = RD32(m + 8u); }
		else { m = RD32(n + 4u); for (int k = 0; k < 64 && !RD8(m + 0x15u) && n == RD32(m); k++) { n = m; m = RD32(m + 4u); } }
		n = m;
	}
	return 0;
}
int psn_camera_stick(void) { return cam_stick_frame && display_frames() - cam_stick_frame <= 2; }   /* (pcmenu.c) */
void recomp_hook_psn_pc_cam_normal(Cpu *c) { play_cam_frame = display_frames(); if (c->r[0] && cam_has_stick(c->r[0])) cam_stick_frame = play_cam_frame; active_camera = c->r[14] == 0x81883c15u && c->r[0] && RD32(c->r[0]) == 0x82416e58u ? c->r[0] : 0; }
static _Thread_local float tps_turn, tps_limit; static _Thread_local uint32_t tps_cam;   /* (tps_reach) */
void recomp_hook_psn_pc_cam_tps(Cpu *c) {
	play_cam_frame = display_frames(); tps_turn = 0;
	if (tps_cam) { if (tps_cam == c->r[0]) wrf(tps_cam + 0x224u, tps_limit); tps_cam = 0; }   /* (the game's own limit again) */
	active_camera = c->r[14] == 0x816c5925u && c->r[0] && RD32(c->r[0]) == 0x8240c7bcu ? c->r[0] : 0;
}
static void delta(Cpu *c, int tps) {
	const uint32_t cam = c->r[4];
	static _Thread_local uint32_t prev_cam; static _Thread_local uint64_t prev_frame;
	window_game_target_locked = target_locked; window_game_center = pc_center;
	if (!cam || cam != active_camera) return;
	if (!pc_on() || !window_raw_look() || overlay_game_paused() || overlay_dialog_active()) { prev_cam = 0; return; }
	const uint64_t f = display_frames();
	float dx = 0, dy = 0;
	if (cam != prev_cam || f != prev_frame) {
		if (!window_mouse_delta(&dx, &dy)) { prev_cam = 0; return; }
		if (cam != prev_cam || f - prev_frame > 2) dx = dy = 0;   /* (a new camera, or after a pause: no jump) */
		prev_cam = cam; prev_frame = f;
	}
	if (target_locked()) return;   /* (locked on: the lock camera follows the target; the wheel switches) */
	const float sens = window_mouse_sens();
	if (!isfinite(dx) || !isfinite(dy) || !(sens > 0 && sens <= 5)) return;
	const float rate = 0.0013962634f * sens * (float)settings_float(tps ? "pc_tps_gain" : "pc_normal_gain", 1.0);   /* radians a count: 0.08 degrees at 1.0 */
	c->vfp.f[0] = dx * rate;
	c->vfp.f[1] = -dy * rate * (window_mouse_invert() ? -1.0f : 1.0f);
	if (tps) tps_turn = fabsf(c->vfp.f[0]) + fabsf(c->vfp.f[1]);
}
/* Over the shoulder the camera's place follows you at a limited speed (+0x224, a sixtieth of a second's step; fn_816c51fc),
 * enough for the stick's fastest turn. The mouse turns you as far as it moves in one frame, and the camera then swung round
 * after you, aiming somewhere else meanwhile (issue 34). So for a frame the mouse turned, the limit grows by the arc that turn
 * moves the camera along: what the limit is there for (walls, your own movement) stays as smooth as it was. */
static void tps_reach(Cpu *c, uint32_t cam) {   /* fn_816c51fc, before it moves the camera: s16 its time step in sixtieths */
	const float dt = c->vfp.f[16], limit = rdf(cam + 0x224u);
	if (!(tps_turn > 0) || !(dt > 0) || !isfinite(limit)) return;
	float d2 = 0; for (unsigned k = 0; k < 12; k += 4) { const float d = rdf(cam + 0xd0u + k) - rdf(cam + 0xc0u + k); d2 += d * d; }
	if (!isfinite(d2)) return;
	tps_cam = cam; tps_limit = limit;
	wrf(cam + 0x224u, limit + tps_turn * sqrtf(d2) * 1.1f * 60.0f / dt);
}
void recomp_ihook_psn_pc_delta_normal(Cpu *c, int reg) { (void)reg; delta(c, 0); }
void recomp_ihook_psn_pc_delta_tps(Cpu *c, int reg) { (void)reg; delta(c, 1); }
static int take_center(uint32_t cam, uint32_t vt) {
	if (!cam || cam != active_camera || RD32(cam) != vt || overlay_is_open() || overlay_game_paused()) return 0;
	pthread_mutex_lock(&cl);
	const int v = center_pending && display_frames() - center_frame <= 3; center_pending = 0;
	pthread_mutex_unlock(&cl);
	return v;
}
void recomp_ihook_psn_pc_center_normal(Cpu *c, int reg) {   /* r4 the camera, r0 the player's orientation (a quaternion) */
	(void)reg;
	const uint32_t cam = c->r[4], o = c->r[0];
	if (!o || !take_center(cam, 0x82416e58u)) return;
	const float x = rdf(o), y = rdf(o + 4), z = rdf(o + 8), w = rdf(o + 12);
	const float yaw = atan2f(2.0f * (x * z + y * w), 1.0f - 2.0f * (x * x + y * y));
	if (!isfinite(yaw)) return;
	wrf(cam + 0x180u, yaw); WR32(cam + 0x184u, RD32(cam + 0x2bcu)); WR32(cam + 0x2a8u, 0);
	if (tr()) fprintf(stderr, "    psn pc: centre (normal, yaw %.3f; frame %llu)\n", yaw, (unsigned long long)display_frames());
}
void recomp_ihook_psn_pc_center_tps(Cpu *c, int reg) {   /* r5 the camera, s0 the player's yaw */
	(void)reg;
	const uint32_t cam = c->r[5];
	if (cam && cam == active_camera) tps_reach(c, cam);
	if (!take_center(cam, 0x8240c7bcu) || !isfinite(c->vfp.f[0])) return;
	wrf(cam + 0xe0u, c->vfp.f[0]); WR32(cam + 0xe4u, 0);
	if (tr()) fprintf(stderr, "    psn pc: centre (over the shoulder; frame %llu)\n", (unsigned long long)display_frames());
}
void recomp_hook_psn_pc_lock(Cpu *c) {
	const uint32_t cam = c->r[0];
	if (!cam || RD32(cam) != 0x82416de4u) return;
	play_cam_frame = display_frames();
	const uint32_t t = RD32(cam + 0xa0u), part = RD32(cam + 0xa4u);
	pthread_mutex_lock(&cl);
	const int was = locked; locked = (t | part) != 0; lock_frame = display_frames();
	pthread_mutex_unlock(&cl);
	if (tr() && was != ((t | part) != 0)) fprintf(stderr, "    psn pc: lock %s (frame %llu)\n", (t | part) ? "on" : "off", (unsigned long long)display_frames());
}
