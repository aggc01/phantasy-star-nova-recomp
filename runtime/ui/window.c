/*
 * The host window (SDL3): shows presented frames and turns keyboard and gamepad input into the
 * Vita's controller state. SDL wants the process's main thread, so in windowed mode the game runs
 * on its own thread (window_run) and hands each frame over through a shared buffer. Presentation
 * goes through SDL's GPU API (SDL_GPU): the software backend's frame is uploaded as a sampled
 * texture and blitted to the swapchain. This also stands up the SDL_GPUDevice/SDL_Window that a
 * future RECOMP_GFX=gpu backend (gfx_gpu.c) will render into directly instead of blitting.
 *
 * keys: arrows d-pad, Z cross, X circle, A square, S triangle, Enter start, Backspace select,
 *       Q/W L/R triggers; any SDL gamepad (A/B/X/Y as cross/circle/square/triangle); F1 cycles the
 *       performance panel off / the frame rate / with the PC's load (metrics.c, overlay.cpp); F10 (or a gamepad's
 *       Back+Start held together, or its Guide button) opens/closes the in-game menu (overlay.c*,
 *       Dear ImGui), Escape also closes it -- while it's open every key/mouse/gamepad event above
 *       goes to the menu instead, not the game (see the event loop's own comment on why). The mouse
 *       resting at the window's top edge slides the menu BAR down (overlay.cpp: the same settings,
 *       without pausing; every item shows its hotkey); mouse events always reach ImGui so it can see
 *       that hover, and one it captures (the bar, a menu, the pull tab) is never a touch. Escape
 *       hides the bar. The OS cursor hides after a few seconds still over the picture (overlay.cpp).
 * env:  RECOMP_HEADLESS=1   no window (tests, the checker); RECOMP_SCALE=n window scale (default 1)
 *       RECOMP_RENDER_SCALE=n the GPU backend's internal resolution (1-6, default 1; F2 cycles them: gfx_gpu.c)
 *       RECOMP_OSD=0|1|2|3  the performance panel's level at start-up (default 0); 3: the technical numbers as text (metrics.c)
 *       RECOMP_METRICS=1    one performance line to stderr a second (metrics.c), with or without a window
 *       RECOMP_OSD_DUMP=f   writes the overlay's own bitmap to f once, to check the font (see metrics.c)
 *       RECOMP_OVERLAY_DUMP=f.ppm  headless: renders the in-game menu once, open, over the next
 *                           presented frame, into an offscreen texture, and writes it to f -- so the
 *                           menu can be looked at without a screen (see overlay_dump_maybe below)
 *       RECOMP_OVERLAY_DUMP_UI=menu|menu:<tab>|bar|Game|View|Controls|Help|toast|hud|intro[:pad|:touch][@<s>]|quit|layout[,...]  what that dump
 *                           shows (overlay.h: overlay_render_forced); several, comma-separated, write
 *                           one file each, f_<name>.ppm. RECOMP_OVERLAY_DUMP_SIZE=WxH: as a window that size shows it
 */
#include <SDL3/SDL.h>
#include "gpulock.h"   /* every SDL submit/fence call below is the locked one: Homebrew SDL 3.4.16's Metal fence race, see that header */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "rt.h"
#include "hle.h"
#include "metrics.h"
#include "settings.h"
#include "overlay.h"
#include "game_wheel.h"
#include "game_title.h"   /* a game's title screen on a PC: its hooks set these */
int (*window_title_get)(WindowTitleRow *, int); int (*window_title_live)(void);
#include "platform.h"

enum { SELECT = 0x1, START = 0x8, UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80, LTRIG = 0x100, RTRIG = 0x200,
       TRIANGLE = 0x1000, CIRCLE = 0x2000, CROSS = 0x4000, SQUARE = 0x8000,
       /* a PS TV's pad only (window_input_pad2; the handheld's reads never see them): the stick clicks, and its L2/R2 here
        * (0x100/0x200 in its reads, where LTRIG/RTRIG become its L1/R1) */
       L3 = 0x2, R3 = 0x4, L1 = 0x400, R1 = 0x800, PAD_L2 = 0x10000, PAD_R2 = 0x20000 };

void (*window_f9)(void);   /* F9: set by a VERIFY build (verify.c's count window); none otherwise */
void (*window_f6)(void);   /* F6: set by a VERIFY build (verify.c's 60/30 A/B capture); none otherwise */
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }   /* metrics.c: the window loop's own upload/blit cost */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
/* One window thread, latest frame wins. Producers hold lock, so at most
 * one notification builds up even while the window is minimized. */
static SDL_Semaphore *frame_ready;
static void notify_frame(void) {
	if (frame_ready && !SDL_GetSemaphoreValue(frame_ready)) SDL_SignalSemaphore(frame_ready);
}
static uint8_t *frame;                 /* RGBA, the latest presented frame */
static uint32_t fw, fh, new_frame;
static volatile uint32_t buttons;
static volatile uint8_t sticks[4] = {128, 128, 128, 128};
static int active;
static int self_paced; static uint64_t last_paced_us;   /* a present mode that doesn't wait for vsync: the present loop paces itself */
static uint64_t last_game_us;   /* (self_paced) when the loop last presented a new game frame: GAME_IDLE_US without one, the loop's own pictures need repeats */
enum { GAME_IDLE_US = 100000 };
/* An outside frame limiter (RivaTuner, a driver's) sleeps inside the present call. SDL's Vulkan backend holds its own submit
 * lock around that call, and this loop the renderer's: the game waited out every sleep too, 26 fps through the start and the
 * title with a limiter at the game's own rate (issue 9). Leaving our lock out can't help, SDL's stays. So the loop learns the
 * limiter's step and sleeps it itself, before it takes any lock; the limiter then finds nothing left to wait for.
 *   learn   a present held for over 2 ms ends one step after the present before it; 6 of those in 90 presents that agree.
 *   check   with the wait outside, the present must be quick. If 3 of the first 8 are still held it was no limiter (a busy
 *           GPU or driver): off for a minute.
 *   wait    until the present would reach the limiter 0.3 ms before its time, the way from here to the submit counted in
 *           (lead). Early, so that the limiter's clock leads: a little late each time, a limiter that keeps a fixed beat
 *           falls behind and holds nothing any more, which looked like no limiter.
 *   again   every 64th present comes 2.5 ms early: held, the limiter is still there; 4 in a row not held, it is gone. One
 *           submitted too late to tell doesn't count. 30 held in a row: the limiter's step is another now; learn anew.
 * Without a limiter no present is held and nothing here waits. RECOMP_LIMITER_WAIT=0: off. */
static struct { uint64_t end, step, sample, off_until, lead, woke; int agree, age, on, n, held, probe, missed, said; } lim;
enum { LIM_HELD_US = 2000, LIM_MIN_US = 2000, LIM_MAX_US = 50000 };
static int limiter_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_LIMITER_WAIT"); v = !(e && *e == '0'); } return v; }
static void limiter_wait(void) {   /* before the locks */
	lim.woke = 0;
	if (!lim.on) return;
	lim.probe = lim.n >= 8 && lim.n % 64 == 0;
	const uint64_t due = lim.end + lim.step - lim.lead - (lim.probe ? 2500 : 300), now = now_us();
	if (now < due) SDL_DelayPrecise((due - now) * 1000); else if (lim.probe) { lim.probe = 0; lim.n--; }   /* (late already: this one shows nothing, the next is the probe) */
	lim.woke = now_us();
}
static void limiter_note(uint64_t start, uint64_t held, uint64_t end) {   /* after a present: when it was submitted, how long its calls took, and when they were done */
	const uint64_t d = end - lim.end, due = lim.end + lim.step; lim.end = end;
	if (!limiter_on()) return;
	if (lim.on) {
		lim.n++;
		if (lim.woke) { const uint64_t way = start - lim.woke; lim.lead = (lim.lead * 7 + (way < 3000 ? way : 3000)) / 8; }
		if (lim.probe) {
			if (held > 1200) lim.missed = 0;
			else if (start + 1500 > due) lim.n--;
			else if (++lim.missed == 4) { lim.on = 0; lim.agree = 0; if (lim.said == 1) { lim.said = 2; fprintf(stderr, "    window: the outside frame limiter is gone\n"); } }
		} else if (held <= LIM_HELD_US) { if (lim.n > 8) lim.held = 0; }
		else if (++lim.held == 3 && lim.n <= 8) { lim.on = 0; lim.agree = 0; lim.off_until = end + 60000000; }
		else if (lim.held >= 30) { lim.on = 0; lim.agree = 0; }
		return;
	}
	if (++lim.age > 90) lim.agree = 0;
	if (held < LIM_HELD_US || d < LIM_MIN_US || d > LIM_MAX_US || end < lim.off_until) return;
	const uint64_t off = d > lim.sample ? d - lim.sample : lim.sample - d;
	if (!lim.agree || off > lim.sample / 16) { lim.sample = d; lim.agree = 1; lim.age = 0; return; }
	lim.sample = (lim.sample * lim.agree + d) / (lim.agree + 1);
	if (++lim.agree < 6) return;
	lim.on = 1; lim.step = lim.sample; lim.lead = lim.n = lim.held = lim.missed = lim.probe = 0;
	if (!lim.said) { lim.said = 1; fprintf(stderr, "    window: an outside frame limiter holds each present (about %.0f fps): waiting for it outside the renderer's lock\n", 1e6 / (double)lim.step); }
}
static volatile int touch_down, touch_x, touch_y;   /* the mouse as the front touch panel (1920x1088) */
/* Gamepad touch -- the agreed scheme (memory: input-touch-mapping-design): the triggers are L and R;
 * the bumpers are touch modifiers. A DS4/DualSense touchpad's fingers touch the front panel finger
 * for finger, or the rear one when RB is held as the finger lands (it stays on that panel until it
 * lifts). Holding LB (front) or RB (rear) on any pad turns the sticks into a cursor on that panel
 * (either one moves it) and Cross into the touch (hold to drag); the game sees both sticks centred meanwhile,
 * and a marker shows where the cursor is (overlay_marks). The right mouse button touches the rear
 * panel as the left one does the front. Panels: front 0..1919 x 0..1087, rear 0..1919 x 108..889
 * (display.c's sceTouchGetPanelInfo). Written by this thread, read by the game's through
 * window_touch_contacts. */
enum { TP_FINGERS = 2, REAR_Y0 = 108, REAR_Y1 = 889 };
static volatile int tp_down[TP_FINGERS], tp_port[TP_FINGERS], tp_x[TP_FINGERS], tp_y[TP_FINGERS];
/* a touchscreen's own fingers (screen_finger): the front panel where each touches the picture, the rear with RB held as it lands */
enum { ST_FINGERS = 6 };
static volatile int st_down[ST_FINGERS], st_port[ST_FINGERS], st_x[ST_FINGERS], st_y[ST_FINGERS]; static SDL_FingerID st_id[ST_FINGERS];
static volatile int cur_mode;              /* 0 off, 1 front (LB held), 2 rear (RB held) */
static volatile int cur_down, cur_x[2] = {960, 960}, cur_y[2] = {544, (REAR_Y0 + REAR_Y1) / 2};
/* Two cursors (two-finger gestures -- Killzone's valves): while a bumper is held, once BOTH sticks have moved the cursor
 * splits in two -- the left stick keeps the first, the right stick steers a second that starts where the first was -- and
 * the press (Cross, L2 or R2) puts both down. Until then either stick moves the one cursor, as before, so one-finger use
 * (menus, drawing) never grows a stray second touch. Reset when the bumper is let go. */
static volatile int cur2_on, cur2_x[2], cur2_y[2];
static int cur_used_l, cur_used_r;
static int cur_cross, cur_trig[2];   /* what holds the cursor touch down: Cross, L2, R2 (cur_down = any of them) */
static int trig_touch[2];            /* this trigger pressed a cursor touch: no L/R to the game until it is let go */
static volatile int mouse_rear_down, mouse_rear_x, mouse_rear_y;
static int lb_held, rb_held, ltrig_on, rtrig_on;   /* the pair that holds the touch cursor; the pair that is L and R (pad_second, pad_main) */
static int ptrig[2];                                /* the physical triggers past their press point (hysteresis) */
/* "shoulder_buttons" (shared): "triggers", the default: the triggers are the game's L and R and the bumpers the other pair
 * (the touch cursor; a PS TV's L2/R2); "bumpers": the other way round, as a PS TV's own pad has it. Read with the bindings
 * (kb_reload: at start and as the menu closes, when nothing is held) */
static int shoulders_swapped;
static volatile int pad_gyro;               /* the pad has a gyroscope and accelerometer streaming (motion.c) */
void motion_feed_accel(const float s[3], uint64_t t_ns); void motion_feed_gyro(const float s[3], uint64_t t_ns);
void motion_recenter(void); void motion_pause(void); void motion_lost(void); void motion_feed_virtual(float angle, uint64_t t_ns); int motion_use_virtual(int on, float *roll);
int window_gyro_present(void) { return pad_gyro; }
static SDL_Window *win;

/* ---- keyboard + mouse (settings "input_mode": auto | pad | kbm, default auto; "mouse_look" 1, "mouse_sens"
 * 1.0, "mouse_invert" 0, "bind_<action>" an SDL key name). auto: the scheme follows the device last used --
 * a bound key switches to keyboard+mouse, a pad button or stick back to the pad. With keyboard+mouse on
 * (and the menu closed, the window focused, Alt not held) the mouse is captured: its motion is the look,
 * the left button R (fire), the right L (aim); holding Alt frees the cursor, which is then the touch panel
 * as before (left button front, right rear). The keys are a PC layout by default (WASD the left stick,
 * Space Cross, ...), every one rebindable on the menu's Controls page.
 * The look: a game with a raw-look hook (hooks.c, e.g. uc_mouse_look) takes the motion each game frame
 * through window_mouse_delta and turns it into its camera directly, no stick curve in between; with no
 * such hook taking it (none for the game, or not in play) the motion is a right-stick stand-in instead.
 * The window thread writes, game threads read: the motion is two fixed-point accumulators, exchanged. */
static int kbm_auto;                       /* auto mode's current choice: 1 keyboard+mouse, 0 pad */
static char kbm_why[48];                   /* what made that choice last (logged as the scheme changes) */
static volatile int kbm_on, rel_on;
static uint64_t mouse_moved_us;            /* the mouse last moved over the game (not a touch, not a capture's warp) */
static uint64_t rel_since_us;              /* when the capture last began (rel_on) */        /* keyboard+mouse in use; the mouse captured (looking) */
static int mouse_dx_q8, mouse_dy_q8;       /* motion since a raw-look hook last took it, x256 (atomics) */
static int look_dx_q8, look_dy_q8;         /* the same motion, for the right-stick stand-in (this thread) */
static volatile uint64_t raw_taken_us;     /* when a raw-look hook last took the motion */
static int kbm_lmb, kbm_rmb;               /* captured mouse buttons held (R, L) */
/* Tilt (motion.c's virtual pad): Uncharted's balance beams and river slide are steered by tilting the Vita, and
 * keyboard and mouse have no gyro. In a tilt section (window_tilt_tick: the section's per-frame update, hooked in
 * hooks.c) movement is restricted, so the move-left/right keys (A / D) tilt -- easing to a full tilt while held,
 * back to level on release -- and a pad without a gyro tilts with its left stick; that stick's left/right is held
 * back from the game there (window_input). The mouse stays the look. A gyro pad in hand tilts itself. */
static volatile uint64_t tilt_tick_ns;     /* the game's last tilt-section tick (window_tilt_tick, any thread; SDL_GetTicksNS) */
static int tilt_section;                   /* in a tilt section: a tick within the last 0.25 s (this thread, each frame) */
static volatile int tilt_kind;             /* what the section is (window_tilt_tick): 1 a balance beam, 2 a slide -- the toast's wording */
static float tilt;                         /* radians, positive = the right side down */
#define TILT_MAX 0.70f                     /* ~40 degrees either way */
/* the game is in a tilt section this frame (a hook on the section's per-frame update, hooks.c): the section lasts
 * while these keep coming and lapses 0.25 s after the last (a paused game stops them too) */
