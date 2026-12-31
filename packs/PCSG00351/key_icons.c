/*
 * Key pictures in Phantasy Star Nova's own button pictures (controls phase 6, 2026-12-13; notes/controls-upgrade.md).
 * buttons.c rewrites the PlayStation pictures in the menus' atlas (tex_nova_ui_common) for an Xbox controller; with the
 * PC keyboard layout (window.c pc_down) and the keyboard and mouse in use it asks this file for a third set: each
 * picture becomes a keycap with the key that presses that button. In the menus: Enter confirms and Esc goes back (Circle
 * and Cross, by confirm_button), F Square, R Triangle, Q / E L and R, Tab Select. In the battle HUD (ui_field): F talk
 * (Circle), Space jump (Cross, drawn as its bar), the mouse's left / right button the weapon actions (Square / Triangle),
 * its middle button lock-on (L). Pictures with no key keep the game's own.
 *
 * From PSNova PC Overhaul by caesarnothere (GPL-2.0; its src/PCSG00351/nova_key_icons.c), with this layout's keys in
 * place of its rebindable ones; the drawing is the mod's.
 */
#include "settings.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "third_party/imgui/imstb_truetype.h"

// buttons.c's picture kinds, in its order.
// SELECT_PILL: the SELECT picture build.py adds to the menus' atlas (KIND_N there).
// SMALL_*: the menus' small L/R tabs build.py adds (KIND_N + 1..4 there), _LIT the cyan ones.
enum { CIRCLE, CROSS, SQUARE, TRIANGLE, PILL_L, PILL_R, PILL_L1, PILL_R1, PILL_L2, PILL_R2, STICK_L3, STICK_R3, SELECT_PILL,
       SMALL_L, SMALL_R, SMALL_L_LIT, SMALL_R_LIT, KIND_LAST = SMALL_R_LIT };
enum { PAD_SELECT = 0x0001, PAD_L = 0x0100, PAD_R = 0x0200, PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000,
       PAD_SQUARE = 0x8000, ICON_LIMIT = 64 };

static struct {
    int tried, ready;
    unsigned char *data;
    stbtt_fontinfo font;
} face;

// The system's bold UI face (the PC HUD's key names use the system face); none: the game's pictures stay.
static int load_face(void)
{
    if (face.tried)
        return face.ready;
    face.tried = 1;
    static const char *const paths[] = {
        "C:\\Windows\\Fonts\\segoeuib.ttf", "C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\arialbd.ttf",
        "/System/Library/Fonts/SFNS.ttf", "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "/usr/share/fonts/noto/NotoSans-Bold.ttf", NULL,
    };
    for (int i = 0; paths[i] && !face.ready; ++i) {
        FILE *file = fopen(paths[i], "rb");
        if (!file)
            continue;
        fseek(file, 0, SEEK_END);
        const long size = ftell(file);
        fseek(file, 0, SEEK_SET);
        unsigned char *data = size > 0 && size < (64l << 20) ? malloc((size_t)size) : NULL;
        if (data && fread(data, 1, (size_t)size, file) == (size_t)size &&
            stbtt_InitFont(&face.font, data, stbtt_GetFontOffsetForIndex(data, 0))) {
            face.data = data;
            face.ready = 1;
        } else {
            free(data);
        }
        fclose(file);
    }
    return face.ready;
}

static const char *label_for(int kind, int menu);
int nova_menu_root_open(void);   /* nova_menu.c: the main menu is up (no HUD then) */
int window_pc_layout(void); int window_kbm_active(void); const char *window_pc_key_label(int action);   /* window.c: the PC keys, as rebound */

