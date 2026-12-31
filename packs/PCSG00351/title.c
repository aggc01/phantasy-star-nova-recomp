/*
 * Phantasy Star Nova's title screen on a PC (2026-12-31, notes/pc-feel.md part 1):
 * - PRESS START BUTTON says PRESS ENTER while the keyboard and mouse are in use; a click passes it, as Enter and Space do;
 * - a fourth row, QUIT GAME, under NEW GAME, CONTINUE and OPTION, for the mouse, the keyboard and a controller. The game
 *   has no such row and no picture for one: its own three move up a little, and the overlay draws the fourth in their style
 *   (game_title.h, overlay.cpp build_title). It asks before it quits (the quit card);
 * - the opening movie before it goes with Enter, Space, Esc, a click or the controller's confirm button, not Start alone;
 * - Esc asks the same, on both screens. A controller's back button still goes back to PRESS START, as in the game.
 *
 * What the game has (the title object, vtable 0x8240aa9c; its tick fn_81682ef6 is the hook pc_title_tick): +0xb8 the row
 * (1 New Game, 2 Continue, 3 Option), +0xb4 a save to continue, +0xbc the frames without input, a float (7200: the opening movie),
 * +0xc0..+0xc3 and +0xd0 busy. fn_81683dc6(object, key) answers keys: 8 up, 9 down (round and round), 0 confirm, 1 back.
 * fn_81683b52(object) lights the row of +0xb8 and puts the others out: with 4 there all three are out, and the key handler
 * leaves a number it does not know alone but for confirm, which the pad filter keeps from it. The widgets on show are the
 * node's *(*(object + 0x3c) + 0x98): PressStart alone, or NewGame, Continue and Config. A widget's layout part (group
 * +0x94, key +0x128) has its place at +0x384 (x) and +0x388 (y), added to where the layout puts it (found by trying each).
 */
#include "hooks.h"
#include "nova_layout.h"
#include "nova_actions.h"
#include "title.h"
#include "game_title.h"
#include <stdatomic.h>
#include <SDL3/SDL.h>

int window_kbm_active(void);
enum { PAD_UP = 0x10, PAD_DOWN = 0x40, PAD_START = 8 };
enum { NONE, PRESS_START, ROWS };
enum { FADE_MS = 250, OUT_OF_SIGHT = 2000 };
static const char *const row_names[3] = {"NewGame", "Continue", "Config"};
static const float row_up[3] = {-17, -21, -25};   /* 427, 461, 495 to 410, 440, 470; the fourth at 500, the copyright line at 531 */
static const float quit_y = 500, press_y = 461, words_x = 480;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int screen, row, busy, seen; float idle; uint64_t frame, since_ms; int gone; float press_alpha; } now;   /* what the last tick saw; since: this screen, or its end */
static _Atomic int want_row, ask_when_up;
static _Atomic uint64_t start_until;

static int live(int screen) { return now.screen == screen && display_frames() - now.frame <= 2; }
int psn_title_rows(void) { pthread_mutex_lock(&lock); const int r = live(ROWS); pthread_mutex_unlock(&lock); return r; }
static int title_live(void) {   /* 1 the title screen is up, 2 with its words (the logo comes first) */
	pthread_mutex_lock(&lock);
	const int up = now.screen != NONE && display_frames() - now.frame <= 2, r = up + (up && (now.screen == ROWS || now.press_alpha >= 1));
	pthread_mutex_unlock(&lock); return r;
}
/* the logos and the opening movie: before the title's first time, and again when it was left alone for its two minutes.
 * (Caller holds lock) */
static int opening(void) { return !now.seen || (now.idle >= 7190 && display_frames() - now.frame > 2); }
void psn_title_quit(void) { window_quit_ask(); }
int psn_title_quit_rect(float r[4]) { r[0] = 220; r[2] = 742; r[1] = quit_y - 13; r[3] = quit_y + 17; return psn_title_rows(); }

static void put(uint32_t at, float v) { uint32_t w; memcpy(&w, &v, 4); if (RD32(at) != w) WR32(at, w); }
static void sound(Cpu *c, uint32_t id) {   /* the menus' own: 0 the cursor's */
	const GuestFn f = recomp_lookup(0x81959bcau); Cpu call = *c;
	call.r[0] = id; call.vfp.f[0] = 0; if (f) f(&call);
}