void window_tilt_tick(int kind) { tilt_kind = kind; __atomic_store_n(&tilt_tick_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
enum { KB_MOVE_UP, KB_MOVE_DOWN, KB_MOVE_LEFT, KB_MOVE_RIGHT };   /* the first four bindings: the left stick */
typedef struct { const char *key, *label, *def; uint32_t bit; SDL_Keycode kc; int held; } KbBind;
static KbBind kb_binds[] = {
	{"bind_move_up", "Move forward (left stick)", "W", 0}, {"bind_move_down", "Move back", "S", 0},
	{"bind_move_left", "Move left", "A", 0}, {"bind_move_right", "Move right", "D", 0},
	{"bind_cross", "Cross", "Space", CROSS}, {"bind_circle", "Circle", "C", CIRCLE},
	{"bind_square", "Square", "F", SQUARE}, {"bind_triangle", "Triangle", "E", TRIANGLE},
	{"bind_l", "L (also the right mouse button)", "Q", LTRIG}, {"bind_r", "R (also the left mouse button)", "R", RTRIG},
	{"bind_start", "Start", "Return", START}, {"bind_select", "Select", "Tab", SELECT},
	{"bind_up", "D-pad up", "Up", UP}, {"bind_down", "D-pad down", "Down", DOWN},
	{"bind_left", "D-pad left", "Left", LEFT}, {"bind_right", "D-pad right", "Right", RIGHT},
	/* a game that reads a PS TV's extra buttons for things it otherwise does by touch (window_ext_buttons; Phantasy Star Nova:
	 * R3 switches the view, L3 the radar, R2 presses the item cursor's slot) */
	{"bind_wheel", "Weapon wheel (hold, point, let go)", "T", 0},
	{"bind_view", "Switch view (normal / over the shoulder)", "Left Ctrl", 0}, {"bind_radar", "Radar zoom", "M", 0},
	{"bind_item_use", "Use the item under the cursor", "", 0},
	/* a game's item cursor, when it has its own button (window_item_cursor_held; the mouse wheel does the same) */
	{"bind_item_cursor", "Item cursor (when it has its own button)", "G", 0},
	/* the item slots of a game that places them (window_slot_pos): a key taps its slot on the touch screen */
	{"bind_slot1", "Item slot 1", "1", 0}, {"bind_slot2", "Item slot 2", "2", 0}, {"bind_slot3", "Item slot 3", "3", 0},
	{"bind_slot4", "Item slot 4", "4", 0}, {"bind_slot5", "Item slot 5", "5", 0}, {"bind_slot6", "Item slot 6", "6", 0},
	{"bind_slot7", "Item slot 7", "7", 0}, {"bind_slot8", "Item slot 8", "8", 0}, {"bind_slot9", "Item slot 9", "9", 0},
	{"bind_slot10", "Item slot 10", "0", 0},
};
enum { KB_SLOTS = 10 };   /* (the slot keys last, the item cursor's key just before them: KB_ITEM_CURSOR) */
/* A game's item slots on its touch screen (Phantasy Star Nova's Subpalette, packs/PCSG00351/hooks.c): slot 0..9's centre in
 * panel points (1920 x 1088), 1 if the slot can be tapped now (the game's HUD is up), else 0. NULL: the game has none, and
 * the Controls page doesn't list the slot keys. */
int (*window_slot_pos)(int slot, int *x, int *y);
static volatile int slot_tap_x, slot_tap_y; static volatile uint64_t slot_tap_until;   /* a slot key's tap: down until then (ns) */
/* A game whose hooks use a slot themselves, without a touch (Phantasy Star Nova: hooks.c psn_slot_use, through its PS TV
 * path), sets window_slot_direct; a slot key is then held for as long as the key is (window_slot_held: 0..9, -1 none; one
 * at a time), so the game sees a press and a release, and a held technique charges. window_slot_pos still says where the
 * slot is (the key's label) and whether the game is in play. */
int window_slot_direct;
static volatile int slot_held = -1;
int window_slot_held(void) { return slot_held; }
enum { KB_N = (int)(sizeof kb_binds / sizeof kb_binds[0]), KB_ITEM_CURSOR = KB_N - KB_SLOTS - 1,
       KB_WHEEL = KB_ITEM_CURSOR - 4, KB_VIEW = KB_ITEM_CURSOR - 3, KB_RADAR = KB_ITEM_CURSOR - 2, KB_ITEM_USE = KB_ITEM_CURSOR - 1 };
/* a game's weapon wheel (game_wheel.h): its hooks set these; NULL, no wheel (the key is then listed with the other game keys only for a game that offers them) */
int (*window_wheel_request)(void); void (*window_wheel_point)(float, float, int); void (*window_wheel_step)(int);
void (*window_wheel_close)(int); int (*window_wheel_get)(WindowWheel *); int (*window_wheel_busy)(void);
static int wheel_busy(void) { return window_wheel_busy && window_wheel_busy(); }
/* The PC keyboard layout (controls phase 5; setting kb_layout: pc, the default, or classic -- the pad-style keys of Beta 4),
 * for a game that offers it (window_ext_offered; Phantasy Star Nova: packs/PCSG00351/pcplay.c). While you play: the left
 * and right mouse buttons, Q / E and mouse buttons 4 / 5 are the four weapon actions (window_game_weapons), Left Shift
 * dodges, F talks and uses (Circle for a moment, the sticks still), the middle button locks on (L) and the wheel then
 * steps between targets (a right-stick pulse), else turns the item palette's page; R the next page, V centres the camera,
 * Tab holds the weapon wheel, G is autorun (Select), Escape the main menu (Start). In menus and scenes: W A S D and the
 * arrows the D-pad, Q / E L and R, Enter confirms, Escape and the right button go back, the left button confirms, F
 * Square, R Triangle, Tab Select. Keys and buttons it doesn't name keep their bindings (kb_binds). */
static int pc_layout_set = 1;                 /* kb_layout (kb_reload) */
/* The PC layout's actions while you play, each on two keys or mouse buttons (settings pc_bind_<name>, pc_bind_<name>_2: an SDL key
 * name or Mouse Left / Right / Middle / X1 / X2; F10 > Controls > PC keys rebinds them). Mouse buttons are keycodes
 * PC_MOUSE + button here. The menus' keys stay the fixed scheme (W A S D, Q / E, Enter, Esc, F, R, Tab). */
enum { PCA_W1, PCA_W2, PCA_W3, PCA_W4, PCA_DODGE, PCA_TALK, PCA_LOCK, PCA_PAGE, PCA_CENTER, PCA_WHEEL, PCA_AUTORUN, PCA_MENU,
       PCA_ITEMS, PCA_EQUIP, PCA_STORY, PCA_STATUS, PCA_N };
#define PC_MOUSE 0x40000000
static const struct { const char *key, *label, *def, *def2; } pc_acts[PCA_N] = {
	{"pc_bind_weapon1", "Weapon action 1 (front palette, Square)", "Mouse Left", ""},
	{"pc_bind_weapon2", "Weapon action 2 (front palette, Triangle)", "Mouse Right", ""},
	{"pc_bind_weapon3", "Weapon action 3 (back palette, Square)", "Q", "Mouse X1"},
	{"pc_bind_weapon4", "Weapon action 4 (back palette, Triangle)", "E", "Mouse X2"},
	{"pc_bind_dodge", "Dodge", "Left Shift", ""}, {"pc_bind_talk", "Talk, use", "F", ""},
	{"pc_bind_lock", "Lock on (the wheel then switches targets)", "Mouse Middle", ""}, {"pc_bind_page", "Next item palette page", "R", ""},
	{"pc_bind_center", "Centre the camera", "V", ""}, {"pc_bind_wheel", "Weapon wheel (hold)", "Tab", ""},
	{"pc_bind_autorun", "Autorun", "G", ""}, {"pc_bind_menu", "Main menu", "Escape", ""},
	{"pc_bind_items", "Items", "I", ""}, {"pc_bind_equipment", "Equipment", "P", ""},
	{"pc_bind_story", "Story", "J", ""}, {"pc_bind_status", "Status", "K", ""},
};
static SDL_Keycode pc_kc[PCA_N][2];
static const char *const pc_mouse_names[6] = {"", "Mouse Left", "Mouse Middle", "Mouse Right", "Mouse X1", "Mouse X2"};
static SDL_Keycode pc_code(const char *name) {   /* a binding's name to its code (0: none) */
	if (!name || !*name) return 0;
	for (int b = 1; b <= 5; b++) if (!strcmp(name, pc_mouse_names[b])) return PC_MOUSE + b;
	return SDL_GetKeyFromName(name);
}
static const char *pc_code_name(SDL_Keycode k) { return !k ? "" : k > PC_MOUSE && k <= PC_MOUSE + 5 ? pc_mouse_names[k - PC_MOUSE] : SDL_GetKeyName(k); }
static void pc_reload(void) {
	for (int i = 0; i < PCA_N; i++) for (int j = 0; j < 2; j++) {
		char key[48], b[48]; snprintf(key, sizeof key, j ? "%s_2" : "%s", pc_acts[i].key);
		pc_kc[i][j] = pc_code(settings_str(key, j ? pc_acts[i].def2 : pc_acts[i].def, b, sizeof b));
	}
}
static int pc_action(SDL_Keycode k) { if (k) for (int i = 0; i < PCA_N; i++) if (pc_kc[i][0] == k || pc_kc[i][1] == k) return i; return -1; }
int window_pc_count(void) { return PCA_N; }
const char *window_pc_label(int i) { return i >= 0 && i < PCA_N ? pc_acts[i].label : ""; }
const char *window_pc_key_name(int i, int slot) { return i >= 0 && i < PCA_N && slot >= 0 && slot < 2 ? pc_code_name(pc_kc[i][slot]) : ""; }
/* a short name for a picture or a chip: LMB / RMB / MMB / M4 / M5 for the mouse, the key's name otherwise ("" none) */
const char *window_pc_key_label(int i) {
	static const char *const m[6] = {"", "LMB", "MMB", "RMB", "M4", "M5"};
	if (i < 0 || i >= PCA_N) return "";
	const SDL_Keycode k = pc_kc[i][0] ? pc_kc[i][0] : pc_kc[i][1];
	return k > PC_MOUSE && k <= PC_MOUSE + 5 ? m[k - PC_MOUSE] : pc_code_name(k);
}
/* Both lists of keys act while you play with the PC layout: these actions, and of the bound keys above those that press none
 * of the buttons the layout presses itself (PC_OWNED: the walk keys, the views, the item slots, ...). A key given to one
 * list is taken from the other: with "Move left" put on Q, weapon action 3 kept taking Q and the walk never saw it.
 * spare_defaults: an action on its own default key keeps it (a reset; the item cursor and Autorun share G). */
int window_pc_layout(void);
#define PC_OWNED (CIRCLE | SQUARE | TRIANGLE | LTRIG | RTRIG | SELECT)
static int kb_with_pc(int i) { return !(kb_binds[i].bit & PC_OWNED); }
static void kb_give_up(SDL_Keycode k, int spare_defaults) {
	for (int j = 0; j < KB_N; j++) if (k && kb_binds[j].kc == k && kb_with_pc(j) && !(spare_defaults && SDL_GetKeyFromName(kb_binds[j].def) == k)) {
		kb_binds[j].kc = SDLK_UNKNOWN; kb_binds[j].held = 0; settings_set_str(kb_binds[j].key, "");
	}
}
static void pc_give_up(SDL_Keycode k, int spare_defaults) {
	for (int a = 0; a < PCA_N; a++) for (int j = 0; j < 2; j++) if (k && pc_kc[a][j] == k && !(spare_defaults && pc_code(j ? pc_acts[a].def2 : pc_acts[a].def) == k)) {
		char key[48]; snprintf(key, sizeof key, j ? "%s_2" : "%s", pc_acts[a].key); pc_kc[a][j] = 0; settings_set_str(key, "");
	}
}
/* F10's rebind: action i's key `slot` (0 or 1) becomes code k (0 clears it); another action that had it loses it */
void window_pc_bind(int i, int slot, SDL_Keycode k) {
	if (i < 0 || i >= PCA_N || slot < 0 || slot > 1) return;
	pc_give_up(k, 0);
	if (window_pc_layout()) kb_give_up(k, 0);
	char key[48]; snprintf(key, sizeof key, slot ? "%s_2" : "%s", pc_acts[i].key);
	pc_kc[i][slot] = k; settings_set_str(key, pc_code_name(k)); settings_save();
}
void window_pc_reset(void) {
	for (int i = 0; i < PCA_N; i++) for (int j = 0; j < 2; j++) { char key[48]; snprintf(key, sizeof key, j ? "%s_2" : "%s", pc_acts[i].key); settings_set_str(key, j ? pc_acts[i].def2 : pc_acts[i].def); }
	pc_reload();
	if (window_pc_layout()) for (int i = 0; i < PCA_N; i++) for (int j = 0; j < 2; j++) kb_give_up(pc_kc[i][j], 1);
	settings_save();
}
/* the menus with the mouse (pcmenu.c) ask whether a key (a scancode) is this action's */
int window_pc_action_matches(int i, int scancode) { const int a = pc_action(SDL_GetKeyFromScancode((SDL_Scancode)scancode, SDL_KMOD_NONE, true)); return a >= 0 && a == i; }   /* (true: as the key events name it -- a Russian or a French keyboard's Q, or its 1) */
extern int window_ext_offered; static int game_in_play(void);
int window_pc_layout(void) { return window_ext_offered && pc_layout_set; }
int (*window_game_target_locked)(void); int (*window_game_weapons)(unsigned); int (*window_game_dodge)(void); int (*window_game_center)(void);
/* A game's menus with the mouse (controls phase 8; Phantasy Star Nova: packs/PCSG00351/pcmenu.c): every key and mouse event
 * goes to window_game_menu_event first (x, y: the pointer on the touch panel, -2 when off the picture); a click no adapter took
 * reaches the game's touch only if window_game_touch_pass says so; the cursor is free outside the field
 * (window_game_world_active); the adapters' presses join the pad (window_game_pad). NULL: a game without them. */
union SDL_Event; int (*window_game_menu_event)(const SDL_Event *, int, int); int (*window_game_touch_pass)(const SDL_Event *);
void (*window_game_pad)(uint32_t *, uint8_t *); int (*window_game_world_active)(void);
void (*window_game_pad_last)(uint32_t *, uint8_t *);   /* the pad as the game is about to read it, every press in (Phantasy Star Nova: packs/PCSG00351/title.c) */
int (*window_game_together)(void);            /* a game's own word that you are in a party with other players now (overlay.cpp: nothing pauses it then) */
/* a game's menu that reads the left stick (Phantasy Star Nova's colour editor: its cursor on the stick, a slider on the
 * D-pad): there the PC layout leaves the Move keys to the stick, and the arrows stay the D-pad. NULL: none. */
int (*window_game_stick_menu)(void);
static int kb_find(SDL_Keycode k);
static unsigned pc_weapons;                   /* the weapon actions held (bit 0-3: front Square, front Triangle, back Square, back Triangle) */
static uint32_t pc_bits;                      /* Vita buttons the PC layout holds now (menus' D-pad, L, R, ...; L for lock-on) */
static volatile uint64_t pc_circle_until, pc_pulse_until; static volatile uint32_t pc_pulse_bit; static volatile int pc_stick_pulse;   /* (ns) */
static struct { SDL_Keycode k; uint32_t bit; int weapon; uint64_t t; } pc_held[16];   /* what each key or button the layout took is holding, since when (ns) */
static volatile uint32_t pc_late_bits; static volatile uint64_t pc_late_until;   /* a press let go within 60 ms: held on to that long, so the game sees it (a click turned into a key, a quick tap) */
static void pc_weapons_set(unsigned m) { pc_weapons = m; if (window_game_weapons) window_game_weapons(m); }
static void pc_pulse(uint32_t bit) { pc_pulse_bit = bit; pc_pulse_until = SDL_GetTicksNS() + 60000000ull; }   /* a 60 ms press (several game frames) */
static uint32_t pc_confirm_bit(void) { char cb[16]; return !strcmp(settings_str("confirm_button", "circle", cb, sizeof cb), "cross") ? CROSS : CIRCLE; }
static int pc_hold(SDL_Keycode k, uint32_t bit, int weapon) {   /* 1: taken */
	for (int i = 0; i < 16; i++) if (!pc_held[i].k) { pc_held[i].k = k; pc_held[i].bit = bit; pc_held[i].weapon = weapon; pc_held[i].t = SDL_GetTicksNS(); pc_bits |= bit; if (weapon >= 0) pc_weapons_set(pc_weapons | 1u << weapon); return 1; }
	return 0;
}
static int pc_release(SDL_Keycode k) {   /* 1: it was the layout's */
	for (int i = 0; i < 16; i++) if (pc_held[i].k == k) {
		if (pc_held[i].bit && SDL_GetTicksNS() - pc_held[i].t < 60000000ull) { pc_late_bits |= pc_held[i].bit; pc_late_until = pc_held[i].t + 60000000ull; }
		pc_bits &= ~pc_held[i].bit; if (pc_held[i].weapon >= 0) pc_weapons_set(pc_weapons & ~(1u << pc_held[i].weapon));
		pc_held[i].k = 0; return 1;
	}
	return 0;
}
static void pc_release_all(void) { for (int i = 0; i < 16; i++) pc_held[i].k = 0; pc_bits = 0; if (pc_weapons) pc_weapons_set(0); }
static int kb_is_move(SDL_Keycode k) { const int b = kb_find(k); return b >= KB_MOVE_UP && b <= KB_MOVE_RIGHT; }
/* a key or mouse button down with the PC layout (mouse buttons as keycodes 0x40000000 + button): 1 when the layout took it */
static int pc_down(SDL_Keycode k) {
	const int play = game_in_play();
	if (play) switch (pc_action(k)) {
	case PCA_W1: return pc_hold(k, 0, 0);
	case PCA_W2: return pc_hold(k, 0, 1);
	case PCA_W3: return pc_hold(k, 0, 2);
	case PCA_W4: return pc_hold(k, 0, 3);
	case PCA_LOCK: return pc_hold(k, LTRIG, -1);   /* lock-on: the game's L (its own Toggle / Hold option) */
	case PCA_DODGE: if (window_game_dodge) window_game_dodge(); return pc_hold(k, 0, -1);
	case PCA_TALK: pc_circle_until = SDL_GetTicksNS() + 50000000ull; return pc_hold(k, 0, -1);
	case PCA_CENTER: if (window_game_center) window_game_center(); return pc_hold(k, 0, -1);
	case PCA_PAGE: pc_pulse(RIGHT); return pc_hold(k, 0, -1);
	case PCA_AUTORUN: return pc_hold(k, SELECT, -1);
	case PCA_MENU: return pc_hold(k, START, -1);
	case PCA_WHEEL: if (window_wheel_request && !wheel_busy()) window_wheel_request(); return pc_hold(k, 0, -2);
	default: return 0;   /* (Items / Equipment / Story / Status: the menus with the mouse open them, pcmenu.c) */
	}
	if (window_game_stick_menu && window_game_stick_menu()) {   /* the Move keys are the stick; the arrows the D-pad, or W/A/S/D where Move has the arrow */
		static const SDL_Keycode dpad[4][2] = {{SDLK_W, SDLK_UP}, {SDLK_S, SDLK_DOWN}, {SDLK_A, SDLK_LEFT}, {SDLK_D, SDLK_RIGHT}};
		if (kb_is_move(k)) return 0;
		for (int i = 0; i < 4; i++) if (k == dpad[i][0] && !kb_is_move(dpad[i][1])) return 0;   /* (a letter Move no longer has: only what it is bound to) */
	}
	switch (k) {   /* menus and scenes */
	case SDLK_W: case SDLK_UP: return pc_hold(k, UP, -1);
	case SDLK_S: case SDLK_DOWN: return pc_hold(k, DOWN, -1);
	case SDLK_A: case SDLK_LEFT: return pc_hold(k, LEFT, -1);
	case SDLK_D: case SDLK_RIGHT: return pc_hold(k, RIGHT, -1);
	case SDLK_Q: return pc_hold(k, LTRIG, -1);
	case SDLK_E: return pc_hold(k, RTRIG, -1);
	case SDLK_RETURN: case SDLK_KP_ENTER: case 0x40000000 + SDL_BUTTON_LEFT: return pc_hold(k, pc_confirm_bit(), -1);
	case SDLK_ESCAPE: case 0x40000000 + SDL_BUTTON_RIGHT: return pc_hold(k, pc_confirm_bit() == CIRCLE ? CROSS : CIRCLE, -1);
	case SDLK_F: return pc_hold(k, SQUARE, -1);
	case SDLK_R: return pc_hold(k, TRIANGLE, -1);
	case SDLK_TAB: return pc_hold(k, SELECT, -1);
	default: return 0;
	}
}
static int pc_up(SDL_Keycode k) {
	for (int i = 0; i < 16; i++) if (pc_held[i].k == k && pc_held[i].weapon == -2) { if (wheel_busy()) window_wheel_close(1); break; }   /* (Tab let go: the wheel equips) */
	return pc_release(k);
}
/* the mouse wheel with the PC layout, while you play: locked on, the next / previous target; else the item palette's page */
static void pc_wheel(float y) {
	if (!game_in_play() || y == 0) return;
	if (window_game_target_locked && window_game_target_locked()) { pc_stick_pulse = y > 0 ? 1 : -1; pc_pulse_until = SDL_GetTicksNS() + 50000000ull; pc_pulse_bit = 0; }
	else pc_pulse(y > 0 ? RIGHT : LEFT);
}
/* A game whose hooks read a PS TV's L2 / R2 / L3 / R3 for things it otherwise does by touch (Phantasy Star Nova:
 * packs/PCSG00351/hooks.c psn_cursor_pad) sets window_ext_offered; the Controls page then lists the view, radar and item-use
 * keys and offers "pad_layout": classic (the default: the other shoulder pair holds the touch cursor, L3 the item cursor)
 * or vitatv (as a PS TV plays it: that pair is L2 / R2, L3 is L3). R3 is the game's R3 in both. window_ext_buttons: those
 * four as the bindings hold them now, in the PS TV's bits (0x100 L2, 0x200 R2, 2 L3, 4 R3). */
int window_ext_offered;
static int pad_layout;                       /* pad_layout (kb_reload): 0 classic, 1 vitatv, 2 recommended (the default) */
/* The Recommended controller layout (controls phase 3; a game that uses its slots itself, window_slot_direct): held, the
 * other shoulder pair's left one (LB with the triggers as L and R) is the Subpalette layer -- Y, B, A, X the right column's
 * slots 1-4, the left stick click slot 5, the D-pad left, up, right, down the bottom row's 6-9, the right stick click slot
 * 10, each held as long as its button is (window_slot_held), and the right one of the pair the next Subpalette page
 * (the D-pad's right, the game's own). Out of the layer L3 is the radar and R3 the view (window_ext_buttons). Out of play
 * (menus, scenes) that pair is L and R too, so pages and tabs work on the bumpers as on the triggers. */
static int layer_on, layer_btn = -1;          /* the layer is held; the button using a slot now (-1 none) */
static int sec_mode[2];                       /* what each of that pair did on its press: 1 the layer, 2 L / R, 3 the next page */
static int layer_slot(int b) {
	switch (b) {
	case SDL_GAMEPAD_BUTTON_NORTH: return 0; case SDL_GAMEPAD_BUTTON_EAST: return 1; case SDL_GAMEPAD_BUTTON_SOUTH: return 2;
	case SDL_GAMEPAD_BUTTON_WEST: return 3; case SDL_GAMEPAD_BUTTON_LEFT_STICK: return 4; case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return 5;
	case SDL_GAMEPAD_BUTTON_DPAD_UP: return 6; case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return 7; case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return 8;
	case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return 9; default: return -1;
	}
}
static volatile int ext_l2, ext_r2, pad_l3, pad_r3;   /* the controller's: the Vita TV layout's shoulder pair, its stick clicks */
/* A game's item cursor with a button of its own (Phantasy Star Nova, issue 10: its L both locks on and steps a cursor down
 * the Subpalette; packs/PCSG00351/hooks.c psn_cursor_pad). The game's hooks set window_item_cursor_offered, and the F10
 * Controls page then offers "item_cursor" (own, the default: L only locks on; l: the game's own L) and the key. With "own" the hooks
 * ask window_item_cursor_held() in L's place: held while the Item cursor key is, or a controller's left stick click (not
 * in a PS TV layout, where L3 is the game's), and for 70 ms of every 120 for each notch of the mouse wheel (captured). */
int window_item_cursor_offered;
static volatile uint64_t ic_pulse_ns; static volatile int ic_pending;   /* the wheel's notches: the current one's start, the ones waiting */
static volatile int ic_pad;   /* the controller's left stick click held */
static void item_cursor_wheel(void) {
	const uint64_t t = SDL_GetTicksNS();
	if (t - ic_pulse_ns >= 120000000ull) ic_pulse_ns = t; else if (ic_pending < 3) ic_pending++;
}
int window_item_cursor_held(void) {
	const uint64_t t = SDL_GetTicksNS();
	if (ic_pending > 0 && t - ic_pulse_ns >= 120000000ull) { ic_pulse_ns = t; ic_pending--; }
	return kb_binds[KB_ITEM_CURSOR].held || ic_pad || (ic_pulse_ns && t - ic_pulse_ns < 70000000ull);
}
static void tilt_section_update(void) {
	uint64_t t = __atomic_load_n(&tilt_tick_ns, __ATOMIC_RELAXED);
	int on = t && SDL_GetTicksNS() - t < 250000000ull;
	if (on && !tilt_section) {   /* what tilts, as a badge (overlay.cpp) */
		const char *title = tilt_kind == 2 ? "Slide" : "Balance", *verb = tilt_kind == 2 ? "steer" : "tilt";
		char msg[160];
		if (kbm_on) snprintf(msg, sizeof msg, "[%s] [%s] %s left / right", SDL_GetKeyName(kb_binds[KB_MOVE_LEFT].kc), SDL_GetKeyName(kb_binds[KB_MOVE_RIGHT].kc), verb);
		else if (!pad_gyro) snprintf(msg, sizeof msg, "Left stick: %s left / right", verb);
		else snprintf(msg, sizeof msg, "Tilt the controller to %s", verb);
		overlay_toast_titled(title, msg, 5.0);
	}
	tilt_section = on;
}
static void kb_reload(void) {   /* the bindings from settings (at start, and when the menu closes: a rebind may have changed them) */
	for (int i = 0; i < KB_N; i++) {
		char b[48]; const char *name = settings_str(kb_binds[i].key, kb_binds[i].def, b, sizeof b);
		SDL_Keycode k = SDL_GetKeyFromName(name);
		kb_binds[i].kc = k != SDLK_UNKNOWN || !*name ? k : SDL_GetKeyFromName(kb_binds[i].def);   /* (empty: its key went to another action, not back to the default) */
	}
	char sb[16]; shoulders_swapped = !strcmp(settings_str("shoulder_buttons", "triggers", sb, sizeof sb), "bumpers");
	char kl[16]; pc_layout_set = strcmp(settings_str("kb_layout", "pc", kl, sizeof kl), "classic") != 0;
	pc_reload();
	char pl[16]; settings_str("pad_layout", "recommended", pl, sizeof pl); pad_layout = !strcmp(pl, "classic") ? 0 : !strcmp(pl, "vitatv") ? 1 : 2;
}
int window_kb_count(void) { return window_slot_pos ? KB_N : window_item_cursor_offered ? KB_N - KB_SLOTS : window_ext_offered ? KB_ITEM_CURSOR : KB_WHEEL; }   /* (the game's own keys last: listed for a game that has them) */
int window_pad_vitatv(void) { return window_ext_offered && pad_layout == 1; }
int window_pad_recommended(void) { return window_ext_offered && window_slot_direct && pad_layout == 2; }
static int game_in_play(void) { int x, y; return window_slot_pos && window_slot_pos(0, &x, &y); }   /* (the game's word: its field is up, no menu) */
uint32_t window_ext_buttons(void) {
	if (!window_ext_offered || overlay_is_open() || overlay_dialog_active()) return 0;
	const int tv = pad_layout == 1;
	return (ext_l2 && tv ? 0x100u : 0) | ((ext_r2 && tv) || kb_binds[KB_ITEM_USE].held ? 0x200u : 0)
	     | ((pad_l3 && pad_layout) || kb_binds[KB_RADAR].held ? 0x2u : 0) | (pad_r3 || kb_binds[KB_VIEW].held ? 0x4u : 0);
}
const char *window_kb_label(int i) { return i >= 0 && i < KB_N ? kb_binds[i].label : ""; }
const char *window_kb_key_name(int i) { return i >= 0 && i < KB_N ? SDL_GetKeyName(kb_binds[i].kc) : ""; }
void window_kb_bind(int i, SDL_Keycode k) {   /* the menu's Rebind: that action now on that key (a key another action had is taken from it) */
	if (i < 0 || i >= KB_N || k == SDLK_UNKNOWN) return;
	for (int j = 0; j < KB_N; j++) if (j != i && kb_binds[j].kc == k) { kb_binds[j].kc = SDLK_UNKNOWN; settings_set_str(kb_binds[j].key, ""); }
	if (window_pc_layout() && kb_with_pc(i)) pc_give_up(k, 0);
	kb_binds[i].kc = k; settings_set_str(kb_binds[i].key, SDL_GetKeyName(k)); settings_save();
}
void window_kb_reset(void) { for (int i = 0; i < KB_N; i++) settings_set_str(kb_binds[i].key, kb_binds[i].def); kb_reload(); if (window_pc_layout()) for (int i = 0; i < KB_N; i++) if (kb_with_pc(i)) pc_give_up(kb_binds[i].kc, 1); settings_save(); }
int window_kbm_active(void) { return kbm_on; }
/* a game's raw-look hook, once per game frame: the mouse's motion since its last call, in counts (y down),
 * and whether the mouse is looking at all (0: nothing to apply, the deltas are 0) */
/* RECOMP_INPUT_MOUSE="from-to:dx,dy;...": mouse counts per call over presented-frame ranges -- a headless
 * test's mouse (the raw-look hooks), as RECOMP_INPUT_STICKS is its sticks (display.c) */
extern uint64_t display_frames(void);
static int mouse_script(float *ix, float *iy) {
	static const char *s = (const char *)-1; if (s == (const char *)-1) s = getenv("RECOMP_INPUT_MOUSE");
	int hit = 0; uint64_t f = display_frames();
	for (const char *q = s; q && *q; ) {
		unsigned long a = strtoul(q, (char **)&q, 10), z = a; float vx = 0, vy = 0;
		if (*q == '-') z = strtoul(q + 1, (char **)&q, 10);
		if (*q == ':') { vx = strtof(q + 1, (char **)&q); if (*q == ',') vy = strtof(q + 1, (char **)&q); }
		if (f >= a && f <= z) { *ix += vx; *iy += vy; hit = 1; }
		if (*q == ';') q++; else break;
	}
	return hit;
}
int window_mouse_delta(float *dx, float *dy) {
	int x = __atomic_exchange_n(&mouse_dx_q8, 0, __ATOMIC_RELAXED), y = __atomic_exchange_n(&mouse_dy_q8, 0, __ATOMIC_RELAXED);
	raw_taken_us = now_us();
	float ix = 0, iy = 0; int scripted = mouse_script(&ix, &iy);
	if (!rel_on && !scripted) { *dx = *dy = 0; return 0; }
	*dx = (rel_on ? x / 256.0f : 0) + ix; *dy = (rel_on ? y / 256.0f : 0) + iy; return 1;
}
float window_mouse_sens(void) { return (float)settings_float("mouse_sens", 1.0); }
int window_mouse_invert(void) { return settings_int("mouse_invert", 0) != 0; }
/* direct mouse aim (raw look: a game's hook writing mouse counts into its camera, hooks.c), the menu's Mouse aim and F8
 * live (setting raw_look): on by default in a played run -- a game with no such hook, or a hook not in play, leaves the
 * motion to the stick stand-in above by itself, so it never takes the mouse look away. Off: always the stand-in, which
 * the stick's own curve and speed make stepped and late (a fresh install's Killzone, 2026-10-22). A scripted run
 * (RECOMP_HEADLESS) keeps the stand-in, as its recorded input was made with */
static int raw_look = -1;
int window_raw_look(void) {
	if (raw_look < 0) raw_look = getenv("RECOMP_RAW_LOOK") ? atoi(getenv("RECOMP_RAW_LOOK")) != 0 : settings_int("raw_look", getenv("RECOMP_HEADLESS") ? 0 : 1) != 0;   /* (RECOMP_RAW_LOOK: a test's) */
	return raw_look;
}
void window_set_raw_look(int on) { raw_look = on != 0; settings_set_int("raw_look", raw_look); settings_save(); }
static void raw_look_toggle(void) {
	window_set_raw_look(!window_raw_look());
	overlay_toast_titled("Mouse aim", raw_look ? "Direct: the game turns as far as the mouse moves [F8]" : "Stick: the mouse drives the right stick [F8]", 3.0);
}
static int kb_find(SDL_Keycode k) { for (int i = 0; i < KB_N; i++) if (kb_binds[i].kc == k && k != SDLK_UNKNOWN) return i; return -1; }

/* ---- aspect modes (the overlay's Display page, settings key "aspect"): how the Vita's 960x544
 * picture meets a window of any other shape. fit (today's default): letterbox, the whole picture
 * visible, bars where it doesn't reach. stretch: fills the window, non-uniform scale, no bars, the
 * picture distorted. fill: uniform scale to cover the window with no bars, cropping whatever
 * overhangs on one axis, centred. One function computes both rects (the window.c present loop's
 * blit source/destination AND mouse_to_touch's inverse of it) so a touch always lands under the
 * pixel it looks like it's under, in every mode -- see present_rect's own comment. */
enum { ASPECT_FIT, ASPECT_STRETCH, ASPECT_FILL };
static int aspect_mode = ASPECT_FIT;
static const char *aspect_name(int m) { return m == ASPECT_STRETCH ? "stretch" : m == ASPECT_FILL ? "fill" : "fit"; }
int window_get_aspect(void) { return aspect_mode; }
void window_set_aspect(int mode) {
	if (mode < ASPECT_FIT || mode > ASPECT_FILL) return;
	aspect_mode = mode;
	settings_set_str("aspect", aspect_name(mode)); settings_save();
}
int window_get_fullscreen(void) { return win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0; }
/* ---- window mode (settings "window_mode": 0 windowed, 1 borderless fullscreen -- the desktop's own mode, what "fullscreen" has
 * always been -- 2 exclusive fullscreen at the desktop's resolution; "fullscreen" 0/1 kept beside it for older builds), and the
 * monitor (settings "display_index", SDL_GetDisplays' order). The menu's Display page; both on the window thread */
static int full_plain;   /* (below) Fullscreen was asked for and opened as Borderless is */
int window_get_mode(void) {
	if (!win || !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)) return 0;
	return full_plain || SDL_GetWindowFullscreenMode(win) ? 2 : 1;
}
/* Borderless on an AMD card (Vulkan): the window one pixel row taller than the screen, the row out of sight. AMD's driver takes a
 * window of exactly the screen's size for its own exclusive fullscreen, and with a 4K desktop that switch never came back: a
 * black screen, the window loop stuck in the swapchain, "not responding" until it was killed (issue 32: RX 580, 3840 x 2160;
 * the same PC at 1080p was fine). That PC's player says it works this way (0.3.7). Fullscreen is this same window there: SDL's own
 * way sets the display's mode again and makes the window exactly the screen's size, and hung in the same way every time. Not on
 * other cards: their drivers may use the exact size for variable refresh. RECOMP_BORDERLESS_OVERSCAN=0|1 picks */
static SDL_GPUDevice *gpu;   /* (below, with the present path) */
static int overscan_wanted(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("RECOMP_BORDERLESS_OVERSCAN"), *dv = gpu ? SDL_GetGPUDeviceDriver(gpu) : 0;
		const char *name = gpu ? SDL_GetStringProperty(SDL_GetGPUDeviceProperties(gpu), SDL_PROP_GPU_DEVICE_NAME_STRING, "") : "";
		v = e && *e ? *e != '0' : dv && !strcmp(dv, "vulkan") && (SDL_strcasestr(name, "radeon") || SDL_strcasestr(name, "amd"));
	}
	return v;
}
int window_fullscreen_plain(void) { return overscan_wanted(); }   /* (the menu's text) Fullscreen is the same window as Borderless on this card */
static void overscan_apply(void) {   /* after every change of the window's size: SDL puts the screen's own back */
	if (win && (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) && !SDL_GetWindowFullscreenMode(win) && overscan_wanted()) plat_window_overscan(SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0));
}
/* a fullscreen mode is on trial until its pictures have reached the screen for a while (mode_trial_present). If the switch hangs
 * the game instead, the mark stays in the settings file and the next start opens in a window: without it every start went back
 * into the same hang, and only editing the file by hand helped (issue 32) */
