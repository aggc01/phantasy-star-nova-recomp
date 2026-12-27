/*
 * Phantasy Star Nova (PCSG00351): its hooks, built into this game alone (runtime/build.py RECOMP_PACK_SOURCES);
 * packs/PCSG00351/pack.toml's HOOKS= / IHOOKS= place them (1.05 addresses). What every game's hooks share is
 * runtime/core/hooks.h.
 */
#include "hooks.h"

/*
 * Diagnostics for the input thread (RECOMP_PSN_INPUT_TRACE=1), 2026-11-18. The game's controller is read by an Aska
 * worker whose job, fn_81a1f276, loops "while not quit: for each of 3 device slots (+0x18): slot->update() (vtable
 * +0x24); sleep 8 ms". The pad device's update (fn_81b1cd18 -> fn_81b1c958) reads sceCtrlPeekBufferPositive -- yet in
 * play that read happened once, at frame 0, and buttons never reached the game. psn_input_slot (after the slot load at
 * 0x81a1f284): which device each slot holds, as the loop sees it; psn_pad_update (fn_81b1c958's entry): how often the
 * pad's update runs and with what lock state.
 */
static int psn_trace(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_PSN_INPUT_TRACE") != 0; return v; }
void recomp_ihook_psn_input_slot(Cpu *c, int reg) {
	if (!psn_trace()) return;
	static unsigned n;
	if (n++ < 24 || n % 2000 == 0) {
		uint32_t dev = c->r[0], vt = dev ? RD32(dev) : 0, upd = vt ? RD32(vt + 0x24) : 0;
		fprintf(stderr, "    psn input: pass %u slot %#x -> device %#x vtable %#x update %#x quit %u (frame %llu)\n",
		        n, c->r[4], dev, vt, upd, RD8(c->r[5] + 0x24), (unsigned long long)display_frames());
	}
}
void recomp_hook_psn_pad_update(Cpu *c) {
	if (!psn_trace()) return;
	static unsigned n;
	uint32_t o = c->r[0];
	if (n++ < 12 || n % 500 == 0)
		fprintf(stderr, "    psn pad update #%u: device %#x lock %#x waiters %#x (frame %llu)\n", n, o, o ? RD32(o + 4) : 0, o ? RD32(o + 8) : 0,
		        (unsigned long long)display_frames());
}

/*
 * Confirm with Cross (settings.ini confirm_button = cross; the F10 Controls page, Nova only). Nova is a Japanese game:
 * its menus and prompts confirm with Circle and go back with Cross, and it ignores the Vita's enter-button setting.
 * Every button the game reacts to is an action, with a list of buttons (a map from the action's number). Two paths ask
 * about one: fn_8196b440 (r1 = the number, r2 = held 1 / pressed 2 / repeated 4; 224 call sites) and fn_8196b874 (the
 * actions listeners registered: the title menu's); both end in fn_8196b232 with r1 = the action's button list. The
 * menus' Confirm is action 0x16 (Circle) and their Back 0x17 (Cross); the title, the main menu, Yes/No prompts and
 * dialogs all use these two (RECOMP_PSN_ACT_TRACE=1 lists each action asked for, 2026-12-06). Gameplay has actions of
 * its own, from Button Settings: 1 move, 3 Attack 1 (Square), 4 Attack 2 (Triangle), 5 Jump (Cross), 6 and 0xf Dodge
 * (Circle), 9 and 0xa the weapon palette, 7 and 0xb L and R.
 * psn_action (fn_8196b440's entry) notes when 0x16 or 0x17 is asked for; psn_buttons_check (fn_8196b232's entry) then
 * learns that action's list from the call (lr 0x8196b5dd, inside fn_8196b440), and with the option on gives every
 * check of one list the other: Cross confirms and Circle goes back in every menu, and no gameplay action moves.
 */
static int psn_confirm_cross(void) {
	static int v = -1; static uint64_t at = ~0ull;
	const uint64_t f = display_frames();
	if (f != at) { at = f; char s[16]; v = !strcmp(settings_str("confirm_button", "circle", s, sizeof s), "cross"); }
	return v;
}
static void psn_act_trace(Cpu *c);
static __thread uint32_t psn_asked;          /* this thread's fn_8196b440 is asking about 0x16 / 0x17 (0: another) */
static uint32_t psn_confirm_list[2];         /* the button lists of 0x16 (Confirm) and 0x17 (Back) */
static volatile uint64_t psn_play_frame;   /* the last frame Attack 1's buttons were checked (psn_slot_pos) */
static uint32_t psn_attack_list;            /* Attack 1's (action 3's) button list */
static volatile uint64_t psn_menu_frame;    /* the last frame the menus' Confirm or Back buttons were checked */
void recomp_hook_psn_action(Cpu *c) {
	psn_asked = c->r[1] == 0x16 || c->r[1] == 0x17 || c->r[1] == 3 ? c->r[1] : 0;
	psn_act_trace(c);
}
static __thread uint32_t psn_trace_id = ~0u;   /* RECOMP_PSN_ACT_TRACE: the action this thread's fn_8196b440 asks about */
/*
 * The item cursor (issue 10, 2026-12-09). On the field Nova's L does two things at once: it locks on, and it shows and
 * steps a highlight down the Subpalette's slots (the first press shows it on the first slot, each press after moves it
 * on; switching Subpalettes is the D-pad's left and right, actions 0xd and 0xe). Both come from the game: lock-on reads
 * L through its actions (action 7, button 13; fn_8196b232), and the Subpalette cursor reads the pad itself: fn_815920de
 * calls sceCtrlReadBufferPositive2(0, buf, 1) every frame and takes 0x100 (L, a PS TV pad's L2), 0x200 (R, R2), 2 (L3)
 * and 4 (R3) from its buttons (`ldr.w lr, [sp, #0x20]` at 0x81592122). On a PC the right mouse button and a controller's
 * LT are L, so every lock-on also moved the cursor (both reporters of issue 10).
 * With item_cursor = own (the F10 Controls page): psn_cursor_pad, an IHOOK after that load, gives that read L's bit
 * from the cursor's own input instead (window_item_cursor_held: the mouse wheel, the Item cursor key, a controller's left
 * stick click); the actions still see L, so it only locks on. "own" is the default (12-09: both reporters asked for
 * it, and nothing found uses the cursor outside the PS TV layout); "l" is the game's own L.
 * (Found by elimination, 12-09: dropping L's events in the player's input handler fn_818939e2, or answering "up" to
 * every action check of L's list, still showed the cursor; with no L at all it never showed.)
 */
/*
 * The PS TV's four extra buttons (controls phase 1, 2026-12-13; notes/controls-upgrade.md). The same read is Nova's PS TV
 * control: 0x100 (L2) shows and steps the Subpalette cursor, 0x200 (R2) presses the slot under it, 2 (L3) switches the
 * radar between the area map and the close-up radar, 4 (R3) switches Normal / over-the-shoulder view (fn_815920de makes
 * bits 1 / 2 / 4 / 8 of them; the HUD task fn_8192bed2 and the radar fn_8135aa22 read the pressed edges). A handheld
 * answers this "2" read with L / R as L1 / R1 (0x400 / 0x800), so on a Vita only the touch screen does these things; the
 * runtime's answer carried L / R as 0x100 / 0x200, which is what made L show the cursor (issue 10) and R press its slot.
 * psn_cursor_pad now builds the whole word: with item_cursor = own, L and R are taken out, as a handheld has it, and the
 * bits come from their own bindings (window_ext_buttons: the view and radar keys, R3, and the Vita TV controller layout's
 * shoulders and L3; window_item_cursor_held for the cursor). item_cursor = l keeps the word as the runtime gives it.
 */
extern int window_item_cursor_offered;        /* window.c: the Controls page offers the setting and its key */
extern int window_ext_offered;                /* window.c: the view / radar keys and the controller layout choice */
uint32_t window_ext_buttons(void);
int window_item_cursor_held(void);
static int psn_cursor_own(void) {
	static int v = 0; static uint64_t at = ~0ull;
	const uint64_t f = display_frames();
	if (f != at) { at = f; char s[8]; v = !strcmp(settings_str("item_cursor", "own", s, sizeof s), "own"); }
	return v;
}
/*
 * Direct Subpalette slots (controls phase 2, 2026-12-13). The HUD task fn_8192bed2 uses a slot through the PS TV path:
 * R2 pressed with r8 = the slot (2..11, loaded from the cursor's state HUD +0x1fc at 0x8192bf48) sends message 0x256
 * (the slot lights up), and R2 released sends 0x257 (0x8192c018 -> 0x8192c024 -> 0x8192c038), which uses it -- the same
 * press and release a touch makes, so a technique charges while the key is held. The gate stays the game's (r4: the
 * Subpalette is up), so nothing happens in a menu, a scene or a load. A slot key (window_slot_held: 0..9, keys 1-0 by
 * default) holds R2 in the word below while it is held; psn_slot_use (IHOOK after that ldr) gives r8 its slot from the
 * press until 3 frames after the release, so the game's own press and release edges both see it. No touch, no screen
 * position: it works wherever the HUD is drawn. The cell order is the page's (cell 0 = the right column's top).
 * The game counts the bottom row's cells from right to left (its slot 7 is the rightmost, 11 the leftmost; nova_menu.c's
 * page test sees the same order), our keys and labels from left to right: psn_slot_game turns one into the other
 * (issue 25: Left used R3's slot, Up used Down's, and the reverse).
 */
extern int window_slot_direct;
int window_slot_held(void);
static int psn_slot_active = -1;            /* the slot a key is using (0..9), -1 none */
static uint64_t psn_slot_up;                /* the frame its key was let go (0: still held) */
static uint32_t psn_slot_game(int s) { return (uint32_t)(s < 5 ? s : 14 - s) + 2; }   /* our slot 0..9 -> the game's 2..11 */
static void psn_slot_word(uint32_t *now) {
	const int h = window_slot_held(); const uint64_t f = display_frames();
	if (h >= 0 && (psn_slot_active < 0 || psn_slot_active == h)) { *now |= 0x200u; if (psn_slot_active < 0) psn_slot_up = 0; psn_slot_active = h; }
	else if (psn_slot_active >= 0 && !psn_slot_up) psn_slot_up = f ? f : 1;
	if (psn_slot_active >= 0 && psn_slot_up && f - psn_slot_up > 3) psn_slot_active = -1;
}
void recomp_ihook_psn_slot_use(Cpu *c, int reg) {
	const int s = psn_slot_active;
	if (s < 0 || reg != 8) return;
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_SLOT_TRACE") != 0;
	if (tr && c->r[8] != psn_slot_game(s)) fprintf(stderr, "    psn slot use: slot %d (r8 %u -> %u, %s; frame %llu)\n", s + 1, c->r[8], psn_slot_game(s), psn_slot_up ? "released" : "held", (unsigned long long)display_frames());
	c->r[8] = psn_slot_game(s);
}
void recomp_ihook_psn_cursor_pad(Cpu *c, int reg) {
	const uint32_t was = c->r[reg];
	uint32_t now = was;
	if (psn_cursor_own()) now = (was & ~0x300u) | (window_item_cursor_held() ? 0x100u : 0);   /* (L and R out, as a handheld) */
	now |= window_ext_buttons();
	psn_slot_word(&now);
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_L_TRACE") != 0;
	static uint32_t last;
	if (tr && (now ^ last) & 0x306) fprintf(stderr, "    psn cursor pad: %#x -> %#x (cursor %s, use %s, radar %s, view %s; frame %llu)\n", was & 0x306, now & 0x306,
	        now & 0x100 ? "down" : "up", now & 0x200 ? "down" : "up", now & 2 ? "down" : "up", now & 4 ? "down" : "up", (unsigned long long)display_frames());
	last = now; c->r[reg] = now;
}
static void psn_cursor_frame(void) { window_item_cursor_offered = 1; window_ext_offered = 1; window_slot_direct = 1; }
/*
 * A held direction in the menus above 30 fps (issues 9 and 29). The menus' input object (methods from fn_8190b870) repeats a
 * held button by counting frames: fn_8190b9ee adds 1 to the button's count (+0x38..) each frame it is held, and once that is
 * the first byte (+0x48, 8) the next frame reports a press and takes the second (+0x49, 2) off instead. So a list moves after
 * 8 frames and then every 3rd: after 267 ms and 10 rows a second at the Vita's 30 fps, 133 ms and 20 at 60, 33 ms and 80 at
 * 240. 133 ms is shorter than many presses of a button, so one press went down two rows. Both bytes are copied from the game's
 * settings (*0x82493e28, +0xc and +0xd) when a menu makes its object. Here, as the action dispatcher (fn_8196b874, its call
 * at 0x8196b9f8) is about to check an action of such an object (r9: the action's node, its callback at +0x18, the bound
 * method and object at +0x24), the first becomes as many frames as 267 ms are at every rate, the second as many as at 60.
 * At 30 both are the game's.
 */
static int psn_fps(void); static float psn_fps_avg; int display_frame_rate(void);
static void psn_menu_repeat(Cpu *c) {
	if (c->r[14] != 0x8196b9fdu || RD32(c->r[9] + 0x18) != 0x81b31ae1u) return;
	const uint32_t bound = RD32(c->r[9] + 0x24), cfg = RD32(0x82493e28u);
	if (!bound || !cfg || RD32(bound) != 0x8190b9efu) return;
	const uint32_t o = RD32(bound + 8); if (!o) return;
	const float k = psn_fps() < 0 || psn_fps_avg < 60 ? 1.0f : psn_fps_avg / 60;
	for (uint32_t i = 0; i < 2; i++) {
		const float w = i || display_frame_rate() < 60 ? k : 2 * k;   /* (the first wait: 30 fps's) */
		const int own = RD8(cfg + 0xc + i), v = (int)((own + i) * w + 0.5f) - (int)i;   /* (a repeat takes a frame of its own: 2 is every 3rd) */
		if (own && RD8(o + 0x48 + i) != (v > 255 ? 255 : v)) WR8(o + 0x48 + i, v > 255 ? 255 : v);
	}
}
void recomp_hook_psn_buttons_check(Cpu *c) {
	psn_menu_repeat(c);
	if (psn_trace_id != ~0u && c->r[14] == 0x8196b5ddu && c->r[1]) {   /* each action's button list once: count byte, then words */
		static uint32_t done[64]; static int nd; const uint32_t key = psn_trace_id << 24 ^ c->r[1]; int i;
		for (i = 0; i < nd && done[i] != key; i++) {}
		if (i == nd && nd < 64) { done[nd++] = key; char b[96]; int k = 0; const unsigned n = RD8(c->r[1]);
			for (unsigned j = 0; j < n && j < 8; j++) k += snprintf(b + k, sizeof b - k, " %u", RD32(c->r[1] + 4 + 4 * j));
			b[k] = 0; fprintf(stderr, "    psn action %#x's buttons (list %#x):%s\n", psn_trace_id, c->r[1], b); }
	}
	psn_trace_id = ~0u;
	if (psn_asked == 3 && c->r[14] == 0x8196b5ddu) psn_attack_list = c->r[1];
	if (c->r[1] == psn_attack_list && psn_attack_list) psn_play_frame = display_frames();
	if (c->r[1] && (c->r[1] == psn_confirm_list[0] || c->r[1] == psn_confirm_list[1])) psn_menu_frame = display_frames();
	if (psn_asked && psn_asked != 3 && c->r[14] == 0x8196b5ddu) {
		uint32_t *l = &psn_confirm_list[psn_asked - 0x16];
		if (*l != c->r[1]) { *l = c->r[1]; fprintf(stderr, "    psn confirm: action %#x's buttons at %#x (frame %llu)\n", psn_asked, *l, (unsigned long long)display_frames()); }
	}
	psn_asked = 0;
	{	/* RECOMP_PSN_LIST_COUNT=1: each second, how often each button list was checked, and from where (the two paths' lr) */
		static int on = -1; if (on < 0) on = getenv("RECOMP_PSN_LIST_COUNT") != 0;
		static uint32_t key[32]; static unsigned cnt[32]; static int n; static uint64_t sec;
		if (on) { const uint64_t f = display_frames() / 60;
			if (f != sec) { char b[1200]; int k = 0; for (int i = 0; i < n && k < 1100; i++) k += snprintf(b + k, sizeof b - k, " %x/%x:%u", key[i] >> 8 << 8 >> 8, key[i] & 0xff, cnt[i]);
				b[k] = 0; fprintf(stderr, "    psn lists second %llu (confirm %#x back %#x attack %#x):%s\n", (unsigned long long)sec, psn_confirm_list[0], psn_confirm_list[1], psn_attack_list, b); n = 0; sec = f; }
			const uint32_t kk = (c->r[1] & 0xffffff) << 8 | (c->r[14] & 0xff); int i;
			for (i = 0; i < n && key[i] != kk; i++) {}
			if (i == n && n < 32) { key[n] = kk; cnt[n++] = 0; }
			if (i < n) cnt[i]++; } }
	const uint32_t a = psn_confirm_list[0], b = psn_confirm_list[1];
	if (!a || !b || (c->r[1] != a && c->r[1] != b) || !psn_confirm_cross()) return;
	c->r[1] = c->r[1] == a ? b : a;
}

/*
 * Keys for the item slots (the F10 Controls page's Item slot 1-10, keys 1-9 and 0 by default; window.c window_slot_pos).
 * Nova uses an item or a skill when you touch its icon on the Subpalette (its tutorials: "Touch an icon to use the item
 * or skill assigned to it"): five slots down the right edge, five along the bottom, three Subpalettes switched with
 * buttons. Each key taps its slot: 1-5 the right column top to bottom (the first holds the Monomate the game starts you
 * with), 6-0 the bottom row left to right. The slots were measured on the HUD at 960x544 (right column x 929, y 190 245
 * 300 357 412; bottom row y 512, x 598 653 708 763 818); taps are in the panel's points (twice that).
 * A tap is taken only while you play: Attack 1's buttons (action 3's list, learned in psn_buttons_check) are checked every
 * frame the field is up, and the menus' Confirm and Back buttons are checked every frame a menu or prompt is up and never
 * in the field (RECOMP_PSN_LIST_COUNT=1, 2026-12-07). A key pressed outside play does nothing.
 */
extern int (*window_slot_pos)(int slot, int *x, int *y);
int psn_field_up(void) { return psn_play_frame && display_frames() - psn_play_frame <= 4; }   /* the field takes the buttons (widescreen.c) */
static int psn_in_play(void) { const uint64_t f = display_frames(); return f - psn_play_frame <= 4 && f - psn_menu_frame > 4; }
static int psn_slot_pos(int slot, int *x, int *y) {
	static const short sx[10] = {1858, 1858, 1858, 1858, 1858, 1196, 1306, 1416, 1526, 1636};
	static const short sy[10] = {380, 490, 600, 714, 824, 1024, 1024, 1024, 1024, 1024};
	if (slot < 0 || slot > 9) return 0;
	*x = sx[slot]; *y = sy[slot];
	return psn_in_play();
}
/* in play or not (psn_slot_pos's test), each second: the slot keys' trace */
static void psn_slot_frame(void) {
	window_slot_pos = psn_slot_pos;
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_SLOT_TRACE") != 0;
	const uint64_t f = display_frames();
	if (tr && f % 60 == 0) fprintf(stderr, "    psn slot: frame %llu %s\n", (unsigned long long)f, psn_in_play() ? "in play" : "not in play");
}

/*
 * 60 fps (2026-11-19; docs/psnova/frame-rate.md). The engine is built for 60: its vsync
 * object T = *0x82474314 is constructed with T+0xcc = 60 (fn_81a242bc), and the frame limiter fn_81a24692 waits
 * uidiv(60, T+0xcc) vblanks. One boot-time function, fn_8178c3e4, sets this game to 30 (`movs r1,#0x1e; str.w r1,
 * [r0,#0xcc]` at 0x8178c5f2) and its cloth/physics step 0x82474334 to 1/31 (0x3d042108; the data default is 0.016,
 * 0x3c83126f). Game time comes from measured vblanks (T+0x8c, 1/count, seconds), so nothing runs double speed.
 * psn_frame_rate, at the entry of the per-frame task fn_81a7756c (the limiter's only caller, at 0x81a775b6): with the
 * frame_rate setting at 60 it writes 60 and 0.016; switched back to 30, it restores the game's own 30 and 1/31. It reads
 * the setting every frame, so the F10 menu (or RECOMP_FRAME_RATE / RECOMP_FRAME_RATE_FROM) applies at once. At 30, until
 * a switch, it writes nothing: the game's own code runs untouched.
 */
/*
 * Above 60 fps (2026-12-12): with the frame_rate setting above 60 (the F10 Display page offers 120, 144, 165, 240 and
 * Unlimited for this game: RUN_ENV RECOMP_FPS_MAX) the game's own step runs that many times a second, or as fast as it
 * goes; at 60 and below nothing here changes. RECOMP_PSN_FPS=<R|0> overrides the setting for tests. The game's limiter
 * fn_81a24692 waits uidiv(60, T+0xcc) whole 60 Hz vblanks, which is 0 above 60. Three IHOOKs in it, and the rest stays:
 * - psn_fps_wait, after its uidiv (`bl` at 0x81a246c4, the per-frame call's path only): the interval becomes 0, so the
 *   game's own wait returns at once (it still posts the renderer's command 0xa), and the host sleeps to the next 1/R
 *   slot instead. The overlay's pause holds the game here, as the vblank waits do.
 * - psn_fps_once, after `movs r0, #1` at 0x81a246fc: that 1 is the final wait's 5th argument (fn_81a24408's [sp]): with it
 *   the wait first registers with the vsync object's tick list (fn_81acda22) and sleeps to the next 60 Hz vblank whatever
 *   the target, so every frame took at least one vblank. 0 skips that.
 * - psn_fps_dt, after the vdiv at 0x81a24762 that makes +0xb0 (elapsed vblanks / 59.94): the real seconds since the
 *   last frame instead. Elapsed (+0x8c) stays the real 60 Hz vblank count, 0 or 1 a frame at 120, so everything that
 *   counts vblanks (timers, the x1/30 and x0.5 accumulators) keeps 60 a second without a patch of its own.
 * psn_frame_rate (below) writes T+0xcc = R (the 1/fps "fixed" animation mode) and keeps the cloth step 0x82474334 at 0.016 (60's),
 * and asks the display to present each flip without waiting for a 60 Hz edge (display_set_present_free).
 */
int overlay_game_paused(void); int sched_block_begin(void); void sched_block_end(void); void display_set_present_free(int on); int display_frame_rate(void);
static uint64_t psn_now_us(void);   /* (below, with the job-idle yield) */
static int psn_fps(void) {   /* -1 off (60 and below), 0 unlimited, else the rate */
	/* RECOMP_PSN_FPS=<R|0> wins (a test switch; RECOMP_PSN_FPS_FROM=<frame>: off until that presented frame, for a route's
	 * frame-keyed inputs). Otherwise the frame rate display.c resolves (the F10 Display page's frame_rate setting,
	 * RECOMP_FRAME_RATE, RECOMP_FRAME_RATE_AT for a run that switches it live): above 60 is the
	 * rate, 1000 or more is Unlimited. Read once a presented frame, so a change in the menu applies at once. */
	static int v = -2; static long from;
	if (v == -2) { const char *e = getenv("RECOMP_PSN_FPS"); v = e && *e ? atoi(e) : -3; if (v > 1000) v = 1000; if (v > 0 && v <= 60) v = -1; if (v < -1 && v != -3) v = -1;
	               e = getenv("RECOMP_PSN_FPS_FROM"); from = e && *e ? atol(e) : 0; }
	if (v != -3) return from && display_frames() < (uint64_t)from ? -1 : v;
	static uint64_t at = ~0ull; static int s = -1; const uint64_t f = display_frames();
	if (f != at) {
		at = f; const int r = display_frame_rate();   /* (the setting, RECOMP_FRAME_RATE, RECOMP_FRAME_RATE_AT -- display.c) */
		s = r >= 1000 ? 0 : r > 60 ? r : -1;
	}
	return s;
}
static void psn_sleep_until(uint64_t at) {   /* half of what is left, over and over, then a yield poll for the last 200 us (display.c vb_sleep_until) */
	int b = sched_block_begin();
	for (;;) { uint64_t t = psn_now_us(); if (t >= at) break; uint64_t left = at - t; if (left > 200) usleep((useconds_t)(left / 2)); else sched_yield(); }
	if (b) sched_block_end();
}
static int psn_ticks;                     /* the whole 60 Hz frames that ended with it (psn_count) */
static float psn_fps_dt_s = 1.0f / 60;   /* the real seconds of the frame the limiter just ended (psn_fps_dt) */
static int psn_fps_armed;                  /* psn_fps_wait ran in this call of the limiter */
static float psn_fps_avg = 60;             /* frames a second, smoothed (unlimited's T+0xcc) */
void recomp_ihook_psn_fps_wait(Cpu *c, int reg) {
	(void)reg;
	const int r = psn_fps(); if (r < 0) return;
	c->r[0] = 0;   /* the interval: the game's wait for target = last returns at once */
	static uint64_t next, prev;
	if (r > 0) {
		const uint64_t period = 1000000u / (uint64_t)r, t = psn_now_us();
		next = next && t < next + period ? next + period : t + 0;   /* the next slot on the grid; a late frame restarts it from now */
		if (next > t) psn_sleep_until(next);
	}
	if (overlay_game_paused()) { int b = sched_block_begin(); while (overlay_game_paused()) usleep(2000); if (b) sched_block_end(); prev = 0; }
	const uint64_t now = psn_now_us();
	if (prev && now - prev > 250000) prev = 0;   /* (the first frame after a switch, a load or a pause: one nominal step, not the gap) */
	float dt = prev ? (now - prev) / 1e6f : (r > 0 ? 1.0f / r : 1.0f / 60);
	if (dt > 1.0f) dt = 1.0f; if (dt < 0.0005f) dt = 0.0005f;   /* (the game clamps elapsed at 60 vblanks: 1 s) */
	prev = now; psn_fps_dt_s = dt; psn_fps_armed = 1;
	static float part; part += 60 * dt; psn_ticks = (int)part; part -= psn_ticks;
	psn_fps_avg += (1.0f / dt - psn_fps_avg) * 0.05f;
}
void recomp_ihook_psn_fps_once(Cpu *c, int reg) {   /* after `movs r0, #1` at 0x81a246fc: the final wait's 5th argument ([sp]), "wait for the next vblank first", becomes 0 */
	if (psn_fps_armed && reg >= 0) c->r[reg] = 0;
}
void recomp_ihook_psn_fps_dt(Cpu *c, int reg) {
	(void)reg;
	if (!psn_fps_armed) return;
	psn_fps_armed = 0;
	c->vfp.f[0] = psn_fps_dt_s;   /* stored to +0xb0 next */
}
/*
 * The controller above 60 fps (issue 4: the right stick stopped turning the camera at 240). The pad device keeps two
 * buffers, 40 bytes each at +0x30: held buttons +0x30, the held buttons before +0x32, the events since the game last
 * looked +0x34..+0x3d (pressed, released, ...), the sticks +0x3e..+0x45 and as floats +0x48..+0x57. Its sample
 * (fn_81b1c958) fills the back one, the input task's swap (fn_81b1a2bc) makes it the front, and once the game has read
 * the front, fn_81b1a284 (vtable +0x2c) zeroes all of it. At 60 a sample comes every frame. Above that the input task
 * runs about every other frame at 240 (2026-12-14: the front's right stick read 1, 0, 1, 0 frame by frame with the stick
 * held), so every other frame the game saw a centred stick and nothing held (the camera's turns in 86 frames: 180: 28-32,
 * 220: 9, 240: about 2).
 * psn_pad_clear, before fn_81b1a284 above 60 fps: clear the events only (a press still counts once) and keep what is
 * held and where the sticks are until the next sample. At 60 and below the game's own clear runs.
 */
int recomp_phook_psn_pad_clear(Cpu *c) {
	if (psn_fps() < 0) return 0;
	const uint32_t o = c->r[0], b = o + 0x28u * RD32(o + 0x80);   /* the front buffer (at +0x30 from here) */
	WR32(b + 0x34, 0); WR32(b + 0x38, 0); WR16(b + 0x3c, 0);
	WR8(o + 0x13, 0);
	return 1;   /* on to its `bx lr` */
}
/*
 * The halves must agree (issue 4: at 240 the game kept following a direction the stick had left). Keeping the sticks in the
 * half the game has read leaves it with an older sample: the input task fills only the other one, about every other frame at
 * 240, so with two swaps to a sample one half was never filled again, and the game read the new and the old direction in turn.
 * psn_pad_flip, in the swap (fn_81b1a2bc, before 0x81b1a390) with the pad's lock still held and +0x80 already the new front:
 * both halves get the newest sample's sticks. The front has it when a sample came since the last swap (its time at +0xe8,
 * written under the same lock, changed); otherwise the other half, the front until now, does. The buttons held are copied by
 * the game itself, and the events stay with the half they came in.
 * RECOMP_PSN_PAD_TRACE=1: each change of what the game reads (left x y, right x y).
 */
int recomp_phook_psn_pad_flip(Cpu *c) {
	static struct { uint32_t dev, x, y; uint64_t ts; } seen[4];
	const uint32_t o = c->r[7]; int i = 0;
	while (i < 3 && seen[i].dev && seen[i].dev != o) i++;
	if (seen[i].dev != o) { memset(&seen[i], 0, sizeof seen[i]); seen[i].dev = o; }
	const uint64_t ts = RD32(o + 0xe8) | (uint64_t)RD32(o + 0xec) << 32;
	const uint32_t f = o + 0x30 + 0x28u * RD32(o + 0x80), b = o + 0x30 + 0x28u * (RD32(o + 0x80) ^ 1);
	static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_PSN_PAD_SYNC"); on = !e || *e != '0'; }   /* 0: as before, to compare */
	if (on && psn_fps() >= 0) {
		if (ts != seen[i].ts) memcpy(G(b + 0xe), G(f + 0xe), 0x28 - 0xe);
		else memcpy(G(f + 0xe), G(b + 0xe), 0x28 - 0xe);
	}
	seen[i].ts = ts;
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_PAD_TRACE") != 0;
	if (tr) {
		const uint32_t x = RD16(f + 0xe) | (uint32_t)RD16(f + 0x10) << 16, y = RD16(f + 0x12) | (uint32_t)RD16(f + 0x14) << 16;
		if (x != seen[i].x || y != seen[i].y) fprintf(stderr, "    psn pad: frame %llu left %d %d right %d %d\n", (unsigned long long)display_frames(), (int16_t)x, (int16_t)(x >> 16), (int16_t)y, (int16_t)(y >> 16));
		seen[i].x = x; seen[i].y = y;
	}
	return 0;
}
/*
 * The camera's turn above 60 fps (issue 4, once the stick held steady: at 240 the camera turned 4 times as fast). The
 * camera's input stages, Normal (fn_8188385e, camera vtable 0x82416e58), over the shoulder (fn_816c5580, 0x8240c7bc)
 * and the base camera's own (fn_81115290, through fn_811165a0, which two other cameras keep: vtables at 0x82405bf0 and
 * 0x82405e00), take the frame's step in s0 and clamp it to 2..6 (s16), then scale everything by it: the turn's speed up
 * and down and the angle added to yaw and pitch (speed * s16 / 60, in degrees). A 60 fps frame gets 2, and so did every
 * frame above 60: the same turn per frame.
 * psn_cam_step, before the first instruction after the clamp (0x818838ba / 0x816c55f0 / 0x811152ec, where both of the
 * clamp's paths meet), above 60 fps: s16 = 2 * 60 * the frame's real seconds, at most 6, so the camera turns as fast in
 * real time as at 60. RECOMP_PSN_CAM_TRACE=1 logs the camera (r4, its vtable), its yaw (Normal: r4 + 0x180, radians) and
 * the step every 120th call, =2 every call.
 */
int recomp_phook_psn_cam_step(Cpu *c) {
	static int tr = -1; static unsigned n;
	if (tr < 0) { const char *e = getenv("RECOMP_PSN_CAM_TRACE"); tr = e ? atoi(e) : 0; }
	const float was = c->vfp.f[16];
	if (psn_fps() >= 0) {
		float s = 120.0f * psn_fps_dt_s;
		if (!(s > 0)) s = 2.0f;
		c->vfp.f[16] = s < 6.0f ? s : 6.0f;
	}
	if (tr && (tr > 1 || n++ % 120 == 0))
		fprintf(stderr, "    psn cam: frame %llu cam %#x vt %#x yaw %.4f step %.3f -> %.3f (dt %.4f s)\n", (unsigned long long)display_frames(),
		        c->r[4], RD32(c->r[4]), rdf(c->r[4] + 0x180u), was, c->vfp.f[16], psn_fps_dt_s);
	return 0;
}
/*
 * Hair above 60 fps (issues 9 and 15: long hair flails and never comes to rest). The chain solver is made for one step a
 * 60 Hz frame. Its springs pull a fixed part of the way each step; for a step shorter than 10.7 ms it weakens that pull, and
 * above 125 fps it turns each point past its place, so from about 130 fps a chain standing still swings by 300-900 degrees a second.
 * Two functions a frame do all of it (the manager's list at +0x20): fn_81ad0fb0 stores each chain's seconds at +0x1c and gives
 * those above 1e-6 their animated bones (fn_81a2f8b0) and a job for the step; fn_81ad1766 then writes every chain's points
 * back to its bones (fn_81a2f6d0). A chain with +0x8f set does the same by itself in fn_81a30224. The points' place
 * (+0xf0), turn (+0x100) and size (+0x110) are relative to the bone above, so a chain that is written back without a step still follows
 * the head.
 * - psn_hair_dt, psn_hair_dt_own (before 0x81ad0ff8, s0; before 0x81a302a8, s16): above 60 fps the frame's seconds are
 *   collected, and given to the chain once they make the frame nearest to 1/60; the frames between get 0, the game's own
 *   way for a frame without time. A chain that has just come (or was not run for a few frames) starts with a step of 1/60. The fixed
 *   mode after a jump (+0x98 = 1) takes 1/60 a step, as at 60, not 1 / T+0xcc; psn_hair_warm (before 0x81a304cc, s17) too.
 * - psn_hair_out, psn_hair_out_own (before the calls of fn_81a2f6d0 at 0x81ad178a, 0x81a302d0 and 0x81a30308): what is
 *   written goes from the step before the last one to the last one in the frames until the next, so the hair moves in every
 *   frame. It is behind by less than one step; the step itself begins from the solver's own result.
 * RECOMP_PSN_HAIR=0: a step every frame, as 0.3.0. RECOMP_PSN_HAIR_TRACE=<file>: every chain's steps, with its first and last point.
 */
enum { PSN_HAIR_CHAINS = 128, PSN_HAIR_POINTS = 48 };
typedef struct { uint32_t chain, points; int n, fresh, have, step; uint64_t frame; float acc, len, dt, since, prev[PSN_HAIR_POINTS][12], cur[PSN_HAIR_POINTS][12], out[PSN_HAIR_POINTS][12]; } PsnHair;
static PsnHair psn_hair[PSN_HAIR_CHAINS];
static int psn_hair_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_PSN_HAIR"); v = !e || *e != '0'; } return v && psn_fps() >= 0; }
static pthread_mutex_t psn_hair_mx = PTHREAD_MUTEX_INITIALIZER;   /* (the search only: the game runs several managers at once, and a chain belongs to one) */
static PsnHair *psn_hair_find(uint32_t o) {
	PsnHair *old = &psn_hair[0];
	for (int i = 0; i < PSN_HAIR_CHAINS; i++) {
		if (psn_hair[i].chain == o) return &psn_hair[i];
		if (psn_hair[i].frame < old->frame) old = &psn_hair[i];
	}
	if (old->chain && display_frames() - old->frame < 4) return 0;
	memset(old, 0, offsetof(PsnHair, prev)); old->chain = o; old->fresh = 1; old->frame = display_frames();   /* (taken now: another thread may look for one before this one runs its chain) */
	return old;
}
static PsnHair *psn_hair_of(uint32_t o) {   /* the chain's own record, or the one longest unused; 0 when all are in use */
	pthread_mutex_lock(&psn_hair_mx); PsnHair *h = psn_hair_find(o); pthread_mutex_unlock(&psn_hair_mx);
	return h;
}
static float psn_hair_time(uint32_t o, float dt) {   /* the seconds this chain steps this frame; 0: none */
	const float step = 1.0f / 60; const uint64_t f = display_frames(); const uint32_t p = RD32(o + 0x4c); const int n = (int16_t)RD16(o + 0x40);
	if (!psn_hair_on()) return dt;
	PsnHair *h = psn_hair_of(o); if (!h) return dt;
	const int fresh = h->fresh || f - h->frame > 3 || h->points != p || h->n != n;
	h->frame = f; h->points = p; h->n = n; h->step = h->fresh = 0;
	if (fresh) h->have = 0;
	if (RD32(o + 0x98) == 1) { h->have = 0; h->acc = 0; h->step = 1; h->dt = h->len = step; return step; }
	if (!(dt > 1e-6f)) return dt;
	h->dt = dt; h->acc += dt;
	if (!fresh && h->acc + dt * 0.5f < step) { h->since += dt; return 0; }
	if (h->have) for (int i = 0; i < n; i++) {   /* the solver's own result again, also in a bone the animation has not set since */
		const uint32_t q = p + 0x190u * (uint32_t)i, b = RD32(q + 0x180);
		memcpy(G(q + 0xf0), h->cur[i], 48);
		if (!b) continue;
		if (!memcmp(G(b + 0x50), h->out[i], 16)) memcpy(G(b + 0x50), h->cur[i], 16);
		if (!memcmp(G(b + 0x60), h->out[i] + 4, 16)) memcpy(G(b + 0x60), h->cur[i] + 4, 16);
	}
	dt = fresh ? step : h->acc;
	h->acc = 0; h->since = 0; h->len = dt; h->step = 1;
	return dt;
}
static void psn_hair_write(uint32_t o) {
	static FILE *tr; static int on = -1;
	if (on < 0) { const char *e = getenv("RECOMP_PSN_HAIR_TRACE"); tr = e && *e ? fopen(e, "w") : 0; on = tr != 0; if (tr) fprintf(tr, "us,frame,chain,lr,points,count,steps,k,dt,x0,y0,z0,x1,y1,z1,vx,vy,vz,turns\n"); }
	const uint32_t p = RD32(o + 0x4c); const int n = (int16_t)RD16(o + 0x40);
	PsnHair *h = 0;
	if (psn_hair_on() && n > 0 && n <= PSN_HAIR_POINTS && (h = psn_hair_of(o)) && h->points == p && h->n == n && (h->step || h->have)) {
		if (h->step) {
			if (h->have) memcpy(h->prev, h->cur, 48u * (unsigned)n);
			for (int i = 0; i < n; i++) memcpy(h->cur[i], G(p + 0x190u * (uint32_t)i + 0xf0), 48);
			if (!h->have) memcpy(h->prev, h->cur, 48u * (unsigned)n);
			h->have = 1;
		}
		float t = h->len > 0 ? (h->since + h->dt) / h->len : 1; if (t > 0.999f) t = 1;
		for (int i = 0; i < n; i++) {
			const float *a = h->prev[i], *b = h->cur[i]; float *w = h->out[i];
			if (t == 1) memcpy(w, b, 48);
			else {
				const float sign = a[4] * b[4] + a[5] * b[5] + a[6] * b[6] + a[7] * b[7] < 0 ? -1.0f : 1.0f;
				for (int k = 0; k < 12; k++) w[k] = a[k] + (b[k] * (k >= 4 && k < 8 ? sign : 1.0f) - a[k]) * t;
				const float l = sqrtf(w[4] * w[4] + w[5] * w[5] + w[6] * w[6] + w[7] * w[7]);
				if (l > 0.001f) for (int k = 4; k < 8; k++) w[k] /= l; else memcpy(w + 4, b + 4, 16);
			}
			memcpy(G(p + 0x190u * (uint32_t)i + 0xf0), w, 48);
		}
	}
	if (tr && n > 0 && p) {
		static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&mx);   /* (x y z: the solver's points, new only in a step; turns: every joint's as written) */
		const uint32_t q = p + 0x190u * (uint32_t)(n - 1);
		fprintf(tr, "%llu,%llu,%x,%d,%d,%d,%d,1,%.6f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.4f,%.4f,%.4f,", (unsigned long long)psn_now_us(), (unsigned long long)display_frames(), o, h ? h->have : -1, n,
		        (int)RD32(o + 0x9c), h ? h->step : 1, h && h->step ? h->len : rdf(o + 0x1c), rdf(p + 0x10), rdf(p + 0x14), rdf(p + 0x18), rdf(q + 0x10), rdf(q + 0x14), rdf(q + 0x18), rdf(q + 0x50), rdf(q + 0x54), rdf(q + 0x58));
		for (int i = 0; i < 4 * n; i++) fprintf(tr, "%.7f%c", rdf(p + 0x190u * (uint32_t)(i / 4) + 0x100 + 4u * (uint32_t)(i % 4)), i == 4 * n - 1 ? '\n' : ' ');
		pthread_mutex_unlock(&mx);
	}
	if (h) h->step = 0;
}
int recomp_phook_psn_hair_dt(Cpu *c) { c->vfp.f[0] = psn_hair_time(c->r[5], c->vfp.f[0]); return 0; }
int recomp_phook_psn_hair_dt_own(Cpu *c) { c->vfp.f[16] = psn_hair_time(c->r[6], c->vfp.f[16]); return 0; }
int recomp_phook_psn_hair_warm(Cpu *c) { if (psn_hair_on()) c->vfp.f[17] = 1.0f / 60; return 0; }
int recomp_phook_psn_hair_out(Cpu *c) { psn_hair_write(c->r[5]); return 0; }
int recomp_phook_psn_hair_out_own(Cpu *c) { psn_hair_write(c->r[6]); return 0; }
/*
 * Heads, camera pans and picture moves above 60 fps (issue 15: heads turn slowly like a doll's, and scenes stand still for up to
 * a minute). Five functions move something in whole 60 Hz steps, and get their number from the frame's step as
 * (int)(s0 + 0.5): 2 at 30 fps, 1 at 60, but 0 as soon as a frame is shorter than 8.3 ms. Above 120 fps nothing moved but in a
 * late frame, and a scene that waits for the turn (WaitCharacterLookDirection) or the pan (WaitCameraMove) waited with it;
 * between 60 and 120 fps it moved too fast.
 * - A head's turn: fn_81434774 to a direction, fn_814343be to a target, fn_81433bca back (r0 = the character, +0x4b0 the most
 *   and +0x4bc the last step, +0x4c0 what is left of the turn, 1 to 0). psn_look_step, before each: the frame's step is
 *   collected, and the whole steps in it are given. psn_look_draw, before what is left (s0) is turned into the head's
 *   rotation (0x81434938, 0x81434546, 0x81433d08; r4 = the character): a place between the last two steps, so that the head
 *   moves in every frame.
 * - A camera's place, target and zoom (fn_813fdf88) and a picture's place (fn_813f5698; r1 = the move: +0x34 its speeding up and
 *   +0x38 slowing down a step, +0x3c the most and +0x40 the last step): psn_move_in, before each, gives it one step as long as
 *   the frame, the speeds and what they change by scaled to that; psn_move_out, at its end (r6), puts them back.
 * At 60 fps and below nothing here changes. RECOMP_PSN_TURN=0: as 0.3.0.
 */
