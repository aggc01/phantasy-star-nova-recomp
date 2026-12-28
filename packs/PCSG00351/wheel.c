/*
 * Phantasy Star Nova's weapon wheel (controls phase 4, 2026-12-13; notes/controls-upgrade.md). The six weapon sets on a
 * wheel: hold the wheel key (T) or, in the Recommended controller layout, RB; point with the mouse or the right stick
 * (or step with the arrow keys); let go to equip the set pointed at. The game pauses while it is open, unless you play
 * together (co-op): then it runs on.
 *
 * Adapted from PSNova PC Overhaul by caesarnothere (GPL-2.0; its src/PCSG00351/nova_world.c and nova_wheel_hud.inc),
 * rebuilt as this pack's hooks instead of text inserted into the generated code. The game's own weapon set selector
 * (the one the D-pad opens) does the equipping, so its checks, sounds and HUD stay the game's:
 * - psn_wheel_tick, HOOK at the entry of fn_81947c10, the weapon palette trigger's update (r0 = the trigger, vtable
 *   0x8241c470): whether the field takes input (+8 == 0, +0xc4 set), the set in use (*0x82493f9c +0x6d8) and the six
 *   sets (+0x458 + i x 0x28: a weapon's UID, its type in the low half of +4);
 * - psn_wheel_open, IHOOK after the `bl` at 0x81947c54 (the second "open the selector" action check): r0 = 1, as if the
 *   D-pad had opened it, on the frame a set was chosen;
 * - psn_wheel_confirm, IHOOK after the `bl` at 0x819476c0 (the selector's confirm check): r4 = 1, confirmed;
 * - psn_wheel_index, IHOOK after `ldr.w r6, [r7, #0xc0]` at 0x819476d2: r6 = the chosen set.
 * The pause starts at the frame task's entry (psn_wheel_frame, from hooks.c psn_frame_rate), once the trigger has said
 * whether this is co-op. RECOMP_PSN_WHEEL_TRACE=1 logs the states. Settings: wheel_pause (1, the default; 0 runs on).
 */
#include "hooks.h"
#include "game_wheel.h"
#include <math.h>
#include <pthread.h>

extern int (*window_wheel_request)(void); extern void (*window_wheel_point)(float, float, int); extern void (*window_wheel_step)(int);
extern void (*window_wheel_close)(int); extern int (*window_wheel_get)(WindowWheel *); extern int (*window_wheel_busy)(void);
int overlay_wheel_pause(int on); int overlay_is_open(void); int overlay_dialog_active(void); int overlay_has_input(void);

enum { CLOSED, REQUESTED, OPEN };
enum { SESSION_UNKNOWN, SESSION_SOLO, SESSION_COOP };
static pthread_mutex_t wl = PTHREAD_MUTEX_INITIALIZER;
static struct {
	uint32_t trigger; uint64_t frame; int can_open, equipped;
	int state, session, paused, selected; float x, y;
	unsigned occupied, type[WHEEL_SETS];
	int commit, dispatch, opening; uint64_t commit_frame;
} W = {.equipped = -1, .selected = -1, .commit = -1, .dispatch = -1};