#define MODE_TRIAL "window_mode_trial"
static uint64_t mode_trial_us; static int mode_trial_shown;   /* (window thread) when the mode was asked for, 0 none; pictures since */
static const char *mode_name(int m) { return m == 2 ? "Fullscreen" : m == 1 ? "Borderless" : "Windowed"; }
static void mode_trial_start(int m) {
	settings_set_own(MODE_TRIAL, m == 2 ? "2" : "1"); settings_save();
	mode_trial_us = now_us(); mode_trial_shown = 0;
}
static void mode_trial_end(void) { if (mode_trial_us) { mode_trial_us = 0; settings_set_own(MODE_TRIAL, "0"); settings_save(); } }
static void mode_trial_present(uint32_t w, uint32_t h) {
	if (!mode_trial_us) return;
	int pw = 0, ph = 0; if (!mode_trial_shown && SDL_GetWindowSizeInPixels(win, &pw, &ph) && ((uint32_t)pw != w || (uint32_t)ph != h)) return;   /* (still the size before) */
	if (++mode_trial_shown == 1) fprintf(stderr, "    window: %s, the first picture after %.0f ms (%u x %u)\n", mode_name(window_get_mode()), (now_us() - mode_trial_us) / 1e3, w, h);
	if (mode_trial_shown >= 30 && now_us() - mode_trial_us > 2000000) mode_trial_end();
}
static void apply_mode(int m) {
	if (!win) return;
	const int plain = m == 2 && overscan_wanted(), was = window_get_mode();
	fprintf(stderr, "    window: to %s%s\n", mode_name(m), plain ? " (on this card the same window as Borderless)" : "");
	if (m) mode_trial_start(m); else mode_trial_end();
	const int same = m && was && (plain || m == 1) && !SDL_GetWindowFullscreenMode(win);   /* (Borderless to a Fullscreen that is the same window, or back: nothing to switch) */
	full_plain = plain;
	if (same) { overscan_apply(); return; }
	if (m == 2 && !plain) {
		const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(win));
		SDL_SetWindowFullscreenMode(win, dm);   /* (the desktop's resolution and refresh, exclusive) */
	} else SDL_SetWindowFullscreenMode(win, NULL);   /* (borderless: the desktop's own mode) */
	SDL_SetWindowFullscreen(win, m != 0);
	overscan_apply();
}
void window_set_fullscreen(int on) {
	apply_mode(on ? settings_int("window_mode", 1) == 2 ? 2 : 1 : 0);
	settings_set_int("fullscreen", on != 0); settings_save();
}
void window_set_mode(int m) {
	if (m < 0 || m > 2) return;
	apply_mode(m);
	settings_set_int("window_mode", m); settings_set_int("fullscreen", m != 0); settings_save();
}
int window_display_count(void) { int n = 0; SDL_DisplayID *ids = SDL_GetDisplays(&n); SDL_free(ids); return n; }
int window_display_label(int i, char *buf, int n) {   /* "1: 2560 x 1440, 144 Hz" */
	int c = 0; SDL_DisplayID *ids = SDL_GetDisplays(&c);
	int ok = ids && i >= 0 && i < c;
	if (ok) { const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(ids[i]);
		const int w = dm ? (int)(dm->w * dm->pixel_density) : 0, h = dm ? (int)(dm->h * dm->pixel_density) : 0;
		if (dm && dm->refresh_rate > 0) snprintf(buf, (size_t)n, "%d: %d \xc3\x97 %d, %.0f Hz", i + 1, w, h, dm->refresh_rate);
		else snprintf(buf, (size_t)n, "%d: %d \xc3\x97 %d", i + 1, w, h); }
	SDL_free(ids);
	return ok;
}
int window_display_current(void) {
	int c = 0, cur = 0; SDL_DisplayID *ids = SDL_GetDisplays(&c); const SDL_DisplayID d = win ? SDL_GetDisplayForWindow(win) : 0;
	for (int i = 0; ids && i < c; i++) if (ids[i] == d) cur = i;
	SDL_free(ids);
	return cur;
}
static int mode_fell_back;   /* the mode a start left for a window (window_run) */
static void move_to_display(int i) {   /* (fullscreen: out, moved, back in -- a window changes monitor only while windowed) */
	int c = 0; SDL_DisplayID *ids = SDL_GetDisplays(&c);
	if (win && ids && i >= 0 && i < c) {
		const int m = window_get_mode();
		if (m) SDL_SetWindowFullscreen(win, false);
		SDL_SetWindowPosition(win, (int)SDL_WINDOWPOS_CENTERED_DISPLAY(ids[i]), (int)SDL_WINDOWPOS_CENTERED_DISPLAY(ids[i]));
		if (m) apply_mode(m);
	}
	SDL_free(ids);
}
void window_display_set(int i) { move_to_display(i); settings_set_int("display_index", i); settings_save(); }
/* the window's input focus, as the event loop last saw it: the audio's mute in the background and the menu's pause on it */
static volatile int win_focused = 1;
int window_focused(void) { return win_focused; }
/* ---- wider aspect ratios (settings "aspect_ratio": native | 4:3 | 21:9 | 32:9 | window): the factor k the game's
 * horizontal view is widened by -- its camera hook (hooks.c, aspect_widen) builds the projection that
 * much wider into the same 960x544 frame, and the window shows that frame k times wider than native.
 * Only for a game whose conf declares such a hook (RECOMP_ASPECT_HOOK=1 in its RUN_ENV): without one the
 * picture would only be stretched. 1 = native (960:544, 1.765:1). */
static volatile uint32_t win_pw, win_ph;   /* the swapchain's size in pixels, as the present loop last saw it */
/* the setting's default: "native", or the game's RECOMP_ASPECT_DEFAULT (Phantasy Star Nova: "window", the screen's own
 * shape -- a 16:9 screen is within 2% of native, so it plays exactly as before) */
const char *window_aspect_default(void) {
	static const char *d; if (!d) { const char *e = getenv("RECOMP_ASPECT_DEFAULT"); d = e && (!strcmp(e, "21:9") || !strcmp(e, "32:9") || !strcmp(e, "window")) ? e : "native"; }
	return d;
}
int window_aspect_supported(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_ASPECT_HOOK"); v = e && *e == '1'; } return v; }
float window_aspect_widen(void) {
	if (!window_aspect_supported()) return 1.0f;
	static const char *env = (const char *)-1; if (env == (const char *)-1) env = getenv("RECOMP_ASPECT");   /* (read once: this runs per draw) */
	char b[16]; if (env) snprintf(b, sizeof b, "%s", env); else settings_str("aspect_ratio", window_aspect_default(), b, sizeof b);   /* RECOMP_ASPECT wins (headless tests) */
	const float native = 960.0f / 544.0f;
	float a = !strcmp(b, "21:9") ? 21.0f / 9.0f : !strcmp(b, "32:9") ? 32.0f / 9.0f : 0;
	const int win_shape = !strcmp(b, "window");
	if (win_shape && win_pw && win_ph) a = (float)win_pw / (float)win_ph;
	float k = a > 0 ? a / native : 1.0f;
	if (win_shape && k < 1.10f) return 1.0f;   /* the window's shape: a 16:9 screen, and a maximised window under a taskbar (1920 x 1009: 1.08), keep the native picture */
	return k < 1.02f ? 1.0f : k > 2.5f ? 2.5f : k;   /* narrower than native: native (letterboxed as before) */
}
/* 4:3: how much taller than native the view is (1.32), the same from side to side; 1 with any other setting. Only for a game
 * whose hook does that (hooks.h aspect_heighten_supported). "window" stays native on a narrower screen, bars above and below */
int window_aspect_tall;
float window_aspect_heighten(void) {
	if (!window_aspect_tall || !window_aspect_supported()) return 1.0f;
	static const char *env = (const char *)-1; if (env == (const char *)-1) env = getenv("RECOMP_ASPECT");
	char b[16]; if (env) snprintf(b, sizeof b, "%s", env); else settings_str("aspect_ratio", window_aspect_default(), b, sizeof b);
	return !strcmp(b, "4:3") ? (960.0f / 544.0f) / (4.0f / 3.0f) : 1.0f;
}
/* the shape of the frame on screen: a flat frame (gfx_gpu.c RECOMP_ASPECT_FLAT_2D: no 3D world in it, its 2D drawn k
 * times wide) shows at the native shape, pillarboxed. flat_in: the renderer's word for the frame it is presenting;
 * gflat: each GPU frame's, kept with it; pic_flat: the one on screen, which present_rect and the touch mapping use */
static volatile int flat_in, pic_flat;
void window_frame_flat(int flat) { flat_in = flat != 0; }
static float pic_widen(void) { return pic_flat ? 1.0f : window_aspect_widen() / window_aspect_heighten(); }   /* (below 1: 4:3) */
/* the visible source sub-rect (sx,sy,sw,sh: fit/stretch show it all; fill crops it, centred, to the
 * window's own aspect) and where it lands in the window (dx,dy,dw,dh) -- source and window sizes in
 * any consistent unit (window points for mouse_to_touch's 960x544; actual texture pixels, which may
 * be render-scaled, for the present loop's blit): the aspect ratio is the same either way (960:544),
 * so both callers get the same rects as fractions of their own inputs. */
static void present_rect(float ww, float wh, float sw, float sh,
                          float *sx, float *sy, float *sw_out, float *sh_out,
                          float *dx, float *dy, float *dw, float *dh) {
	switch (aspect_mode) {
	case ASPECT_STRETCH:
		*sx = 0; *sy = 0; *sw_out = sw; *sh_out = sh;
		*dx = 0; *dy = 0; *dw = ww; *dh = wh;
		break;
	case ASPECT_FILL: {
		float wa = ww / wh, sa = (960.0f / 544.0f) * pic_widen();   /* the picture's shape, whatever the frame's pixel ratio (gfx_gpu.c may render it wider) */
		if (wa > sa) { *sw_out = sw; *sh_out = sh * sa / wa; *sx = 0; *sy = (sh - *sh_out) * 0.5f; }
		else { *sh_out = sh; *sw_out = sw * wa / sa; *sy = 0; *sx = (sw - *sw_out) * 0.5f; }
		*dx = 0; *dy = 0; *dw = ww; *dh = wh;
		break;
	}
	default: {   /* ASPECT_FIT: the whole frame, letterboxed, shown window_aspect_widen() times wider than native */
		float ew = sh * (960.0f / 544.0f) * pic_widen();   /* the picture's width at this height: its shape, not the frame's pixel ratio (gfx_gpu.c may render it wider) */
		float s = ww / ew < wh / sh ? ww / ew : wh / sh;
		*sx = 0; *sy = 0; *sw_out = sw; *sh_out = sh;
		*dw = ew * s; *dh = sh * s; *dx = (ww - *dw) * 0.5f; *dy = (wh - *dh) * 0.5f;
	}
	}
}
/* the mouse (window points) as a front-panel position, through present_rect's own picture (fit,
 * stretch or filled and cropped). Outside the visible picture: 0, unless clamping a drag to its
 * edge. present_rect's source rect is in 960x544 "screen" points; the touch panel is exactly double
 * that in both axes (1920x1088), as the hardware's panel is to its screen. */
static int mouse_to_touch(float mx, float my, int clamp, int *tx, int *ty) {
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	if (w <= 0 || h <= 0) return 0;
	float sx, sy, sw, sh, dx, dy, dw, dh;
	present_rect((float)w, (float)h, 960.f, 544.f, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh);
	float u = (mx - dx) / dw, v = (my - dy) / dh;
	if (!clamp && (u < 0 || u >= 1 || v < 0 || v >= 1)) return 0;
	u = u < 0 ? 0 : u > 0.9999f ? 0.9999f : u; v = v < 0 ? 0 : v > 0.9999f ? 0.9999f : v;
	float px = sx + u * sw, py = sy + v * sh;   /* a point in the 960x544 screen, inside the visible crop */
	extern int gfx_gpu_hud_moves(void);
	if (!pic_flat && gfx_gpu_hud_moves()) {   /* a wide frame, or a smaller HUD: a HUD element sits where gfx_gpu.c hud_layout put it -- the point on it, where the game has it */
		extern int gfx_gpu_hud_touch_map(float xw, float yw, float *xn, float *yn);
		float xn, yn; if (gfx_gpu_hud_touch_map(px / 480.f - 1.f, 1.f - py / 272.f, &xn, &yn)) { px = (xn + 1.f) * 480.f; py = (1.f - yn) * 272.f; }
		px = px < 0 ? 0 : px > 959.99f ? 959.99f : px; py = py < 0 ? 0 : py > 543.99f ? 543.99f : py;
	}
	*tx = (int)(px * 2.f); *ty = (int)(py * 2.f);
	return 1;
}

/* the inverse, for drawing a touch where it lands: a panel point (front coordinates; the rear panel's
 * are the same space) to window points */
static void touch_to_point(int tx, int ty, float *x, float *y);
void window_touch_to_point(int tx, int ty, float *x, float *y) { touch_to_point(tx, ty, x, y); }
static void touch_to_point(int tx, int ty, float *x, float *y) {
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	float sx, sy, sw, sh, dx, dy, dw, dh;
	present_rect((float)w, (float)h, 960.f, 544.f, &sx, &sy, &sw, &sh, &dx, &dy, &dw, &dh);
	*x = dx + (tx * 0.5f - sx) / sw * dw; *y = dy + (ty * 0.5f - sy) / sh * dh;
}
/* an item slot's key, for the overlay to draw over the slot (window points) with the key's name: only while the keyboard is
 * in use and the game takes a tap there now (window_slot_pos) -- not in its menus or story scenes. 0: nothing to draw */
int window_pad_family(void);
static void slot_to_point(int tx, int ty, float *x, float *y) {   /* a slot's place in the window: where the wide picture draws its HUD group (mouse_to_touch's reverse) */
	extern int gfx_gpu_hud_touch_unmap(float xn, float yn, float *xw, float *yw); extern int gfx_gpu_hud_moves(void);
	float xw, yw; if (!pic_flat && gfx_gpu_hud_moves() && gfx_gpu_hud_touch_unmap(tx / 960.f - 1.f, 1.f - ty / 544.f, &xw, &yw)) { tx = (int)lroundf((xw + 1.f) * 960.f); ty = (int)lroundf((1.f - yw) * 544.f); }
	touch_to_point(tx, ty, x, y);
}
int window_slot_label(int slot, float *x, float *y, const char **name) {
	int tx, ty;
	if (window_slot_pos && layer_on && !kbm_on && slot >= 0 && slot < KB_SLOTS && window_pad_recommended()) {   /* the controller's layer: its buttons */
		static const char *const xb[10] = {"Y", "B", "A", "X", "LS", "<", "^", ">", "v", "RS"};
		static const char *const ps[10] = {"\xe2\x96\xb3", "\xe2\x97\x8b", "\xe2\x9c\x95", "\xe2\x96\xa1", "L3", "<", "^", ">", "v", "R3"};   /* (triangle, circle, cross, square) */
		static const char *const nin[10] = {"X", "A", "B", "Y", "LS", "<", "^", ">", "v", "RS"};
		if (!window_slot_pos(slot, &tx, &ty)) return 0;
		const int fam = window_pad_family(); slot_to_point(tx, ty, x, y); *name = (fam == 1 ? xb : fam == 2 ? nin : ps)[slot];
		return 1;
	}
	if (!window_slot_pos || !kbm_on || slot < 0 || slot >= KB_SLOTS) return 0;
	const SDL_Keycode k = kb_binds[KB_N - KB_SLOTS + slot].kc;
	if (k == SDLK_UNKNOWN || !window_slot_pos(slot, &tx, &ty)) return 0;
	slot_to_point(tx, ty, x, y); *name = SDL_GetKeyName(k);
	return 1;
}

/* ---- the Controls page (read-only): the GAME's controls -- the mappings kb_binds (the defaults; rebindable)/pad_bit (below) and
 * mouse_to_touch (above) actually implement, kept here as one small table so the overlay can show them
 * without reaching into this file's own logic. Keep in sync with those if a binding changes. The host's
 * own hotkeys (F1, F2, F10, F12, Guide, R3, the menu bar) are overlay.cpp's shortcuts table: keep that in
 * sync with the event loop below. */
static const char *const ctrl_rows[][3] = {
	{"D-pad", "Arrow keys", "D-pad"},
	{"Cross / Circle / Square / Triangle", "Space / C / F / E", "Cross / Circle / Square / Triangle (Xbox: A / B / X / Y)"},
	{"Start / Select", "Enter / Tab", "Options / Share or Create (Xbox: Menu / View)"},
	{"L / R", "Right mouse / left mouse (or Q / R)", "L2 / R2 (Xbox: LT / RT)"},
	{"Left / right stick", "WASD / the mouse", "Left / right stick"},
	{"Front touch panel", "Left mouse button (click, drag); hold Alt first while the mouse looks; a swipe prompt: just drag; a two-finger turn: hold and drag down / up; a touchscreen: touch the picture", "Touchpad; or hold L1: a stick + Cross / L2 / R2 (both sticks: two fingers); a two-finger turn: both sticks out, rolled"},
	{"Rear touch panel", "Right mouse button (click, drag); hold Alt first while the mouse looks; a touchscreen: touch with R1 held", "Touchpad with R1 held; or hold R1: a stick + Cross / L2 / R2 (both sticks: two fingers)"},
	{"Motion sensor (tilt, aim)", "--", "Gyro (DS4/DualSense); R3 recentres"},
	{"A PS TV layout's L2 / R2 / L3 / R3 (controller only)", "--", "L1 / R1 / L3 / R3"},
};
/* the pad column with "shoulder_buttons" = bumpers (the bumpers are L and R, the triggers hold the touch cursor) */
static const char *const ctrl_rows_swapped[][2] = {
	{"L / R", "L1 / R1 (Xbox: LB / RB)"},
	{"Front touch panel", "Touchpad; or hold L2: a stick + Cross / L1 / R1 (both sticks: two fingers); a two-finger turn: both sticks out, rolled"},
	{"Rear touch panel", "Touchpad with R2 held; or hold R2: a stick + Cross / L1 / R1 (both sticks: two fingers)"},
	{"A PS TV layout's L2 / R2 / L3 / R3 (controller only)", "L2 / R2 / L3 / R3"},
};
extern int display_pstv_looked(void);
int window_controls_count(void) { return (int)(sizeof ctrl_rows / sizeof ctrl_rows[0]) - !display_pstv_looked(); }   /* (the last row: a PS TV layout's, only in a game that has one) */
void window_controls_row(int i, const char **action, const char **key, const char **pad) {
	if (i < 0 || i >= window_controls_count()) { *action = *key = *pad = ""; return; }
	*action = ctrl_rows[i][0]; *key = ctrl_rows[i][1]; *pad = ctrl_rows[i][2];
	if (shoulders_swapped) for (size_t j = 0; j < sizeof ctrl_rows_swapped / sizeof ctrl_rows_swapped[0]; j++) if (!strcmp(*action, ctrl_rows_swapped[j][0])) *pad = ctrl_rows_swapped[j][1];
}
int window_touch(int *x, int *y) { *x = touch_x; *y = touch_y; return touch_down; }
/* A game hook's word that the game wants a front-panel swipe now (Killzone: a brutal melee / interrogation gesture window):
 * with the mouse captured (keyboard + mouse), the left button then drags a touch instead of firing -- from the panel's
 * centre, moved by the mouse's motion -- so a quick drag lands inside the window. Without it a swipe meant Alt for the
 * cursor, finding the spot, then dragging, and the window was over (found in testing, 2026-10-19). Valid for 200 ms a call. */
static uint64_t gesture_hint_ns;
void window_touch_gesture_hint(void) { __atomic_store_n(&gesture_hint_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
/* (never in a PS TV layout: no touch screen there, and its prompts want the stick itself, which a swipe would have muted) */
extern int display_pstv_active(void);
static int gesture_wanted(void) { uint64_t t = __atomic_load_n(&gesture_hint_ns, __ATOMIC_RELAXED); return t && SDL_GetTicksNS() - t < 200000000ull && !display_pstv_active(); }
static int gesture_drag;   /* the left button is dragging a touch (gesture_wanted when it went down) */
/* ... and with a pad: while the window is open a flick of the right stick is a swipe that way -- a touch from the panel's centre
 * 450 points out over 80 ms (the stick muted for the game meanwhile). Pressing a bumper, moving the cursor and dragging with
 * Cross never fit a 0.8 s interrogation window (found in testing, 2026-10-20). Another flick needs the stick back near the centre. */
static volatile int flick_down, flick_x, flick_y;
static uint64_t gesture_t0;
/* A game hook's word that the game wants a two-finger twist now (Killzone: a valve or an explosive being planted -- two
 * touches anywhere on the front panel, turned by how much the line between them turns). The pad: each stick is a thumb
 * on the wheel -- its finger sits out from the panel's centre the way the stick points, so both sticks pushed apart and rolled
 * the same way turn the line between them (one stick rolled around the other at rest does too); the fingers are down while
 * either stick is out, and the game sees the sticks centred meanwhile. Keyboard + mouse: the left button grips (two fingers
 * either side of the centre) and dragging down turns them clockwise, up anticlockwise; the camera stays. Settled on this
 * design, 2026-10-20 (two cursors with a press held made rolling them around each other too fiddly). Valid for 200 ms a call. */
static uint64_t twist_hint_ns;
void window_touch_twist_hint(void) { __atomic_store_n(&twist_hint_ns, SDL_GetTicksNS(), __ATOMIC_RELAXED); }
static int twist_wanted(void) { uint64_t t = __atomic_load_n(&twist_hint_ns, __ATOMIC_RELAXED); return t && SDL_GetTicksNS() - t < 200000000ull && !display_pstv_active(); }   /* (nor this) */
static volatile int twist_down, twist_x[2], twist_y[2];
static int twist_drag, twist_pad;   /* the left button / the sticks hold the twist's fingers down */
static float twist_ang;             /* the left button's twist: radians, clockwise on the panel */
static void twist_place(float a) {  /* the left button's two fingers, 300 points either side of the centre at angle a */
	const int dx = (int)lroundf(cosf(a) * 300), dy = (int)lroundf(sinf(a) * 300);
	twist_x[0] = 960 - dx; twist_y[0] = 544 - dy; twist_x[1] = 960 + dx; twist_y[1] = 544 + dy;
}
/* every contact on a panel now (port 0 front, 1 rear), each with a key that stays the same while
 * it's held (display.c gives each new key a new report id): 1 the mouse, 2 / 3 the bumper cursors, 4 a flick,
 * 5 / 6 a twist, 10+n touchpad finger n, 20+n touchscreen finger n. Returns how many, at most `max`. */
static int last_touch_key[2];   /* the input behind each panel's latest contact (window_last_touch_key) */
int window_last_touch_key(int port) { return last_touch_key[port & 1]; }
int window_touch_contacts(int port, int *keys, int *xs, int *ys, int max) {
	int n = 0;
	#define ADD(k, x, y) do { if (n < max) { keys[n] = (k); xs[n] = (x); ys[n] = (y); n++; } } while (0)
	if (port == 0 && touch_down) ADD(1, touch_x, touch_y);
	if (port == 1 && mouse_rear_down) ADD(1, mouse_rear_x, mouse_rear_y);
	if (cur_down && cur_mode == port + 1) ADD(2, cur_x[port], cur_y[port]);
	if (cur_down && cur2_on && cur_mode == port + 1) ADD(3, cur2_x[port], cur2_y[port]);   /* (the second cursor: key 3) */
	if (port == 0 && flick_down) ADD(4, flick_x, flick_y);   /* (a right-stick flick's swipe: key 4) */
	if (port == 0 && SDL_GetTicksNS() < slot_tap_until) ADD(7, slot_tap_x, slot_tap_y);   /* (an item slot key's tap: key 7) */
	if (port == 0 && twist_down) { ADD(5, twist_x[0], twist_y[0]); ADD(6, twist_x[1], twist_y[1]); }   /* (a twist's two fingers: keys 5, 6) */
	for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i] && tp_port[i] == port) ADD(10 + i, tp_x[i], tp_y[i]);
	for (int i = 0; i < ST_FINGERS; i++) if (st_down[i] && st_port[i] == port) ADD(20 + i, st_x[i], st_y[i]);   /* (a touchscreen's fingers: keys 20+) */
	#undef ADD
	if (n && port >= 0 && port < 2) last_touch_key[port] = keys[0];
	return n;
}
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int touchpad_active(void) { for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i]) return 1; return 0; }
/* everything gamepad touch holds, let go: the menu opened, or the pad went away */
static void gamepad_touch_release(void) {
	motion_pause();   /* (and the gyro: the next sample starts a fresh interval) */
	for (int i = 0; i < TP_FINGERS; i++) tp_down[i] = 0;
	cur_down = 0; cur_mode = 0; lb_held = rb_held = 0; ltrig_on = rtrig_on = 0; ptrig[0] = ptrig[1] = 0;
	cur2_on = 0; cur_used_l = cur_used_r = 0; cur_cross = cur_trig[0] = cur_trig[1] = 0; trig_touch[0] = trig_touch[1] = 0;
	twist_pad = 0; twist_down = twist_drag;
	ext_l2 = ext_r2 = pad_l3 = pad_r3 = 0;   /* (the PS TV extras: window_ext_buttons) */
	layer_on = 0; layer_btn = -1; sec_mode[0] = sec_mode[1] = 0;   /* (the Recommended layout's layer) */
	if (wheel_busy() && window_wheel_close) window_wheel_close(0);   /* (an open weapon wheel: closed, no change) */
	pc_release_all();   /* (the PC layout's held keys) */
	slot_held = -1;   /* (a held slot key: the menu took the keyboard) */
	mouse_rear_down = 0;
	for (int i = 0; i < ST_FINGERS; i++) st_down[i] = 0;   /* (and the screen's fingers: the menu takes the screen) */
}
/* A touchscreen (SDL's direct touch devices: a laptop's or a handheld's screen; a trackpad's fingers stay the mouse, unless
 * RECOMP_TOUCH_ANY=1, which takes any touch device's, a Mac trackpad's included, as the screen's: a multi-touch test without a
 * touchscreen). Each finger is a contact of its own on the front panel where it lands on the picture (one on the bars touches
 * nothing), held as it moves (clamped to the picture's edge), the rear panel's instead when RB is held as it lands, as the
 * touchpad's are. Six at once, the front panel's own limit. */