static int psn_turn_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_PSN_TURN"); v = !e || *e != '0'; } return v && psn_fps() >= 0; }
static struct { uint32_t o; uint64_t frame; float acc; } psn_look[64];
static pthread_mutex_t psn_look_mx = PTHREAD_MUTEX_INITIALIZER;
int recomp_phook_psn_look_step(Cpu *c) {
	const float dt = c->vfp.f[0]; if (!psn_turn_on() || !(dt > 0.001f)) return 0;
	const uint32_t o = c->r[0]; const uint64_t f = display_frames(); int k = 0, old = 0;
	pthread_mutex_lock(&psn_look_mx);
	for (; k < 64 && psn_look[k].o != o; k++) if (psn_look[k].frame < psn_look[old].frame) old = k;
	if (k == 64) { k = old; psn_look[k].o = o; psn_look[k].frame = 0; }
	if (f - psn_look[k].frame > 3) psn_look[k].acc = 1 - dt;   /* a turn that begins takes its first step at once */
	psn_look[k].frame = f; psn_look[k].acc += dt;
	const int n = (int)(psn_look[k].acc + 0.001f); psn_look[k].acc -= n; if (psn_look[k].acc < 0) psn_look[k].acc = 0;
	pthread_mutex_unlock(&psn_look_mx);
	c->vfp.f[0] = (float)n;
	return 0;
}
int recomp_phook_psn_look_draw(Cpu *c) {
	const float left = c->vfp.f[0]; if (!(left > 0) || !psn_turn_on()) return 0;
	const uint32_t o = c->r[4]; float acc = 1;
	pthread_mutex_lock(&psn_look_mx);
	for (int k = 0; k < 64; k++) if (psn_look[k].o == o) { acc = psn_look[k].acc; break; }
	pthread_mutex_unlock(&psn_look_mx);
	const float v = left + rdf(o + 0x4bc) * (1 - acc); c->vfp.f[0] = v < 1 ? v : 1;
	return 0;
}
static __thread struct { uint32_t o; float k, was[4], set; } psn_move;   /* +0x34 +0x38 +0x3c +0x40 */
int recomp_phook_psn_move_in(Cpu *c) {
	const float dt = c->vfp.f[0]; const uint32_t o = c->r[1];
	psn_move.o = 0;
	if (!psn_turn_on() || !(dt > 0.001f) || RD32(o + 0x4c) != 1) return 0;   /* (0: it begins with this frame, 2: done) */
	const int n = dt < 1.5f ? 1 : (int)(dt + 0.5f); const float k = dt / n;
	for (int i = 0; i < 4; i++) { const uint32_t a = o + 0x34 + 4u * (uint32_t)i; psn_move.was[i] = rdf(a); wrf(a, psn_move.was[i] * (i < 2 ? k * k : k)); }
	psn_move.set = rdf(o + 0x40); psn_move.k = k; psn_move.o = o;
	c->vfp.f[0] = (float)n;
	return 0;
}
int recomp_phook_psn_move_out(Cpu *c) {
	const uint32_t o = c->r[6]; if (!psn_move.o || psn_move.o != o) return 0;
	psn_move.o = 0;
	const float v = rdf(o + 0x40);
	for (int i = 0; i < 3; i++) wrf(o + 0x34 + 4u * (uint32_t)i, psn_move.was[i]);
	wrf(o + 0x40, v == psn_move.set ? psn_move.was[3] : v / psn_move.k);
	return 0;
}
/*
 * Counters above 60 fps. Five places count 60 Hz frames in a whole number, as (int)(counter + the frame's step): above 60 fps
 * the step is under 1, the sum is cut back to what it was, and the counter never moves. What waits for them never comes:
 * - a computer-controlled character that does not get ahead looks for another way (fn_811a245a, fn_8171a972: every so many
 *   frames they check how far it has come): it ran against the wall for good;
 * - a character that is held up for 300 frames is let go (fn_81855bea; there the counter also fell too fast);
 * - the giant enemies' laser (ActionCommandGigaLazer, fn_8100df16: the delay before each of its rays) and blast
 *   (ActionCommandGigantesBlast..., fn_81d50cf0: the CheckSpan between two looks for its target).
 * Before the sum (s0) is cut, above 60 fps, the whole 60 Hz frames that ended with this frame are added instead of the step
 * (psn_ticks, from the limiter's real seconds): psn_count at 0x811a24e4, 0x8171aa3a and 0x8100df70 (s16 = the step),
 * psn_count_held at 0x81855cd6 and 0x818562b6 (s16 = the counter), psn_count_span at 0x81d50d0a (s2 = the counter).
 * RECOMP_PSN_COUNT=0: as 0.3.0; RECOMP_PSN_COUNT_TRACE=1 logs every step of every counter.
 */