static int tr(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_PSN_WHEEL_TRACE") != 0; return v; }
static int ready(uint64_t f) { return W.trigger && W.can_open && f - W.frame <= 2 && !overlay_is_open() && !overlay_dialog_active(); }

static const char *type_name(unsigned t) {   /* (the mod's table: 2, 4, 7 and 9 are no weapon of this game) */
	static const char *const n[] = {"Unarmed", "Sword", 0, "Partisan", 0, "Double Saber", "Knuckles", 0, "Rifle", 0,
	                                "Twin Machineguns", "Rod", "Talis", "Wand", "Pile", "Halo"};
	return t < sizeof n / sizeof *n && n[t] ? n[t] : "Weapon";
}

static void close_locked(int select) {
	if (select && W.state == OPEN && W.selected >= 0 && W.selected < WHEEL_SETS && W.selected != W.equipped && (W.occupied >> W.selected & 1)) {
		W.commit = W.selected; W.commit_frame = display_frames();
	} else { W.commit = -1; W.opening = 0; }
	if (W.paused) { overlay_wheel_pause(0); W.paused = 0; }
	if (tr() && W.state != CLOSED) fprintf(stderr, "    psn wheel: closed (%s, set %d; frame %llu)\n", W.commit >= 0 ? "equip" : "no change", W.commit + 1, (unsigned long long)display_frames());
	W.state = CLOSED;
}

static int w_request(void) {
	pthread_mutex_lock(&wl);
	const int ok = W.state == CLOSED && ready(display_frames()) && !overlay_has_input();
	if (ok) { W.state = REQUESTED; W.session = SESSION_UNKNOWN; W.selected = -1; W.x = W.y = 0; }
	if (tr()) fprintf(stderr, "    psn wheel: %s (frame %llu)\n", ok ? "asked for" : "not now", (unsigned long long)display_frames());
	pthread_mutex_unlock(&wl);
	return ok;
}
static void select_from(float x, float y) {   /* (-1..1 from the centre; the dead centre is "none") */
	const float d = hypotf(x, y);
	if (d < 0.28f) { W.selected = -1; return; }
	const float sector = atan2f(x, -y) * (3.0f / 3.14159265f);   /* 0 at the top, clockwise, one per set */
	if (W.selected < 0 || fabsf(remainderf(sector - (float)W.selected, 6.0f)) > 37.0f / 60.0f) W.selected = (int)floorf(sector + 6.5f) % WHEEL_SETS;
}
static void w_point(float x, float y, int relative) {
	pthread_mutex_lock(&wl);
	if (W.state == OPEN) {
		if (relative) { x = W.x + x / 104.0f; y = W.y + y / 104.0f; }   /* (a mouse: 104 counts from the centre to the rim) */
		const float d = hypotf(x, y); if (d > 1.0f) { x /= d; y /= d; }
		W.x = x; W.y = y; select_from(x, y);
	}
	pthread_mutex_unlock(&wl);
}
static void w_step(int dir) {
	pthread_mutex_lock(&wl);
	if (W.state == OPEN) { const int cur = W.selected < 0 ? (W.equipped < 0 ? 0 : W.equipped) : W.selected; W.selected = (cur + (dir < 0 ? WHEEL_SETS - 1 : 1)) % WHEEL_SETS; }
	pthread_mutex_unlock(&wl);
}
static void w_close(int select) { pthread_mutex_lock(&wl); close_locked(select); pthread_mutex_unlock(&wl); }
static int w_get(WindowWheel *o) {
	pthread_mutex_lock(&wl);
	const int open = W.state == OPEN;
	if (open) {
		o->equipped = W.equipped; o->selected = W.selected; o->occupied = W.occupied; o->x = W.x; o->y = W.y; o->paused = W.paused;
		for (int i = 0; i < WHEEL_SETS; i++) o->name[i] = W.occupied >> i & 1 ? type_name(W.type[i]) : "";
	}
	pthread_mutex_unlock(&wl);
	return open;
}
int psn_field_active(void) { pthread_mutex_lock(&wl); const int v = ready(display_frames()); pthread_mutex_unlock(&wl); return v; }   /* the field takes input now (pcmenu.c) */
static int w_busy(void) { pthread_mutex_lock(&wl); const int b = W.state != CLOSED; pthread_mutex_unlock(&wl); return b; }

/* co-op or not: the game's own "SF_MultiPlay" flag, looked up in its flag dictionary (fn_81703ce8 on *0x82493ef0) and read
 * from its save-backed bit set (*0x82493eac + 0x3b23c), as the mod does; a scratch string below this thread's guest stack.
 * The flag's number is looked up once; the window's thread reads the flag by it (psn_together) */
static int mp_flag = -1;
static int session_now(void) {
	const int index = __atomic_load_n(&mp_flag, __ATOMIC_ACQUIRE); const uint32_t save = RD32(0x82493eacu);
	if (index < 0 || !save) return SESSION_UNKNOWN;
	return RD32(save + 0x3b23cu + ((uint32_t)index / 32u) * 4u) & (1u << ((uint32_t)index % 32u)) ? SESSION_COOP : SESSION_SOLO;
}
static int psn_together(void) { return __atomic_load_n(&mp_flag, __ATOMIC_ACQUIRE) >= 0 && session_now() == SESSION_COOP; }
static int read_session(Cpu *cpu) {
	if (__atomic_load_n(&mp_flag, __ATOMIC_ACQUIRE) >= 0) return session_now();
	const uint32_t flags = RD32(0x82493ef0u), save = RD32(0x82493eacu);
	const GuestFn flag_index = recomp_lookup(0x81703ce8u);
	if (!flags || !save || !flag_index) return SESSION_UNKNOWN;
	const uint32_t scratch = (cpu->r[13] - 64u) & ~7u, key = scratch + 16u;
	memset(G(scratch), 0, 64);
	memcpy(G(key + 4u), "SF_MultiPlay", sizeof "SF_MultiPlay");
	WR32(key + 0x14u, sizeof "SF_MultiPlay" - 1u); WR32(key + 0x18u, 15u);
	Cpu call = *cpu; call.r[13] = scratch; call.r[0] = scratch; call.r[1] = flags; call.r[2] = key;
	flag_index(&call);
	if (call.stop) { cpu->stop = call.stop; return SESSION_UNKNOWN; }
	const uint32_t index = RD32(scratch);
	if (index >= 4096 || !RD8(scratch + 4u)) return SESSION_UNKNOWN;
	__atomic_store_n(&mp_flag, (int)index, __ATOMIC_RELEASE);
	return session_now();
}
/* asked by the window's thread (overlay.cpp): the menu and the pauses leave the game running in a party. The party's own flag
 * holds while the copies leave their group and join it again, as each room and quest loads */
extern int (*window_game_together)(void);
__attribute__((constructor)) static void together_early(void) { window_game_together = psn_together; }

void recomp_hook_psn_wheel_tick(Cpu *c) {
	const uint32_t actor = c->r[0];
	if (!actor || RD32(actor) != 0x8241c470u) return;
	const uint32_t input = RD32(0x82493f9cu), bindings = RD32(0x82493fc0u);
	const uint64_t f = display_frames();
	const int equipped = input ? (int)RD32(input + 0x6d8u) : -1, menu = (int)RD32(actor + 8u);
	const int allowed = input && equipped >= 0 && equipped < WHEEL_SETS && bindings && RD8(actor + 0xc4u);
	pthread_mutex_lock(&wl);
	if (W.trigger && (W.trigger != actor || f - W.frame > 2) && W.state != CLOSED) close_locked(0);
	if ((!allowed || menu) && W.state != CLOSED) close_locked(0);
	W.trigger = actor; W.frame = f; W.can_open = allowed && !menu;
	if (allowed) W.equipped = equipped;
	const int requested = W.state == REQUESTED;
	pthread_mutex_unlock(&wl);
	static int tries; if (__atomic_load_n(&mp_flag, __ATOMIC_RELAXED) < 0 && tries < 100) { tries++; read_session(c); }   /* (the flag's number, for psn_together) */
	if (!requested) return;
	unsigned occ = 0, ty[WHEEL_SETS] = {0};
	for (int i = 0; i < WHEEL_SETS; i++) {
		const uint32_t item = input + 0x458u + (uint32_t)i * 0x28u, high = RD32(item + 4u);
		if (high || RD32(item)) { occ |= 1u << i; ty[i] = high & 0xffffu; }
	}
	const int session = read_session(c);
	pthread_mutex_lock(&wl);
	if (W.state == REQUESTED) { W.occupied = occ; memcpy(W.type, ty, sizeof ty); W.session = session; if (session == SESSION_UNKNOWN) close_locked(0); }
	pthread_mutex_unlock(&wl);
	if (tr()) fprintf(stderr, "    psn wheel: sets %02x in use %d, %s (frame %llu)\n", occ, equipped + 1, session == SESSION_COOP ? "co-op" : session == SESSION_SOLO ? "solo" : "unknown: closed", (unsigned long long)f);
}

/* the frame task's entry (hooks.c psn_frame_rate): an asked-for wheel opens here, paused when solo */
void psn_wheel_frame(void) {
	window_wheel_request = w_request; window_wheel_point = w_point; window_wheel_step = w_step;
	window_wheel_close = w_close; window_wheel_get = w_get; window_wheel_busy = w_busy;
	pthread_mutex_lock(&wl);
	if (W.state == REQUESTED && W.session != SESSION_UNKNOWN && ready(display_frames())) {
		W.state = OPEN;
		if (W.session == SESSION_SOLO && settings_int("wheel_pause", 1)) W.paused = overlay_wheel_pause(1);
		if (tr()) fprintf(stderr, "    psn wheel: open%s (frame %llu)\n", W.paused ? ", paused" : "", (unsigned long long)display_frames());
	}
	pthread_mutex_unlock(&wl);
}

void recomp_ihook_psn_wheel_open(Cpu *c, int reg) {
	(void)reg;
	pthread_mutex_lock(&wl);
	if (W.commit >= 0 && W.trigger == c->r[4] && display_frames() - W.commit_frame <= 2 && !overlay_has_input()) { c->r[0] = 1; W.opening = 1; }
	pthread_mutex_unlock(&wl);
}
void recomp_ihook_psn_wheel_confirm(Cpu *c, int reg) {
	(void)reg;
	pthread_mutex_lock(&wl);
	if (W.opening && W.commit >= 0 && W.trigger == c->r[7] && display_frames() - W.commit_frame <= 4) {
		c->r[4] = 1; W.dispatch = W.commit; W.commit = -1; W.opening = 0;
	}
	pthread_mutex_unlock(&wl);
}
void recomp_ihook_psn_wheel_index(Cpu *c, int reg) {
	(void)reg;
	pthread_mutex_lock(&wl);
	if (W.dispatch >= 0 && W.trigger == c->r[7]) {
		c->r[6] = (uint32_t)W.dispatch;
		if (tr()) fprintf(stderr, "    psn wheel: equip set %d (frame %llu)\n", W.dispatch + 1, (unsigned long long)display_frames());
		W.dispatch = -1;
	}
	pthread_mutex_unlock(&wl);
}
