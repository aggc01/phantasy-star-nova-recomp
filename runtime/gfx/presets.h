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
 * preset picked: the first-start auto-pick reads its absence).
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

#ifdef __cplusplus
}
#endif
#endif