static void psn_count(Cpu *c, float at) {
	static int on = -1, tr;
	if (on < 0) { const char *e = getenv("RECOMP_PSN_COUNT"); tr = getenv("RECOMP_PSN_COUNT_TRACE") != 0; on = !e || *e != '0'; }
	const float dt = c->vfp.f[0] - at, len = dt < 0 ? -dt : dt;
	if (on && psn_fps() >= 0) c->vfp.f[0] = at + (len > 30 * psn_fps_dt_s ? (dt < 0 ? -psn_ticks : psn_ticks) : 0);   /* (a step under half the frame's: time runs slower or stands still) */
	if (tr) fprintf(stderr, "    psn count: frame %llu at %#x: %.0f %+.3f -> %.3f\n", (unsigned long long)display_frames(), c->r[14], at, dt, c->vfp.f[0]);
}
int recomp_phook_psn_count(Cpu *c) { psn_count(c, (float)(int)(c->vfp.f[0] - c->vfp.f[16] + 0.5f)); return 0; }
int recomp_phook_psn_count_held(Cpu *c) { psn_count(c, c->vfp.f[16]); return 0; }
int recomp_phook_psn_count_span(Cpu *c) { psn_count(c, c->vfp.f[2]); return 0; }
/*
 * A load that never ends (issues 19 and 39). A load makes the characters' textures: fn_812539ca steps 22
 * parts a character, each through its file, its draws, its thread that packs the picture (fn_81465434) and the hand-over,
 * and the load goes on once all are done (fn_81134688). psn_bake (before 0x812539e4; r5 = the character's maker, parts from
 * [r5 + 8] + 8, 0x5e8 bytes each) says once a minute, five times at most, which parts a load still waits for:
 * step (+8), its file's step and flags ([+0xc] + 0xc, 0x20, 0x21, 0x22), its thread's started and done ([+0x554] + 0x1d, 0x1e).
 * RECOMP_PSN_BAKE_TRACE=1: every change of a part's step.
 * The cause (12-27; both reports are from processors with four threads): fn_81465434 lets the thread go (0x81465500) and only
 * then writes "not done" and "started" (0x81465504, 0x81465508). On the Vita that thread has the lowest priority there is
 * (191), so the game's own thread always comes first. Here all threads run alike: on a busy processor the thread can end
 * before those two writes, its "done" is written over, and step 4 waits for good. (Issue 19's log counts 21 waits for a
 * thread's end; a good load has 23, one with all seven parts stuck 16, the other thread calls alike: two of the seven were lost.)
 * A part whose thread is started, not done, and was already gone at the last look gets its "done" back. The job is made with
 * "not done", so nothing needs that late write.
 * RECOMP_PSN_BAKE_FIX=0: as 0.3.5.
 */
