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
extern int window_item_cursor_offered;        /* window.c: the Controls page offers the setting and its key */
int window_item_cursor_held(void);
static int psn_cursor_own(void) {
	static int v = 0; static uint64_t at = ~0ull;
	const uint64_t f = display_frames();
	if (f != at) { at = f; char s[8]; v = !strcmp(settings_str("item_cursor", "own", s, sizeof s), "own"); }
	return v;
}
void recomp_ihook_psn_cursor_pad(Cpu *c, int reg) {
	if (!psn_cursor_own()) return;
	const uint32_t was = c->r[reg], now = (was & ~0x100u) | (window_item_cursor_held() ? 0x100u : 0);
	static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_L_TRACE") != 0;
	static uint32_t last; if (tr && (now ^ last) & 0x100) fprintf(stderr, "    psn cursor pad: L %s -> cursor %s (frame %llu)\n", was & 0x100 ? "down" : "up", now & 0x100 ? "down" : "up", (unsigned long long)display_frames());
	last = now; c->r[reg] = now;
}
static void psn_cursor_frame(void) { window_item_cursor_offered = 1; }
void recomp_hook_psn_buttons_check(Cpu *c) {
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
 * 60 fps (2026-11-19; docs/psnova/60fps-sites.md, docs/psnova/frame-rate.md). The engine is built for 60: its vsync
 * object T = *0x82474314 is constructed with T+0xcc = 60 (fn_81a242bc), and the frame limiter fn_81a24692 waits
 * uidiv(60, T+0xcc) vblanks. One boot-time function, fn_8178c3e4, sets this game to 30 (`movs r1,#0x1e; str.w r1,
 * [r0,#0xcc]` at 0x8178c5f2) and its cloth/physics step 0x82474334 to 1/31 (0x3d042108; the data default is 0.016,
 * 0x3c83126f). Game time comes from measured vblanks (T+0x8c, 1/count, seconds), so nothing runs double speed.
 * psn_frame_rate, at the entry of the per-frame task fn_81a7756c (the limiter's only caller, at 0x81a775b6): with the
 * frame_rate setting at 60 it writes 60 and 0.016; switched back to 30, it restores the game's own 30 and 1/31. It reads
 * the setting every frame, so the F10 menu (or RECOMP_FRAME_RATE / RECOMP_FRAME_RATE_FROM) applies at once. At 30, until
 * a switch, it writes nothing: the game's own code runs untouched.
 */
void psn_icons_frame(void);   /* buttons.c */
void recomp_hook_psn_frame_rate(Cpu *c) {
	(void)c;
	psn_icons_frame();
	psn_slot_frame();
	psn_cursor_frame();
	static int last = 30;
	const int want = display_frame_rate_60() ? 60 : 30;
	{	/* RECOMP_PSN_FPS_TRACE=1: every 300th frame, what the game's clock measured for the frame before (T+0x8c vblanks, T+0xb0 seconds) */
		static int tr = -1; if (tr < 0) tr = getenv("RECOMP_PSN_FPS_TRACE") != 0;
		static unsigned n; const uint32_t t0 = RD32(0x82474314u);
		if (tr && t0 && n++ % 300 == 0) { uint32_t s = RD32(t0 + 0xb0); float f; memcpy(&f, &s, 4);
			fprintf(stderr, "    psn clock: frame %llu target %u fps, last frame %u vblanks = %.4f s\n", (unsigned long long)display_frames(), RD32(t0 + 0xcc), RD16(t0 + 0x8c), f); }
	}
	if (want == 30 && last == 30) return;
	const uint32_t t = RD32(0x82474314u);
	if (!t) return;
	WR32(t + 0xcc, (uint32_t)want);
	static uint32_t step60 = 0;   /* RECOMP_PSN_60_STEP=<hex float bits>: the step written at 60 instead of 0.016 (a test switch: 0x3d042108 keeps the game's 1/31) */
	if (!step60) { const char *e = getenv("RECOMP_PSN_60_STEP"); step60 = e && *e ? (uint32_t)strtoul(e, 0, 16) : 0x3c83126fu; if (!step60) step60 = 0x3c83126fu; }
	WR32(0x82474334u, want == 60 ? step60 : 0x3d042108u);   /* 0.016 (the data default) / 1/31 (the game's 30 fps value) */
	if (want != last) fprintf(stderr, "    psn frame rate: %d fps (frame %llu)\n", want, (unsigned long long)display_frames());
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
 * Arabic right alignment (localization session, 2026-11-19; docs/psnova/right-alignment-research.md). Every UI text box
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