// 0: the game's pictures; else 1 + a digest of the labels (the confirm setting moves Enter and Esc).
int psn_key_icons_wanted(void)
{
    if (!window_pc_layout() || !window_kbm_active() || !load_face())
        return 0;
    uint32_t digest = 2166136261u;
    for (int menu = 0; menu < 2; ++menu)
        for (int kind = CIRCLE; kind <= KIND_LAST; ++kind) {
            const char *label = label_for(kind, menu);
            for (const char *p = label ? label : ""; *p; ++p)
                digest = (digest ^ (unsigned char)*p) * 16777619u;
            digest = (digest ^ 0xffu) * 16777619u;
        }
    return 1 + (int)(digest & 0x3fffu);
}

static int confirm_is_cross(void)
{
    char cb[16];
    return !strcmp(settings_str("confirm_button", "circle", cb, sizeof cb), "cross");
}

// The key that presses this picture's pad button with the PC keyboard layout (window.c pc_down; menu: in the menus,
// else in the field). "LMB"/"RMB"/"MMB" draw a mouse. NULL keeps the game's picture.
static const char *label_for(int kind, int menu)
{
    if (!menu) {
        switch (kind) {
        case CIRCLE: return *window_pc_key_label(5) ? window_pc_key_label(5) : NULL;     /* talk */
        case CROSS: return "Space";
        case SQUARE: return *window_pc_key_label(0) ? window_pc_key_label(0) : NULL;     /* weapon action 1 */
        case TRIANGLE:
            if (nova_menu_root_open())
                return "R";   /* the main menu's own mark for its second page, from the field's pictures: Triangle there */
            return *window_pc_key_label(1) ? window_pc_key_label(1) : NULL;   /* weapon action 2 */
        case PILL_L: return *window_pc_key_label(6) ? window_pc_key_label(6) : NULL;     /* lock on */
        default: return NULL;
        }
    }
    switch (kind) {
    case CIRCLE: return confirm_is_cross() ? "Esc" : "Enter";
    case CROSS: return confirm_is_cross() ? "Enter" : "Esc";
    case SQUARE: return "F";
    case TRIANGLE: return "R";
    case PILL_L: case PILL_L1: case SMALL_L: case SMALL_L_LIT: return "Q";
    case PILL_R: case PILL_R1: case SMALL_R: case SMALL_R_LIT: return "E";
    case SELECT_PILL: return "Tab";
    default: return NULL;
    }
}

// UTF-8 to code points (the labels are Latin; the Enter arrow is U+21B5).
static int code_points(const char *text, int *out, int limit)
{
    int count = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p && count < limit) {
        int cp = *p++;
        if (cp >= 0xe0 && p[0] && p[1]) {
            cp = (cp & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63);
            p += 2;
        } else if (cp >= 0xc0 && p[0]) {
            cp = (cp & 31) << 6 | (p[0] & 63);
            p += 1;
        }
        out[count++] = cp;
    }
    return count;
}

static float text_width(const int *cps, int count, float scale)
{
    float width = 0.0f;
    for (int i = 0; i < count; ++i) {
        int advance, bearing;
        stbtt_GetCodepointHMetrics(&face.font, cps[i], &advance, &bearing);
        width += advance * scale;
        if (i + 1 < count)
            width += stbtt_GetCodepointKernAdvance(&face.font, cps[i], cps[i + 1]) * scale;
    }
    return width;
}

static void over(float dst[4], const float c[3], float a)
{
    if (a <= 0.0f)
        return;
    if (a > 1.0f)
        a = 1.0f;
    const float oa = a + dst[3] * (1.0f - a);
    for (int k = 0; k < 3; ++k)
        dst[k] = oa > 0.0f ? (c[k] * a + dst[k] * dst[3] * (1.0f - a)) / oa : 0.0f;
    dst[3] = oa;
}

static float coverage(float d)
{
    return d < -0.5f ? 1.0f : d > 0.5f ? 0.0f : 0.5f - d;
}