int kernel_thread_gone(uint32_t uid);   /* kernel.c */
int recomp_phook_psn_bake(Cpu *c) {
	static struct { uint32_t o; uint64_t since, said, last; int n; uint8_t step[22]; uint32_t gone[22]; } seen[16];   /* last: the game asks every frame while it waits; after a gap it is another load */
	static int tr = -1, fix; if (tr < 0) { const char *e = getenv("RECOMP_PSN_BAKE_FIX"); tr = getenv("RECOMP_PSN_BAKE_TRACE") != 0; fix = !e || *e != '0'; }
	const uint32_t o = c->r[5], parts = RD32(o + 8); if (!parts) return 0;
	const uint64_t now = psn_now_us(); int k = 0, old = 0, left = 0;
	for (; k < 16 && seen[k].o != o; k++) if (seen[k].since < seen[old].since) old = k;
	if (k == 16) { k = old; memset(&seen[k], 0, sizeof seen[k]); seen[k].o = o; seen[k].since = now; }
	for (int i = 0; i < 22; i++) {
		const uint32_t p = parts + 8 + 0x5e8u * (uint32_t)i, step = RD32(p + 8), file = RD32(p + 0xc);
		left += (step != 0 && step != 6) || (step == 0 && file && RD8(p + 0x571) && !RD8(file + 0x20));
		if (tr && step != seen[k].step[i]) fprintf(stderr, "    psn bake: frame %llu: %x part %d step %d -> %u\n", (unsigned long long)display_frames(), o, i, seen[k].step[i], step);
		seen[k].step[i] = (uint8_t)step;
		const uint32_t job = RD32(p + 0x554), thread = job && RD8(job + 0x1d) && !RD8(job + 0x1e) ? RD32(job + 4) : 0;   /* (its thread's number: +8) */
		const uint32_t gone = thread && kernel_thread_gone(RD32(thread + 8)) ? job : 0;
		if (fix && gone && seen[k].gone[i] == job) {
			WR8(job + 0x1e, 1);
			fprintf(stderr, "    psn bake: frame %llu: part %d's thread ended before its start was noted; the load goes on\n", (unsigned long long)display_frames(), i);
		}
		seen[k].gone[i] = gone;
	}
	const int gap = now - seen[k].last > 2000000u; seen[k].last = now;
	if (!left || gap) { seen[k].since = seen[k].said = now; seen[k].n = 0; return 0; }
	if (seen[k].said < seen[k].since) seen[k].said = seen[k].since;
	if (now - seen[k].said < 60000000u || seen[k].n >= 5) return 0;
	seen[k].said = now; seen[k].n++;
	fprintf(stderr, "    psn bake: a character's textures have been waited for %llu s (%x, step %u):", (unsigned long long)((now - seen[k].since) / 1000000u), o, RD8(o + 0x10));
	for (int i = 0; i < 22; i++) {
		const uint32_t p = parts + 8 + 0x5e8u * (uint32_t)i, file = RD32(p + 0xc), job = RD32(p + 0x554);
		if (!seen[k].step[i] && !file) continue;
		fprintf(stderr, " part %d step %d", i, seen[k].step[i]);
		if (file) fprintf(stderr, " file %u %u%u%u", RD32(file + 0xc), RD8(file + 0x20), RD8(file + 0x21), RD8(file + 0x22));
		if (job) fprintf(stderr, " thread %u%u", RD8(job + 0x1d), RD8(job + 0x1e));
		fprintf(stderr, " %u%u;", RD8(p + 0x570), RD8(p + 0x571));
	}
	fprintf(stderr, "\n");
	return 0;
}
void psn_icons_frame(void);   /* buttons.c */
void psn_aspect_frame(void);  /* widescreen.c */
void psn_wheel_frame(void);   /* wheel.c */
void recomp_hook_psn_frame_rate(Cpu *c) {
	(void)c;
	psn_icons_frame();
	psn_slot_frame();
	psn_cursor_frame();
	psn_aspect_frame();
	psn_wheel_frame();
	static int last = 30;
	const int fps = psn_fps();
	int want = display_frame_rate_60() ? 60 : 30;
	if (fps >= 0) { want = fps > 0 ? fps : (int)(psn_fps_avg + 0.5f); if (want < 61) want = 61; display_set_present_free(1); }
	else display_set_present_free(0);   /* (back at 60 or 30: flips present at the 60 Hz edge again) */
	{	/* RECOMP_PSN_FPS_TRACE=1: every 300th frame, what the game's clock measured for the frame before (T+0x8c vblanks, T+0xb0 seconds) */
		static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_FPS_TRACE") != 0;
		static unsigned n; const uint32_t t0 = RD32(0x82474314u);
		if (tr && t0 && n++ % 300 == 0) { uint32_t s = RD32(t0 + 0xb0); float f; memcpy(&f, &s, 4);
			fprintf(stderr, "    psn clock: frame %llu target %u fps, last frame %u vblanks = %.4f s, step %.5f, avg %.1f fps\n", (unsigned long long)display_frames(), RD32(t0 + 0xcc), RD16(t0 + 0x8c), f, rdf(0x82474334u), psn_fps_avg); }
	}
	if (want == 30 && last == 30) return;
	const uint32_t t = RD32(0x82474314u);
	if (!t) return;
	WR32(t + 0xcc, (uint32_t)want);
	static uint32_t step60 = 0;   /* RECOMP_PSN_60_STEP=<hex float bits>: the step written at 60 instead of 0.016 (a test switch: 0x3d042108 keeps the game's 1/31) */
	if (!step60) { const char *e = getenv("RECOMP_PSN_60_STEP"); step60 = e && *e ? (uint32_t)strtoul(e, 0, 16) : 0x3c83126fu; if (!step60) step60 = 0x3c83126fu; }
	static float step_over = -1; if (step_over < 0) { const char *e = getenv("RECOMP_PSN_FPS_STEP"); step_over = e && *e ? (float)atof(e) : 0; }   /* (a test switch: the cloth step above 60, seconds) */
	if (want > 60) wrf(0x82474334u, step_over > 0 ? step_over : 0.016f);   /* above 60 (RECOMP_PSN_FPS): the 60 fps step. 0.96/R (the count kept at 1) made hair swing at
	                                                                         * 120/144 (Lutina standing: motion 1.05-1.23 against 0.74 at 60); 0.016 keeps it as at 60 (0.66). watch pass 12-12 */
	else WR32(0x82474334u, want == 60 ? step60 : 0x3d042108u);   /* 0.016 (the data default) / 1/31 (the game's 30 fps value) */
	if (want != last && (want <= 60 || last <= 60 || fps > 0)) fprintf(stderr, "    psn frame rate: %d fps (frame %llu)\n", want, (unsigned long long)display_frames());
	last = want;
}