static int touch_any(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_TOUCH_ANY") != 0; return v; }
#define SCRIPT_TOUCH_ID ((SDL_TouchID)0x6e746976)   /* finger_script's device */
/* RECOMP_FINGER_SCRIPT="frame:down|move|up:finger:x,y;..." (x, y 0-1 across the window): those finger events pushed into SDL's
 * queue at those frames, a touchscreen of their own -- screen_finger's test without one (the windowed loop: a window is needed) */
static void finger_script(void) {
	static const char *p = (const char *)1; if (p == (const char *)1) p = getenv("RECOMP_FINGER_SCRIPT");
	extern uint64_t display_frames(void);
	while (p && *p) {
		unsigned long long f; char kind[8]; unsigned id; float x = 0, y = 0;
		const int n = sscanf(p, "%llu:%7[a-z]:%u:%f,%f", &f, kind, &id, &x, &y);
		if (n < 3) { p = 0; break; }
		if (display_frames() < f) break;
		SDL_Event ev; SDL_zero(ev);
		ev.type = !strcmp(kind, "down") ? SDL_EVENT_FINGER_DOWN : !strcmp(kind, "up") ? SDL_EVENT_FINGER_UP : SDL_EVENT_FINGER_MOTION;
		ev.tfinger.touchID = SCRIPT_TOUCH_ID; ev.tfinger.fingerID = (SDL_FingerID)id + 1; ev.tfinger.x = x; ev.tfinger.y = y; ev.tfinger.pressure = 1;
		SDL_PushEvent(&ev);
		fprintf(stderr, "    finger script: frame %llu: %s finger %u at %.3f,%.3f\n", (unsigned long long)display_frames(), kind, id, x, y);
		p = strchr(p, ';'); if (p) p++;
	}
}
/* RECOMP_KEY_SCRIPT="frame:down|up:key;..." (SDL's key names: 1, Space, Return): those key events pushed into SDL's queue at
 * those frames, as finger_script's touches -- a bound key's test in a scripted run (the item slot keys). "frame:wheel:1" is a
 * notch of the mouse wheel for the item cursor (item_cursor_wheel), as a captured mouse gives it. */
/* RECOMP_PAD_SCRIPT="frame:down|up:button;..." (SDL's gamepad button names: a, b, x, y, back, start, leftstick, rightstick,
 * leftshoulder, rightshoulder, dpup, dpdown, dpleft, dpright): a virtual controller, attached at the first entry, presses
 * those buttons at those frames -- a controller's test in a scripted run, through the same events a real one sends.
 * "frame:unplug:it" takes the controller away; the next entry after it plugs in another; "0:plug:it" first: it is there before the window opens
 * ("0:plug:switch" and "0:plug:ps5": as one of those makers') */
static uint64_t script_frame(void) {   /* the scripts' clock: the game's frames, and 60 a second on from there while the menu holds the game still (a test inside F10) */
	extern uint64_t display_frames(void);
	static uint64_t t0; const uint64_t f = display_frames();
	if (!overlay_game_paused()) { t0 = 0; return f; }
	if (!t0) t0 = now_us();
	return f + (now_us() - t0) * 60 / 1000000;
}
static void pad_script(void) {
	static const char *p = (const char *)1; if (p == (const char *)1) p = getenv("RECOMP_PAD_SCRIPT");
	static SDL_Joystick *vj; static uint64_t plug_at;
	extern uint64_t display_frames(void);
	if (!p || !*p || script_frame() < plug_at) return;
	if (!vj) {
		SDL_VirtualJoystickDesc d; SDL_INIT_INTERFACE(&d);
		d.type = SDL_JOYSTICK_TYPE_GAMEPAD; d.naxes = SDL_GAMEPAD_AXIS_COUNT; d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
		d.button_mask = (Uint32)((1ull << SDL_GAMEPAD_BUTTON_COUNT) - 1); d.axis_mask = (Uint32)((1u << SDL_GAMEPAD_AXIS_COUNT) - 1); d.name = "Scripted controller";
		if (!strncmp(p, "0:plug:switch", 13)) { d.vendor_id = 0x057e; d.product_id = 0x2009; } else if (!strncmp(p, "0:plug:ps5", 10)) { d.vendor_id = 0x054c; d.product_id = 0x0ce6; }
		const SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
		vj = id ? SDL_OpenJoystick(id) : 0;
		fprintf(stderr, "    pad script: virtual controller %s\n", vj ? "attached" : SDL_GetError());
		if (!vj) { p = 0; return; }
	}
	while (*p) {
		unsigned long long f; char kind[8], name[32];
		if (sscanf(p, "%llu:%7[a-z]:%31[^;]", &f, kind, name) < 3) { p = ""; break; }
		if (script_frame() < f) break;
		if (!strcmp(kind, "plug")) { p = strchr(p, ';'); p = p ? p + 1 : ""; continue; }
		if (!strcmp(kind, "axis")) {   /* "frame:axis:rightx=-32768": a stick held there (0 centres it) */
			char an[24]; int v = 0; const SDL_GamepadAxis ga = sscanf(name, "%23[a-z]=%d", an, &v) == 2 ? SDL_GetGamepadAxisFromString(an) : SDL_GAMEPAD_AXIS_INVALID;
			if (ga != SDL_GAMEPAD_AXIS_INVALID) SDL_SetJoystickVirtualAxis(vj, (int)ga, (Sint16)v);
			fprintf(stderr, "    pad script: frame %llu: axis %s\n", (unsigned long long)display_frames(), name);
			p = strchr(p, ';'); p = p ? p + 1 : ""; continue;
		}
		if (!strcmp(kind, "unplug")) {
			const SDL_JoystickID id = SDL_GetJoystickID(vj); SDL_CloseJoystick(vj); SDL_DetachVirtualJoystick(id); vj = 0;
			fprintf(stderr, "    pad script: frame %llu: unplugged\n", (unsigned long long)display_frames());
			p = strchr(p, ';'); p = p ? p + 1 : ""; plug_at = 0; if (sscanf(p, "%llu", &f) == 1) plug_at = f; return;
		}
		const SDL_GamepadButton gb = SDL_GetGamepadButtonFromString(name);
		if (gb != SDL_GAMEPAD_BUTTON_INVALID) SDL_SetJoystickVirtualButton(vj, (int)gb, !strcmp(kind, "down"));
		fprintf(stderr, "    pad script: frame %llu: %s %s%s\n", (unsigned long long)display_frames(), kind, name, gb == SDL_GAMEPAD_BUTTON_INVALID ? " (unknown)" : "");
		p = strchr(p, ';'); p = p ? p + 1 : "";
	}
}
static void key_script(void) {
	static const char *p = (const char *)1; if (p == (const char *)1) p = getenv("RECOMP_KEY_SCRIPT");
	extern uint64_t display_frames(void);
	while (p && *p) {
		unsigned long long f; char kind[8], name[32];
		if (sscanf(p, "%llu:%7[a-z]:%31[^;]", &f, kind, name) < 3) { p = 0; break; }
		if (script_frame() < f) break;
		if (!strcmp(kind, "click") || !strcmp(kind, "rclick") || !strcmp(kind, "move")) {   /* "frame:click:0.47,0.95": the mouse moved there (0-1 across the window) and clicked, left or right */
			float fx = 0, fy = 0; int ww = 0, wh = 0; SDL_GetWindowSize(win, &ww, &wh);
			if (sscanf(name, "%f,%f", &fx, &fy) == 2) {
				SDL_Event ev; SDL_zero(ev); ev.type = SDL_EVENT_MOUSE_MOTION; ev.motion.windowID = SDL_GetWindowID(win); ev.motion.x = fx * ww; ev.motion.y = fy * wh; SDL_PushEvent(&ev);
				if (strcmp(kind, "move")) {
					const Uint8 btn = kind[0] == 'r' ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
					SDL_zero(ev); ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN; ev.button.windowID = SDL_GetWindowID(win); ev.button.button = btn; ev.button.down = true; ev.button.clicks = 1; ev.button.x = fx * ww; ev.button.y = fy * wh; SDL_PushEvent(&ev);
					ev.type = SDL_EVENT_MOUSE_BUTTON_UP; ev.button.down = false; SDL_PushEvent(&ev);
				}
			}
			fprintf(stderr, "    key script: frame %llu: %s %s\n", (unsigned long long)display_frames(), kind, name);
			p = strchr(p, ';'); if (p) p++; continue;
		}
		if (!strcmp(kind, "wheel")) { if (window_pc_layout() && kbm_on) pc_wheel(1); else item_cursor_wheel(); fprintf(stderr, "    key script: frame %llu: wheel\n", (unsigned long long)display_frames()); p = strchr(p, ';'); if (p) p++; continue; }
		const char *key = name; SDL_Event ev; SDL_zero(ev); ev.key.windowID = SDL_GetWindowID(win);   /* (the overlay leaves out a key that belongs to no window) */
		if (!strncmp(key, "Alt+", 4)) { key += 4; ev.key.mod = SDL_KMOD_LALT; }
		ev.type = !strcmp(kind, "up") ? SDL_EVENT_KEY_UP : SDL_EVENT_KEY_DOWN; ev.key.key = SDL_GetKeyFromName(key); ev.key.scancode = SDL_GetScancodeFromName(key); /* (nova_menu.c reads it) */ ev.key.down = ev.type == SDL_EVENT_KEY_DOWN;
		SDL_PushEvent(&ev);
		fprintf(stderr, "    key script: frame %llu: %s %s\n", (unsigned long long)display_frames(), kind, name);
		p = strchr(p, ';'); if (p) p++;
	}
}
static void screen_finger(const SDL_Event *e) {
	if (!touch_any() && e->tfinger.touchID != SCRIPT_TOUCH_ID && SDL_GetTouchDeviceType(e->tfinger.touchID) != SDL_TOUCH_DEVICE_DIRECT) return;
	int w = 0, h = 0; SDL_GetWindowSize(win, &w, &h);
	const float mx = e->tfinger.x * (float)w, my = e->tfinger.y * (float)h;   /* (SDL's finger positions: 0-1 across the window) */
	int k = -1, free_k = -1;
	for (int i = 0; i < ST_FINGERS; i++) { if (st_down[i] && st_id[i] == e->tfinger.fingerID) k = i; else if (!st_down[i] && free_k < 0) free_k = i; }
	if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED) { if (k >= 0) st_down[k] = 0; return; }
	int tx, ty;
	if (k < 0) {   /* a new finger (a motion of one that landed on the bars is ignored) */
		if (e->type != SDL_EVENT_FINGER_DOWN || free_k < 0 || !mouse_to_touch(mx, my, 0, &tx, &ty)) return;
		k = free_k; st_id[k] = e->tfinger.fingerID; st_port[k] = rb_held;
	} else if (!mouse_to_touch(mx, my, 1, &tx, &ty)) return;
	st_x[k] = tx; st_y[k] = st_port[k] ? clampi(ty, REAR_Y0, REAR_Y1) : ty;
	st_down[k] = 1;
}

int window_active(void) { return active; }

static SDL_GPUDevice *gpu;
void *window_gpu_device(void) { return gpu; }   /* for a future gfx_gpu.c */
void *window_handle(void) { return win; }

/* ---- audio: an SDL audio stream per Vita output port, bound to the default playback device.
 * Output queues the samples and blocks while more than a few buffers wait, so the game is paced
 * by the sound card as on the hardware */
static SDL_AudioStream *streams[8];
static uint32_t afreq[8], achan[8];
static int nstreams;
int audio_open(uint32_t freq, uint32_t channels, uint32_t samples) {
	(void)samples;
	if (!active || nstreams >= 8) return 0;
	if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) return 0;
	SDL_AudioSpec want = {SDL_AUDIO_S16, (int)channels, (int)freq};
	/* the device's own buffer, in sample frames (before the first stream opens it): small, so what the
	 * game hears as "played" is close to what the speakers play (RECOMP_AUDIO_FRAMES overrides) */
	if (!nstreams) SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, getenv("RECOMP_AUDIO_FRAMES") ? getenv("RECOMP_AUDIO_FRAMES") : "256");
	SDL_AudioStream *s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, 0, 0);
	if (!s) return 0;
	SDL_ResumeAudioStreamDevice(s);
	streams[nstreams] = s; afreq[nstreams] = freq; achan[nstreams] = channels;
	return ++nstreams;   /* 1-based handle; 0 means "failed to open" to callers */
}
/* ---- automatic A/V sync: the audio held back so that sound and picture of one moment of game time come
 * out together, from measured terms (no per-game or per-frame-rate tuning):
 *   picture: the game's update -> its flip (about one flip interval, display.c) + the flip -> this
 *            window's submit (measured in the present loop) + the compositor and scan-out (1.5 display
 *            refreshes, the one estimated term)
 *   sound:   each port's own queue ahead of the new buffer + the device buffer (measured per buffer)
 * delay = picture - sound + a small bias toward late sound (people notice sound early ~3x sooner than
 * late; RECOMP_AV_BIAS_MS, default 10) + "audio_sync_trim_ms" (-100..100, settings.ini only, per game). Uncharted's cutscene dialogue ran ~47 ms ahead of the mouths with
 * none, and the right fixed value moved with the frame rate (2026-10-09). */
static volatile float av_video_ms = 25.0f;   /* flip -> submit + compositor, averaged (the present loop) */
static float av_audio_ms[8] = {10, 10, 10, 10, 10, 10, 10, 10};
static int av_applied[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
int window_audio_auto_delay_ms(void) { return av_applied[0] < 0 ? 0 : av_applied[0]; }
static int av_auto_delay(int port) {
	extern float display_frame_period_ms(void);
	static float bias = -1; if (bias < 0) bias = getenv("RECOMP_AV_BIAS_MS") ? (float)atof(getenv("RECOMP_AV_BIAS_MS")) : 10.0f;
	float trim = (float)settings_int("audio_sync_trim_ms", 0);   /* settings.ini's fine-tune: the constant part no measurement covers (compositor, speakers, a game's pipeline depth) */
	float target = display_frame_period_ms() + av_video_ms - av_audio_ms[port] + bias + trim;
	if (target < 0) target = 0; if (target > 300) target = 300;
	static float last_trim[8] = {-1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f, -1e9f};
	int moved = trim != last_trim[port]; last_trim[port] = trim;   /* the fine-tune moved: apply it at once, whatever the size */
	if (moved || av_applied[port] < 0 || target - (float)av_applied[port] > 5 || (float)av_applied[port] - target > 5) av_applied[port] = (int)(target + 0.5f);   /* else 5 ms hysteresis: each change is a small skip */
	return av_applied[port];
}
void audio_output(int dev, const void *buf, uint32_t bytes) {
	if (dev < 1 || dev > nstreams) return;
	SDL_AudioStream *s = streams[dev - 1];
	/* the overlay is open, or the menu bar's Game > Pause is on: the game is paused (display.c's vblank
	 * wait parks it; see that file's comment), but a buffer already queued before the pause would
	 * otherwise keep playing out -- drop this one and clear what's left so the pause is silent at
	 * once, not a fraction of a second late */
	if (overlay_game_paused()) {
		SDL_ClearAudioStream(s);
		/* and the game's audio thread waits the pause out with the rest of the game. Returned to at once, it ran its
		 * sound system flat out for as long as the menu stayed open -- every voice and stream played on to its end
		 * unheard (Killzone: three times real time over a session with menu visits; after them its streamed ambience
		 * and dialogue had run dry or out of step) */
		int b = sched_block_begin();
		while (overlay_game_paused()) SDL_Delay(5);
		if (b) sched_block_end();
		return;
	}
	/* metrics.c's audio stats: a port that already held less than one buffer's worth when this
	 * one arrives was about to run (or just ran) dry -- the best this path can tell about an
	 * underrun without deeper SDL hooks, counted cumulatively across the run */
	static uint32_t underruns;
	if (SDL_GetAudioStreamQueued(s) < (int)bytes) underruns++;
	/* the master volume (settings "volume" 0..1, the menu's slider; RECOMP_VOLUME wins): the port's
	 * gain, set when it changes */
	static float applied[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
	float vol = getenv("RECOMP_VOLUME") ? (float)atof(getenv("RECOMP_VOLUME")) : (float)settings_float("volume", 1.0);
	if (vol < 0) vol = 0; if (vol > 1) vol = 1;
	if (!win_focused && win && settings_int("focus_mute", 0)) vol = 0;   /* settings "focus_mute": silent while another window has the focus */
	if (vol != applied[dev - 1]) { SDL_SetAudioStreamGain(s, vol); applied[dev - 1] = vol; }
	/* the audio delay: av_auto_delay's measured A/V sync (plus settings.ini's "audio_sync_trim_ms" fine-tune),
	 * that much audio held in the port's queue beyond the pacing depth, so everything the game hands over
	 * reaches the speakers that much later while the game's own timing (the buffers it has handed over)
	 * is unchanged. The queue is topped up with silence when it holds less (the delay rose, or the port
	 * ran dry); a lower delay drains through the pacing wait below. (A fixed delay, settings
	 * "audio_delay_ms" / RECOMP_AUDIO_DELAY_MS, was removed 2026-10-15: the dialogue running ahead of the
	 * lips it was set to hide was NGS reporting a stereo voice's samples at half the hardware's count --
	 * ngs.c h_voice_state -- and a fixed number went stale with every fix.) */
	int extra = 0;
	/* RECOMP_AUDIO_LOG=1: each port's handover every 5 s -- buffers, the silence the delay top-up below put in
	 * (each top-up is a gap in the sound), the times the port was found empty, and the longest wait between two
	 * buffers (Phantasy Star Nova's CRI port hands over 256 samples, 5.3 ms: a top-up whenever it was a little
	 * late chopped its sound every ~21 ms, 2026-11-19) */
	static int alog = -1; if (alog < 0) { const char *e = getenv("RECOMP_AUDIO_LOG"); alog = e && *e && *e != '0'; }
	static uint64_t al_t0[8], al_last[8], al_calls[8], al_pads[8], al_padf[8], al_dry[8], al_late[8], al_max[8];
	/* RECOMP_AUDIO_PAD=dip: the old top-up (whenever the queue held less than the delay); default: only when the port
	 * ran dry or the delay rose -- a port still holding sound is not topped up with silence in the middle of it */
	static int pad_dip = -1; if (pad_dip < 0) { const char *e = getenv("RECOMP_AUDIO_PAD"); pad_dip = e && !strcmp(e, "dip"); }
	static int held[8];   /* the delay (bytes) each port's queue was last brought up to */
	{	int frame = (int)achan[dev - 1] * 2, q = SDL_GetAudioStreamQueued(s);
		static int dev_frames = -1; if (dev_frames < 0) dev_frames = getenv("RECOMP_AUDIO_FRAMES") ? atoi(getenv("RECOMP_AUDIO_FRAMES")) : 256;
		{	/* this port's own latency for the new buffer, our delay excluded (av_auto_delay) */
			float bpms = (float)afreq[dev - 1] / 1000.0f * (float)frame, held = av_applied[dev - 1] > 0 ? (float)av_applied[dev - 1] * bpms : 0;
			float lat = ((float)q - held) / bpms; if (lat < 0) lat = 0;
			lat += (float)dev_frames * 1000.0f / (float)afreq[dev - 1];
			av_audio_ms[dev - 1] += (lat - av_audio_ms[dev - 1]) * 0.05f;
		}
		int dms = av_auto_delay(dev - 1);
		extra = (int)((uint64_t)dms * afreq[dev - 1] / 1000) * frame;
		/* the top-up: silence up to the delay. Only when the port ran dry (the speakers are getting silence already:
		 * the delay is set up again so the next late buffer doesn't run dry too) or the delay rose (by the rise) --
		 * not whenever the queue dipped under the delay: the pacing wait below leaves exactly the delay plus one
		 * buffer queued, so with small buffers every slightly late handover was a dip, and each top-up cut the
		 * sound for a device period while the delay's own sound still waited. A lower delay drains through the
		 * pacing wait. */
		int pad = 0, d = dev - 1;
		if (pad_dip) { if (extra && q < extra) pad = extra - q; }
		else if (extra && q == 0) pad = extra;
		else if (extra > held[d]) { pad = extra - held[d]; if (pad > extra - q) pad = extra - q; if (pad < 0) pad = 0; }
		if (q == 0 || extra > held[d] || extra < held[d]) held[d] = extra;
		pad = pad / frame * frame;
		if (pad > 0) { static uint8_t zero[8192]; al_pads[d]++; al_padf[d] += (uint64_t)(pad / frame); for (int left = pad; left > 0;) { int n = left < (int)sizeof zero ? left : (int)sizeof zero; SDL_PutAudioStreamData(s, zero, n); left -= n; } }
		if (alog) {
			uint64_t now = SDL_GetTicksNS() / 1000;
			if (!al_t0[d]) al_t0[d] = now;
			if (q == 0) al_dry[d]++;
			if (al_last[d]) { uint64_t gap = now - al_last[d], blen = (uint64_t)bytes / (uint64_t)frame * 1000000ull / afreq[d]; if (gap > al_max[d]) al_max[d] = gap; if (gap > blen + blen / 2) al_late[d]++; }
			al_last[d] = now; al_calls[d]++;
			if (now - al_t0[d] >= 5000000) {
				fprintf(stderr, "    audio port dev %d: %llu buffers of %u frames in %.1f s, %llu top-ups (%.0f ms of silence put in), %llu found empty, %llu late (> 1.5 buffers), longest wait %.1f ms, delay %d ms, queue %d ms\n",
				        dev, (unsigned long long)al_calls[d], bytes / (uint32_t)frame, (double)(now - al_t0[d]) / 1e6, (unsigned long long)al_pads[d],
				        (double)al_padf[d] * 1000.0 / afreq[d], (unsigned long long)al_dry[d], (unsigned long long)al_late[d], (double)al_max[d] / 1000.0, dms,
				        (int)((uint64_t)SDL_GetAudioStreamQueued(s) * 1000 / ((uint64_t)afreq[d] * frame)));
				al_t0[d] = now; al_calls[d] = al_pads[d] = al_padf[d] = al_dry[d] = al_late[d] = al_max[d] = 0;
			}
		}
	}
	SDL_PutAudioStreamData(s, buf, (int)bytes);
	{	uint32_t ms = 0;
		for (int i = 0; i < nstreams; i++) { int q = SDL_GetAudioStreamQueued(streams[i]); uint32_t bps = achan[i] * 2 * (afreq[i] / 1000); if (bps) ms += (uint32_t)q / bps; }
		metrics_set_audio(ms, (uint32_t)nstreams, underruns);
	}
	/* pacing: the call returns once at most `depth` buffers wait behind the one playing -- the Vita's
	 * output is double-buffered (one pending), and a game times its cutscenes by the buffers it has
	 * handed over. Three (until 2026-10-09) put Uncharted's dialogue port (1024-sample buffers) up to
	 * ~85 ms behind the lips. settings "audio_buffers" 1..4 (default 1; RECOMP_AUDIO_QUEUE wins): more if
	 * a slow machine crackles. The pacing sleep gives the guest thread's run slot up (RECOMP_SCHED). */
	static int env_depth = -2; if (env_depth == -2) env_depth = getenv("RECOMP_AUDIO_QUEUE") ? atoi(getenv("RECOMP_AUDIO_QUEUE")) : -1;
	int depth = env_depth >= 0 ? env_depth : settings_int("audio_buffers", 1);   /* (read each buffer: the menu's Audio latency applies at once) */
	if (depth < 1) depth = 1; if (depth > 4) depth = 4;
	if (SDL_GetAudioStreamQueued(s) > depth * (int)bytes + extra) {
		int b = sched_block_begin();
		while (SDL_GetAudioStreamQueued(s) > depth * (int)bytes + extra) SDL_Delay(1);
		if (b) sched_block_end();
	}
}

/* the GPU backend's frame: blitted (on the game thread) into one of three RGBA8 textures here, the
 * present loop shows the latest; three so the one being written is never the one being shown */
static SDL_GPUTexture *gtex[3]; static uint32_t gtw[3], gth[3]; static int gidx = -1, gshow = -1, gnew; static int gflat[3];
static uint32_t gtl[3];   /* each one's mip levels (window_present_gpu: more than one when it is over twice the window's size) */
void window_pixel_size(uint32_t *w, uint32_t *h) { *w = win_pw; *h = win_ph; }
static uint64_t gready_us[3];   /* when each was handed over (the game's flip, as the GPU backend presents it): RECOMP_LATENCY_LOG */
static int frames_in_flight = 2;
/* the overlay needs real pixels to blend against, and the GPU-rendered path's frame never otherwise
 * touches the CPU; these two transfer buffers (one each direction -- SDL_GPU's usage hint may pick
 * different memory for them, so one buffer doesn't stand in for both) round-trip it through the
 * composite only while the overlay is actually on. ensure_osd_rt resizes both together. */
static SDL_GPUTransferBuffer *osd_dl, *osd_ul; static uint32_t osd_rtw, osd_rth;
static int ensure_osd_rt(uint32_t w, uint32_t h) {
	if (osd_dl && osd_rtw == w && osd_rth == h) return 1;
	if (osd_dl) SDL_ReleaseGPUTransferBuffer(gpu, osd_dl);
	if (osd_ul) SDL_ReleaseGPUTransferBuffer(gpu, osd_ul);
	SDL_GPUTransferBufferCreateInfo dci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 4 * w * h };
	SDL_GPUTransferBufferCreateInfo uci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * w * h };
	osd_dl = SDL_CreateGPUTransferBuffer(gpu, &dci); osd_ul = SDL_CreateGPUTransferBuffer(gpu, &uci);
	osd_rtw = w; osd_rth = h;
	return osd_dl && osd_ul;
}
/* the overlay onto a GPU-rendered frame: download `src`, composite on the CPU, upload into `dst`
 * (1 done, 0 if any step failed: the caller blits the plain frame instead) */