// Line strokes in units of the picture's smaller inner side, centred: anti-aliased, half width `half`.
static void draw_strokes(float (*px)[4], int w, int h, const float (*strokes)[4], int count, float size, float half,
                         const float ink[3])
{
    const float cx = w * 0.5f, cy = h * 0.5f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float qx = x + 0.5f - cx, qy = y + 0.5f - cy;
            float d = 1e9f;
            for (int s = 0; s < count; ++s) {
                const float ax = strokes[s][0] * size, ay = strokes[s][1] * size;
                const float bx = strokes[s][2] * size - ax, by = strokes[s][3] * size - ay;
                float t = ((qx - ax) * bx + (qy - ay) * by) / (bx * bx + by * by);
                t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
                d = fminf(d, hypotf(qx - ax - bx * t, qy - ay - by * t));
            }
            over(px[y * w + x], ink, coverage(d - half));
        }
}

// A mouse: a dark rounded body with a light rim, the two buttons split above its middle, the pressed one lit.
static void draw_mouse(float (*px)[4], int w, int h, int button)
{
    static const float fill[3] = {38, 38, 40}, rim[3] = {235, 235, 238}, lit[3] = {120, 220, 255};
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float hh = h * 0.5f - 0.7f, hw = fminf(w * 0.5f - 0.7f, hh * 0.72f), radius = hw * 0.95f;
    const float split = cy - hh * 0.12f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float *o = px[y * w + x];
            o[0] = o[1] = o[2] = o[3] = 0.0f;
            const float sx = x + 0.5f - cx, sy = y + 0.5f;
            const float qx = fabsf(sx) - (hw - radius), qy = fabsf(sy - cy) - (hh - radius);
            const float d = (qx > 0 && qy > 0 ? hypotf(qx, qy) : fmaxf(qx, qy)) - radius;
            over(o, fill, coverage(d));
            if (sy < split && (button == 2 ? fabsf(sx) < hw * 0.24f && sy > cy - hh * 0.8f : button ? sx > 0.0f : sx < 0.0f))
                over(o, lit, coverage(d + 0.9f));
            if (d < 0.0f) {
                if (sy < split)
                    over(o, rim, coverage(fabsf(sx) - 0.45f));
                over(o, rim, coverage(fabsf(sy - split) - 0.45f) * coverage(d + 0.5f));
            }
            over(o, rim, coverage(fabsf(d + 0.7f) - 0.6f));
        }
}