/*
 * The abort after "Start the Game" (2026-11-18): an Aska worker calls fn_81b2a8bc, a std::map/set insert (MS STL:
 * "if (size >= max_size) _Xlength_error"; max_size 0x071c71c6 = 36-byte nodes), on a tree whose size field (+8) reads
 * >= 0x071c71c6, so the game aborts. psn_tree_insert (its entry) prints the tree and its caller when the size is that
 * large -- which call site (lr), the caller's callee-saved registers (the object the tree belongs to) and the memory
 * around the tree -- then the native chain. Costs one guest read per insert; prints only on the bad one.
 */
void recomp_hook_psn_tree_insert(Cpu *c) {
	uint32_t t = c->r[0];
	if (!t || RD32(t + 8) < 0x071c71c6u) return;
	static int shown;
	if (shown++ >= 2) return;
	fprintf(stderr, "    psn tree insert: tree %#x head %#x size %#x  r1 %#x r2 %#x [sp+0]=%#x lr %#x (frame %llu)\n", t, RD32(t + 4),
	        RD32(t + 8), c->r[1], c->r[2], RD32(c->r[13]), c->r[14], (unsigned long long)display_frames());
	fprintf(stderr, "    psn tree insert: r4 %#x r5 %#x r6 %#x r7 %#x r8 %#x r9 %#x r10 %#x r11 %#x sp %#x\n", c->r[4], c->r[5], c->r[6],
	        c->r[7], c->r[8], c->r[9], c->r[10], c->r[11], c->r[13]);
	for (int k = -0x40; k < 0x40; k += 16)
		fprintf(stderr, "    psn tree insert: %08x: %08x %08x %08x %08x\n", t + k, RD32(t + k), RD32(t + k + 4), RD32(t + k + 8), RD32(t + k + 12));
	plat_backtrace(stderr);
}