/* the game's tick (its thread), before nova_menu.c's own */
void psn_title_tick(Cpu *c) {
	const uint32_t o = c->r[0];
	if (!o || RD32(o) != 0x8240aa9cu) return;
	const uint32_t holder = RD32(o + 0x3cu), node = holder ? RD32(holder + 0x98u) : 0;
	const uint32_t begin = node ? RD32(node + 0x24u) : 0, end = node ? RD32(node + 0x28u) : 0;
	uint32_t press = 0, rows[3] = {0, 0, 0};
	if (begin && end > begin && end - begin <= 64u * 4u) for (uint32_t at = begin; at < end; at += 4u) {
		const uint32_t w = RD32(at); if (!w) continue;
		const uint32_t part = nova_layout_part(RD32(w + 0x94u), RD32(w + 0x128u)); if (!part) continue;
		if (nova_widget_named(w, "PressStart")) press = part;
		else for (int i = 0; i < 3; i++) if (nova_widget_named(w, row_names[i])) rows[i] = part;
	}
	const int kbm = window_kbm_active(), busy = RD32(o + 0xc0u) || RD8(o + 0xd0u);
	const int screen = rows[0] && rows[1] && rows[2] && nova_layout_part_shown(rows[2]) ? ROWS : press && nova_layout_part_shown(press) ? PRESS_START : NONE;
	if (press) put(press + 0x384u, kbm ? OUT_OF_SIGHT : 0);
	const uint32_t casts = press ? RD32(press + 0x2ecu) : 0;   /* its fourth piece grows from nothing to its size once the logo is there: ours fades in with it */
	float press_alpha = 0;
	if (casts) { const uint32_t w = RD32(casts + 3u * 0x110u + 0x94u); memcpy(&press_alpha, &w, 4); press_alpha = press_alpha > 0.02f ? press_alpha < 1 ? press_alpha : 1 : 0; }
	for (int i = 0; i < 3; i++) if (rows[i]) put(rows[i] + 0x388u, row_up[i]);
	const int want = atomic_exchange(&want_row, 0);
	if (want && screen == ROWS && !busy && RD32(o + 0xb8u) != (uint32_t)want) {
		const GuestFn light = recomp_lookup(0x81683b52u); Cpu call = *c;
		WR32(o + 0xb8u, (uint32_t)want); WR32(o + 0xbcu, 0);
		if (light) light(&call);
		sound(c, 0);
	}
	pthread_mutex_lock(&lock);
	const int show = busy ? NONE : screen;
	if (now.screen != show || display_frames() - now.frame > 2) {
		now.gone = now.screen == ROWS && show == NONE; now.since_ms = SDL_GetTicks();
		if (getenv("NOVA_PC_INPUT_LOG")) fprintf(stderr, "    title: %s (frame %llu)\n", show == ROWS ? "the rows" : show ? "press start" : "away", (unsigned long long)display_frames());
	}
	now.press_alpha = press_alpha;
	const uint32_t idle = RD32(o + 0xbcu); memcpy(&now.idle, &idle, 4); now.seen = 1;
	now.screen = show; now.busy = busy; now.row = (int)RD32(o + 0xb8u); now.frame = display_frames();
	pthread_mutex_unlock(&lock);
}

/* what the game reads from the pad (window.c window_input: the keyboard's keys are in it too). Down on OPTION and Up on NEW
 * GAME go to the fourth row, whose presses the game never sees; it opens the card as the button comes up, so that the same
 * press does not answer the card. A press taken here stays taken until it is let go: the row it moved to must not answer it too */
