/*
 * Graphics presets (presets.c): Low, Medium, High and Very high, each a set of the cost settings in settings.h --
 * render_scale, post_aa, sharpen, anisotropy, shadow_filter, and ssao / full_res_world for a game that has them. Bloom
 * strength and brightness are taste, not cost: no preset touches them. Low is the PS Vita's own picture (960 x 544, no
 * anti-aliasing, sharpening or anisotropic filtering, the game's one-sample shadows).
 *
 * The settings stay the truth: a preset is only a name for one set of them. gfx_preset_current() compares the live
 * values with each preset (render scale capped at the backend's maximum, sharpening within 0.01, a setting the game
 * lacks left out), so a hand change anywhere -- the menu, F2, settings.ini -- shows Custom by itself, and an old
 * settings.ini whose values match a preset shows that preset. gfx_preset_apply also writes graphics_preset (the last
 * preset picked).
 *
 * The first-start auto-pick, for a player with no graphics settings yet (no render_scale, no graphics_preset, no
 * graphics_autopick): at the first present, a guessed preset from the GPU's name (integrated GPUs Medium, the rest High;
 * SDL doesn't hand out the Vulkan device type or memory); then, once a 3D scene has run 5 s (60+ draws a frame), the GPU's
 * busy time a frame over the next 5 s (gfx_gpu.c's fence marks, on only while it measures). Every preset's cost is
 * projected from it with the shape measured on an RTX 5060 Ti (2.0 ms + 0.23 ms x scale², scaled to this GPU), and the
 * highest preset that stays within 60% of the frame (10 ms at 60 fps) is applied, capped at twice the desktop's height
 * (beyond that the extra pixels don't show). A toast says what was picked. graphics_autopick: "pending" from the guess
 * until the pick (a game quit before it measures again next start), then "done"; a preset picked in the menu, or any
 * hand change while it waits, ends it. Off in a headless run, with RECOMP_RENDER_SCALE, or RECOMP_PRESET_AUTO=0 (route.py);
 * RECOMP_PRESET_AUTO=1 runs it whatever the settings say, RECOMP_PRESET_AUTO_SLOW=<factor> multiplies the measured time
 * (to see a slower GPU's pick).
 */
#ifndef PRESETS_H
#define PRESETS_H
#ifdef __cplusplus
extern "C" {
#endif

enum { GFX_PRESET_LOW, GFX_PRESET_MEDIUM, GFX_PRESET_HIGH, GFX_PRESET_VERYHIGH, GFX_PRESET_N, GFX_PRESET_CUSTOM = -1 };

int gfx_preset_current(void);                 /* the preset the live settings match, or GFX_PRESET_CUSTOM */
void gfx_preset_apply(int p);                 /* writes the preset's settings (and graphics_preset), saves; the scale applies at the next scene */
const char *gfx_preset_name(int p);           /* "Low" ... "Very high"; "Custom" for GFX_PRESET_CUSTOM */
const char *gfx_preset_note(int p);           /* one short line: "PS Vita, 960 x 544", ... */
int gfx_preset_scale(int p);                  /* its render scale, capped at the backend's maximum */

void gfx_preset_autopick_start(void);         /* gfx_gpu.c, at the first present: a first start's guess (settings only: the scale is read next) */
void gfx_preset_frame(int draws);             /* gfx_gpu.c, every present: this frame's GPU draws (the auto-pick's clock) */
void gfx_preset_autopick_again(void);         /* the menu's "Test this PC again": measure now and pick, whatever the settings */
int gfx_preset_autopick_busy(void);           /* 1 while it waits for a 3D scene or measures */
int gfx_preset_default(void);                 /* the menu's Restore defaults: the auto-pick's choice for this PC (graphics_autopick_pick), else High */
double gfx_preset_gpu_ms(int scale);          /* this PC's GPU ms a frame at that render scale, projected from its last measurement (graphics_gpu_ms at graphics_gpu_scale); -1: never measured */

#ifdef __cplusplus
}
#endif
#endif