/*
 * Arabic right alignment (2026-11-19). Every UI text box
 * has an alignment at box+0x94 (0 left, 1 centre, 2 right) that the line-placement routine fn_81905ae0 reads at
 * 0x81905b10 (x = 0 / (box - line) / 2 / box - line); most boxes have no Align in their .crbpj and stay left. Our encoder
 * starts every Arabic message with the control code 0x8095 (bytes 95 80), a no-op in all five text decoders.
 * psn_rtl_mark (entry of the message layouts fn_817e850e / fn_817e882e): remember, per text-output block (RD32(sp) =
 * box+0xa4), whether the message laid out there starts with 95 80 -- every layout rewrites it, so a box that later shows a
 * non-Arabic message is cleared. psn_rtl_align (after 0x81905b10 ldr r2,[r5,#0x94], r5 = the box): a marked box's
 * "left" becomes "right"; centred and right-aligned boxes are left alone; guest memory is never written.
 * Without the mark (Japanese / English text) nothing changes.
 */
#define PSN_RTL_N 2048
static uint32_t psn_rtl_key[PSN_RTL_N]; static volatile uint8_t psn_rtl_val[PSN_RTL_N];
static int psn_rtl_slot(uint32_t k, int add) {   /* open addressing; keys are box addresses (never 0) */
	unsigned h = (k >> 2) * 2654435761u % PSN_RTL_N;
	for (int i = 0; i < PSN_RTL_N; i++, h = (h + 1) % PSN_RTL_N) {
		uint32_t cur = __atomic_load_n(&psn_rtl_key[h], __ATOMIC_ACQUIRE);
		if (cur == k) return (int)h;
		if (!cur) {
			if (!add) return -1;
			uint32_t z = 0;
			if (__atomic_compare_exchange_n(&psn_rtl_key[h], &z, k, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) || z == k) return (int)h;
		}
	}
	return -1;
}
void recomp_hook_psn_rtl_mark(Cpu *c) {
	uint32_t out = RD32(c->r[13]), obj = c->r[1];
	if (!out) return;
	uint32_t hdr = obj ? RD32(obj) : 0, base = obj ? RD32(obj + 8) : 0;
	uint32_t p = (hdr && base) ? base + RD32(hdr + 8) : 0;
	int rtl = p && RD8(p) == 0x95 && RD8(p + 1) == 0x80;
	int s = psn_rtl_slot(out, rtl);
	if (s >= 0) psn_rtl_val[s] = (uint8_t)rtl;
	if (rtl && getenv("RECOMP_PSN_RTL_TRACE")) {
		static unsigned n; if (n++ < 40) fprintf(stderr, "    psn rtl: Arabic message at %#x laid out in box block %#x (frame %llu)\n", p, out, (unsigned long long)display_frames());
	}
}
void recomp_ihook_psn_rtl_align(Cpu *c, int reg) {
	if (reg != 2 || c->r[2] != 0) return;
	int s = psn_rtl_slot(c->r[5] + 0xa4, 0);
	if (s >= 0 && psn_rtl_val[s]) c->r[2] = 2;
}