void psn_title_pad(uint32_t *b, uint8_t s[4]) {
	static uint32_t was, taken; static int stick_was, stick_taken;
	if (SDL_GetTicks() < atomic_load(&start_until)) *b |= PAD_START;
	pthread_mutex_lock(&lock);
	const int on = live(ROWS), row = now.row, movie = opening();
	pthread_mutex_unlock(&lock);
	const int stick = s[1] < 64 ? -1 : s[1] > 192 ? 1 : 0;
	const uint32_t edge = *b & ~was; was = *b;
	const int up = (edge & PAD_UP) || (stick < 0 && stick_was >= 0), down = (edge & PAD_DOWN) || (stick > 0 && stick_was <= 0);
	stick_was = stick;
	taken &= *b; stick_taken = stick_taken && stick;
	*b &= ~taken; if (stick_taken) s[1] = 128;
	if (movie && (edge & nova_menu_confirm_button())) atomic_store(&start_until, SDL_GetTicks() + 80);
	if (!on) { atomic_store(&ask_when_up, 0); return; }
	const uint32_t ok = nova_menu_confirm_button() | PAD_START;
	if (row == 4) {
		if (up) atomic_store(&want_row, 3); else if (down) atomic_store(&want_row, 1);
		if (edge & nova_menu_back_button()) atomic_store(&want_row, 3);
		if (edge & ok) atomic_store(&ask_when_up, 1);
		else if (atomic_load(&ask_when_up) && !(was & ok)) { atomic_store(&ask_when_up, 0); psn_title_quit(); }
		const uint32_t mine = *b & (ok | nova_menu_back_button() | PAD_UP | PAD_DOWN);
		taken |= mine; *b &= ~mine; if (stick) { stick_taken = 1; s[1] = 128; }
		return;
	}
	if (row == 3 && ((*b & PAD_DOWN) || stick > 0)) { if (down) atomic_store(&want_row, 4); taken |= *b & PAD_DOWN; *b &= ~PAD_DOWN; if (stick > 0) { stick_taken = 1; s[1] = 128; } }
	if (row == 1 && ((*b & PAD_UP) || stick < 0)) { if (up) atomic_store(&want_row, 4); taken |= *b & PAD_UP; *b &= ~PAD_UP; if (stick < 0) { stick_taken = 1; s[1] = 128; } }
}

/* the window's keys and clicks, before nova_menu.c's (the window's thread): 1, taken */
int psn_title_event(const SDL_Event *e) {
	static SDL_Scancode owned; static int click, ask;
	if (e->type == SDL_EVENT_KEY_UP && owned && e->key.scancode == owned) { owned = SDL_SCANCODE_UNKNOWN; if (ask) psn_title_quit(); ask = 0; return 1; }
	if (e->type == SDL_EVENT_MOUSE_BUTTON_UP && click && e->button.button == SDL_BUTTON_LEFT) { click = 0; return 1; }
	pthread_mutex_lock(&lock);
	const int movie = opening(), press = live(PRESS_START) || movie, rows = live(ROWS), fourth = rows && now.row == 4;   /* (the movie takes what PRESS START does) */
	pthread_mutex_unlock(&lock);
	if (!press && !rows) return 0;
	if (e->type == SDL_EVENT_KEY_DOWN && !(e->key.mod & (SDL_KMOD_ALT | SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
		const SDL_Scancode k = e->key.scancode;
		const int enter = k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER;
		if (e->key.repeat) return k == owned;
		if ((k == SDL_SCANCODE_ESCAPE && !movie) || (fourth && enter)) { owned = k; ask = 1; return 1; }   /* (the card opens as the key comes up: it is not the card's) */
		if (press && (enter || k == SDL_SCANCODE_SPACE || (movie && k == SDL_SCANCODE_ESCAPE))) { owned = k; atomic_store(&start_until, SDL_GetTicks() + 80); return 1; }
	}
	if (press && e->type == SDL_EVENT_MOUSE_BUTTON_DOWN && e->button.button == SDL_BUTTON_LEFT && e->button.which != SDL_TOUCH_MOUSEID) {
		click = 1; atomic_store(&start_until, SDL_GetTicks() + 80); return 1;
	}
	return 0;
}

static int title_get(WindowTitleRow *r, int limit) {   /* (the window's thread, each picture) */
	int n = 0;
	pthread_mutex_lock(&lock);
	const uint64_t t = SDL_GetTicks() - now.since_ms; const float f = t >= FADE_MS ? 1.0f : (float)t / FADE_MS;
	if (limit > 0 && live(ROWS)) r[n++] = (WindowTitleRow){"QUIT GAME", words_x, quit_y, f, now.row == 4};
	else if (limit > 0 && now.gone && f < 1 && display_frames() - now.frame <= 2) r[n++] = (WindowTitleRow){"QUIT GAME", words_x, quit_y, 1 - f, 0};
	else if (limit > 0 && live(PRESS_START) && window_kbm_active()) r[n++] = (WindowTitleRow){"PRESS ENTER", words_x, press_y, now.press_alpha, 1};
	pthread_mutex_unlock(&lock);
	return n;
}
void psn_title_join(void) { window_title_get = title_get; window_title_live = title_live; }
