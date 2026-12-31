/*
 * Phantasy Star Nova's menus with the mouse (controls phase 8, 2026-12-13; notes/controls-upgrade.md): hover moves the
 * focus, a click selects, a right click goes back, the wheel scrolls, in the main menu and its screens, every shop and
 * counter of the base, conversations, prompts and settings, with the PC keyboard layout and the keyboard and mouse in
 * use. The work is PSNova PC Overhaul's menu code by caesarnothere (GPL-2.0; nova_menu.c and nova_layout.c, copied in
 * unchanged but for a credit line): it reads the game's live layout tree for each screen's hit areas, so the mouse lands
 * where the game draws, at any window size and picture mode. This file joins it to the game and the window:
 * - the game: its 21 hook sites are PREHOOKS in pack.toml (before an instruction, as the mod's text patches were; three
 *   of them skip a step of the game: recomp.py --pre-hooks with a jump target);
 * - the window: window.c asks window_game_menu_event first for every key and mouse event, lets the game's touch have only
 *   a click no adapter took (window_game_touch_pass), frees the cursor outside the field (window_game_world_active) and
 *   adds the adapters' button presses to the pad (window_game_pad);
 * - what the mod's code asks of the rest of the mod (nova_actions.h, nova_world.h here): the PC layout leads, the field
 *   takes input (wheel.c's word), the menus' confirm and back buttons, and the PC keys for the menu and its pages
 *   (Esc / I / P / J / K by default; F10 > Controls > PC keys).
 */
#include "hooks.h"
#include "nova_menu.h"
#include "nova_actions.h"
#include "nova_world.h"
#include "title.h"
#include <SDL3/SDL.h>

int window_pc_layout(void); int window_kbm_active(void); int psn_field_active(void); int psn_camera_stick(void);
void window_touch_to_point(int tx, int ty, float *x, float *y);
int window_pc_action_matches(int action, int scancode);   /* window.c: the PC keys (F10 rebinds them) */
enum { PCA_MENU = 11, PCA_ITEMS, PCA_EQUIP, PCA_STORY, PCA_STATUS };   /* (window.c's PCA_* numbers) */
extern int (*window_game_menu_event)(const SDL_Event *e, int x, int y);
extern int (*window_game_touch_pass)(const SDL_Event *e);
extern void (*window_game_pad)(uint32_t *b, uint8_t s[4]);
extern void (*window_game_pad_last)(uint32_t *b, uint8_t s[4]);   /* ... after the PC layout's own presses are in */
extern int (*window_game_world_active)(void);
extern int (*window_game_stick_menu)(void);

int nova_world_enabled(void) { return window_pc_layout() && window_kbm_active(); }
int nova_world_active(void) { return psn_field_active() && !nova_menu_owns_input(); }
int nova_action_matches(int action, int sc) {
	switch (action) {
	case NOVA_MENU: return window_pc_action_matches(PCA_MENU, sc);
	case NOVA_INVENTORY: return window_pc_action_matches(PCA_ITEMS, sc);
	case NOVA_EQUIPMENT: return window_pc_action_matches(PCA_EQUIP, sc);
	case NOVA_JOURNAL: return window_pc_action_matches(PCA_STORY, sc);
	case NOVA_STATUS: return window_pc_action_matches(PCA_STATUS, sc);
	default: return 0;
	}
}
uint32_t nova_menu_confirm_button(void) { char cb[16]; return !strcmp(settings_str("confirm_button", "circle", cb, sizeof cb), "cross") ? 0x4000u : 0x2000u; }
uint32_t nova_menu_back_button(void) { return nova_menu_confirm_button() == 0x2000u ? 0x4000u : 0x2000u; }
void nova_hud_panel_anchor(int tx, int ty, float *x, float *y) { window_touch_to_point(tx, ty, x, y); }

/* the mouse is the game's, not a cursor: you play, or the game lets the stick look around all the same (pcplay.c: sitting on
 * furniture). When you sit down the mouse just stays what it was. After a menu or a loading screen the cursor is there, and it
 * stays for a second and a half first: between two menus of a counter the stick looks around for up to 1.2 seconds, and the
 * cursor would blink. (The window's thread.) */
static int mouse_looks(void) {
	static int looks; static Uint64 since;
	if (nova_menu_owns_input() || psn_field_active() || !psn_camera_stick()) { since = 0; return looks = !nova_menu_owns_input() && psn_field_active(); }
	const Uint64 now = SDL_GetTicks(); if (!since) since = now;
	return looks = looks || now - since >= 1500;
}
static void menu_pad(uint32_t *b, uint8_t s[4]) { nova_menu_pad(b); nova_menu_axes(s); }
static int menu_event(const SDL_Event *e, int x, int y) { return psn_title_event(e) || nova_menu_event(e, x, y); }
static void join(void) {
	window_game_menu_event = menu_event; window_game_touch_pass = nova_menu_touch_pass; window_game_pad_last = psn_title_pad; psn_title_join();
	window_game_pad = menu_pad; window_game_world_active = mouse_looks;
	window_game_stick_menu = nova_menu_stick_picker;   /* (the colour editor: the Move keys are its cursor, issue 21) */
}
/* from the start, not from the first menu: the cursor's rule (the logos and the title held the mouse, issue 32), and what
 * passes the opening movie, which comes before the first hook (title.c) */
static int title_event(const SDL_Event *e, int x, int y) { (void)x; (void)y; return psn_title_event(e); }
__attribute__((constructor)) static void join_early(void) {
	window_game_world_active = mouse_looks; window_game_menu_event = title_event; window_game_pad_last = psn_title_pad; psn_title_join();
}
#define PH(name, call) int recomp_phook_##name(Cpu *c) { join(); call; return 0; }
PH(pc_tutorial_ready, nova_tutorial_ready(c))
PH(pc_tutorial_close, nova_tutorial_action(c, 1u))
PH(pc_tutorial_prev, nova_tutorial_action(c, 2u))
PH(pc_tutorial_next, nova_tutorial_action(c, 3u))
PH(pc_result_advance, nova_result_advance(c))
PH(pc_list_shown, nova_list_shown(c))
PH(pc_list_tick, nova_list_tick(c))
PH(pc_settings_close, nova_menu_settings_close(c))
PH(pc_prompt_created, nova_prompt_created(c->r[4]))
PH(pc_prompt_destroyed, nova_prompt_destroyed(c->r[6]))
PH(pc_event_key, nova_event_key(c))
PH(pc_menu_tick, nova_menu_tick(c))
PH(pc_initial_selection, nova_menu_initial_selection(c))
PH(pc_menu_row, nova_menu_row(c))
PH(pc_menu_confirm, nova_menu_confirm(c))
PH(pc_command_help, nova_command_help(c))
PH(pc_dialogue_tick, nova_dialogue_tick(c))
PH(pc_dialogue_advance, nova_dialogue_advance(c))
PH(pc_title_tick, (psn_title_tick(c), nova_title_tick(c)))
PH(pc_menu_route, nova_menu_route(c))
/* the three that skip a step: a list the mouse has just focused declines the input (on to 0x815e6da6); the menu's row
 * seek (on to 0x81938948) and its tab change (on to 0x81938a90) when the mouse picked the row or tab itself */
int recomp_phook_pc_widget_input(Cpu *c) { join(); return nova_menu_widget_input(c); }
int recomp_phook_pc_seek_row(Cpu *c) { return nova_menu_seek_row(c); }
int recomp_phook_pc_menu_tab(Cpu *c) { return nova_menu_tab(c); }