/* RECOMP_PSN_ACT_TRACE=1: each action the game asks about (once per action and call site): its number, the caller, how
 * (1 held, 2 pressed, 4 repeated) and its buttons (the button list's numbers: 3 and 4 the sticks, 5-8 the D-pad, 9 Circle,
 * 10 Cross, 11 Square, 12 Triangle, 13 L, 14 R; table 0x823b9034 gives each its pad bit) */
static void psn_act_trace(Cpu *c) {
	{	/* RECOMP_PSN_ACT_COUNT=1: how often each action 0..0x3f was asked about in each second */
		static int on = -1; if (on < 0) on = getenv("RECOMP_PSN_ACT_COUNT") != 0;
		static unsigned cnt[64]; static uint64_t sec;
		if (on) { const uint64_t f = display_frames() / 60; if (f != sec) { char b[600]; int k = 0;
			for (int i = 0; i < 64; i++) if (cnt[i]) k += snprintf(b + k, sizeof b - k, " %x:%u", i, cnt[i]);
			b[k] = 0; fprintf(stderr, "    psn actions second %llu:%s\n", (unsigned long long)sec, b); memset(cnt, 0, sizeof cnt); sec = f; }
			if (c->r[1] < 64) cnt[c->r[1]]++; } }
	static int on = -1; if (on < 0) on = getenv("RECOMP_PSN_ACT_TRACE") != 0;
	if (!on) return;
	psn_trace_id = c->r[1];
	static uint32_t seen[512]; static int ns;
	const uint32_t id = c->r[1], lr = c->r[14], key = id ^ lr * 31;
	for (int i = 0; i < ns; i++) if (seen[i] == key) return;
	if (ns < 512) seen[ns++] = key;
	fprintf(stderr, "    psn action %#x: how %u, from %#x (frame %llu)\n", id, c->r[2], lr, (unsigned long long)display_frames());
}

