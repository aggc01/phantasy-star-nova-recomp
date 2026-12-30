/* metrics.c's public edge: who feeds it data and who reads it back. See metrics.c's own header
 * comment for the design (what each stat means, why it's computed where it is, the overlay font). */
#ifndef RECOMP_METRICS_H
#define RECOMP_METRICS_H
#include <stdint.h>
#include "platform.h"   /* PlatLoad */

/* gfx_dispatch.c: each gfx_begin_scene/draw/end_scene/present call's own wall-clock cost (its
 * LOCKED section) -- folded into the render-time total metrics_game_frame() harvests at the next
 * presented frame. metrics_add_scene/draw also count that call. metrics_set_backend records which
 * backend gfx_dispatch.c picked (0 soft, 1 gpu) -- fixed for the run, set once, read every tick. */
int metrics_on(void);   /* anything reading the numbers (a window, RECOMP_METRICS, RECOMP_OSD): the hooks' own gate */
void metrics_add_render(uint64_t us);
void metrics_add_scene(void);
void metrics_add_draw(void);
void metrics_set_backend(int gpu);
void metrics_set_render_scale(int n);   /* the GPU backend's internal resolution multiplier (gfx_gpu.c RECOMP_RENDER_SCALE / F2), shown with the backend */

/* display.c: once per sceDisplaySetFrameBuf, i.e. once per real game frame -- rolls the renderer
 * accumulators above plus gfx_gpu.c's own GPU/software-fallback draw counts into "last frame"
 * stats, pushes a frame-time sample, and (so RECOMP_METRICS works with no window at all) may print
 * the stderr line. */
void metrics_game_frame(void);
void metrics_frame_gap(void);   /* display.c: the game was held (the menu, a pause) and goes on now. That time is no frame's */

/* window.c: once per window-loop iteration that reached the swapchain -- window/present fps and
 * how long that iteration's own upload+blit took (excluding the vsync wait inside
 * SDL_WaitAndAcquireGPUSwapchainTexture, which isn't a cost); also pokes the same stderr gate as
 * metrics_game_frame, so a hung game thread still reports 0 fps instead of going silent. */
void metrics_window_frame(uint64_t blit_us);
/* fills buf (>=128 bytes recommended) with the title-bar line when it's next due (~2 Hz); returns
 * 0 (buf untouched) otherwise, so window.c only calls SDL_SetWindowTitle when there's something new */
int metrics_title(char *buf, int bufsz);

/* window.c's audio path: queued milliseconds summed over open ports, how many ports are open, and
 * a best-effort cumulative underrun count (a port whose stream already held less than one
 * buffer's worth when the next buffer arrived) */
void metrics_set_audio(uint32_t queued_ms, uint32_t ports, uint32_t underruns);

/* the F1 overlay's level: 0 off, 1 the frame rate, 2 with the PC's load (both drawn by overlay.cpp as a panel, metrics_panel
 * below), 3 the technical numbers as text (RECOMP_OSD=3 only; F1 leaves it). RECOMP_OSD sets the start-up value.
 * metrics_osd_composite is the text drawn without ImGui: it alpha-blends the lines onto `rgba` (tightly packed RGBA8, `stride_px`
 * pixels per row, visible area w x h) at a fixed corner margin, with this module's own hand-authored bitmap font. Call it
 * on a CPU buffer about to be uploaded to the swapchain, for both present paths, AFTER the game frame is in it; never on guest
 * memory. A cheap no-op while the level is 0. */
int metrics_osd_level(void);
void metrics_osd_cycle(void);
void metrics_osd_set(int level);   /* the overlay menu's Performance page: a direct pick (0/1/2), same effect as cycling to it */
void metrics_osd_composite(uint8_t *rgba, uint32_t stride_px, uint32_t w, uint32_t h);
int metrics_osd_lines(char (*out)[40], int max);   /* the text level's lines (none at the others), for overlay.cpp to draw */

/* the F1 panel's numbers (overlay.cpp draws them): returns the panel's level, 1 the frame rate, 2 with the PC's load, or 0 with
 * nothing filled in when the panel is off. The frame numbers change twice a second, the PC's once. */
typedef struct {
	double fps, frame_ms;      /* over the last 1.5 s; 0 while no frame came */
	double low_fps;            /* the 1% low: 99 of 100 frames of the last 10 s were at least this fast; -1 under 100 frames */
	double gpu_ms;             /* the GPU's time per frame; -1 not known (yet) */
	int pc_known; PlatLoad pc; /* the whole PC (platform.h); pc_known 0: not read yet */
	int render_scale, picture_w, picture_h;
} MetricsPanel;
int metrics_panel(MetricsPanel *out);
void metrics_set_picture(uint32_t w, uint32_t h, int scaled);   /* window.c: the size of the picture the game hands to the window; scaled: it was drawn at the render scale (not a movie, or another frame from the game's own memory) */

/* the last ~1.5s of game frames' fps (game_frame_stats' own number): for the overlay menu's
 * Performance page ("show fps"), which wants the figure as a plain double, not drawn into a bitmap */
double metrics_fps(void);
int metrics_frame_times(float *ms, int max);   /* the newest game frame times in ms, oldest first (at most 512): the menu's frame time graph */
unsigned metrics_frame_draws(void);   /* the last finished game frame's draws (0 with metrics off): the graphics auto-pick's 3D test (presets.c) */

#endif