static int osd_round_trip(SDL_GPUTexture *src, SDL_GPUTexture *dst, uint32_t w, uint32_t h) {
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
	if (!cmd) return 0;
	SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
	SDL_GPUTextureRegion sr = { .texture = src, .w = w, .h = h, .d = 1 };
	SDL_GPUTextureTransferInfo dt = { .transfer_buffer = osd_dl, .pixels_per_row = w, .rows_per_layer = h };
	SDL_DownloadFromGPUTexture(cp, &sr, &dt);
	SDL_EndGPUCopyPass(cp);
	SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
	if (fence) { SDL_WaitForGPUFences(gpu, true, &fence, 1); SDL_ReleaseGPUFence(gpu, fence); }
	void *dl = SDL_MapGPUTransferBuffer(gpu, osd_dl, false);
	void *ul = dl ? SDL_MapGPUTransferBuffer(gpu, osd_ul, true) : 0;
	if (ul) { memcpy(ul, dl, 4u * w * h); metrics_osd_composite((uint8_t *)ul, w, w, h); SDL_UnmapGPUTransferBuffer(gpu, osd_ul); }
	if (dl) SDL_UnmapGPUTransferBuffer(gpu, osd_dl);
	SDL_GPUCommandBuffer *cmd2 = ul ? SDL_AcquireGPUCommandBuffer(gpu) : 0;
	if (!cmd2) return 0;
	SDL_GPUCopyPass *up = SDL_BeginGPUCopyPass(cmd2);
	SDL_GPUTextureTransferInfo si = { .transfer_buffer = osd_ul, .pixels_per_row = w, .rows_per_layer = h };
	SDL_GPUTextureRegion dr = { .texture = dst, .w = w, .h = h, .d = 1 };
	SDL_UploadToGPUTexture(up, &si, &dr, true);
	SDL_EndGPUCopyPass(up);
	SDL_SubmitGPUCommandBuffer(cmd2);
	return 1;
}
static int osd_cpu(void) { static int v = -1; if (v < 0) v = getenv("RECOMP_OSD_CPU") != 0; return v; }   /* RECOMP_OSD_CPU=1: the overlay composited into the frame's pixels on the CPU, as before the ImGui HUD */
void window_present_gpu(void *src, uint32_t w, uint32_t h, int raw) {
	if (!active || !gpu || !w || !h || w > 16384 || h > 16384) return;
	metrics_set_picture(w, h, 1);
	pthread_mutex_lock(&lock);
	int n = (gidx + 1) % 3; if (n == gshow) n = (n + 1) % 3;
	/* a frame over twice the window's size (render scale 4x and up on most displays) carries mip levels,
	 * so the present loop can blit from the level just above the window's size: a linear blit across a
	 * bigger ratio samples only some of the pixels -- the extra resolution came out as shimmer instead of
	 * supersampling */
	uint32_t levels = 1;
	if (win_pw && win_ph) while (levels < 6 && (w >> levels) >= win_pw && (h >> levels) >= win_ph) levels++;
	if (gtex[n] && (gtw[n] != w || gth[n] != h || gtl[n] != levels)) { SDL_ReleaseGPUTexture(gpu, gtex[n]); gtex[n] = 0; }
	if (!gtex[n]) {
		SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
			.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = levels, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
		gtex[n] = SDL_CreateGPUTexture(gpu, &ci); gtw[n] = w; gth[n] = h; gtl[n] = levels;
	}
	/* the performance overlay, drawn on the CPU: without
	 * a blending shader of its own in gfx_gpu.c (not written yet), the only way to blend a
	 * translucent overlay onto a frame that's already a GPU texture is to round-trip it through the
	 * CPU -- download `src`, composite, re-upload into gtex[n] below -- with a GPU fence wait to
	 * make the download safe to read. That's a real per-frame stall, only worth paying when someone
	 * actually asked to see the overlay (F1 or RECOMP_OSD); otherwise this falls through to the
	 * plain same-GPU blit at the bottom, unchanged from before this feature existed. */
	/* ... which is why, with the ImGui overlay up (overlay_draws_hud: every windowed run), the lines are
	 * drawn by ImGui (as a panel) into the swapchain in the present loop below, beside the touch markers
	 * (overlay_marks), and this round trip isn't taken: the overlay on, the frame no longer costs a GPU
	 * sync. Our test setup had osd=2 on at render scale 2: 8 MB down, 8 MB up and the frame's whole
	 * GPU time waited for, every frame. RECOMP_OSD_CPU=1: the composite below, as before. */
	int osd = gtex[n] && metrics_osd_level() > 0 && !(overlay_draws_hud() && !osd_cpu()) && ensure_osd_rt(w, h);
	if (osd) {
		/* the round trip waits on the GPU: not under the lock the present loop takes every
		 * iteration. Only this thread (gfx_gpu_present, under the renderer's lock) uses the
		 * transfer buffers, and slot n can't be shown until it's published below. */
		SDL_GPUTexture *dst = gtex[n];
		pthread_mutex_unlock(&lock);
		int done = osd_round_trip(src, dst, w, h);
		pthread_mutex_lock(&lock);
		if (done) { gidx = n; gnew = 1; new_frame = 0; gready_us[n] = now_us(); gflat[n] = flat_in; } else osd = 0;
	}
	if (!osd) {
		SDL_GPUCommandBuffer *cmd = gtex[n] ? SDL_AcquireGPUCommandBuffer(gpu) : 0;
		if (cmd && raw) {
			/* raw: an sRGB frame (Killzone's). A blit would decode it on the way into this plain texture; a copy moves
			 * the bytes as they are, which is what the display scans out */
			SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureLocation s = { .texture = src }, d = { .texture = gtex[n] };
			SDL_CopyGPUTextureToTexture(cp, &s, &d, w, h, 1, false);
			SDL_EndGPUCopyPass(cp);
		} else if (cmd) {
			SDL_GPUBlitInfo blit = { .source = { .texture = src, .w = w, .h = h }, .destination = { .texture = gtex[n], .w = w, .h = h }, .load_op = SDL_GPU_LOADOP_DONT_CARE, .filter = SDL_GPU_FILTER_NEAREST };
			SDL_BlitGPUTexture(cmd, &blit);
		}
		if (cmd) {
			if (gtl[n] > 1) SDL_GenerateMipmapsForGPUTexture(cmd, gtex[n]);
			SDL_SubmitGPUCommandBuffer(cmd);
			gidx = n; gnew = 1; new_frame = 0; gready_us[n] = now_us(); gflat[n] = flat_in;
		}
	}
	if (gnew) notify_frame();
	pthread_mutex_unlock(&lock);
}
/* RECOMP_OVERLAY_DUMP=path.ppm (a verification aid, no window needed): the first time this frame
 * passes through here, render the in-game menu once, forced open, over a copy of it, and write the
 * result -- then let the run carry on exactly as before. It calls overlay_render_forced, never
 * overlay_open/overlay_is_open, so nothing else that keys off the overlay being open (display.c's
 * pause gate, this file's own input routing and audio mute above) is ever affected by it; a run with
 * this unset pays one cached getenv and a branch, same as metrics.c's RECOMP_OSD_DUMP. Works with
 * either graphics backend: by the time window_present is called, RECOMP_GFX=gpu has already synced
 * its rendered frame into this same guest memory (gfx_gpu.c's present, for exactly this reason). */
static void overlay_dump_maybe(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch) {
	static int done = -1;
	if (done < 0) { const char *e = getenv("RECOMP_OVERLAY_DUMP"); done = e ? 0 : 1; }
	if (done) return;
	/* vitarecomp test sets RECOMP_SHOT_LAST to the frame it's capturing (TEST_FRAMES) and exits the
	 * process right after writing that shot -- one window_present call later than this one, which as
	 * a result never happens (gfx_soft.c's gfx_soft_present calls shot() then checks that exit
	 * before it ever reaches window_present). Wait for the LAST window_present call the run will
	 * ever make instead: display_frames() reaches RECOMP_SHOT_LAST exactly once, on the call right
	 * before that exit -- as close to the shot frame as this hook can structurally get, and the same
	 * scene. Standalone (no RECOMP_SHOT_LAST), fire on the first frame there is. */
	extern uint64_t display_frames(void);
	static long target = -2; if (target == -2) { const char *e = getenv("RECOMP_SHOT_LAST"); target = e ? atol(e) : -1; }
	if (target >= 0 && (long)display_frames() != target) return;
	done = 1;
	const char *path = getenv("RECOMP_OVERLAY_DUMP");
	if (!gpu) { fprintf(stderr, "RECOMP_OVERLAY_DUMP: no GPU device, skipping\n"); return; }
	if (!overlay_init(gpu, 0, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM)) { fprintf(stderr, "RECOMP_OVERLAY_DUMP: overlay_init failed\n"); return; }
	/* RECOMP_OVERLAY_DUMP_SIZE=WxH: as a window that size shows it, the frame stretched to fill it (a 4K or a 21:9 window on any screen) */
	const uint32_t fw0 = w, fh0 = h; { unsigned a, b; const char *e = getenv("RECOMP_OVERLAY_DUMP_SIZE"); if (e && sscanf(e, "%ux%u", &a, &b) == 2 && a && b && a <= 8192 && b <= 8192) { w = a; h = b; } }
	uint8_t *tmp = malloc(4u * w * h);
	if (!tmp) return;
	for (uint32_t y = 0; y < h; y++) {
		const uint32_t *row = (const uint32_t *)G(base + 4 * pitch * (uint32_t)((uint64_t)y * fh0 / h)); uint32_t *to = (uint32_t *)(tmp + 4u * w * y);
		for (uint32_t x = 0; x < w; x++) to[x] = row[(uint64_t)x * fw0 / w];
	}
	SDL_GPUTextureCreateInfo ci = { .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
		.width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1, .sample_count = SDL_GPU_SAMPLECOUNT_1 };
	SDL_GPUTexture *tex = SDL_CreateGPUTexture(gpu, &ci);
	SDL_GPUTransferBufferCreateInfo uci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4u * w * h };
	SDL_GPUTransferBuffer *up = SDL_CreateGPUTransferBuffer(gpu, &uci);
	SDL_GPUTransferBufferCreateInfo dci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = 4u * w * h };
	SDL_GPUTransferBuffer *down = SDL_CreateGPUTransferBuffer(gpu, &dci);
	if (!tex || !up || !down) {
		fprintf(stderr, "RECOMP_OVERLAY_DUMP: out of GPU memory\n"); free(tmp);
		if (tex) SDL_ReleaseGPUTexture(gpu, tex);
		if (up) SDL_ReleaseGPUTransferBuffer(gpu, up);
		if (down) SDL_ReleaseGPUTransferBuffer(gpu, down);
		return;
	}
	/* RECOMP_OVERLAY_DUMP_UI: what to show (overlay.h's overlay_render_forced; default the full menu), one
	 * dump per comma-separated entry, each over a fresh copy of the same frame, named f_<entry>.ppm when
	 * there are several */
	char uis[256]; snprintf(uis, sizeof uis, "%s", getenv("RECOMP_OVERLAY_DUMP_UI") ? getenv("RECOMP_OVERLAY_DUMP_UI") : "menu");
	int several = strchr(uis, ',') != 0;
	for (char *ui = strtok(uis, ","); ui; ui = strtok(0, ",")) {
		void *dst = SDL_MapGPUTransferBuffer(gpu, up, true);
		if (dst) { memcpy(dst, tmp, 4u * w * h); SDL_UnmapGPUTransferBuffer(gpu, up); }
		/* three command buffers in order: the frame's upload; the overlay's own (overlay_render_forced
		 * submits one per frame it draws -- the ImGui backend's buffers are per frame; the closed-state
		 * modes draw the HUD, RECOMP_OSD's lines, under the bar in that same frame, as the live path does);
		 * the download. The device runs them in submission order. */
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
		SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTextureTransferInfo si = { .transfer_buffer = up, .pixels_per_row = w, .rows_per_layer = h };
		SDL_GPUTextureRegion dr = { .texture = tex, .w = w, .h = h, .d = 1 };
		SDL_UploadToGPUTexture(cp, &si, &dr, true);
		SDL_EndGPUCopyPass(cp);
		SDL_SubmitGPUCommandBuffer(cmd);
		overlay_render_forced(gpu, tex, w, h, ui);   /* draws over the uploaded frame: LOAD, not CLEAR */
		cmd = SDL_AcquireGPUCommandBuffer(gpu);
		SDL_GPUCopyPass *cp2 = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTextureRegion sr = { .texture = tex, .w = w, .h = h, .d = 1 };
		SDL_GPUTextureTransferInfo dt = { .transfer_buffer = down, .pixels_per_row = w, .rows_per_layer = h };
		SDL_DownloadFromGPUTexture(cp2, &sr, &dt);
		SDL_EndGPUCopyPass(cp2);
		SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
		if (fence) { SDL_WaitForGPUFences(gpu, true, &fence, 1); SDL_ReleaseGPUFence(gpu, fence); }
		char out[600]; const char *dot = strrchr(path, '.');
		if (several) snprintf(out, sizeof out, "%.*s_%s%s", (int)(dot ? dot - path : (long)strlen(path)), path, ui, dot ? dot : "");
		else snprintf(out, sizeof out, "%s", path);
		const uint8_t *px = SDL_MapGPUTransferBuffer(gpu, down, false);
		FILE *f = px ? fopen(out, "wb") : 0;
		if (f) {
			fprintf(f, "P6\n%u %u\n255\n", w, h);
			for (uint32_t i = 0; i < w * h; i++) fwrite(px + 4 * i, 1, 3, f);
			fclose(f);
			fprintf(stderr, "    overlay: wrote the %ux%u dump (%s) to %s\n", w, h, ui, out);
		} else fprintf(stderr, "RECOMP_OVERLAY_DUMP: cannot write %s (%s)\n", out, SDL_GetError());
		if (px) SDL_UnmapGPUTransferBuffer(gpu, down);
	}
	free(tmp);
	SDL_ReleaseGPUTransferBuffer(gpu, down); SDL_ReleaseGPUTransferBuffer(gpu, up); SDL_ReleaseGPUTexture(gpu, tex);
}
void window_present(uint32_t base, uint32_t w, uint32_t h, uint32_t pitch) {
	if (!w || !h || w > 4096 || h > 4096) return;
	overlay_dump_maybe(base, w, h, pitch);
	if (!active) return;
	metrics_set_picture(w, h, 0);
	pthread_mutex_lock(&lock);
	gnew = 0; gshow = -1;   /* a software frame supersedes any GPU one */
	if (!frame || fw != w || fh != h) { free(frame); frame = malloc(4 * w * h); fw = w; fh = h; }
	for (uint32_t y = 0; y < h; y++) memcpy(frame + 4 * w * y, G(base + 4 * pitch * y), 4 * w);
	new_frame = 1;
	notify_frame();
	pthread_mutex_unlock(&lock);
}

void window_input(uint32_t *b, uint8_t s[4]) {
	*b = buttons & ~(L3 | R3 | PAD_L2 | PAD_R2);
	for (int i = 0; i < 4; i++) s[i] = sticks[i];
	/* the sticks are the touch cursor while a bumper is held -- unless the touchpad is doing the touching
	 * (RB held only to put its fingers on the rear panel: the sticks stay the game's) */
	if (cur_mode && !touchpad_active()) s[0] = s[1] = s[2] = s[3] = 128;
	if (gesture_wanted()) s[2] = s[3] = 128;   /* a gesture window: the right stick flicks a swipe (window_touch_gesture_hint) */
	if (twist_wanted() && !kbm_on) s[0] = s[1] = s[2] = s[3] = 128;   /* a twist: the sticks are its fingers (window_touch_twist_hint) */
	if (tilt_section && (kbm_on || !pad_gyro)) s[0] = 128;   /* a tilt section: left/right is the tilt (A / D, a gyro-less pad's stick), not a step or a steer */
	if (window_game_pad) window_game_pad(b, s);   /* (a game's menus with the mouse: their presses) */
	if (kbm_on && window_pc_layout()) {   /* the PC layout's own presses */
		const uint64_t t = SDL_GetTicksNS();
		*b |= pc_bits;
		if (t < pc_late_until) *b |= pc_late_bits; else pc_late_bits = 0;
		if (t < pc_pulse_until && pc_pulse_bit) *b |= pc_pulse_bit;
		if (t < pc_circle_until) { *b |= CIRCLE; s[0] = s[1] = 128; }   /* (talk / use: Circle alone, not a dodge with a direction) */
		if (window_game_target_locked && window_game_target_locked()) { s[2] = s[3] = 128; if (t < pc_pulse_until && pc_stick_pulse) s[2] = pc_stick_pulse > 0 ? 255 : 0; }   /* (locked: the mouse turns nothing; the wheel's step) */
	}
	if (window_game_pad_last) window_game_pad_last(b, s);
}
/* a PS TV's pad (display.c: the "2" reads of port 1): the handheld's L and R are its L1 and R1, as a PS TV gives them to a
 * game that never asks; the other shoulder pair is its L2 and R2, and the stick clicks are there */
void window_input_pad2(uint32_t *b, uint8_t s[4]) {
	const uint32_t v = buttons;
	window_input(b, s);
	*b = (*b & ~(LTRIG | RTRIG)) | (v & LTRIG ? L1 : 0) | (v & RTRIG ? R1 : 0) | (v & PAD_L2 ? LTRIG : 0) | (v & PAD_R2 ? RTRIG : 0) | (v & (L3 | R3));
}

static uint32_t pad_bit(int b) {
	switch (b) {
	case SDL_GAMEPAD_BUTTON_SOUTH: return CROSS; case SDL_GAMEPAD_BUTTON_EAST: return CIRCLE;
	case SDL_GAMEPAD_BUTTON_WEST: return SQUARE; case SDL_GAMEPAD_BUTTON_NORTH: return TRIANGLE;
	case SDL_GAMEPAD_BUTTON_START: return START; case SDL_GAMEPAD_BUTTON_BACK: return SELECT;
	case SDL_GAMEPAD_BUTTON_DPAD_UP: return UP; case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return DOWN;
	case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return LEFT; case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return RIGHT;
	case SDL_GAMEPAD_BUTTON_LEFT_STICK: return L3; case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return R3;
	default: return 0;
	}
}
/* The two shoulder pairs, whichever physical pair each is ("shoulder_buttons": the triggers by default are pad_main).
 * pad_main: the game's L and R; with the touch cursor up (the other pair held) a press is the cursor's touch, like
 * Cross (two cursors: both go down), and a press that touched sends no L/R until it is let go, whatever the other pair
 * does meanwhile. pad_second: held, the touch cursor (left: the front panel, right: the rear; right wins when both are
 * held); a game playing a PS TV has no touch, and there it is the pad's L2 and R2. k: 0 left, 1 right. */
static void pad_main(SDL_Gamepad *pad, int k, int dn) {
	(void)pad;
	int *on = k ? &rtrig_on : &ltrig_on; const uint32_t bit = k ? RTRIG : LTRIG;
	if (dn && !*on) { *on = 1; if (cur_mode) { cur_trig[k] = trig_touch[k] = 1; } else buttons |= bit; }
	else if (!dn && *on) { *on = 0; buttons &= ~bit; cur_trig[k] = trig_touch[k] = 0; }
	cur_down = cur_mode && (cur_cross || cur_trig[0] || cur_trig[1]);
}
static void pad_second(SDL_Gamepad *pad, int k, int dn) {
	if (display_pstv_active()) { const uint32_t bit = k ? PAD_R2 : PAD_L2; if (dn) buttons |= bit; else buttons &= ~bit; return; }
	if (window_pad_vitatv()) { if (k) ext_r2 = dn; else ext_l2 = dn; return; }   /* (the game's own PS TV layout: L2 / R2, no touch cursor) */
	if (window_pad_recommended()) {   /* the Subpalette layer, the next page, or L / R out of play */
		const uint32_t lr = k ? RTRIG : LTRIG;
		if (!dn) {
			if (sec_mode[k] == 1) { layer_on = 0; if (layer_btn >= 0) { slot_held = -1; layer_btn = -1; } }
			else if (sec_mode[k] == 2) { buttons &= ~lr; if (k ? rtrig_on : ltrig_on) buttons |= lr; }
			else if (sec_mode[k] == 3) buttons &= ~RIGHT;
			else if (sec_mode[k] == 5 && window_wheel_close) window_wheel_close(1);   /* (the weapon wheel: let go, equip) */
			sec_mode[k] = 0; return;
		}
		if (!game_in_play()) { buttons |= lr; sec_mode[k] = 2; }
		else if (!k) { layer_on = 1; sec_mode[k] = 1; }
		else if (layer_on) { buttons |= RIGHT; sec_mode[k] = 3; }
		else sec_mode[k] = window_wheel_request && window_wheel_request() ? 5 : 4;   /* (alone, in play: the weapon wheel, while held) */
		return;
	}
	if (k) rb_held = dn; else lb_held = dn;
	int m = rb_held ? 2 : lb_held ? 1 : 0;
	if (m != cur_mode) { cur_cross = cur_trig[0] = cur_trig[1] = 0; cur2_on = 0; cur_used_l = cur_used_r = 0; }   /* a cursor touch (and the split) ends with its mode */
	if (m && !cur_mode && pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH)) { cur_cross = 1; buttons &= ~CROSS; }   /* Cross already held: it's the touch now, not Cross */
	if (m && !cur_mode) for (int j = 0; j < 2; j++) if (j ? rtrig_on : ltrig_on) { cur_trig[j] = trig_touch[j] = 1; buttons &= ~(j ? RTRIG : LTRIG); }   /* L or R already held: the touch too */
	cur_mode = m;
	cur_down = m && (cur_cross || cur_trig[0] || cur_trig[1]);
}
/* display.c's layout card is offered only with a controller there: SDL's own list too, before the loop has seen its event */
static int pad_connected;   /* (the window loop's gamepad, for other threads) */
/* the gamepad's family, for a game's own button pictures (Phantasy Star Nova: packs/PCSG00351/buttons.c): -1 no controller,
 * 0 a PlayStation pad, 1 an Xbox pad or one SDL has no maker for (most of those carry Xbox letters), 2 a Nintendo one */
static int pad_family = -1;
int window_pad_family(void) { return __atomic_load_n(&pad_family, __ATOMIC_RELAXED); }
int window_gamepad_connected(void) { return __atomic_load_n(&pad_connected, __ATOMIC_RELAXED) || (active && SDL_HasGamepad()); }
/* keyboard or mouse tried to play the game in the PS TV layout, a controller's only: the notice why, once a run */
static int kbm_pstv_said;
static void kbm_used(void) {
	if (kbm_pstv_said || !display_pstv_active()) return;
	kbm_pstv_said = 1;
	overlay_toast_titled("Controller layout", "The PS TV layout is for a controller: keyboard and mouse don't play the game in it. For them, choose touch controls when the game starts (or [F10] > Game > Controller layout).", 10.0);
}
static void pad_resync(SDL_Gamepad *pad) {   /* L and R as held now (the menu closing): no event says so */
	for (int k = 0; k < 2; k++) {
		ptrig[k] = pad && SDL_GetGamepadAxis(pad, k ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER : SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000;
		if (pad) pad_main(pad, k, shoulders_swapped ? SDL_GetGamepadButton(pad, k ? SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER : SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) : ptrig[k]);
	}
}

/* Keep the same controller in gameplay and the overlay across
 * startup, hot-plug, and disconnect. The first remaining pad takes over. */
static SDL_Gamepad *pad_open(SDL_JoystickID preferred) {
	SDL_Gamepad *pad = preferred ? SDL_OpenGamepad(preferred) : NULL;
	if (!pad) {
		int count = 0;
		SDL_JoystickID *ids = SDL_GetGamepads(&count);
		for (int i = 0; i < count && !pad; i++) pad = SDL_OpenGamepad(ids[i]);
		SDL_free(ids);
	}
	overlay_set_gamepad(pad);
	__atomic_store_n(&pad_connected, pad != NULL, __ATOMIC_RELAXED);
	{	const SDL_GamepadType t = pad ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN;
		const int fam = !pad ? -1 : t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5 ? 0
		              : t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ? 2 : 1;
		__atomic_store_n(&pad_family, fam, __ATOMIC_RELAXED); }
	if (!pad) return NULL;

	int gyro = SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) && SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true);
	int accel = SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL) && SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_ACCEL, true);
	pad_gyro = gyro && accel;
	const char *name = SDL_GetGamepadName(pad);
	fprintf(stderr, "gamepad: %s%s%s\n", name ? name : "?", SDL_GetNumGamepadTouchpads(pad) > 0 ? ", touchpad" : "", pad_gyro ? ", gyro" : "");
	return pad;
}