/*
 * Job workers that poll without sleeping (2026-12-09). Two of Nova's Aska job workers run fn_81fe3fd0: take the queue's
 * lock (spin 512 times, then wait on its semaphore), ask the queue for a job (fn_81fe45c8, through the vtable at
 * +0xc), run it, and when there is none release the lock and start over at once. On the Vita each worker owns a core
 * and the spinning costs nothing. On a PC that shares cores with other programs it does: with the game on 4 cores and
 * two busy programs on the same cores, these two workers took 25-30% each and the threads that make a frame waited a
 * whole Windows time slice (31-34 ms) to run, so the base fell to 43-46 fps and the field to 40 (60 with the same
 * load on other cores; raising the game's priority raised the pollers too and did not help).
 * psn_job_empty runs on the no-job path (after the ldr at 0x81fe4110, the lock still held) and only marks it;
 * psn_job_idle runs after the lock is released (after 0x81fe410a, on the way back to the loop's top) and yields when
 * the pass found nothing: a thread waiting for this core gets it, and with nothing waiting the yield returns at once.
 * Yielding with the lock still held (the first try) made every other taker wait on it: loading under the same load
 * took frames of 1-7 s. RECOMP_PSN_JOB_IDLE=0: no yield, as before.
 */
#include <sched.h>
static void psn_job_yield(void) {
#ifdef _WIN32
	/* A runnable thread that yields can sit behind a CPU-bound program for
	 * a whole time slice. A short timer wait lets Windows wake it again
	 * promptly. Only wait outside the queue lock or at a stalled barrier.
	 * (The high-resolution timer rounds 50 us up to about 0.5 ms.) Measured 12-12: 4 cores shared with
	 * 4 busy programs, base 47.9 -> 55.7 / 59.6 fps (two runs); 2 busy 59.97 -> 59.99; normal runs
	 * unchanged, +0.06-0.17 ms median frame preparation, no missed refresh. */
	plat_sleep_ns(50000);
#else
	sched_yield();
#endif
}
static _Thread_local int psn_job_was_empty;
static int psn_job_idle_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("RECOMP_PSN_JOB_IDLE"); on = !(e && *e == '0'); } return on; }
void recomp_ihook_psn_job_empty(Cpu *c, int reg) { (void)c; (void)reg; psn_job_was_empty = 1; }
void recomp_ihook_psn_job_idle(Cpu *c, int reg) {
	(void)c; (void)reg;
	if (!psn_job_was_empty) return;
	psn_job_was_empty = 0;
	if (psn_job_idle_on()) psn_job_yield();
}

/*
 * The wait for the job workers (2026-12-09). fn_81a7859e is how the main thread waits for its job workers: it walks
 * the workers (count at +0x24, each at +0x10 + 4n) until every active one (+0x32) shows done (+0x30), calling
 * fn_81b1dd98 between passes -- an empty function (bx lr) here, so the wait is a pure spin. On the Vita the workers own
 * their cores; on a PC with every core shared (4 busy programs on the game's 4 cores) the main thread spun through its
 * time slices while the workers it waited for sat queued: 21-25 fps even with the game at AboveNormal and the
 * workers' own polling fixed (the sampler: 313 of 484 samples of the busiest thread in fn_81a7859e). fn_81b1dd98
 * has about 1200 callers, so the yield goes on these two call sites only (after 0x81a785da and 0x81a7860e: the
 * barrier's two loops). RECOMP_PSN_JOB_IDLE=0 turns it off with the workers' yield.
 * Two more job-manager spins take the same hook (2026-12-13): fn_81a78042 waits until every worker's busy flag
 * (+0x34) is clear (its two loops, after 0x81a7806e and 0x81a78092), and fn_81a786cc, which hands a job to an idle
 * worker, starts over when none is free (after 0x81a7877c).
 */
#include <time.h>
static uint64_t psn_now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000); }
/* yielding at once lost the main thread a whole time slice to another program on medium load (4 cores, 2 busy: 59.7
 * fps -> 46-48), where the workers had cores of their own and the wait was short; so a wait spins as before for its
 * first millisecond and yields only once it has gone on longer (the workers queued behind other programs). A pass
 * more than 2 ms after the last one starts a new wait. */
static _Thread_local uint64_t psn_barrier_since, psn_barrier_last;
void recomp_ihook_psn_barrier_wait(Cpu *c, int reg) {
	(void)c; (void)reg;
	if (!psn_job_idle_on()) return;
	uint64_t t = psn_now_us();
	if (t - psn_barrier_last > 2000) psn_barrier_since = t;
	psn_barrier_last = t;
	if (t - psn_barrier_since >= 1000) psn_job_yield();
}
