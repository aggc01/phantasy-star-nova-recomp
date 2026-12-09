/* Graphics presets: presets.h has the why. The table was measured on an RTX 5060 Ti in Phantasy Star Nova's base and field
 * routes at 60 fps (GPU busy ms a frame, field: Low 2.2, Medium 2.7, High 5.4, Very high 10.5): render scale is nearly all
 * of the cost, the other settings together about 1 ms at 6x. */
#include "presets.h"
#include "settings.h"
#include <math.h>

int gfx_gpu_render_scale_max(void);
int gfx_gpu_render_scale_wanted(void);
void gfx_gpu_render_scale_request(int n);
int gfx_gpu_ssao_supported(void);
int gfx_gpu_target_scale_supported(void);

typedef struct { const char *name, *note, *key; int scale, aa; double sharpen; int aniso, shadow, ssao, full_res; } Preset;
static const Preset P[GFX_PRESET_N] = {
	{"Low", "PS Vita, 960 \xc3\x97 544", "low", 1, 0, 0.0, 1, 0, 0, 0},
	{"Medium", "2\xc3\x97, laptops", "medium", 2, 1, 0.35, 4, 1, 0, 1},
	{"High", "4\xc3\x97, most PCs", "high", 4, 1, 0.5, 16, 1, 1, 1},
	{"Very high", "6\xc3\x97, fast GPUs", "veryhigh", 6, 1, 0.5, 16, 2, 1, 1},
};
/* the consumers' own defaults (post.c, gfx_gpu.c, ssao.c), for a key not in either settings file */
#define DEF_AA 1
#define DEF_SHARPEN 0.35
#define DEF_ANISO 16
#define DEF_SHADOW 1
#define DEF_SSAO 1
#define DEF_FULL_RES 1

int gfx_preset_scale(int p) {
	if (p < 0 || p >= GFX_PRESET_N) return 1;
	int mx = gfx_gpu_render_scale_max();
	return P[p].scale < mx ? P[p].scale : mx;
}
int gfx_preset_current(void) {
	const int rs = gfx_gpu_render_scale_wanted(), aa = settings_int("post_aa", DEF_AA) != 0, an = settings_int("anisotropy", DEF_ANISO),
		sf = settings_int("shadow_filter", DEF_SHADOW), ao = settings_int("ssao", DEF_SSAO) != 0, fr = settings_int("full_res_world", DEF_FULL_RES) != 0;
	const double sh = settings_float("sharpen", DEF_SHARPEN);
	for (int p = 0; p < GFX_PRESET_N; p++) {
		const Preset *q = &P[p];
		if (rs != gfx_preset_scale(p) || aa != q->aa || an != q->aniso || sf != q->shadow || fabs(sh - q->sharpen) > 0.01) continue;
		if (gfx_gpu_ssao_supported() && ao != q->ssao) continue;
		if (gfx_gpu_target_scale_supported() && fr != q->full_res) continue;
		return p;
	}
	return GFX_PRESET_CUSTOM;
}
void gfx_preset_apply(int p) {
	if (p < 0 || p >= GFX_PRESET_N) return;
	const Preset *q = &P[p];
	settings_set_int("post_aa", q->aa);
	settings_set_float("sharpen", q->sharpen);
	settings_set_int("anisotropy", q->aniso);
	settings_set_int("shadow_filter", q->shadow);
	if (gfx_gpu_ssao_supported()) settings_set_int("ssao", q->ssao);
	if (gfx_gpu_target_scale_supported()) settings_set_int("full_res_world", q->full_res);
	settings_set_str("graphics_preset", q->key);
	settings_save();
	gfx_gpu_render_scale_request(gfx_preset_scale(p));   /* (gfx_gpu.c writes render_scale when the next scene takes it) */
}
const char *gfx_preset_name(int p) { return p >= 0 && p < GFX_PRESET_N ? P[p].name : "Custom"; }
const char *gfx_preset_note(int p) { return p >= 0 && p < GFX_PRESET_N ? P[p].note : "your own mix"; }