/* Ignore events from controllers other than the active pad. */
static SDL_JoystickID pad_event_id(const SDL_Event *e) {
	switch (e->type) {
	case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP: return e->gbutton.which;
	case SDL_EVENT_GAMEPAD_AXIS_MOTION: return e->gaxis.which;
	case SDL_EVENT_GAMEPAD_SENSOR_UPDATE: return e->gsensor.which;
	case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN: case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION: case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
		return e->gtouchpad.which;
	default: return 0;
	}
}

/* the keys for looking into a fault (F12 a frame capture, F5 a mark in the log, F6 and F9 a verify build's, F7 another game's lamp):
 * off unless you turn them on (F10 > Help > Test keys, settings "test_keys"), so F12 stays the screenshot key it is elsewhere */
int window_test_keys(void) { static int env = -1; if (env < 0) env = getenv("RECOMP_TEST_KEYS") != 0; return env || settings_int("test_keys", 0); }
static int quit_asked;
void window_quit_ask(void) { __atomic_store_n(&quit_asked, 1 + QUIT_GAME, __ATOMIC_RELAXED); }
void window_quit_ask_end(void) { __atomic_store_n(&quit_asked, 1 + QUIT_END, __ATOMIC_RELAXED); }   /* (a game's own End Game: the title screen too) */

/* ---- the window's place and size (settings "window_w", "window_h", "window_x", "window_y", "window_max"): as you left it. Kept
 * a second after the last change and at the end, never from full screen. A test's fixed size (RECOMP_WINDOW_SIZE, RECOMP_SCALE)
 * neither reads nor writes them. */
static uint64_t geometry_us;   /* when it last changed, 0: saved */
static int geometry_on(void) { return !getenv("RECOMP_WINDOW_SIZE") && !getenv("RECOMP_SCALE"); }
static void geometry_save(void) {
	if (!geometry_us) return;
	geometry_us = 0;
	const SDL_WindowFlags f = win ? SDL_GetWindowFlags(win) : 0;
	if (!win || !geometry_on() || (f & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN))) return;
	const int max = (f & SDL_WINDOW_MAXIMIZED) != 0;
	if (settings_int("window_max", 0) != max) settings_set_int("window_max", max);
	int w, h, x, y;
	if (!max && SDL_GetWindowSize(win, &w, &h) && SDL_GetWindowPosition(win, &x, &y) && w >= 320 && h >= 180) {
		settings_set_int("window_w", w); settings_set_int("window_h", h); settings_set_int("window_x", x); settings_set_int("window_y", y);
	}
	settings_save();
}
static void geometry_event(const SDL_Event *e) {
	if (e->type == SDL_EVENT_WINDOW_RESIZED || e->type == SDL_EVENT_WINDOW_MOVED || e->type == SDL_EVENT_WINDOW_MAXIMIZED || e->type == SDL_EVENT_WINDOW_RESTORED) geometry_us = now_us();
}
static int geometry_size(int *w, int *h) {   /* the size to open with; 1: it is the one you left */
	if (!geometry_on()) return 0;
	SDL_Rect b; const SDL_DisplayID d = SDL_GetPrimaryDisplay(); const int have = d && SDL_GetDisplayUsableBounds(d, &b);
	const int sw = settings_int("window_w", 0), sh = settings_int("window_h", 0);
	if (sw >= 320 && sh >= 180) { *w = sw; *h = sh; return 1; }
	if (have && settings_int("fullscreen", 0) && b.w * 3 / 4 > *w) {   /* (opens in full screen, never seen as a window: three quarters of the screen when it leaves it) */
		*w = b.w * 3 / 4; *h = *w * 544 / 960; if (*h > b.h * 3 / 4) { *h = b.h * 3 / 4; *w = *h * 960 / 544; }
	}
	return 0;
}
static void geometry_place(void) {   /* where you left it, when its title bar is still on a screen there (a monitor may be gone since) */
	if (!settings_has("window_x") || !settings_has("window_y")) return;
	int n = 0, on = 0, c = 0, w = 0, h = 0; const int x = settings_int("window_x", 0), y = settings_int("window_y", 0);
	SDL_GetWindowSize(win, &w, &h);
	SDL_DisplayID *ids = SDL_GetDisplays(&n);
	for (int i = 0; ids && i < n; i++) { SDL_Rect b; if (SDL_GetDisplayUsableBounds(ids[i], &b) && x + w > b.x + 80 && x < b.x + b.w - 80 && y >= b.y && y < b.y + b.h - 40) { on = 1; c = i; } }
	SDL_free(ids);
	if (on && (!settings_has("display_index") || settings_int("display_index", 0) == c)) SDL_SetWindowPosition(win, x, y);
}

typedef struct { void *(*fn)(void *); void *arg; } Game;
static void *game_main(void *p) { Game *g = p; g->fn(g->arg); return 0; }

/* (re)create the GPU-side texture + transfer buffer that the CPU frame is uploaded into, when its
 * size changes; returns 0 if the GPU texture isn't ready (e.g. device/window not yet claimed) */
static SDL_GPUTexture *src_tex;
static SDL_GPUTransferBuffer *xfer;
static uint32_t stw, sth;
static int ensure_src_texture(uint32_t w, uint32_t h) {
	if (src_tex && stw == w && sth == h) return 1;
	if (src_tex) SDL_ReleaseGPUTexture(gpu, src_tex);
	if (xfer) SDL_ReleaseGPUTransferBuffer(gpu, xfer);
	SDL_GPUTextureCreateInfo tci = {
		.type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
		.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, .width = w, .height = h, .layer_count_or_depth = 1, .num_levels = 1,
		.sample_count = SDL_GPU_SAMPLECOUNT_1,
	};
	src_tex = SDL_CreateGPUTexture(gpu, &tci);
	SDL_GPUTransferBufferCreateInfo xci = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = 4 * w * h };
	xfer = src_tex ? SDL_CreateGPUTransferBuffer(gpu, &xci) : 0;
	stw = w; sth = h;
	return src_tex && xfer;
}

