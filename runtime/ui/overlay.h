/*
 * The in-game overlay menu: a C API in front of host/overlay.cpp, the one C++ file in this project
 * (Dear ImGui, third_party/imgui/). Everything else in host/ stays plain C and reaches
 * the overlay only through these calls, the same way it reaches window.c's other state.
 *
 * Ownership split with window.c (which actually owns the SDL window, the gamepad and the swapchain
 * present loop -- see its own header comment): window.c decides WHEN the overlay opens/closes (F10,
 * Escape, a gamepad combo, window_present/window_present_gpu's one-shot RECOMP_OVERLAY_DUMP path)
 * and WHERE it draws (the swapchain texture, after the frame blit); overlay.cpp owns everything
 * about WHAT it draws and reads/writes settings.c directly for persistence.
 */
#ifndef RECOMP_OVERLAY_H
#define RECOMP_OVERLAY_H
#include <stdint.h>
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

/* the messages over the game, from any thread. "[F10]" in a text draws as the key (a controller's buttons while you play with
 * one), "\n" breaks the line.
 * overlay_toast: a line at the left edge for `seconds`, one at a time, the newest in the last one's place. Settings "messages":
 * 0 as asked, 1 three times as long, 2 none. Short: 4 seconds, 7 with a key to read; only what you'd want to know
 * overlay_toast_titled: the same with "title: " before it
 * overlay_busy: a line for as long as something goes on, NULL when it is over; behind any other line
 * overlay_band: a band across the middle, whatever the setting, for what you must know: `seconds`, or 0 until a press, which
 * only closes it (window.c asks overlay_band_up, once it has been up long enough to read) */
void overlay_toast(const char *msg, double seconds);
void overlay_toast_titled(const char *title, const char *body, double seconds);
void overlay_busy(const char *msg);
void overlay_band(const char *msg, double seconds);
int overlay_band_up(void);
void overlay_band_close(void);
/* Save and name-entry prompts own input while the guest polls.
 * The window forwards events to the overlay, releases mouse capture and neutralizes gameplay input. */
int overlay_dialog_active(void);

/* once, after the SDL_GPUDevice (and, in windowed mode, the SDL_Window) exist. `window` is the real
 * window in interactive mode, or NULL for a headless one-shot render (RECOMP_OVERLAY_DUMP below) --
 * ImGui's SDL3 platform backend (mouse/keyboard/IME/clipboard) only attaches when there is a window
 * to attach it to; the SDLGPU3 renderer backend (the only one that actually draws) always does.
 * `color_fmt` is the texture format the overlay will be drawn into: the swapchain's in windowed
 * mode, or the dump path's own offscreen texture headless. Returns 1 on success, 0 if ImGui or its
 * SDLGPU3 backend failed to initialise (no device, out of memory): every other call below is then a
 * safe no-op, so a failure here never takes the game down with it. */
int overlay_init(SDL_GPUDevice *device, SDL_Window *window, SDL_GPUTextureFormat color_fmt);
void overlay_shutdown(void);

/* open/close state of the FULL menu. While open, window.c must: route keyboard/mouse/gamepad to
 * overlay_process_event instead of the game, keep the game paused (display.c's vblank wait checks
 * overlay_game_paused -- see its own comment), and keep audio silent (window.c's audio_output checks
 * the same). */
int overlay_is_open(void);
/* the layout card (display.c, the game's thread, as Killzone 1.12 asks whether it's a PS TV, with a controller connected):
 * the game's PS TV layout offered, its touch controls the default (Escape, no window), the game waiting behind it. 2 the
 * PS TV layout, 1 touch. "Remember my choice" stores it as controller_layout. */
int overlay_layout_ask(void);
void overlay_open(void);
void overlay_close(void);
void overlay_toggle(void);
/* Game > Pause in the menu bar: the game held without the menu (a band says so). overlay_game_paused
 * is the one flag display.c and window.c's audio poll: the full menu open OR this pause. Closing the
 * full menu (Resume, Escape, F10) clears this pause too.
 * Never while you play together (this copy is in its game's ad hoc group, or the game says it is in a party): a copy that
 * stops answering is dropped by the others within seconds, and the host's own room closes. The menu is then drawn over the
 * running game, which gets no input. overlay_pause_follow, once a loop on the window's thread: that changed meanwhile. */
void overlay_pause_follow(void);
void overlay_set_paused(int on);
int overlay_game_paused(void);
/* the menu has the keyboard, the mouse and the pad, or the game is held: what a pack's own mouse and key adapters ask before they
 * act for you (the game runs on behind the menu while you play together) */
int overlay_has_input(void);

/* the menu bar (overlay.cpp's own header comment): drawn by overlay_marks while the full menu is closed,
 * from the mouse events window.c forwards to overlay_process_event at all times. overlay_mouse_captured:
 * ImGui wants the pointer (over the bar, one of its menus, or the pull tab) as of the last frame drawn --
 * window.c checks it before a mouse button or motion becomes a touch, so clicks and drags on the bar
 * never reach the game. overlay_bar_dismiss (Escape while the full menu is closed): closes any open bar
 * menu and hides the bar; with neither there, ends the bar's own Game > Pause (1: that is all the key did). */