// One picture (w x h, RGB 0-255 and alpha 0-1, straight) as a keycap: a dark rounded key with a light rim
// and the key's name in white, as large as the cap allows. Returns 0 to keep the game's picture.
int psn_key_icon(float (*px)[4], int w, int h, int kind, int menu)
{
    if (w < 8 || h < 8 || w > ICON_LIMIT || h > ICON_LIMIT || !load_face())
        return 0;
    const char *label = label_for(kind, menu);
    if (!label || !*label)
        return 0;
    if (!strcmp(label, "LMB") || !strcmp(label, "RMB") || !strcmp(label, "MMB")) {
        draw_mouse(px, w, h, label[0] == 'R' ? 1 : label[0] == 'M' ? 2 : 0);
        return 1;
    }
    int cps[16];
    int count = code_points(label, cps, 16);
    // Room for the name: inside the rim, a little air at the sides.
    const float inner_w = w - 4.0f, inner_h = h - 5.0f;
    int x0, y0, x1, y1;
    stbtt_GetCodepointBox(&face.font, 'H', &x0, &y0, &x1, &y1);
    const float cap_units = (float)(y1 - y0 > 0 ? y1 - y0 : 1);
    const float full = inner_h * 0.72f / cap_units;
    float scale = full;
    float width = text_width(cps, count, scale);
    if (width > inner_w)
        scale *= inner_w / width;
    // Squeezed well below the cap's height: Enter becomes its arrow (drawn, the UI faces lack U+21B5).
    const int arrow = scale < full * 0.8f && !strcmp(label, "Enter");
    // Squeezed the same way, Space becomes its bar.
    const int bar = scale < full * 0.8f && !strcmp(label, "Space");
    if (arrow || bar)
        count = 0;
    width = text_width(cps, count, scale);

    static const float dark_fill[3] = {38, 38, 40}, dark_rim[3] = {200, 200, 204}, ink[3] = {245, 245, 245};
    static const float lit_fill[3] = {18, 70, 96}, lit_rim[3] = {120, 220, 255};
    const int lit = kind == SMALL_L_LIT || kind == SMALL_R_LIT;
    const float *key_fill = lit ? lit_fill : dark_fill, *key_rim = lit ? lit_rim : dark_rim;
    const float cx = w * 0.5f, cy = h * 0.5f, radius = fminf(w, h) * 0.24f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float *o = px[y * w + x];
            o[0] = o[1] = o[2] = o[3] = 0.0f;
            const float qx = fabsf(x + 0.5f - cx) - (w * 0.5f - 0.5f - radius);
            const float qy = fabsf(y + 0.5f - cy) - (h * 0.5f - 0.5f - radius);
            const float d = (qx > 0 && qy > 0 ? hypotf(qx, qy) : fmaxf(qx, qy)) - radius;
            over(o, key_fill, coverage(d));
            over(o, key_rim, coverage(fabsf(d + 0.7f) - 0.6f));
        }
    const float size = fminf(inner_w, inner_h), half = fmaxf(0.6f, size * 0.07f);
    if (arrow) {
        // ↵: a stem down the right, a bar to the left, the head at its end.
        static const float strokes[4][4] = {
            {0.32f, -0.34f, 0.32f, 0.12f}, {0.32f, 0.12f, -0.30f, 0.12f},
            {-0.30f, 0.12f, -0.08f, -0.10f}, {-0.30f, 0.12f, -0.08f, 0.34f},
        };
        draw_strokes(px, w, h, strokes, 4, size, half, ink);
    }
    if (bar) {
        // ⎵: a bar along the bottom with its ends turned up.
        static const float strokes[3][4] = {
            {-0.36f, -0.06f, -0.36f, 0.18f}, {-0.36f, 0.18f, 0.36f, 0.18f}, {0.36f, 0.18f, 0.36f, -0.06f},
        };
        draw_strokes(px, w, h, strokes, 3, size, half, ink);
    }

    // The name, centred on the cap height, rasterised glyph by glyph at its sub-pixel place.
    float pen = cx - width * 0.5f;
    const float baseline = cy + scale * cap_units * 0.5f;
    unsigned char glyph[ICON_LIMIT * ICON_LIMIT];
    for (int i = 0; i < count; ++i) {
        int advance, bearing, gx0, gy0, gx1, gy1;
        stbtt_GetCodepointHMetrics(&face.font, cps[i], &advance, &bearing);
        const float base_x = floorf(pen), shift = pen - base_x;
        stbtt_GetCodepointBitmapBoxSubpixel(&face.font, cps[i], scale, scale, shift, 0.0f, &gx0, &gy0, &gx1, &gy1);
        const int gw = gx1 - gx0, gh = gy1 - gy0;
        if (gw > 0 && gh > 0 && gw <= ICON_LIMIT && gh <= ICON_LIMIT) {
            stbtt_MakeCodepointBitmapSubpixel(&face.font, glyph, gw, gh, gw, scale, scale, shift, 0.0f, cps[i]);
            const int left = (int)base_x + gx0, top = (int)floorf(baseline) + gy0;
            for (int y = 0; y < gh; ++y)
                for (int x = 0; x < gw; ++x) {
                    const int tx = left + x, ty = top + y;
                    if (tx >= 0 && ty >= 0 && tx < w && ty < h && glyph[y * gw + x])
                        over(px[ty * w + tx], ink, glyph[y * gw + x] / 255.0f);
                }
        }
        pen += advance * scale;
        if (i + 1 < count)
            pen += stbtt_GetCodepointKernAdvance(&face.font, cps[i], cps[i + 1]) * scale;
    }
    return 1;
}