/* run fn(arg) as the game; with a window, on its own thread while this one shows frames */
void window_run(void *(*fn)(void *), void *arg) {
	const char *hl = getenv("RECOMP_HEADLESS");
	if ((hl && *hl && *hl != '0') || !SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
		if (!(hl && *hl && *hl != '0')) fprintf(stderr, "no window (%s): running headless\n", SDL_GetError());
		/* RECOMP_GFX=gpu needs an SDL_GPUDevice even here: gfx_gpu.c never presents to a window
		 * swapchain (window.c's own present loop below does that, for the software backend's
		 * frame, and isn't reached in headless mode) -- it only renders into its own offscreen
		 * colour/depth textures and reads them back for RECOMP_SHOT/window_present, neither of
		 * which needs a window. SDL_GPU itself still needs SDL_INIT_VIDEO initialised. */
		extern void *gfx_gpu_create_device(void);
		if (SDL_Init(SDL_INIT_VIDEO)) gpu = gfx_gpu_create_device();
		fn(arg);
		return;
	}
	int scale = getenv("RECOMP_SCALE") ? atoi(getenv("RECOMP_SCALE")) : 1;
	if (scale < 1) scale = 1;
	int ww0 = 960 * scale, wh0 = 544 * scale;
	{ const char *e = getenv("RECOMP_WINDOW_SIZE"); int a, b; if (e && sscanf(e, "%dx%d", &a, &b) == 2 && a >= 320 && b >= 180) { ww0 = a; wh0 = b; } }   /* RECOMP_WINDOW_SIZE=<w>x<h> (points): a test window of another shape, e.g. 1280x540 for 21:9 */
	const int kept_size = geometry_size(&ww0, &wh0);
	{ const char *name = getenv("RECOMP_GAME_NAME"); win = SDL_CreateWindow(name && *name ? name : "Phantasy Star Nova Recomp", ww0, wh0, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY); }
	{	/* the app icon (assets/brand): the install's, as vitarecomp run names it (an AppImage's moves on every start), else
		 * the one the build saw */
		const char *ip = getenv("RECOMP_ICON");
#ifdef RECOMP_ICON
		if (!ip) ip = RECOMP_ICON;
#endif
		SDL_Surface *icon = ip ? SDL_LoadPNG(ip) : NULL; if (icon) { SDL_SetWindowIcon(win, icon); SDL_DestroySurface(icon); }
	}
	SDL_SetWindowPosition(win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	{ extern void *gfx_gpu_create_device(void); gpu = gfx_gpu_create_device(); }
	if (gpu) SDL_ClaimWindowForGPUDevice(gpu, win);
	if (gpu) {
		/* the swapchain's present mode. On Vulkan, mailbox where the display has it: with vsync (fifo) this loop's submit
		 * waits for the swapchain image on the GPU's one queue, and every scene the game submits after it waits out the
		 * refresh too. Killzone's CPU reads of its exposure target waited ~6 ms each: 40 fps windowed against 66 headless
		 * (RTX laptop, 2026-10-26), 47 with mailbox. Mailbox doesn't block, so this loop paces itself (self_paced, below).
		 * Metal blocks the CPU in nextDrawable instead, not the queue: vsync there. RECOMP_PRESENT_MODE=fifo|mailbox|immediate */
		const char *pe = getenv("RECOMP_PRESENT_MODE"), *dv = SDL_GetGPUDeviceDriver(gpu);
		/* (with mailbox, Killzone at 3x and 21:9 lost the device in about half its runs: the FRAGCOLOR copy, a blit since,
		 * gfx_gpu.c fetch_blit) */
		SDL_GPUPresentMode pm = pe ? (!strcmp(pe, "immediate") ? SDL_GPU_PRESENTMODE_IMMEDIATE : !strcmp(pe, "mailbox") ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC)
		                           : dv && !strcmp(dv, "vulkan") ? SDL_GPU_PRESENTMODE_MAILBOX : SDL_GPU_PRESENTMODE_VSYNC;
		if (pm != SDL_GPU_PRESENTMODE_VSYNC && SDL_WindowSupportsGPUPresentMode(gpu, win, pm) && SDL_SetGPUSwapchainParameters(gpu, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, pm)) self_paced = 1;
		fprintf(stderr, "    window: present mode %s\n", !self_paced ? "vsync" : pm == SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : "immediate");
	}
	/* frames the swapchain may have queued for presentation (SDL's default 2): each one is a refresh
	 * between a game's flip and the screen. 1 here -- with the frame picked after the drawable wait
	 * (the present loop) -- is the Vita's single flip; games time their audio against that (Uncharted's
	 * cutscene dialogue ran ~47 ms ahead of the mouths with 2 and the frame picked first, 2026-10-09).
	 * settings "frames_in_flight" 1..3 (RECOMP_FRAMES_IN_FLIGHT wins) */
	if (gpu) {
		frames_in_flight = getenv("RECOMP_FRAMES_IN_FLIGHT") ? atoi(getenv("RECOMP_FRAMES_IN_FLIGHT")) : settings_int("frames_in_flight", 1);
		if (frames_in_flight < 1) frames_in_flight = 1; if (frames_in_flight > 3) frames_in_flight = 3;
		if (!SDL_SetGPUAllowedFramesInFlight(gpu, (Uint32)frames_in_flight)) { fprintf(stderr, "frames in flight %d refused (%s): SDL's 2\n", frames_in_flight, SDL_GetError()); frames_in_flight = 2; }
	}
	if (!gpu) fprintf(stderr, "no GPU device (%s): presenting nothing\n", SDL_GetError());
	/* the overlay's own settings (its Display page), read once here the same way render_scale_init
	 * (gfx_gpu.c) reads "render_scale": the environment doesn't override these two, there being no
	 * scripted test that cares what the window looks like */
	{ char b[16]; settings_str("aspect", "fit", b, sizeof b);
	  aspect_mode = !strcmp(b, "stretch") ? ASPECT_STRETCH : !strcmp(b, "fill") ? ASPECT_FILL : ASPECT_FIT; }   /* window_set_aspect also saves: read it in directly instead, nothing changed yet */
	if (settings_has("display_index") && settings_int("display_index", 0) < window_display_count()) move_to_display(settings_int("display_index", 0));
	if (kept_size) { geometry_place(); if (settings_int("window_max", 0) && !settings_int("fullscreen", 0)) SDL_MaximizeWindow(win); }
	if (settings_int("fullscreen", 0) && settings_int(MODE_TRIAL, 0)) {   /* (the last switch, or the last start in that mode, never showed a picture) */
		const int m = settings_int(MODE_TRIAL, 0);
		fprintf(stderr, "    window: %s did not finish last time: in a window\n", mode_name(m));
		settings_set_int("fullscreen", 0); settings_set_int("window_mode", 0); settings_set_own(MODE_TRIAL, "0"); settings_save();
		mode_fell_back = m;
	}
	if (settings_int("fullscreen", 0)) apply_mode(settings_int("window_mode", 1) == 2 ? 2 : 1);   /* (window_mode 2: exclusive; else the borderless "fullscreen" it always was) */
	if (gpu) overlay_init(gpu, win, SDL_GetGPUSwapchainTextureFormat(gpu, win));
	if (mode_fell_back) {
		char b[160]; snprintf(b, sizeof b, "%s didn't finish opening last time, so the game is in a window.\nF10 > Display changes it.", mode_name(mode_fell_back));
		overlay_toast_titled("Back in a window", b, 12.0);
	}
	{ const char *ps = getenv("RECOMP_PAD_SCRIPT"); if (ps && !strncmp(ps, "0:plug", 6)) pad_script(); }
	SDL_Gamepad *pad = pad_open(0);
	/* no controller: a PC's keyboard and mouse, so the game shows their keys from its first screen, not a PlayStation's buttons.
	 * A controller that is there leads until you use the others */
	int from_start = 0;
	if (!pad) { kbm_auto = from_start = 1; snprintf(kbm_why, sizeof kbm_why, "no controller"); }
	int pad_back = 0, pad_start = 0, pad_combo_latch = 0;
	uint64_t last_overlay_t = 0;
	if (self_paced) frame_ready = SDL_CreateSemaphore(0);
	active = 1;
	Game g = {fn, arg};
	pthread_t t;
	pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 64u << 20);
	pthread_create(&t, &at, game_main, &g);
	for (;;) {
		SDL_Event e;
		finger_script(); key_script(); pad_script();
		while (SDL_PollEvent(&e)) {
			/* _exit, not SDL_Quit()+exit(): the game thread is still running and may be mid-call
			 * into SDL (audio_output, window_present) or guest code; tearing down SDL subsystems
			 * out from under it raced into a SIGSEGV at a null host function pointer. The OS
			 * reclaims everything on process exit; skip the unsafe graceful-shutdown step. */
			/* (a close request asks first: the quit card, overlay.cpp; a second one while it's up quits) */
			if (e.type == SDL_EVENT_QUIT && !overlay_quit_confirm()) { extern void host_summary(const char *why); extern void gfx_gpu_quit(void); mode_trial_end(); geometry_save(); host_summary("window closed"); gfx_gpu_quit(); _exit(0); }   /* the import histogram and the stubbed-import list land in the log */
			if (e.type == SDL_EVENT_QUIT) { buttons = 0; touch_down = 0; gamepad_touch_release(); continue; }
			/* fullscreen however it was entered or left -- the window's own button (macOS's green one), the OS's
			 * shortcut, the menu -- is the setting: the next game starts the same way */
			geometry_event(&e);
			if (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED || e.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) overscan_apply();
			if ((e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) && settings_int("fullscreen", 0) != (e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN)) {
				settings_set_int("fullscreen", e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN); settings_save();
			}
			/* Device handling and Auto input detection also run
			 * while a host dialog or the full menu owns the controls. */
			if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = pad_open(e.gdevice.which);
			if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
				overlay_set_gamepad(NULL);
				SDL_CloseGamepad(pad);
				pad_gyro = 0;
				motion_lost();
				gamepad_touch_release();
				buttons = 0;
				pad_back = pad_start = pad_combo_latch = 0;
				pad = pad_open(0);
				if (!pad) {   /* none left: the keys lead; the game waits if you were playing with it */
					char m[8]; const int led = !kbm_on && strcmp(settings_str("input_mode", "auto", m, sizeof m), "kbm");
					kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the controller is gone");
					fprintf(stderr, "gamepad: disconnected%s\n", led ? ", it was in use" : "");
					if (led) overlay_pad_lost(1);
				}
			}
			SDL_JoystickID source = pad_event_id(&e);
			if (source && (!pad || SDL_GetGamepadID(pad) != source)) continue;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
			    (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && abs(e.gaxis.value) > 16000)) {
				kbm_auto = 0;
				snprintf(kbm_why, sizeof kbm_why, e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? "pad button %d" : "pad axis %d",
					e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? e.gbutton.button : e.gaxis.axis);
			}
			/* the overlay itself: always live, open or not, so it can always be reached and always
			 * closed. Opening (or re-opening by the same gamepad combo) clears whatever buttons/touch
			 * were down so the game never sees them as still held on resume. */
			/* Alt+Enter, as everywhere on a PC, and F11: full screen (the kind chosen in F10 > Display) and back */
			if (e.type == SDL_EVENT_KEY_DOWN && (e.key.key == SDLK_F11 || ((e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER) && (e.key.mod & SDL_KMOD_ALT)))) {
				if (!e.key.repeat) window_set_fullscreen(!window_get_fullscreen());
				continue;
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F10) { overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } continue; }   /* (neither the menu's nor the game's: a key being rebound took it) */
			/* the controller went away and the game waits: any key, click or button goes on, and is not the game's */
			if (overlay_pad_is_lost() && ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)) { overlay_pad_lost(0); continue; }
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE && wheel_busy() && !overlay_is_open()) { window_wheel_close(0); continue; }   /* (the weapon wheel: closed, no change) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_ESCAPE) { if (overlay_is_open()) { overlay_close(); continue; } overlay_bar_dismiss(); }   /* (closed: Escape hides the menu bar and its menus) */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) { overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) pad_back = 1;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_UP && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) { pad_back = 0; pad_combo_latch = 0; }
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_START) pad_start = 1;
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_UP && e.gbutton.button == SDL_GAMEPAD_BUTTON_START) { pad_start = 0; pad_combo_latch = 0; }
			if (pad_back && pad_start && !pad_combo_latch) { pad_combo_latch = 1; overlay_toggle(); if (overlay_is_open()) { buttons = 0; touch_down = 0; gamepad_touch_release(); } continue; }   /* (closing the menu with it is no Start for the game) */
			if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {   /* (settings focus_pause, focus_mute: overlay.cpp, audio_output; also with the menu or a prompt up) */
				win_focused = e.type == SDL_EVENT_WINDOW_FOCUS_GAINED; extern void overlay_focus_changed(int focused); overlay_focus_changed(win_focused);
			}
			/* exclusive while open: the menu gets every key/mouse/gamepad event instead of the game
			 * (which is paused anyway -- display.c) */
			if (overlay_is_open()) { overlay_process_event(&e); continue; }
			/* Dialogs own input. A keyboard press or mouse click
			 * returns Auto to keyboard/mouse without forwarding that input to Nova. */
			if (overlay_dialog_active()) {
				if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) ||
				    (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.which != SDL_TOUCH_MOUSEID)) {
					kbm_auto = 1;
					snprintf(kbm_why, sizeof kbm_why, "dialog keyboard or mouse");
				}
				overlay_process_event(&e); continue;
			}
			/* closed: ImGui still sees the mouse (and the window's focus/enter/leave), so the menu bar can
			 * show on a hover at the top edge; a press or a move it has claimed (the pointer over the bar,
			 * a menu or the pull tab, as of the last frame drawn) never becomes a touch below. A release
			 * always falls through: letting a touch go is never wrong, and a click that began on the
			 * picture then dragged onto the bar ends as the game's (ImGui doesn't claim a drag that began
			 * outside it: its MouseDownOwned). Keys and the pad stay the game's -- the bar is pointer-only. */
			if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL ||
			    e.type == SDL_EVENT_WINDOW_MOUSE_ENTER || e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED || e.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
				overlay_process_event(&e);
				if (overlay_mouse_captured() && e.type != SDL_EVENT_MOUSE_BUTTON_UP) continue;
			}
			/* a touchscreen's fingers (screen_finger). SDL also makes the first finger the mouse (which == SDL_TOUCH_MOUSEID):
			 * that stops here, after the menu bar has seen it, so a tap never fires, looks, captures the mouse or switches
			 * the input to keyboard + mouse */
			if (e.type == SDL_EVENT_FINGER_DOWN || e.type == SDL_EVENT_FINGER_MOTION || e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_FINGER_CANCELED) { screen_finger(&e); continue; }
			if ((e.type == SDL_EVENT_MOUSE_MOTION && e.motion.which == SDL_TOUCH_MOUSEID) || ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) && e.button.which == SDL_TOUCH_MOUSEID)) continue;
			if (window_game_menu_event && window_pc_layout() && !wheel_busy() &&   /* a game's menus with the mouse take what they use first: keys and the mouse, never a controller's */
			    (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_WHEEL ||
			     e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP)) {
				int x = -2, y = -2;
				if (e.type == SDL_EVENT_MOUSE_MOTION) mouse_to_touch(e.motion.x, e.motion.y, 0, &x, &y);
				if (e.type == SDL_EVENT_MOUSE_WHEEL) mouse_to_touch(e.wheel.mouse_x, e.wheel.mouse_y, 0, &x, &y);
				if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) mouse_to_touch(e.button.x, e.button.y, 0, &x, &y);
				if (window_game_menu_event(&e, x, y)) {
					if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) { kbm_used(); kbm_auto = 1; }
					continue;
				}
				/* a click no adapter took is not the touch panel's, unless the game takes touch there now (the adapters' word) */
				if (kbm_on && !rel_on && (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) &&
				    (e.button.button == SDL_BUTTON_RIGHT || e.button.button == SDL_BUTTON_LEFT) && e.button.which != SDL_TOUCH_MOUSEID &&
				    !(SDL_GetModState() & SDL_KMOD_ALT) &&
				    !(e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && window_game_touch_pass && window_game_touch_pass(&e))) {
					if (e.button.button == SDL_BUTTON_RIGHT) mouse_rear_down = 0; else touch_down = 0;
					continue;
				}
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F12 && window_test_keys()) { extern void gfxcap_request(void); gfxcap_request(); fprintf(stderr, "capture requested (F12)\n"); }
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F1) metrics_osd_cycle();
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F5 && window_test_keys()) {   /* a marker in the log: "that just happened" for a bug report (a doubled voice line, a glitch) */
				static int n; n++; extern uint64_t display_frames(void);
				fprintf(stderr, "user mark %d at frame %llu\n", n, (unsigned long long)display_frames());
				{ extern void gfx_gpu_history_save(int mark); gfx_gpu_history_save(n); }   /* and the frames before it (gfx_gpu.c: F5's frame history) */
				char b[48]; snprintf(b, sizeof b, "Mark %d at frame %llu", n, (unsigned long long)display_frames()); overlay_toast_titled("Marked in the log", b, 2.0);
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F6 && window_test_keys()) {   /* a VERIFY build's 60/30 A/B capture (verify.c sets window_f6) */
				if (window_f6) window_f6(); else fprintf(stderr, "F6: the A/B capture needs the verify build (vitarecomp build <title> verify)\n");
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F9 && window_test_keys()) {   /* a VERIFY build's hand-held count window (verify.c sets window_f9) */
				if (window_f9) window_f9(); else fprintf(stderr, "F9: count windows need the verify build (vitarecomp build <title> verify)\n");
			}
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F8) raw_look_toggle();   /* the experimental raw mouse look (hooks.c) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F4) { extern void gfx_gpu_fsr_toggle(void); gfx_gpu_fsr_toggle(); }   /* FSR 3.1 anti-aliasing off and on, live (RECOMP_FSR: gfx_gpu.c) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F7 && window_test_keys()) { extern void camera_light_toggle(void); camera_light_toggle(); }   /* the rear camera's lamp (camera.c: Uncharted's hold-it-to-the-light puzzles) */
			if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.key == SDLK_F2) { extern void gfx_gpu_render_scale_cycle(void); gfx_gpu_render_scale_cycle(); }   /* the GPU backend's internal resolution, 1x -> 2x -> ... -> 6x, from the next frame */
			if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_KEY_UP) {   /* a game's weapon wheel: its key held, the arrows step it */
				const int i = kb_find(e.key.key), dn = e.type == SDL_EVENT_KEY_DOWN;
				if (i == KB_WHEEL && window_wheel_request) {
					if (dn && !wheel_busy()) window_wheel_request(); else if (!dn && wheel_busy()) window_wheel_close(1);
					kb_binds[i].held = dn; if (dn) { kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the key %s", SDL_GetKeyName(e.key.key)); }
					continue;
				}
				if (wheel_busy() && (e.key.key == SDLK_LEFT || e.key.key == SDLK_RIGHT || e.key.key == SDLK_RETURN)) {
					if (dn) { if (e.key.key == SDLK_RETURN) window_wheel_close(1); else window_wheel_step(e.key.key == SDLK_LEFT ? -1 : 1); }
					continue;
				}
			}
			if (window_pc_layout() && !wheel_busy() && ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_KEY_UP)) {   /* the PC layout's keys */
				const int dn = e.type == SDL_EVENT_KEY_DOWN;
				if (dn ? !(SDL_GetModState() & SDL_KMOD_ALT) && pc_down(e.key.key) : pc_up(e.key.key)) {
					if (dn) { kbm_used(); kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the key %s", SDL_GetKeyName(e.key.key)); }
					continue;
				}
			}
			if (e.type == SDL_EVENT_KEY_UP && pc_up(e.key.key)) continue;   /* (a key the layout took, let go while the wheel was open) */
			if ((e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) || e.type == SDL_EVENT_KEY_UP) {   /* the bound keys (kb_binds) */
				int i = kb_find(e.key.key), dn = e.type == SDL_EVENT_KEY_DOWN;
				if (i >= KB_N - KB_SLOTS && window_slot_pos && window_slot_direct) {   /* an item slot key, a game that uses its slots itself: held while the key is */
					int x, y;
					const int s = i - (KB_N - KB_SLOTS);
					if (dn && slot_held < 0) { if (window_slot_pos(s, &x, &y)) slot_held = s; fprintf(stderr, "    item slot %d: %s\n", s + 1, slot_held == s ? "held" : "not now (the game isn't in play)"); }
					else if (!dn && slot_held == s) { slot_held = -1; fprintf(stderr, "    item slot %d: let go\n", s + 1); }
				} else if (i >= KB_N - KB_SLOTS && dn && window_slot_pos) {   /* an item slot key: a 100 ms tap on the slot, when the game can take one */
					int x, y;
					const int s = i - (KB_N - KB_SLOTS);
					if (window_slot_pos(s, &x, &y)) { slot_tap_x = x; slot_tap_y = y; slot_tap_until = SDL_GetTicksNS() + 100000000ull; }
					fprintf(stderr, "    item slot %d: %s\n", s + 1, SDL_GetTicksNS() < slot_tap_until ? "tapped" : "not now (the game isn't in play)");
				}
				if (i >= 0) {
					kb_binds[i].held = dn;
					const uint32_t pc_owned = window_pc_layout() ? PC_OWNED : 0;   /* (the PC layout's actions press these, not the Classic keys) */
					if (kb_binds[i].bit && !(kb_binds[i].bit & pc_owned) && !display_pstv_active()) { if (dn) buttons |= kb_binds[i].bit; else buttons &= ~kb_binds[i].bit; }   /* (the PS TV layout: a controller's only, kbm_used) */
					if (dn) { kbm_used(); kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the key %s", SDL_GetKeyName(e.key.key)); }
				}
			}
			if (e.type == SDL_EVENT_GAMEPAD_SENSOR_UPDATE) {
				if (e.gsensor.sensor == SDL_SENSOR_ACCEL) motion_feed_accel(e.gsensor.data, e.gsensor.sensor_timestamp);
				else if (e.gsensor.sensor == SDL_SENSOR_GYRO) motion_feed_gyro(e.gsensor.data, e.gsensor.sensor_timestamp);
			}
			int layer_took = 0;   /* the Recommended layout's Subpalette layer (LB held): its buttons use slots, the game doesn't see them */
			if ((e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && layer_on && window_pad_recommended()) {
				const int b = e.gbutton.button, s = layer_slot(b);
				if (s >= 0 && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
					int x, y; layer_took = 1;
					if (slot_held < 0 && window_slot_pos(s, &x, &y)) { slot_held = s; layer_btn = b; }
					fprintf(stderr, "    item slot %d (controller): %s\n", s + 1, layer_btn == b ? "held" : "not now");
				} else if (s >= 0 && layer_btn == b) { slot_held = -1; layer_btn = -1; layer_took = 1; buttons &= ~pad_bit(b); fprintf(stderr, "    item slot %d (controller): let go\n", s + 1); }
			}
			if (!layer_took && (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && e.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK) {
				const int dn = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
				pad_l3 = dn && (window_pad_vitatv() || window_pad_recommended());   /* Vita TV and Recommended: the game's L3, the radar (window_ext_buttons) */
				ic_pad = dn && !display_pstv_active() && !window_pad_vitatv() && !window_pad_recommended();   /* Classic: the item cursor's own button (window_item_cursor_held) */
			}
			if (!layer_took && (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK)
				pad_r3 = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && window_ext_offered;   /* R3: the game's R3 (window_ext_buttons) */
			if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) motion_recenter();   /* R3 (the Vita has no stick clicks): the gyro's heading becomes straight ahead */
			if (!layer_took && (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP)) {
				int dn = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN, b = e.gbutton.button;
				if (b == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) {
					const int k = b == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
					if (shoulders_swapped) pad_main(pad, k, dn); else pad_second(pad, k, dn);
				} else if (b == SDL_GAMEPAD_BUTTON_SOUTH && (cur_mode || cur_down || cur_cross)) {
					cur_cross = dn && cur_mode;            /* Cross is the touch while a bumper is held */
					cur_down = cur_mode && (cur_cross || cur_trig[0] || cur_trig[1]);
					if (!dn) buttons &= ~CROSS;            /* (a Cross pressed before the bumper, let go after) */
				} else if (dn) buttons |= pad_bit(b);
				else buttons &= ~pad_bit(b);
			}
			if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) {
				/* a trigger is pressed past ~37%, released under ~24% (no chatter at the edge) */
				const int k = e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, was = ptrig[k];
				if (!was && e.gaxis.value > 12000) ptrig[k] = 1;
				else if (was && e.gaxis.value < 8000) ptrig[k] = 0;
				if (ptrig[k] != was) { if (shoulders_swapped) pad_second(pad, k, ptrig[k]); else pad_main(pad, k, ptrig[k]); }
			}
			if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN || e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION || e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP) {
				int f = e.gtouchpad.finger;
				if (e.gtouchpad.touchpad == 0 && f >= 0 && f < TP_FINGERS) {
					if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_UP) tp_down[f] = 0;
					else {
						if (e.type == SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN || !tp_down[f]) tp_port[f] = rb_held;   /* the panel is chosen as the finger lands */
						float u = e.gtouchpad.x < 0 ? 0 : e.gtouchpad.x > 1 ? 1 : e.gtouchpad.x, v = e.gtouchpad.y < 0 ? 0 : e.gtouchpad.y > 1 ? 1 : e.gtouchpad.y;
						tp_x[f] = clampi((int)(u * 1920.f), 0, 1919);
						tp_y[f] = tp_port[f] ? clampi(REAR_Y0 + (int)(v * (REAR_Y1 - REAR_Y0 + 1)), REAR_Y0, REAR_Y1) : clampi((int)(v * 1088.f), 0, 1087);
						tp_down[f] = 1;
					}
				}
			}
			if (e.type == SDL_EVENT_MOUSE_MOTION && now_us() - rel_since_us >= 60000 && (e.motion.xrel != 0 || e.motion.yrel != 0)) mouse_moved_us = now_us();
			/* the mouse moved for real over the picture while the pad had the input (auto mode): back to keyboard +
			 * mouse, so the capture returns at once -- it used to wait for a key, the pointer loose and stopping at
			 * the window's edges after any touch of the pad (Alt still frees it; a nudge under a few points doesn't count) */
			if (!rel_on && e.type == SDL_EVENT_MOUSE_MOTION && now_us() - rel_since_us >= 60000 &&
			    !overlay_mouse_captured() && settings_int("mouse_look", 1) &&   /* Ignore capture-release warps. */
			    fabsf(e.motion.xrel) + fabsf(e.motion.yrel) > 3.0f && !(SDL_GetModState() & SDL_KMOD_ALT)) { kbm_auto = 1; snprintf(kbm_why, sizeof kbm_why, "the mouse, not captured"); }
			if (wheel_busy() && (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL)) {
				/* a game's weapon wheel is open: the mouse points (by its motion, captured or not), the left button equips, the right one closes it */
				if (e.type == SDL_EVENT_MOUSE_MOTION) window_wheel_point(e.motion.xrel, e.motion.yrel, 1);
				else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) window_wheel_close(1);
				else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT) window_wheel_close(0);
				continue;
			}
			if (rel_on && e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0.0f && window_pc_layout()) { pc_wheel(e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y); continue; }   /* (the PC layout: targets or pages) */
			if (rel_on && e.type == SDL_EVENT_MOUSE_WHEEL && e.wheel.y != 0.0f) { if (window_item_cursor_offered) item_cursor_wheel(); continue; }   /* captured: a notch steps the item cursor (with item_cursor = own) */
			if (rel_on && (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP)) {   /* captured: the look, and R / L */
				if (e.type == SDL_EVENT_MOUSE_MOTION && now_us() - rel_since_us < 60000) continue;
				if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && gesture_wanted()) {   /* a swipe: see window_touch_gesture_hint */
					gesture_drag = 1; touch_x = 960; touch_y = 544; touch_down = 1; gesture_t0 = now_us();
					fprintf(stderr, "    touch swipe: down (mouse, a gesture window)\n"); continue;
				}
				if (gesture_drag && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
					fprintf(stderr, "    touch swipe: up after %.0f ms, moved %d,%d\n", (now_us() - gesture_t0) / 1e3, touch_x - 960, touch_y - 544);
					gesture_drag = 0; touch_down = 0; continue;
				}
				if (gesture_drag && e.type == SDL_EVENT_MOUSE_MOTION) {   /* the touch follows the motion, 2.5 panel pixels a mouse unit (a short flick crosses a good part of the panel); the camera stays */
					touch_x = clampi(touch_x + (int)lroundf(e.motion.xrel * 2.5f), 0, 1919); touch_y = clampi(touch_y + (int)lroundf(e.motion.yrel * 2.5f), 0, 1087);
					continue;
				}
				if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && twist_wanted() && !twist_pad) {   /* a twist: see window_touch_twist_hint */
					twist_drag = 1; twist_ang = 0; twist_place(0); twist_down = 1;
					fprintf(stderr, "    touch twist: grip (mouse)\n"); continue;
				}
				if (twist_drag && e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) {
					fprintf(stderr, "    touch twist: let go (mouse), turned %.0f deg\n", twist_ang * 57.29578f);
					twist_drag = 0; twist_down = 0; continue;
				}
				if (twist_drag && e.type == SDL_EVENT_MOUSE_MOTION) {   /* down turns clockwise: 0.4 degrees a mouse unit x "touch_twist_speed" */
					twist_ang += e.motion.yrel * 0.4f * (float)(M_PI / 180) * (float)settings_float("touch_twist_speed", 1.0);
					twist_place(twist_ang); continue;
				}
				if (e.type == SDL_EVENT_MOUSE_MOTION) {
					int qx = (int)lroundf(e.motion.xrel * 256.0f), qy = (int)lroundf(e.motion.yrel * 256.0f);
					__atomic_fetch_add(&mouse_dx_q8, qx, __ATOMIC_RELAXED); __atomic_fetch_add(&mouse_dy_q8, qy, __ATOMIC_RELAXED);
					look_dx_q8 += qx; look_dy_q8 += qy;
				} else {
					int dn = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
					if (window_pc_layout()) {   /* the PC layout: weapon actions, lock-on (in play), confirm and back (menus) */
						const SDL_Keycode mk = 0x40000000 + e.button.button;
						if (dn) pc_down(mk); else pc_up(mk);
						continue;
					}
					if (e.button.button == SDL_BUTTON_LEFT) { kbm_lmb = dn; if (dn) buttons |= RTRIG; else buttons &= ~RTRIG; }
					if (e.button.button == SDL_BUTTON_RIGHT) { kbm_rmb = dn; if (dn) buttons |= LTRIG; else buttons &= ~LTRIG; }
				}
				continue;
			}
			int tx, ty;
			if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT && mouse_to_touch(e.button.x, e.button.y, 0, &tx, &ty)) { touch_x = tx; touch_y = ty; touch_down = 1; }   /* (a click on the bars touches nothing) */
			if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT) touch_down = 0;
			if (e.type == SDL_EVENT_MOUSE_MOTION && touch_down && mouse_to_touch(e.motion.x, e.motion.y, 1, &tx, &ty)) { touch_x = tx; touch_y = ty; }
			/* the right button: the rear panel, at the same place on the picture (the rear panel's
			 * coordinates face the same way as the front's; it's shorter, so y clamps to its rows) */
			if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT && mouse_to_touch(e.button.x, e.button.y, 0, &tx, &ty)) { mouse_rear_x = tx; mouse_rear_y = clampi(ty, REAR_Y0, REAR_Y1); mouse_rear_down = 1; }
			if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_RIGHT) mouse_rear_down = 0;
			if (e.type == SDL_EVENT_MOUSE_MOTION && mouse_rear_down && mouse_to_touch(e.motion.x, e.motion.y, 1, &tx, &ty)) { mouse_rear_x = tx; mouse_rear_y = clampi(ty, REAR_Y0, REAR_Y1); }
		}
		const int input_captured = overlay_is_open() || overlay_dialog_active();
		{	/* keyboard + mouse, once a loop: which scheme, the capture, WASD as the left stick, the look's stand-in */
			static uint64_t last; uint64_t t = now_us(); double dt = last ? (t - last) / 1e6 : 0; last = t;
			if (dt > 0.1) dt = 0.1;
			static int loaded; if (!loaded) { loaded = 1; kb_reload(); }
			char mb[8]; const char *mode = settings_str("input_mode", "auto", mb, sizeof mb);
			int on = !strcmp(mode, "kbm") ? 1 : !strcmp(mode, "pad") ? 0 : kbm_auto;
			const int pstv = display_pstv_active();   /* the PS TV layout is a controller's only: no keyboard-and-mouse scheme, no capture */
			if (on && pstv) { kbm_used(); on = 0; }
			static int said, hint_at_capture;
			if (on != kbm_on) { extern uint64_t display_frames(void); fprintf(stderr, "    input: %s (%s%s, frame %llu)\n", on ? "keyboard and mouse" : "the controller", strcmp(mode, "auto") ? "Play with: " : "", strcmp(mode, "auto") ? mode : kbm_why[0] ? kbm_why : "start", (unsigned long long)display_frames()); }
			if (on && !kbm_on && !said && from_start) { from_start = 0; hint_at_capture = !settings_has("look_hint_shown"); }   /* (nothing to aim yet: said once, the first time the mouse is the camera, below) */
			else if (on && !kbm_on && !said) { said = 1; overlay_toast_titled("Keyboard & mouse", "The mouse looks and aims -- hold [Alt] for the cursor\nControls: [F10]", 6.0); }
			kbm_on = on;
			/* Sample all four axes when the controller owns the
			 * sticks. A held axis may not produce a new SDL event on a switch. */
			if (!on && !input_captured) {
				/* settings "stick_deadzone" 0..0.4 (default 0: the game's own): a radial dead zone on each stick, the rest
				 * stretched back to full tilt -- for a worn stick that drifts */
				const float dz = (float)settings_float("stick_deadzone", 0.0);
				for (int k = 0; k < 2; k++) {
					float x = pad ? SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)(2 * k)) / 32767.5f : 0, y = pad ? SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)(2 * k + 1)) / 32767.5f : 0;
					if (dz > 0.001f) { const float m = sqrtf(x * x + y * y); const float g = m <= dz ? 0 : (m - dz) / ((1 - dz) * m); x *= g; y *= g; }
					x = x < -1 ? -1 : x > 1 ? 1 : x; y = y < -1 ? -1 : y > 1 ? 1 : y;
					if (k == 1 && wheel_busy()) { if (fabsf(x) + fabsf(y) > 0.3f) window_wheel_point(x, y, 0); x = y = 0; }   /* (a weapon wheel open: the right stick points; the camera stays) */
					sticks[2 * k] = (uint8_t)lroundf(127.5f + x * 127.5f); sticks[2 * k + 1] = (uint8_t)lroundf(127.5f + y * 127.5f);
				}
			}
			/* the capture: while keyboard and mouse have the input, or a mouse beside a controller is turning the camera (direct
			 * aim; auto only). It used to be held for direct aim alone, so a game played with a controller, and one just started,
			 * kept the pointer hidden in its window until F10 or the Windows key (issue 32). Outside the field the cursor is
			 * free: the PC layout's menus take the mouse, and in a window (any layout) you can reach the window and the desktop */
			const SDL_WindowFlags wf = win ? SDL_GetWindowFlags(win) : 0;
			const int beside = window_raw_look() && !pstv && strcmp(mode, "pad") && mouse_moved_us && now_us() - mouse_moved_us < 3000000;
			const int in_play = !window_game_world_active || window_game_world_active() || (!window_pc_layout() && (wf & SDL_WINDOW_FULLSCREEN));
			int want = (on || beside) && settings_int("mouse_look", 1) && !input_captured && (wf & SDL_WINDOW_INPUT_FOCUS) && in_play && !(SDL_GetModState() & SDL_KMOD_ALT);
			/* SDL's own state, not just ours: the system can drop the capture behind our back (a focus change as
			 * the window opens, say) and rel_on then claimed a capture that wasn't there -- the pointer showed,
			 * left the window and stopped tracking at its edge. Re-applied whenever the two disagree. */
			if (win && want && rel_on && !SDL_GetWindowRelativeMouseMode(win)) {
				static int said; if (!said++) fprintf(stderr, "mouse: the capture was lost -- re-applied\n");
				SDL_SetWindowRelativeMouseMode(win, true); rel_since_us = now_us();
			}
			/* RECOMP_MOUSE_DIAG=1: once a second, the capture as we, SDL and the system see it -- for a capture
			 * that holds in one game and not another (the pointer stopping at the window's edge) */
			{
				static int diag = -1; if (diag < 0) diag = getenv("RECOMP_MOUSE_DIAG") != 0;
				static uint64_t last;
				if (diag && win && now_us() - last > 1000000) {
					last = now_us();
					float gx, gy, wx, wy; SDL_GetGlobalMouseState(&gx, &gy); SDL_GetMouseState(&wx, &wy);
					int px, py, ww, wh; SDL_GetWindowPosition(win, &px, &py); SDL_GetWindowSize(win, &ww, &wh);
					fprintf(stderr, "mouse: want %d rel_on %d sdl_rel %d kbm %d raw %d focus %d fullscreen %d | global %.0f,%.0f in-window %.0f,%.0f | window %d,%d %dx%d | pending %d,%d\n",
						want, rel_on, SDL_GetWindowRelativeMouseMode(win), on, window_raw_look(), !!(SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS),
						!!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN), gx, gy, wx, wy, px, py, ww, wh,
						__atomic_load_n(&mouse_dx_q8, __ATOMIC_RELAXED) / 256, __atomic_load_n(&mouse_dy_q8, __ATOMIC_RELAXED) / 256);
				}
			}
			if (want != rel_on && win) {
				if (!SDL_SetWindowRelativeMouseMode(win, want) && want) fprintf(stderr, "mouse: capture refused: %s\n", SDL_GetError());
				rel_since_us = now_us();   /* SDL may warp the pointer on capture or release. */
				if (!want) { if (gesture_drag) { gesture_drag = 0; touch_down = 0; } if (twist_drag) { twist_drag = 0; twist_down = twist_pad; } if (kbm_lmb) buttons &= ~RTRIG; if (kbm_rmb) buttons &= ~LTRIG; kbm_lmb = kbm_rmb = 0; for (int i = 0; i < 16; i++) if (pc_held[i].k > PC_MOUSE && pc_held[i].k <= PC_MOUSE + 5 && pc_held[i].weapon != -2) pc_release(pc_held[i].k); /* (their release won't come here: an attack stayed held) */ __atomic_store_n(&mouse_dx_q8, 0, __ATOMIC_RELAXED); __atomic_store_n(&mouse_dy_q8, 0, __ATOMIC_RELAXED); }
				rel_on = want;
				if (want && hint_at_capture && !said) {
					said = 1; hint_at_capture = 0; settings_set_int("look_hint_shown", 1); settings_save();
					overlay_toast_titled("Keyboard & mouse", "The mouse looks and aims -- hold [Alt] for the cursor\nControls: [F10]", 6.0);
				}
			}
			tilt_section_update();
			if (dt > 0) {   /* the motion sensor's source, and the virtual pad's tilt */
				/* keyboard + mouse, or a pad without a gyro: the virtual pad; a pad with one in hand: its gyro. A change
				 * mid-section glides (motion.c) and the virtual tilt carries on from the angle the game was reading. */
				float roll;
				if (motion_use_virtual(on || !pad_gyro, &roll)) tilt = roll > TILT_MAX ? TILT_MAX : roll < -TILT_MAX ? -TILT_MAX : roll;
				float want = 0;
				if (tilt_section && !overlay_is_open()) {
					if (on) want = (float)(kb_binds[KB_MOVE_RIGHT].held - kb_binds[KB_MOVE_LEFT].held) * TILT_MAX;   /* A / D: eased toward a full tilt while held */
					else if (!pad_gyro) { float sx = (sticks[0] - 127.5f) / 127.5f; if (fabsf(sx) < 0.12f) sx = 0; want = sx * TILT_MAX; }   /* the left stick, analog */
				}
				tilt += (want - tilt) * (float)(1.0 - exp(-dt / (on ? 0.12 : 0.06)));   /* (out of a section: back to level) */
				motion_feed_virtual(tilt, SDL_GetTicksNS());   /* (dropped unless the virtual pad is the source) */
			}
			if (on && !input_captured) {   /* Host prompts keep the guest sticks neutral. */
				int x = kb_binds[KB_MOVE_RIGHT].held - kb_binds[KB_MOVE_LEFT].held, y = kb_binds[KB_MOVE_DOWN].held - kb_binds[KB_MOVE_UP].held;
				float k = x && y ? 0.7071f : 1.0f;
				sticks[0] = (uint8_t)lroundf(127.5f + x * k * 127.5f); sticks[1] = (uint8_t)lroundf(127.5f + y * k * 127.5f);
				/* the look's stand-in: no raw-look hook has taken the motion lately -- counts per second
				 * as a right-stick deflection (about 900 counts/s full tilt at sensitivity 1), eased over ~8 ms */
				static float vx, vy;
				int raw = t - raw_taken_us < 300000;
				float tx = 0, ty = 0;
				if (rel_on && !raw && dt > 0) {
					float g = window_mouse_sens() / 900.0f / (float)dt;
					tx = look_dx_q8 / 256.0f * g; ty = look_dy_q8 / 256.0f * g * (window_mouse_invert() ? -1.0f : 1.0f);
					tx = tx > 1 ? 1 : tx < -1 ? -1 : tx; ty = ty > 1 ? 1 : ty < -1 ? -1 : ty;
				} else if (rel_on && raw) {
					/* a raw-look hook has the motion: only a nudge just past the game's dead zone on a frame the
					 * mouse moved, so a camera update the game runs only while the stick is deflected still runs
					 * (Uncharted's uc_camera_yaw, hooks.c) -- the turn itself is the hook's. Here, before the
					 * game's pad read: a nudge written after it (an IHOOK past the read) is overwritten unseen. */
					const float n = 0.0f;   /* (off: the hook sets the game's own "stick deflected" flag itself -- hooks.c uc_pad_nudge) */
					tx = look_dx_q8 > 0 ? n : look_dx_q8 < 0 ? -n : 0;
					ty = (look_dy_q8 > 0 ? n : look_dy_q8 < 0 ? -n : 0) * (window_mouse_invert() ? -1.0f : 1.0f);
				}
				look_dx_q8 = look_dy_q8 = 0;
				float a = dt > 0 ? (float)(dt / 0.008) : 1; if (a > 1) a = 1;   /* (eased over ~8 ms: one display frame's jitter, no more) */
				vx += (tx - vx) * a; vy += (ty - vy) * a;
				/* past the game's own radial dead zone: a slow mouse is a small deflection, which the stick
				 * curve would swallow -- start the motion at the dead zone's edge ("mouse_deadzone", the
				 * fraction of full tilt the game ignores; RECOMP_MOUSE_DEADZONE from a game's conf) */
				float ox = vx, oy = vy, m = sqrtf(vx * vx + vy * vy);
				if (m > 0.002f) {
					static float dz = -1; if (dz < 0) { const char *e = getenv("RECOMP_MOUSE_DEADZONE"); dz = (float)settings_float("mouse_deadzone", e ? atof(e) : 0.2); }
					float m2 = dz + m * (1 - dz); if (m2 > 1) m2 = 1;
					ox = vx * m2 / m; oy = vy * m2 / m;
				} else ox = oy = 0;
				sticks[2] = (uint8_t)lroundf(127.5f + ox * 127.5f); sticks[3] = (uint8_t)lroundf(127.5f + oy * 127.5f);
			}
		}
		{	/* a gesture window: a right-stick flick swipes (see flick_down) */
			static int armed = 1; static uint64_t t0; static float fx, fy;
			if (pad && gesture_wanted() && !cur_mode && !touchpad_active() && !overlay_is_open()) {
				float ax = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX) / 32767.f, ay = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY) / 32767.f, mag = sqrtf(ax * ax + ay * ay);
				if (!flick_down && armed && mag > 0.6f) { flick_down = 1; armed = 0; t0 = now_us(); fx = ax / mag; fy = ay / mag; flick_x = 960; flick_y = 544; fprintf(stderr, "    touch swipe: right-stick flick %.2f,%.2f\n", fx, fy); }
				if (mag < 0.3f) armed = 1;
			}
			if (flick_down) {
				double q = (now_us() - t0) / 80000.0;
				if (q >= 1.25) flick_down = 0;   /* (held at the end a moment, then lifted) */
				else { if (q > 1) q = 1; flick_x = clampi(960 + (int)lround(fx * 450 * q), 0, 1919); flick_y = clampi(544 + (int)lround(fy * 450 * q), 0, 1087); }
			}
		}
		{	/* a twist (see window_touch_twist_hint): the sticks are two thumbs on the wheel -- a finger 400 points out from the
			 * centre at full tilt, at the centre inside a 0.15 deadzone (a stick at rest jittering the line would creep the
			 * valve: it takes the turns its way and drops the others); down past 0.35 on either stick, up below 0.2 on both */
			const int w = twist_wanted() && !overlay_is_open();
			if (!w) { twist_drag = 0; twist_pad = 0; }
			else if (pad && !cur_mode && !touchpad_active() && !twist_drag) {
				float v[2][2], mx = 0;
				for (int st = 0; st < 2; st++) {
					float ax = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
					float ay = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
					float m = sqrtf(ax * ax + ay * ay); if (m > mx) mx = m;
					if (m < 0.15f) ax = ay = 0; else if (m > 1) { ax /= m; ay /= m; }
					v[st][0] = ax; v[st][1] = ay;
				}
				if (!twist_pad && mx > 0.35f) { twist_pad = 1; fprintf(stderr, "    touch twist: grip (sticks)\n"); }
				else if (twist_pad && mx < 0.2f) { twist_pad = 0; fprintf(stderr, "    touch twist: let go (sticks)\n"); }
				if (twist_pad) for (int i = 0; i < 2; i++) { twist_x[i] = clampi(960 + (int)lroundf(v[i][0] * 400), 0, 1919); twist_y[i] = clampi(544 + (int)lroundf(v[i][1] * 400), 0, 1087); }
			} else twist_pad = 0;
			twist_down = twist_pad || twist_drag;
			static int was, shown;   /* the prompt, the first few valves of a session */
			if (w && !was && shown < 3) { shown++; overlay_toast_titled("Two-finger turn", kbm_on ? "Hold the left button and drag down / up" : "Push both sticks out and roll them", 4.0); }
			if (!w && was) fprintf(stderr, "    touch twist: the game stopped asking for it\n");
			was = w;
		}
		{	/* "Compiling shaders": the game waiting on shader or pipeline builds -- one wait past 300 ms, or over 150 ms of the
			 * last half second in waits (a level's first load: hundreds of ~50 ms ones) -- or a big batch building in the
			 * background for over a second: a badge instead of an unexplained freeze or pop-in */
			extern void gfx_gpu_build_status(double *wait_ms, double *total_ms, int *inflight);
			double wait_ms, total_ms; int inflight; gfx_gpu_build_status(&wait_ms, &total_ms, &inflight);
			static uint64_t busy_since, win_t; static double win_total; const uint64_t t = now_us();
			if (inflight < 16) busy_since = 0; else if (!busy_since) busy_since = t;
			static int burst; if (t - win_t >= 500000) { burst = total_ms - win_total > 150; win_t = t; win_total = total_ms; }
			if (wait_ms > 300 || burst || (busy_since && t - busy_since > 1000000))
				overlay_toast_titled("Compiling shaders", "Building this area's graphics for the first time", 0.6);
		}
		{	/* the bumper cursor: either stick moves it (both add up), full deflection crossing the panel's
			 * width in about 1.3 s times the "touch_cursor_speed" setting; a small deadzone each keeps it still at rest */
			static uint64_t last; uint64_t t = now_us(); double dt = last ? (t - last) / 1e6 : 0; last = t;
			if (dt > 0.1) dt = 0.1;
			if (cur_mode && pad && !overlay_is_open()) {
				int port = cur_mode - 1;
				float vx = 0, vy = 0, sv[2][2] = {{0, 0}, {0, 0}};   /* sv: each stick's own vector, past its deadzone */
				for (int st = 0; st < 2; st++) {   /* left stick, then right */
					float ax = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX) / 32767.f;
					float ay = SDL_GetGamepadAxis(pad, st ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
					float mag = sqrtf(ax * ax + ay * ay);
					if (mag > 0.12f) { float k = (mag - 0.12f) / (0.88f * mag); sv[st][0] = ax * k; sv[st][1] = ay * k; vx += ax * k; vy += ay * k; if (st) cur_used_r = 1; else cur_used_l = 1; }   /* rescaled past the deadzone */
				}
				if (!cur2_on && cur_used_l && cur_used_r && !touchpad_active()) {   /* both sticks in this hold: the second cursor splits off the first */
					cur2_on = 1; cur2_x[port] = cur_x[port]; cur2_y[port] = cur_y[port];
				}
				if (cur2_on) {   /* two cursors: the left stick steers the first, the right the second, free steering (no straight-line drawing) */
					if (!touchpad_active()) {
						const double v = 1500.0 * settings_float("touch_cursor_speed", 1.0) * dt;
						cur_x[port] = clampi(cur_x[port] + (int)lround(sv[0][0] * v), 0, 1919); cur_y[port] = clampi(cur_y[port] + (int)lround(sv[0][1] * v), port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
						cur2_x[port] = clampi(cur2_x[port] + (int)lround(sv[1][0] * v), 0, 1919); cur2_y[port] = clampi(cur2_y[port] + (int)lround(sv[1][1] * v), port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
					}
					vx = vy = 0;   /* (the one-cursor path below moves nothing) */
				}
				float vm = sqrtf(vx * vx + vy * vy); if (vm > 1) { vx /= vm; vy /= vm; }   /* both sticks together: no faster than one at full tilt */
				/* drawing (Cross held: the touch is down), the cursor goes in straight lines along
				 * "touch_cursor_draw_directions" (16) directions: it turns when the stick has pointed into another
				 * sector for 40 ms, so a swing through the directions between is a clean corner, and a stick let
				 * back to centre turns at once. A stick steers a cursor in curves -- rounded corners, overshoot,
				 * wobble -- and drawn shapes are judged on shape alone (Uncharted's "$1" matcher: stick-traced
				 * Z's and loops scored 0.48-0.62 where a mouse's scored 0.76, 2026-10-13); straight strokes with
				 * sharp corners are what a finger draws. 0: free steering while drawing too. Aiming (Cross up)
				 * stays free either way. Fractions of a point carry over between frames, so a line at 22.5
				 * degrees stays one at any speed. */
				static int draw_dir = -1, pend_dir = -1; static double pend_t, carry_x, carry_y;
				int ndir = settings_int("touch_cursor_draw_directions", 16);
				if (!cur_down || !(vx || vy)) { draw_dir = pend_dir = -1; }
				if (!cur_down) carry_x = carry_y = 0;
				if ((vx || vy) && !touchpad_active()) {
					double v = 1500.0 * settings_float("touch_cursor_speed", 1.0) * dt, mx = vx, my = vy;
					if (cur_down && ndir >= 4) {
						double step = 2 * M_PI / ndir, mag = sqrt((double)vx * vx + (double)vy * vy);
						int sec = (int)lround(atan2(vy, vx) / step); sec = ((sec % ndir) + ndir) % ndir;
						if (draw_dir < 0) draw_dir = sec;
						if (sec == draw_dir) pend_dir = -1;
						else { if (sec != pend_dir) { pend_dir = sec; pend_t = 0; } pend_t += dt; if (pend_t >= 0.04) { draw_dir = sec; pend_dir = -1; } }
						mx = cos(draw_dir * step) * mag; my = sin(draw_dir * step) * mag;
					}
					double nx = mx * v + carry_x, ny = my * v + carry_y;
					int ix = (int)lround(nx), iy = (int)lround(ny);
					if (cur_down) { carry_x = nx - ix; carry_y = ny - iy; }
					cur_x[port] = clampi(cur_x[port] + ix, 0, 1919);
					cur_y[port] = clampi(cur_y[port] + iy, port ? REAR_Y0 : 0, port ? REAR_Y1 : 1087);
				}
			}
		}
		{	/* the menu just closed (any way: F10, Escape, a pad combo, its Resume button): the sticks moved
			 * while it had the events -- a stick let go with the menu up would otherwise stay deflected */
			static int was_open; int open = overlay_is_open() || overlay_dialog_active();
			if (open) { /* keep gameplay neutral throughout the prompt. */
				buttons = 0; touch_down = 0; kbm_lmb = kbm_rmb = 0;
				gamepad_touch_release();
				for (int i = 0; i < KB_N; i++) kb_binds[i].held = 0;
				ic_pad = 0;
				for (int i = 0; i < 4; i++) sticks[i] = 128;
			}
			if (was_open && !open) {
				kb_reload();   /* (the Controls page may have rebound keys) */
				pad_resync(pad);   /* and L and R: one held through the menu sends no new event (the other pair, held through, waits for a new press) */
			}
			was_open = open;
		}
		{ const int q = __atomic_exchange_n(&quit_asked, 0, __ATOMIC_RELAXED); if (q && overlay_quit_card(q - 1)) { buttons = 0; touch_down = 0; gamepad_touch_release(); } }
		if (geometry_us && now_us() - geometry_us > 1000000) geometry_save();
		if (overlay_wants_quit()) { extern void host_summary(const char *why); extern void gfx_gpu_quit(void); mode_trial_end(); geometry_save(); host_summary("window closed"); gfx_gpu_quit(); _exit(0); }
		if (overlay_wants_capture()) { extern void gfxcap_request(void); gfxcap_request(); fprintf(stderr, "capture requested (overlay)\n"); }


		if (!gpu) { SDL_Delay(1); continue; }
		overlay_pause_follow();   /* (the game's ad hoc group joined or left while the menu is up) */
		if (overlay_game_paused()) { extern void gfx_shader_prep_tick(void); gfx_shader_prep_tick(); }   /* (a paused game doesn't present: the shader warm-up steps on from here, its prep card's too) */
		{	/* minimized, hidden or covered (an alt-tab out of fullscreen): no swapchain acquire, submit or present until the
			 * window shows again; the game plays on, its newest frame taken as shown so its slots keep turning. A report's
			 * session (RTX 4070 Ti, mailbox, 3x, 2026-12-03) ran 29 minutes, then within seconds of its window going away
			 * the window loop's submit took 2 s, the GPU stalled and the driver faulted in the next draw. Logged both ways,
			 * so a crash report shows whether the window was away. RECOMP_PRESENT_HIDDEN=1: present anyway, as before */
			static int away, keep = -1; if (keep < 0) keep = getenv("RECOMP_PRESENT_HIDDEN") && *getenv("RECOMP_PRESENT_HIDDEN") != '0';
			int now_away = !keep && (SDL_GetWindowFlags(win) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0;
			if (now_away != away) { fprintf(stderr, "    window: %s\n", now_away ? "minimized or hidden: not presenting" : "shown again: presenting"); away = now_away; }
			if (away) {
				pthread_mutex_lock(&lock); if (gnew) { gshow = gidx; gnew = 0; } new_frame = 0; pthread_mutex_unlock(&lock);
				/* no present: nothing else makes SDL's Vulkan backend free what the game's frames used (gpulock.c gpu_collect) */
				static int collect = -1; if (collect < 0) { const char *dv = SDL_GetGPUDeviceDriver(gpu); collect = dv && !strcmp(dv, "vulkan"); }
				if (collect) { extern void gfx_lock_enter(void), gfx_lock_leave(void); gfx_lock_enter(); gpu_collect(gpu); gfx_lock_leave(); }
				SDL_Delay(16);
				continue;
			}
		}
		if (self_paced) {   /* no vsync wait paces this loop: a present once the game has a new frame, else a pass once a refresh (the events; menus, the overlay); spinning presented ~1200 times a second and slowed the game */
			const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
			const uint64_t period = (uint64_t)(1e6 / (dm && dm->refresh_rate > 1 ? dm->refresh_rate : 60.0f));
			/* Wake on publication and keep the refresh deadline for the UI
			 * while paused. Recheck after a stale wake or an early timeout. */
			int repeat = 0;
			for (;;) {
				pthread_mutex_lock(&lock);
				int pending = gnew || new_frame;
				pthread_mutex_unlock(&lock);
				uint64_t elapsed = now_us() - last_paced_us;
				if (pending) break;
				if (elapsed >= period) { repeat = 1; break; }
				if (frame_ready) SDL_WaitSemaphoreTimeout(frame_ready, (Sint32)((period - elapsed + 999) / 1000));
				else SDL_DelayPrecise(250000);
			}
			last_paced_us = now_us();
			if (!repeat) last_game_us = last_paced_us;
			/* a refresh with no new game frame shows the last one again only for the window's own pictures: the game paused
			 * (F10, the weapon wheel, Game > Pause) or drawing nothing for GAME_IDLE_US (the boot, a load, a dialog it waits
			 * in). While the game draws, its next frame is the next present. Shown again at every refresh, a 60 fps game
			 * presented 240 times a second on a 240 Hz screen, 3 of 4 of them repeats: frame generation (Lossless Scaling,
			 * NVIDIA Smooth Motion) saw a 240 fps stream with nothing to add, and every repeat ran the post passes and took
			 * the renderer's lock (issue 9, 2026-12-16). The events are still read once a refresh, as before. */
			if (repeat && !overlay_game_paused() && last_paced_us - last_game_us < GAME_IDLE_US) continue;
			limiter_wait();
		}
		uint64_t t_blit0 = now_us();
		SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
		if (!cmd) continue;
		uint64_t t_blit1 = now_us();   /* the swapchain wait below is vsync, not a cost metrics.c should count */
		/* this loop's frame two submits back is finished before SDL's acquire below looks at its own
		 * in-flight fence (SDL allows two frames in flight: that fence is this frame's or an older one):
		 * a locked poll of this loop's own fence for it, then the sweep that retires it from SDL's
		 * submitted list -- in SDL 3.4.16 the acquire reads, waits on and releases that fence unlocked,
		 * racing every other thread's submit, and then blocks for vsync, so it can't run under the
		 * host's lock itself; see gpulock.h. The pacing is what it was: the acquire's wait finds the
		 * fence done and blocks only in nextDrawable, for vsync, as before. */
		static SDL_GPUFence *frame_fence[3]; static int frame_fi;
		{ int k = (frame_fi + 3 - frames_in_flight) % 3;   /* the submit SDL's acquire will look at: frames_in_flight back */
		  if (frame_fence[k]) { SDL_WaitForGPUFences(gpu, true, &frame_fence[k], 1); SDL_ReleaseGPUFence(gpu, frame_fence[k]); frame_fence[k] = 0; } }
		/* this loop's SDL_GPU calls under the renderer's lock (gfx_dispatch.c), with Vulkan: SDL's Vulkan backend (3.4.16) isn't
		 * safe against this thread recording and submitting while the renderer creates, records and submits on others. With
		 * GPU transfers and snapshots on (gfx_gpu.c), which make and copy more each frame, Killzone crashed inside SDL in this
		 * thread's submit, or jumped into garbage, in 3 of 4 windowed runs; under the lock, none in 7+ (2026-10-26). Mailbox
		 * doesn't wait in the acquire, so it goes under the lock too; with vsync the acquire waits a refresh, outside it.
		 * RECOMP_WINDOW_LOCK=0|1 picks */
		extern void gfx_lock_enter(void), gfx_lock_leave(void);
		static int wlock = -1; if (wlock < 0) { const char *e = getenv("RECOMP_WINDOW_LOCK"), *dv = SDL_GetGPUDeviceDriver(gpu); wlock = e && *e ? *e != '0' : dv && !strcmp(dv, "vulkan"); }
		if (wlock) gfx_lock_enter();
		const uint64_t t_held = now_us();
		gpu_sweep(gpu);
		if (wlock && !self_paced) gfx_lock_leave();   /* (vsync: the acquire waits a refresh, outside the lock) */
		SDL_GPUTexture *swap = 0;
		uint32_t ww = 0, wh = 0;
		int got_swap = SDL_WaitAndAcquireGPUSwapchainTexture(cmd, win, &swap, &ww, &wh);
		uint64_t t_blit2 = now_us();
		if (wlock && !self_paced) gfx_lock_enter();
		if (got_swap && ww && wh) { win_pw = ww; win_ph = wh; }
		/* the frame to show, picked after the drawable wait: whatever the game flipped while this loop
		 * waited for vsync goes out now, not a refresh later */
		pthread_mutex_lock(&lock);
		int have_frame = new_frame;
		uint32_t pw = fw, ph = fh;
		SDL_GPUTransferBuffer *up_xfer = 0;
		if (gnew) { gshow = gidx; gnew = 0; }
		SDL_GPUTexture *gsrc = gshow >= 0 ? gtex[gshow] : 0; uint32_t gw = gshow >= 0 ? gtw[gshow] : 0, gh = gshow >= 0 ? gth[gshow] : 0, gl = gshow >= 0 ? gtl[gshow] : 1;
		pic_flat = gsrc ? gflat[gshow] : flat_in;   /* (the frame about to be shown: its shape) */
		if (have_frame && gpu && ensure_src_texture(pw, ph)) {
			void *dst = SDL_MapGPUTransferBuffer(gpu, xfer, true);
			/* the overlay goes on AFTER the game frame, into this upload copy -- never into
			 * `frame` itself (the software path's next guest-memory read overwrites it fresh
			 * anyway) and nowhere near guest memory, so RECOMP_SHOT (read straight from guest
			 * memory, elsewhere) never sees it */
			if (dst) { memcpy(dst, frame, 4 * pw * ph); if (!(overlay_draws_hud() && !osd_cpu())) metrics_osd_composite((uint8_t *)dst, pw, pw, ph); SDL_UnmapGPUTransferBuffer(gpu, xfer); up_xfer = xfer; }   /* (the ImGui HUD draws the overlay below otherwise) */
			new_frame = 0;
		}
		pthread_mutex_unlock(&lock);
		if (up_xfer) {
			SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
			SDL_GPUTextureTransferInfo src = { .transfer_buffer = up_xfer, .pixels_per_row = pw, .rows_per_layer = ph };
			SDL_GPUTextureRegion dst = { .texture = src_tex, .w = pw, .h = ph, .d = 1 };
			SDL_UploadToGPUTexture(cp, &src, &dst, true);
			SDL_EndGPUCopyPass(cp);
		}
		if (got_swap && swap && (gsrc || src_tex)) {
			/* the 960x544-aspect frame inside the (resizable) window, in whichever aspect mode the
			 * overlay's Display page picked (present_rect, above: fit/stretch/fill) */
			uint32_t sw = gsrc ? gw : stw, sh = gsrc ? gh : sth;
			float px, py, pw2, ph2, dx, dy, dw, dh;
			present_rect((float)ww, (float)wh, (float)sw, (float)sh, &px, &py, &pw2, &ph2, &dx, &dy, &dw, &dh);
			/* a frame with mip levels (window_present_gpu): the smallest level still at least the size it is
			 * drawn at, so the last linear step shrinks by under 2x */
			uint32_t lv = 0;
			if (gsrc) while (lv + 1 < gl && ph2 / (float)(2u << lv) >= dh && pw2 / (float)(2u << lv) >= dw) lv++;
			/* FXAA and sharpening (post.c), or else the plain scaled blit */
			extern int post_present(SDL_GPUDevice *, SDL_GPUCommandBuffer *, SDL_GPUTexture *, uint32_t, uint32_t, uint32_t, float, float, float, float, SDL_GPUTexture *, SDL_GPUTextureFormat, float, float, float, float);
			if (!post_present(gpu, cmd, gsrc ? gsrc : src_tex, sw, sh, gsrc ? gl : 1, px, py, pw2, ph2, swap, SDL_GetGPUSwapchainTextureFormat(gpu, win), dx, dy, dw, dh)) {
				SDL_GPUBlitInfo blit = {
					.source = { .texture = gsrc ? gsrc : src_tex, .mip_level = lv, .x = (Uint32)px >> lv, .y = (Uint32)py >> lv, .w = (Uint32)pw2 >> lv, .h = (Uint32)ph2 >> lv },
					.destination = { .texture = swap, .x = (Uint32)dx, .y = (Uint32)dy, .w = (Uint32)dw, .h = (Uint32)dh },
					.load_op = SDL_GPU_LOADOP_CLEAR, .clear_color = { 0, 0, 0, 1 }, .filter = SDL_GPU_FILTER_LINEAR,
				};
				SDL_BlitGPUTexture(cmd, &blit);
			}
			/* the overlay, if open, on top of the frame just blitted -- after it, on the same
			 * swapchain texture, for both the GPU-presented path (gsrc) and the software path
			 * (src_tex): see overlay_frame's own comment on why LOAD, not CLEAR */
			double dt = last_overlay_t ? (double)(t_blit0 - last_overlay_t) / 1e6 : 1.0 / 60.0;
			last_overlay_t = t_blit0;
			/* the free pointer as a touch cursor -- Alt / Option held, or a click under way -- over the picture: the
			 * bumper cursor's ring in its place (the OS arrow hidden, overlay_touch_cursor), blue on the front panel,
			 * orange on the rear (the right button), filled while pressed; over the bars or a menu, the arrow */
			int mt = 0, mtx = 0, mty = 0;
			if (!rel_on && !overlay_is_open() && !overlay_mouse_captured() && ((SDL_GetModState() & SDL_KMOD_ALT) || touch_down || mouse_rear_down)) {
				float px, py; SDL_GetMouseState(&px, &py);
				mt = mouse_to_touch(px, py, 0, &mtx, &mty);
			}
			overlay_touch_cursor(mt);
			overlay_frame(cmd, swap, ww, wh, dt);
			/* the gamepad-touch markers: the bumper cursor, the touchpad's fingers, a right-button rear
			 * touch; the rear panel's rows outlined while rear touch is in play */
			OverlayMark mk[TP_FINGERS + ST_FINGERS + 6]; int nm = 0; float rear[4] = {0, 0, 0, 0};
			if (flick_down) { touch_to_point(flick_x, flick_y, &mk[nm].x, &mk[nm].y); mk[nm].rear = 0; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			if (twist_down) for (int i = 0; i < 2; i++) { touch_to_point(twist_x[i], twist_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = 0; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			if (cur_mode) { touch_to_point(cur_x[cur_mode - 1], cur_y[cur_mode - 1], &mk[nm].x, &mk[nm].y); mk[nm].rear = cur_mode == 2; mk[nm].pressed = cur_down; mk[nm].cursor = 1; nm++; }
			if (cur_mode && cur2_on) { touch_to_point(cur2_x[cur_mode - 1], cur2_y[cur_mode - 1], &mk[nm].x, &mk[nm].y); mk[nm].rear = cur_mode == 2; mk[nm].pressed = cur_down; mk[nm].cursor = 1; nm++; }
			for (int i = 0; i < TP_FINGERS; i++) if (tp_down[i]) { touch_to_point(tp_x[i], tp_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = tp_port[i]; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			for (int i = 0; i < ST_FINGERS; i++) if (st_down[i] && st_port[i]) { touch_to_point(st_x[i], st_y[i], &mk[nm].x, &mk[nm].y); mk[nm].rear = 1; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }   /* (a rear touch from the screen: the finger isn't where it lands) */
			if (mt) { touch_to_point(mtx, mouse_rear_down ? clampi(mty, REAR_Y0, REAR_Y1) : mty, &mk[nm].x, &mk[nm].y); mk[nm].rear = mouse_rear_down; mk[nm].pressed = touch_down || mouse_rear_down; mk[nm].cursor = 1; nm++; }
			else if (mouse_rear_down) { touch_to_point(mouse_rear_x, mouse_rear_y, &mk[nm].x, &mk[nm].y); mk[nm].rear = 1; mk[nm].pressed = 1; mk[nm].cursor = 0; nm++; }
			int rear_in_play = cur_mode == 2 || rb_held || mouse_rear_down;
			for (int i = 0; i < TP_FINGERS; i++) rear_in_play |= tp_down[i] && tp_port[i];
			for (int i = 0; i < ST_FINGERS; i++) rear_in_play |= st_down[i] && st_port[i];
			if (rear_in_play) { float x0, y0, x1, y1; touch_to_point(0, REAR_Y0, &x0, &y0); touch_to_point(1920, REAR_Y1 + 1, &x1, &y1); rear[0] = x0; rear[1] = y0; rear[2] = x1 - x0; rear[3] = y1 - y0; }
			overlay_marks(cmd, swap, ww, wh, dt, mk, nm, rear);
		}
		const uint64_t t_submit = now_us();
		frame_fence[frame_fi] = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); frame_fi = (frame_fi + 1) % 3;   /* vsync via the swapchain paces this loop; the fence is for the poll above, frames_in_flight on */
		if (wlock) gfx_lock_leave();
		uint64_t t_blit3 = now_us();
		if (got_swap && swap) mode_trial_present(ww, wh);
		if (self_paced) limiter_note(t_submit, (t_blit2 - t_held) + (t_blit3 - t_submit), t_blit3);
		{	/* each newly shown GPU frame: the flip -> submit time, plus the compositor and scan-out estimate,
			 * into the automatic A/V sync's picture term (av_video_ms); RECOMP_LATENCY_LOG=1 prints the
			 * terms once a second */
			static int on = -1; if (on < 0) on = getenv("RECOMP_LATENCY_LOG") != 0;
			static int last_shown = -1; static uint64_t sum, n, mx, t_rep; static float refresh_ms = 16.7f; static uint64_t t_mode;
			if (t_blit3 - t_mode > 2000000) {   /* the display's refresh, re-read now and then (the window may move) */
				const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
				if (dm && dm->refresh_rate > 1) refresh_ms = 1000.0f / dm->refresh_rate;
				t_mode = t_blit3;
			}
			if (gsrc && gshow >= 0 && gshow != last_shown && gready_us[gshow]) {
				uint64_t d = t_blit3 - gready_us[gshow];
				if (d < 200000) av_video_ms += ((float)d / 1e3f + 1.5f * refresh_ms - av_video_ms) * 0.05f;
				sum += d; n++; if (d > mx) mx = d;
				if (on && t_blit3 - t_rep > 1000000) {
					extern float display_frame_period_ms(void);
					fprintf(stderr, "    latency: flip -> submit avg %.1f ms max %.1f ms over %llu frames (frames in flight %d); A/V: flip interval %.1f + after flip %.1f (refresh %.1f) - audio %.1f/%.1f -> delay %d/%d ms\n",
					        sum / 1e3 / (double)n, mx / 1e3, (unsigned long long)n, frames_in_flight, display_frame_period_ms(), av_video_ms, refresh_ms, av_audio_ms[0], av_audio_ms[1], av_applied[0], av_applied[1]);
					sum = n = mx = 0; t_rep = t_blit3;
				}
			}
			last_shown = gshow;
		}
		metrics_window_frame((t_blit1 - t_blit0) + (t_blit3 - t_blit2));   /* upload + blit/submit; (t_blit2 - t_blit1) is the vsync wait, excluded */

		char title[160];
		if (metrics_title(title, sizeof title)) SDL_SetWindowTitle(win, title);
	}
}