int overlay_mouse_captured(void);
int overlay_bar_dismiss(void);

/* one-shot flags the Quit and Capture frame buttons set; window.c polls and clears them once a loop
 * iteration, the same way it reacts to SDL_EVENT_QUIT and F12 */
int overlay_wants_quit(void);
int overlay_quit_confirm(void);   /* a request to close the window: 1 when the quit card is now up (stay), 0 to quit (it was up, or headless) */
/* the same card for a game's own way out: QUIT_END also offers the title screen (the game's End Game; its hooks go there).
 * overlay_quit_answer, once: 0 nothing yet (or read already), QUIT_STAY, QUIT_TITLE. On the window's thread (window_quit_ask) */
enum { QUIT_GAME, QUIT_END };
enum { QUIT_STAY = 1, QUIT_TITLE };
int overlay_quit_card(int kind);
int overlay_quit_answer(void);
/* the controller in use was unplugged: the game is held under a band that says so (1), until window.c lets it go on (0) */
void overlay_pad_lost(int on);
int overlay_pad_is_lost(void);
int overlay_wants_capture(void);

/* interactive mode only (window != NULL at overlay_init): forwards one SDL event to ImGui. A no-op,
 * cheaply, when the overlay wasn't initialised with a window (headless) or ImGui isn't capturing.
 * The window sends dialog events too, and owns the controller shared with ImGui. */
void overlay_process_event(const SDL_Event *event);
void overlay_set_gamepad(SDL_Gamepad *pad);

/* builds one ImGui frame (the pages below) and renders it into `target`, sized w x h pixels, with
 * SDL_GPU_LOADOP_LOAD -- drawn over whatever is already there, never clearing it. `dt_s`: seconds
 * since the overlay last built a frame (0 is fine for the one-shot headless dump). Call only while
 * overlay_is_open(); a no-op otherwise. Must be called with `cmd` mid-recording (after the frame's
 * own blit, before SDL_SubmitGPUCommandBuffer) -- see window.c's present loop and its own comment on
 * why both the GPU-presented and the software path's blit land in the same swapchain texture first. */
void overlay_frame(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s);

/* the gamepad-touch markers (window.c): where the bumper cursor and the touchpad's fingers touch, on
 * the picture, while the menu is closed -- x, y in window points; rear (orange) or front (blue);
 * pressed fills it; cursor adds a crosshair. rear_rect (x, y, w, h in window points, or w 0) outlines
 * the rear panel's rows while rear touch is in play. Drawn like overlay_frame (LOAD, after the blit);
 * a no-op with nothing to show or the menu open. */
typedef struct { float x, y; int rear, pressed, cursor; } OverlayMark;
/* window.c: the free pointer is a touch cursor this frame (drawn as a mark): the OS arrow is hidden over the picture */
void overlay_touch_cursor(int on);
void overlay_marks(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s, const OverlayMark *marks, int n, const float rear_rect[4]);
/* overlay_marks also draws the performance overlay (F1: metrics.c's numbers as a panel, metrics_panel) when its level is
 * on: the HUD. overlay_draws_hud says whether it will (ImGui up, with a window), so window.c can skip the
 * CPU composite of the same numbers as text into the frame -- on the GPU path a fence wait + download + re-upload
 * of every frame (window_present_gpu's own comment). RECOMP_OSD_CPU=1 (window.c) keeps that composite.
 * Windowed, overlay_marks builds a frame every present whether or not anything shows: the menu bar's
 * hover and timers, the idle cursor and overlay_mouse_captured live in it (a frame that draws nothing
 * costs no render pass). */
int overlay_draws_hud(void);

/* RECOMP_OVERLAY_DUMP's own entry (window.c): renders one frame into `target` (LOAD, as above) with
 * no platform backend and no regard for overlay_is_open() -- see this call's own comment in
 * overlay.cpp for why it must never touch open/close state. Acquires and submits its own command
 * buffer(s) on `device` (one per drawn frame: the backend's buffers are per frame), so the caller
 * submits whatever wrote `target` before this and records anything that reads it after. `ui` is one
 * entry of RECOMP_OVERLAY_DUMP_UI (window.c): NULL or "menu" the full menu (the default), "menu:<tab>"
 * the full menu on that page (Display, Performance, Game, Controls, Help); "bar" the menu bar slid
 * down; "Game", "View", "Controls" or "Help" the bar with that menu open; "toast" the first-launch
 * hint with the pull tab; "line", "band", "paused" and "unplugged" the messages over the game; "hud" only what is up during play (the F1 panel: RECOMP_OSD); "intro", "intro:pad" or "intro:touch" the touch card with that device
 * highlighted, and after it "@<seconds>" that moment of its demonstration's loop; "quit" the quit card; "layout" the layout card. */
void overlay_render_forced(SDL_GPUDevice *device, SDL_GPUTexture *target, uint32_t w, uint32_t h, const char *ui);

#ifdef __cplusplus
}
#endif
#endif
