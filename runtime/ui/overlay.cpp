/*
 * The in-game overlay: the one C++ translation unit in this project, so Dear ImGui
 * (third_party/imgui/) stays out of every other file. overlay.h is the plain-C contract the rest of
 * the host (window.c, mainly) calls through; this file never reaches back into window.c's own
 * statics -- it calls the small getters/setters window.c, gfx_gpu.c, metrics.c and settings.c each
 * expose for it, declared locally below, the same way every other file in this project declares an
 * `extern` for a function it needs instead of sharing a header (see e.g. window.c's own use of
 * gfx_gpu_render_scale_cycle).
 *
 * Two states, one ImGui frame per present (window.c's present loop calls overlay_frame, then
 * overlay_marks; exactly one of them builds, keyed on overlay_is_open()):
 *   - the full menu (build_ui; F10, Escape, Back+Start or Guide in window.c): a tabbed window with
 *     every setting, the controls reference and the help page. The game is paused while it's up
 *     (display.c), every event is ImGui's (window.c), keyboard and gamepad navigation are on.
 *   - closed (build_closed): the HUD -- the performance overlay (build_panel) and the gamepad-touch
 *     markers -- plus the MENU BAR: a strip that slides down from the window's top edge when the
 *     pointer rests within a few pixels of it (or the pull tab at the top centre is tapped: touch
 *     has no hover), stays while the pointer is over it or one of its menus is open, and slides
 *     away about a second after the pointer leaves. The game keeps running under it; only the full
 *     menu (which the bar's reference pages open) pauses. Its menus edit the same settings the
 *     full menu's pages do, through the same setters, and every item with a hotkey shows it, so
 *     the bar teaches the keys. Pointer-only by design (no keyboard/gamepad navigation while
 *     closed: a game's keys and pad are never ImGui's then); window.c asks overlay_mouse_captured()
 *     before it turns a mouse event into a touch, so a click or drag on the bar never reaches the
 *     game. Also here: the messages over the game (build_line, build_band), Game > Pause without
 *     the menu, and the OS cursor hidden after a few seconds still over the picture.
 *   - the shader prep window (build_prep): a start whose shader warm-up would take more than a few seconds (gfx_gpu.c's
 *     shader prep: a first start, an update's new recipes, a cleared OS cache) pauses the game under it with the
 *     progress and Start now; it closes by itself when the builds are done. Skipped (or closed any way: Escape, F10, the
 *     quit window's Keep playing), the builds go on behind the game with a line at the left edge until they're done.
 *   - the touch card (build_intro): the first game a player starts shows it over the game, paused as Game > Pause
 *     pauses it, so input keeps its in-game path (the hidden, captured mouse, Alt's touch pointer, a bumper's
 *     crosshair, the touchpad's marks): how to touch the Vita's screen with a keyboard and mouse, a controller or a
 *     touch screen, the device in use highlighted; done by a real touch on either panel (window_touch_contacts), or
 *     skipped with Escape or F10. Once per player: shared settings key touch_intro_shown.
 *   - the quit window (build_quit): a request to close the game window (Cmd+W, Cmd+Q, the close button, Alt+F4) opens it
 *     first, the game paused: Keep playing, or Quit to desktop; a second request while it's up quits (window.c).
 *   - headless, one-shot (overlay_render_forced, RECOMP_OVERLAY_DUMP: window.c's own comment) --
 *     never touches overlay_is_open()/open/close, so it can never leave the real pause/input/audio
 *     state the rest of the host keys off that open flag for stuck on. No platform backend (no
 *     window to attach one to): the caller's own w/h stand in for a display size, there is no
 *     pointer, and RECOMP_OVERLAY_DUMP_UI picks what to force on screen (see overlay.h).
 */
#include "imgui.h"
#include "imgui_internal.h"   /* ClosePopupsExceptModals (Escape with a bar menu open: overlay_bar_dismiss below); ImFontAtlasTextureBlockConvert (prompts_load) */
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlgpu3.h"
#include "gpulock.h"   /* the SDL submit below is the locked one, and ImGui's own submits run under the same lock (render_frame): Homebrew SDL 3.4.16's Metal fence race, see that header */
#include "overlay.h"
#include "savedlg.h"
#include "ime.h"
#include "nova_save_display.h"
#include "game_wheel.h"   /* a game's weapon wheel (build_wheel) */
#include "game_title.h"   /* a game's title screen on a PC (build_title) */
#include "save_backups.h"   /* the Saves page's file work (save_backups.c) */
#include "save_import.h"    /* and its Vita save import (save_import.c) */
#include "ui_theme.h"
#include "presets.h"
#include "game_look.h"   /* the F10 menu's own look: the game's frames and colours */
#include "ui_font_ttf.h"   /* the game's UI font as bytes (runtime/build.py; empty: the system's face) */   /* the Display page's Graphics preset row (runtime/gfx/presets.c) */
#define STBI_NO_STDIO
#include "third_party/stb/stb_image.h"   /* (its implementation: runtime/media/jpeg.c) */
#include "prompts_png.h"                 /* third_party/kenney-prompts/prompts.png as bytes (runtime/build.py writes it) */
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <ctype.h>
#include <mutex>

extern "C" {
int gfx_gpu_ui_filter_default_hd(void);
#include "online/m2.h"   /* (online_status: the Game page's Online now) */
int net_adhoc_active(void); int net_adhoc_just_left(void); extern int (*window_game_together)(void); int net_online(void); int net_online_default(void); const char *net_online_needs(void);
/* display.c */
void display_set_paused(int on); int display_frame_rate(void);   /* the frame rate limit in force: 30, 60, ... 1000 for Unlimited */
/* window.c */
int window_get_aspect(void); void window_set_aspect(int mode);
int window_get_fullscreen(void); void window_set_fullscreen(int on);
int window_get_mode(void); int window_fullscreen_plain(void); void window_set_mode(int m);   /* 0 windowed, 1 borderless, 2 exclusive fullscreen */
int window_display_count(void); int window_display_label(int i, char *buf, int n); int window_display_current(void); void window_display_set(int i);
int window_focused(void);
int window_raw_look(void); void window_set_raw_look(int on);
int window_controls_count(void);
int window_gyro_present(void);
int window_gamepad_connected(void);
void motion_recenter(void);
void window_controls_row(int i, const char **action, const char **key, const char **pad);
/* gfx_gpu.c: the GPU backend's internal resolution (1-gfx_gpu_render_scale_max) and F2's own cycle */
int gfx_gpu_render_scale(void); int gfx_gpu_render_scale_wanted(void); void gfx_gpu_render_scale_request(int n); void gfx_gpu_render_scale_cycle(void); int gfx_gpu_render_scale_max(void);
int gfx_gpu_hud_supported(void);   /* the game names its HUD draws (RECOMP_HUD_DRAWS): the HUD row applies */
int gfx_gpu_ssao_supported(void);   /* the game names its main 3D scene (RECOMP_SSAO): the ambient occlusion rows apply */
int gfx_gpu_fsr_supported(void);   /* the game's pack verified FSR 3.1 (RECOMP_FSR_SUPPORTED): the anti-aliasing row offers it */
int gfx_gpu_target_scale_supported(void);   /* the game names buffers it draws below the screen's resolution (RECOMP_TARGET_SCALE) */
int gfx_bloom_supported(void);   /* gfx_dispatch.c: the game names its bloom targets (RECOMP_BLOOM_TARGETS): the Bloom row applies */
int gfx_bloom_composite_supported(void); double gfx_bloom_strength(void); double gfx_brightness(void);   /* gfx_dispatch.c: the game names its composite (RECOMP_BLOOM_COMPOSITE): Bloom is a strength, and Brightness shows */
int gfx_gpu_shader_prep(int *done, int *total, double *eta_s); void gfx_gpu_shader_prep_skip(void);   /* the shader prep card's state (build_prep) */
int display_pstv_looked(void);   /* display.c: the game asked for a PS TV's pad (the controller layout row applies) */
/* window.c: the swapchain's size in pixels (0 x 0 before the first frame); wider aspect support */
void window_pixel_size(uint32_t *w, uint32_t *h);
int window_aspect_supported(void);
const char *window_aspect_default(void);
float window_aspect_widen(void);
float window_aspect_heighten(void); extern int window_aspect_tall;
#include "metrics.h"   /* the F1 overlay: its level, its numbers (build_panel), the live fps and the frame times for the Performance page */
/* settings.c */
int settings_has(const char *key);
int settings_int(const char *key, int def);
double settings_float(const char *key, double def);
void settings_set_int(const char *key, int v);
void settings_set_float(const char *key, double v);
void settings_set_str(const char *key, const char *v);
const char *settings_str(const char *key, const char *def, char *buf, int bufsize);
void settings_save(void);
}

static ImGuiContext *g_ctx;
static bool g_has_window;      /* overlay_init was given a real SDL_Window: the platform backend is live */
static SDL_Window *g_window;   /* (the Saves page's file dialogs open over it) */
static std::atomic<bool> g_ime_available;   /* visible to the guest thread */
extern "C" int overlay_ime_available(void) { return g_ime_available; }
static SDL_GPUDevice *g_save_gpu;
static SDL_GPUTexture *g_save_icon;
static bool nova_title(void) {
	const char *title = std::getenv("RECOMP_TITLE");
	return title && !std::strcmp(title, "PCSG00351");
}

/* The firmware picker receives its own display copy of the slot. */
extern "C" void nova_save_translate_fields(char *subtitle, size_t subtitle_size,
                                           char *detail, size_t detail_size) {
	if (!nova_title() || !nova_save_english()) return;
	if (std::memchr(subtitle, 0, subtitle_size)) {
		const std::string translated = nova_save_subtitle(subtitle, true);
		if (translated.size() < subtitle_size)
			std::memcpy(subtitle, translated.c_str(), translated.size() + 1);
	}
	if (std::memchr(detail, 0, detail_size)) {
		const std::string translated = nova_save_detail(detail, true);
		if (translated.size() < detail_size)
			std::memcpy(detail, translated.c_str(), translated.size() + 1);
	}
}

/* Nova's slot records reference the same app0 save icon. */
static SDL_GPUTexture *load_nova_save_icon(SDL_GPUDevice *device) {
	const char *root = std::getenv("RECOMP_FS");
	const std::string path = std::string(root ? root : "fs") + "/app0/saveicon.png";
	SDL_Surface *image = SDL_LoadPNG(path.c_str());
	if (!image) return nullptr;
	SDL_Surface *rgba = SDL_ConvertSurface(image, SDL_PIXELFORMAT_ABGR8888);
	SDL_DestroySurface(image);
	if (!rgba) return nullptr;
	const Uint32 w = rgba->w, h = rgba->h;
	SDL_GPUTextureCreateInfo ci = {};
	ci.type = SDL_GPU_TEXTURETYPE_2D;
	ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
	ci.width = w; ci.height = h; ci.layer_count_or_depth = ci.num_levels = 1;
	SDL_GPUTexture *icon = SDL_CreateGPUTexture(device, &ci);
	SDL_GPUTransferBufferCreateInfo ti = {};
	ti.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	ti.size = w * h * 4;
	SDL_GPUTransferBuffer *buffer = SDL_CreateGPUTransferBuffer(device, &ti);
	bool uploaded = false;
	if (icon && buffer) {
		if (auto *pixels = static_cast<unsigned char *>(SDL_MapGPUTransferBuffer(device, buffer, false))) {
			for (Uint32 y = 0; y < h; ++y)
				std::memcpy(pixels + y * w * 4, static_cast<unsigned char *>(rgba->pixels) + y * rgba->pitch, w * 4);
			SDL_UnmapGPUTransferBuffer(device, buffer);
			if (SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device)) {
				SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
				SDL_GPUTextureTransferInfo src = {};
				src.transfer_buffer = buffer; src.pixels_per_row = w; src.rows_per_layer = h;
				SDL_GPUTextureRegion dst = {};
				dst.texture = icon; dst.w = w; dst.h = h; dst.d = 1;
				SDL_UploadToGPUTexture(copy, &src, &dst, false);
				SDL_EndGPUCopyPass(copy);
				uploaded = SDL_SubmitGPUCommandBuffer(cmd);
			}
		}
	}
	if (buffer) SDL_ReleaseGPUTransferBuffer(device, buffer);
	SDL_DestroySurface(rgba);
	if (!uploaded && icon) SDL_ReleaseGPUTexture(device, icon);
	return uploaded ? icon : nullptr;
}
/* written by the window thread, read by the game thread (display.c's pause, window.c's audio): atomic,
 * like every other flag that crosses those threads (rscale_req, osd_level_v). g_paused: Game > Pause
 * in the menu bar -- the game held (display.c, as for the menu) with nothing but a banner on screen */
static std::atomic<bool> g_open, g_want_quit, g_want_capture, g_paused;
static std::atomic<bool> g_intro;                 /* the touch card is up (the game paused under it) */
static void intro_end(void); static void build_intro(void);
static std::atomic<bool> g_prep_card;             /* the shader prep card is up (in the menu's open state: the game paused, input to the card) */
static int g_prep_demo[3] = {-1, 0, 0};           /* RECOMP_OVERLAY_DUMP_UI=prep: the card with these numbers (done, total, seconds left) */
static void build_prep(void);
static std::atomic<bool> g_quit_card;             /* the quit card is (overlay_quit_confirm) */
static std::atomic<int> g_layout_ask, g_layout_answer;   /* the layout card: asked, and its answer (1 touch, 2 PS TV) */
static bool g_layout_card, g_layout_remember;

/* the game's UI font (ui_font_ttf.h, embedded by runtime/build.py) for the F10 menu, with the system's face and a Japanese one
 * merged in for the glyphs it lacks (x, arrows, Arabic, kana); none embedded: null, the menu keeps the system's face */
static ImFont *g_menu_font;
static ImFont *g_bold_font;   /* (null: none on this system) */
static ImFont *menu_font_load(ImGuiIO &io) {
	if (!ui_font_ttf_len) return nullptr;
	ImFontConfig cfg; cfg.FontDataOwnedByAtlas = false;   /* (a static array: the atlas must not free it) */
	ImFont *f = io.Fonts->AddFontFromMemoryTTF((void *)ui_font_ttf, (int)ui_font_ttf_len, 0.0f, &cfg);
	if (!f) return nullptr;
	static const char *const faces[] = {"C:\\Windows\\Fonts\\segoeui.ttf", "C:\\Windows\\Fonts\\msgothic.ttc", "/System/Library/Fonts/SFNS.ttf",
		"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0};
	for (int i = 0; faces[i]; i++) { struct stat st; if (stat(faces[i], &st) == 0) { ImFontConfig m; m.MergeMode = true; io.Fonts->AddFontFromFileTTF(faces[i], 0.0f, &m); } }
	return f;
}
int overlay_init(SDL_GPUDevice *device, SDL_Window *window, SDL_GPUTextureFormat color_fmt) {
	if (!device) return 0;
	if (g_ctx) return 1;   /* window.c calls this once at start-up; a repeat (shouldn't happen) is harmless */
	IMGUI_CHECKVERSION();
	g_ctx = ImGui::CreateContext();
	ImGui::SetCurrentContext(g_ctx);
	ImGuiIO &io = ImGui::GetIO();
	io.IniFilename = nullptr;   /* never write imgui.ini into the game's own run directory */
	/* (keyboard/gamepad navigation: set per frame in render_frame -- on with the full menu only) */
	ui::load_system_font(io);   /* an explicit face: without one, ImGui 1.92's own automatic choice (vector vs. bitmap)
		depends on a DPI scale the headless path never sets, and picks a degenerate (zero-size) one */
	ui::apply(15.0f, 1.0f);     /* the launcher's look (ui_theme.h), a point smaller: the menu sits over a 960x544 game */
	g_menu_font = menu_font_load(io);   /* the F10 menu's face: the game's own (null: the system's) */
	{ struct stat st; if (stat("C:\\Windows\\Fonts\\seguisb.ttf", &st) == 0) g_bold_font = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\seguisb.ttf"); }   /* the F1 panel's names and its big number: Segoe UI Semibold (elsewhere the system's face) */
	gl::cur_look() = nova_title() ? &gl::nova_look() : &gl::neutral_look();
	g_has_window = window != nullptr; g_window = window;
	if (g_has_window && !ImGui_ImplSDL3_InitForSDLGPU(window)) { ImGui::DestroyContext(g_ctx); g_ctx = nullptr; return 0; }
	ImGui_ImplSDLGPU3_InitInfo info = {};
	info.Device = device; info.ColorTargetFormat = color_fmt; info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
	if (!ImGui_ImplSDLGPU3_Init(&info)) {
		if (g_has_window) ImGui_ImplSDL3_Shutdown();
		ImGui::DestroyContext(g_ctx); g_ctx = nullptr;
		return 0;
	}
	g_ime_available = g_has_window;
	if (g_has_window && nova_title()) {
		g_save_gpu = device;
		g_save_icon = load_nova_save_icon(device);
	}
	return 1;
}
void overlay_shutdown(void) {
	g_ime_available = false;
	if (g_save_icon) SDL_ReleaseGPUTexture(g_save_gpu, g_save_icon);
	g_save_icon = nullptr;
	if (!g_ctx) return;
	ImGui::SetCurrentContext(g_ctx);
	ImGui_ImplSDLGPU3_Shutdown();
	if (g_has_window) ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext(g_ctx);
	g_ctx = nullptr; g_has_window = false; g_window = nullptr; g_open = false; g_want_quit = false; g_want_capture = false; g_paused = false;
}

int overlay_is_open(void) { return g_ctx && g_open; }
/* every pause goes through here: display.c freezes the game's clock for exactly the time the menu is up
 * or Game > Pause is on, whichever lasts longer (overlay_game_paused is what display.c and window.c's
 * audio actually poll) */
static std::atomic<bool> g_focus_paused;   /* settings "focus_pause": paused while another window has the focus (window.c's focus events) */
static std::atomic<bool> g_wheel_paused;    /* a game's weapon wheel is open and pauses it (game_wheel.h; Phantasy Star Nova: packs/PCSG00351/wheel.c) */
static std::atomic<bool> g_held;           /* the game is held now: what overlay_game_paused gives, and what the clock was last told */
static std::atomic<bool> g_together;       /* playing together: nothing holds the game (overlay.h) */
static std::mutex g_pause_m;               /* (the window's thread, and the game's own through the weapon wheel) */
/* in the group, or between two rooms of the party: the copies leave the group and join it again as each one loads. Only for a minute:
 * the game's own word (window_game_together) can stay on after a party ended */
static bool together_now(void) { return net_adhoc_active() || (net_adhoc_just_left() && window_game_together && window_game_together()); }
static void apply_pause(void) {
	std::lock_guard<std::mutex> l(g_pause_m);
	const bool want = g_open || g_paused || g_focus_paused || g_wheel_paused, was = g_together; g_together = together_now();
	if (was != g_together) std::fprintf(stderr, "    window: %s\n", g_together ? "playing together: the menu and the pauses don't stop the game now" : "no longer playing together: they stop it again");
	g_held = want && !g_together; display_set_paused(g_held);
}
void overlay_pause_follow(void) { if (g_ctx && g_together != together_now()) apply_pause(); }
extern "C" void overlay_focus_changed(int focused) { g_focus_paused = !focused && settings_int("focus_pause", 0) != 0; if (g_ctx) apply_pause(); }
static int g_rebind = -1;   /* the Controls page's Rebind: the next key pressed goes to this action */
static int g_pc_rebind = -1, g_pc_mouse_up;   /* the PC keys' Change: action x 2 + slot; the next key or mouse button (after the click that asked) goes there */
void overlay_open(void) { if (g_ctx) { g_rebind = g_pc_rebind = -1; intro_end(); g_open = true; apply_pause(); } }   /* (F10 over the touch card: it's skipped) */
static int g_quit_kind; static std::atomic<int> g_quit_answer;   /* the quit card's (overlay.h) */
static bool g_pad_lost;   /* paused because the controller went away */
static void intro_end(void) {   /* the touch card, done or skipped: never again */
	if (!g_intro) return;
	g_intro = false; settings_set_int("touch_intro_shown", 1); settings_save();
	g_paused = false; apply_pause();
}
void overlay_close(void) {   /* closing the menu resumes: a Game > Pause doesn't outlive it */
	if (g_layout_card) { g_layout_card = false; g_layout_ask = 0; g_layout_answer = 1; }   /* (Escape on the layout card: touch, the default) */
	intro_end();
	if (g_prep_card) { g_prep_card = false; gfx_gpu_shader_prep_skip(); }   /* (the card closed before the builds were done: Skip) */
	if (g_quit_card && !g_quit_answer) g_quit_answer = QUIT_STAY;
	g_quit_card = false;
	g_open = false; g_paused = false; g_pad_lost = false; apply_pause();
}
void overlay_toggle(void) { if (g_open) overlay_close(); else overlay_open(); }
void overlay_set_paused(int on) { if (g_ctx) { g_paused = on != 0; apply_pause(); } }
int overlay_game_paused(void) { return g_ctx && g_held; }
int overlay_has_input(void) { return g_ctx && (g_open || g_held); }
extern "C" int overlay_wheel_pause(int on) { if (!g_ctx) return 0; g_wheel_paused = on != 0; apply_pause(); return on != 0; }
int overlay_wants_quit(void) { return g_want_quit.exchange(false); }
int overlay_quit_card(int kind) {   /* 1: the card is up now; 0: it already was, or can't be */
	if (!g_ctx || !g_has_window || g_quit_card) return 0;
	g_quit_kind = kind; g_quit_answer = 0; g_quit_card = true; overlay_open(); return 1;
}
int overlay_quit_confirm(void) { return overlay_quit_card(QUIT_GAME); }   /* (window.c, on a request to close the window) 0: quit */
int overlay_quit_answer(void) { return g_quit_answer.exchange(0); }
extern "C" { int window_test_keys(void); }   /* window.c: the keys for looking into a bug are on */
/* a controller went away in the middle of the game (window.c): held, with a banner that says so, until a key or a button */
void overlay_pad_lost(int on) {
	if (!g_ctx || !g_has_window || g_pad_lost == (on != 0)) return;
	if (on && together_now()) { overlay_toast("Controller disconnected. Keyboard and mouse are on.", 7.0); return; }
	g_pad_lost = on != 0; if (!g_open) g_paused = g_pad_lost; apply_pause();
}
int overlay_pad_is_lost(void) { return g_ctx && g_pad_lost && !g_open; }
/* quitting a game the launcher started (ATIV_LAUNCHER, hub.cpp) returns to the launcher's library, which comes to the
 * front: the button says so */
static const char *quit_label(void) { return std::getenv("ATIV_LAUNCHER") ? "Back to the library" : "Quit game"; }
int overlay_wants_capture(void) { return g_want_capture.exchange(false); }

extern "C" { int window_kb_count(void); const char *window_kb_label(int i); const char *window_kb_key_name(int i);
             void window_kb_bind(int i, SDL_Keycode k); void window_kb_reset(void); int window_kbm_active(void);
             extern int window_item_cursor_offered; extern int window_ext_offered; }   /* (window.c: the game offers an item cursor of its own: the Controls page's row) */
extern "C" { int window_pc_count(void); const char *window_pc_label(int i); const char *window_pc_key_name(int i, int slot);
             void window_pc_bind(int i, int slot, SDL_Keycode k); void window_pc_reset(void); int window_pc_layout(void); }
void overlay_process_event(const SDL_Event *event) {
	if (!g_ctx || !g_has_window) return;
	if (event->type == SDL_EVENT_KEY_DOWN && event->key.repeat) return;   /* (ImGui repeats a held key itself; the system's repeats of a key held since before a card opened would answer it) */
	if (!g_open) g_rebind = g_pc_rebind = -1;   /* (the menu closed while a key was asked for: a click in the game isn't it) */
	if (g_rebind >= 0 && event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) { window_kb_bind(g_rebind, event->key.key); g_rebind = -1; return; }
	if (g_pc_rebind >= 0) {
		if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) { window_pc_bind(g_pc_rebind / 2, g_pc_rebind % 2, event->key.key == SDLK_BACKSPACE ? 0 : event->key.key); g_pc_rebind = -1; return; }   /* (Backspace: none) */
		if (event->type == SDL_EVENT_MOUSE_BUTTON_UP) g_pc_mouse_up = 1;
		else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && g_pc_mouse_up && event->button.button >= 1 && event->button.button <= 5) {
			window_pc_bind(g_pc_rebind / 2, g_pc_rebind % 2, 0x40000000 + event->button.button); g_pc_rebind = -1; return;
		}
	}   /* (Escape and F10 close the menu first: window.c) */
	ImGui::SetCurrentContext(g_ctx);
	ImGui_ImplSDL3_ProcessEvent(event);
}

/* The window owns this handle and clears it before closing the device. */
static SDL_Gamepad *g_pad;
void overlay_set_gamepad(SDL_Gamepad *pad) {
	g_pad = pad;
	if (!g_ctx || !g_has_window) return;
	ImGui::SetCurrentContext(g_ctx);
	ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, pad ? &pad : nullptr, pad ? 1 : 0);
}

/* the left stick moves the mark as the D-pad does: ImGui itself scrolls the page with it and leaves the mark where it was
 * (issue 32). After its backend has read the controller: the stick's direction goes in as the D-pad's */
static void stick_as_dpad(void) {
	static const ImGuiKey dpad[4] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown},
		stick[4] = {ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_GamepadLStickUp, ImGuiKey_GamepadLStickDown};
	static const SDL_GamepadButton button[4] = {SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN};
	ImVector<ImGuiInputEvent> &q = GImGui->InputEventsQueue;
	for (int i = q.Size - 1; i >= 0; i--) {
		bool ours = false; for (int k = 0; k < 4; k++) ours |= q[i].Type == ImGuiInputEventType_Key && (q[i].Key.Key == dpad[k] || q[i].Key.Key == stick[k]);
		if (ours) q.erase(&q[i]);
	}
	bool on[4] = {};
	if (g_pad) {
		const int x = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(g_pad, SDL_GAMEPAD_AXIS_LEFTY), ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
		if (ax > 16000 || ay > 16000) on[ax > ay ? (x < 0 ? 0 : 1) : (y < 0 ? 2 : 3)] = true;
		for (int k = 0; k < 4; k++) on[k] |= SDL_GetGamepadButton(g_pad, button[k]);
	}
	for (int k = 0; k < 4; k++) ImGui::GetIO().AddKeyEvent(dpad[k], on[k]);
}

/* ---- the settings both the full menu's pages and the menu bar's menus edit: read once from settings.c
 * (it has no "changed since" signal, and a slider mid-drag must not snap back to the file's value on the
 * next frame), then this copy is the live value and every edit saves at once. One setter per key, so
 * the page and the menu can't drift apart. The values with a live owner elsewhere (render scale,
 * aspect, fullscreen, the overlay level) are read from that owner every frame instead. */
static struct { bool loaded; float fov, view, scen, chr, tcs, gyro_sens, vol; int fr, gyro, gyro_flat; } P;
static void prefs_load(void) {
	if (P.loaded) return;
	char b[16];
	P.fov = (float)settings_float("fov", 1.0); P.fr = settings_int("frame_rate", 30);
	P.view = (float)settings_float("view_distance", 1.0);
	P.scen = (float)settings_float("scenery_detail", 1.0);
	P.chr = (float)settings_float("character_detail", 1.0);
	P.tcs = (float)settings_float("touch_cursor_speed", 1.0);
	P.gyro = settings_int("gyro", 1); P.gyro_flat = !strcmp(settings_str("gyro_pose", "upright", b, sizeof b), "flat");
	P.gyro_sens = (float)settings_float("gyro_sens", 1.0);
	P.vol = (float)settings_float("volume", 1.0);
	P.loaded = true;
}
static void set_fov(float v) { P.fov = v; settings_set_float("fov", v); settings_save(); }
static void set_view(float v) { P.view = v; settings_set_float("view_distance", v); settings_save(); }
static void set_scen(float v) { P.scen = v; settings_set_float("scenery_detail", v); settings_save(); }
static void set_chr(float v) { P.chr = v; settings_set_float("character_detail", v); settings_save(); }
/* the per-game options this game's hooks honour, from its conf (RECOMP_GAME_OPTIONS in RUN_ENV, e.g. "fov,view_distance"):
 * a row is shown only where it does something -- Uncharted's view distance and Killzone's scenery detail are different
 * hooks, and Shovel Knight has none */
static bool game_option(const char *name) {
	const char *e = std::getenv("RECOMP_GAME_OPTIONS"); if (!e) return false;
	const size_t n = std::strlen(name);
	for (const char *p = e; (p = std::strstr(p, name)); p += n)
		if ((p == e || p[-1] == ',' || p[-1] == ' ') && (p[n] == 0 || p[n] == ',' || p[n] == ' ')) return true;
	return false;
}
static void set_frame_rate(int fr) { P.fr = fr; settings_set_int("frame_rate", fr); settings_save(); }
/* Frame rates above 60: only for a game whose pack says it can (RUN_ENV RECOMP_FPS_MAX, Phantasy Star Nova's hooks run its
 * own step at the rate); the rest keep 30 and 60. 1000 in the setting is Unlimited. */
static int fps_max(void) { static int v = -1; if (v < 0) { const char *e = getenv("RECOMP_FPS_MAX"); v = e && *e ? atoi(e) : 60; if (v < 60) v = 60; } return v; }
static const int g_fr_vals[7] = {30, 60, 120, 144, 165, 240, 1000};
static int fr_count(void) { int n = 0; for (int i = 0; i < 7; i++) if (g_fr_vals[i] <= fps_max()) n++; return n; }
static int fr_index(int fr) { int k = 0; for (int i = 0; i < fr_count(); i++) if (g_fr_vals[i] <= fr) k = i; return k; }
static void set_tcs(float v) { P.tcs = v; settings_set_float("touch_cursor_speed", v); settings_save(); }
static void set_gyro(int on) { P.gyro = on != 0; settings_set_int("gyro", P.gyro); settings_save(); }
static void set_gyro_pose(int flat) { P.gyro_flat = flat != 0; settings_set_str("gyro_pose", flat ? "flat" : "upright"); settings_save(); }
static void set_gyro_sens(float v) { P.gyro_sens = v; settings_set_float("gyro_sens", v); settings_save(); }
static void set_volume(float v) { P.vol = v; settings_set_float("volume", v); settings_save(); }   /* window.c applies it to every output port */
static void set_osd(int level) { metrics_osd_set(level); settings_set_int("osd", level); settings_save(); }

/* ---- the host's own hotkeys, one table: the Help page's Shortcuts list and the Controls page's second
 * table both draw it (the game's controls are window.c's ctrl_rows; these are the keys window.c binds
 * beside them -- keep in sync with its event loop). The bar's own shortcut texts name the same keys. */
static const char *const g_shortcuts[][3] = {
	{"Menu bar", "Move the mouse to the top edge (Esc hides it)", "Tap the tab at the top centre (touch screen)"},
	{"This menu (pauses the game, not in co-op)", "F10 (Esc closes it)", "Guide, or Back + Start together"},
	{"On-screen stats: off, FPS, full", "F1", "\u2014"},
	{"Resolution: 1\u00d7 to 6\u00d7", "F2", "\u2014"},
	{"Full screen or window", "Alt+Enter, or F11", "\u2014"},
	{"Recentre the gyro", "\u2014", "R3"},
	{"Capture a frame (to captures/)", "F12", "\u2014"},   /* (the last SHORTCUTS_TEST: only with the test keys on, page_help) */
	{"Mark the log (for a bug report: \"that just happened\")", "F5", "\u2014"},
};
enum { SHORTCUTS_TEST = 2 };
static void volume_slider(void) {   /* (the bar's Game menu) */
	prefs_load();
	float pct = P.vol * 100.0f;
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
	if (ImGui::SliderFloat("##vol", &pct, 0.0f, 100.0f, "%.0f%%")) set_volume(pct / 100.0f);
}
/* render scale labels: "3x  2880 x 1632" (the 960x544 frame's size at n), and the scale that matches the
 * window: the smallest whose frame is at least the window's pixel height (Vita frames are 16:9-ish, so
 * height decides in the fit aspect), capped at the backend's maximum */
static void scale_label(char *b, size_t n, int k) { std::snprintf(b, n, "%dx   %d x %d%s", k, 960 * k, 544 * k, k == 4 ? "  (4K)" : ""); }
static int scale_for_window(void) {
	uint32_t w, h; window_pixel_size(&w, &h);
	if (!h) return 0;
	int k = (int)((h + 543) / 544); if (k < 1) k = 1; if (k > gfx_gpu_render_scale_max()) k = gfx_gpu_render_scale_max();
	return k;
}
static const char *const g_aspect_names[3] = {"Fit", "Stretch", "Fill"};

/* ---- the full menu's pages: settings rows (ui_theme.h) -- what a setting is, a line on what it does, its
 * control on the right. Each reads its live value from its owner every frame (gfx_gpu.c, window.c,
 * metrics.c, settings.c, or P above) and calls that owner's setter the moment the control changes. */
static void slider_row(const char *id, float *v, float lo, float hi, const char *fmt, ImGuiSliderFlags fl = 0) {
	ImGui::SetNextItemWidth(-FLT_MIN);
	ImGui::SliderFloat(id, v, lo, hi, fmt, fl);
}
static int msg_mode(void);   /* (the messages, below) */
static void page_display(void) {
	if (!gl::rows_begin("display")) return;
	gl::row("Window mode", window_fullscreen_plain()
		? "Windowed: a window you can move and size. Borderless: fills the screen, switches at once and keeps other windows a click away. Fullscreen: on your AMD card it opens the same way as Borderless, because the driver's own switch can freeze the game."
		: "Windowed: a window you can move and size. Borderless: fills the screen, switches at once and keeps other windows a click away. Fullscreen: takes the screen over at the desktop's resolution; some screens go black for a few seconds as they switch.");
	{ static const char *const names[3] = {"Windowed##wm", "Borderless##wm", "Fullscreen##wm"}; int v = window_get_mode(); if (gl::choice(names, 3, &v)) window_set_mode(v); }
	{	const int n = window_display_count();
		gl::row("Monitor", n > 1 ? "The screen the game is on, and opens on next time." : "The screen the game is on (one connected).");
		static char labels[8][64]; const char *names[8]; const int k = n < 8 ? n : 8;
		for (int i = 0; i < k; i++) { char l[56]; if (!window_display_label(i, l, sizeof l)) std::snprintf(l, sizeof l, "%d", i + 1); std::snprintf(labels[i], sizeof labels[0], "%s##mon%d", l, i); names[i] = labels[i]; }
		int v = window_display_current();
		ImGui::BeginDisabled(k < 2);
		if (k > 0 && gl::choice(names, k, &v)) window_display_set(v);
		ImGui::EndDisabled();
	}
	prefs_load();
	if (fps_max() > 60) gl::row("Frame rate", "60 doubles the game's own 30, and doubles the work. Above 60 the game runs its own step that many times a second; it needs a strong PC, and at high render scales the graphics card sets the limit. Unlimited runs as fast as the PC allows.", P.fr > 60 ? "a strong PC" : "2\xc3\x97 work at 60");
	else gl::row("Frame rate", "60 doubles the game's own 30, and doubles the work. Parts of a game timed in fixed 1/30 s steps can run fast.", "2\xc3\x97 work at 60");
	{ static const char *const names[7] = {"30##fr", "60##fr", "120##fr", "144##fr", "165##fr", "240##fr", "Unlimited##fr"}; int v = fr_index(P.fr); if (gl::choice(names, fr_count(), &v)) set_frame_rate(g_fr_vals[v]); }
	gl::row("Picture fit", "How the picture fills the window: kept at its shape with bars (Fit), stretched to the window, or filling it with the edges cut (Fill).");
	{ int am = window_get_aspect(); if (gl::choice(g_aspect_names, 3, &am)) window_set_aspect(am); }
	gl::row("Widescreen", window_aspect_supported() ? window_aspect_tall ? "Shows more of the game at the sides on a wider screen, or above and below on a 4:3 one. Window follows a wide window's shape (a 16:9 screen plays as before); Off keeps the game's own shape with bars." : "Shows more of the game at the sides on a wider screen. Window follows your window's shape (a 16:9 screen plays as before); Off keeps the game's own shape with bars." : "This game has no widescreen support yet.");
	{	static const char *const all_ids[5] = {"native", "4:3", "21:9", "32:9", "window"}, *const all_names[5] = {"Off##ar", "4:3##ar", "21:9##ar", "32:9##ar", "Window##ar"};
		const char *ids[5], *names[5]; int na = 0;
		for (int i = 0; i < 5; i++) if (i != 1 || window_aspect_tall) { ids[na] = all_ids[i]; names[na++] = all_names[i]; }
		char cur[16]; settings_str("aspect_ratio", window_aspect_default(), cur, sizeof cur);
		int v = 0; for (int i = 0; i < na; i++) if (!strcmp(cur, ids[i])) v = i;
		ImGui::BeginDisabled(!window_aspect_supported());
		if (gl::choice(names, na, &v)) { settings_set_str("aspect_ratio", ids[v]); settings_save(); }
		ImGui::EndDisabled();
	}
	if (gfx_gpu_hud_supported()) {
		gl::row("HUD", "With widescreen on: the HUD at its own shape, at the screen's edges or in a 16:9 frame in the middle; or stretched to the width.");
		static const char *const ids[3] = {"edges", "16:9", "stretch"}, *const names[3] = {"Edges##hud", "16:9##hud", "Stretched##hud"};
		char cur[16]; settings_str("hud_layout", "edges", cur, sizeof cur);
		int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
		ImGui::BeginDisabled(!window_aspect_supported() || (window_aspect_widen() < 1.01f && window_aspect_heighten() < 1.01f));
		if (gl::choice(names, 3, &v)) { settings_set_str("hud_layout", ids[v]); settings_save(); }
		ImGui::EndDisabled();
	}
	if (game_option("hud_size")) {
		gl::row("HUD size", "The panels along the screen's edges, drawn smaller towards their own corner. Menus, message boxes and what sits in the middle keep their size. 1.00\xc3\x97 is the game's own.");
		static float z = -1; if (z < 0) z = (float)settings_float("hud_size", 1.0);
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##hudsize", &z, 0.5f, 1.0f, "%.2f\xc3\x97")) { settings_set_float("hud_size", z); settings_save(); }
	}
	gl::row("Menu size", "The size of this menu and the overlay's cards and messages. Automatic follows the window.");
	{	static const float ks[3] = {0.85f, 1.0f, 1.2f}; static const char *const names[3] = {"Small##ms", "Automatic##ms", "Large##ms"};
		const float k = (float)settings_float("menu_size", 1.0); int v = k < 0.95f ? 0 : k > 1.05f ? 2 : 1;
		if (gl::choice(names, 3, &v)) { settings_set_float("menu_size", ks[v]); settings_save(); }
	}
	gl::row("Messages", "The short lines at the left edge while you play. Longer keeps each up three times as long. What needs you, like a controller that went away, always shows.");
	{ static const char *const names[3] = {"Normal##msg", "Longer##msg", "Off##msg"}; int v = msg_mode(); if (gl::choice(names, 3, &v)) { settings_set_int("messages", v); settings_save(); } }
	gl::row("When the window loses focus", "Keep running, or pause until you come back to the game's window. Co-op never pauses.");
	{ static const char *const names[2] = {"Keep running##fp", "Pause##fp"}; int v = settings_int("focus_pause", 0) != 0; if (gl::choice(names, 2, &v)) { settings_set_int("focus_pause", v); settings_save(); } }
	gl::rows_end();
}
/* the GPU line under the presets: this PC's last measurement (the auto-pick's, presets.c), projected to the scale now picked */
static void gpu_gauge(void) {
	const int fr = P.fr >= 1000 ? 240 : P.fr > 60 && fps_max() > 60 ? P.fr : P.fr >= 60 ? 60 : 30; const double budget = 1000.0 / fr;
	const double ms = gfx_preset_gpu_ms(gfx_gpu_render_scale_wanted());
	ImDrawList *dl = ImGui::GetWindowDrawList();
	const float h = ImGui::GetFrameHeight(), w = ImGui::GetContentRegionAvail().x; ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
	gl::frame(dl, a, b, gl::col(ImVec4(0.13f, 0.20f, 0.22f, 0.92f)), 0, gl::col(gl::L().rim_lit), gl::col(gl::L().rim_lit));
	const float fs = ImGui::GetFontSize(), pad = fs * 0.6f;
	dl->AddText(nullptr, fs * 0.8f, ImVec2(a.x + pad, a.y + (h - fs * 0.8f) * 0.5f), gl::col(gl::L().gauge), "GPU");
	char num[64];
	if (ms > 0) std::snprintf(num, sizeof num, "%.1f / %.1f ms a frame", ms, budget); else std::snprintf(num, sizeof num, "not measured yet");
	const ImVec2 ns = ImGui::CalcTextSize(num);
	dl->AddText(ImVec2(b.x - pad - ns.x, a.y + (h - ns.y) * 0.5f), gl::col(gl::L().text), num);
	const float gx0 = a.x + pad + fs * 2.6f, gx1 = b.x - pad * 2 - ns.x, gy = (a.y + b.y) * 0.5f, gh = fs * 0.22f;
	if (gx1 > gx0 + fs) {
		dl->AddRectFilled(ImVec2(gx0, gy - gh), ImVec2(gx1, gy + gh), gl::col(gl::L().gauge_bg));
		dl->AddRect(ImVec2(gx0, gy - gh), ImVec2(gx1, gy + gh), gl::col(gl::L().rim));
		if (ms > 0) { const float t = (float)(ms / budget > 1 ? 1 : ms / budget);
			const ImVec4 c = ms > budget * 0.85 ? gl::L().red : ms > budget * 0.6 ? gl::L().select : gl::L().gauge;
			dl->AddRectFilled(ImVec2(gx0, gy - gh), ImVec2(gx0 + (gx1 - gx0) * t, gy + gh), gl::col(c)); }
		const float tick = gx0 + (gx1 - gx0) * 0.6f; dl->AddLine(ImVec2(tick, gy - gh * 2.2f), ImVec2(tick, gy + gh * 2.2f), gl::col(gl::L().muted));
	}
	ImGui::Dummy(ImVec2(w, h));
}
static void page_graphics(void) {
	prefs_load();
	/* the presets, cut like the game's tabs: Low ... Very high, then Custom (a state, not a choice) */
	{	const int cur = gfx_preset_current(); const float gap = ImGui::GetFontSize() * 0.3f, w = (ImGui::GetContentRegionAvail().x - gap * GFX_PRESET_N) / (GFX_PRESET_N + 1), h = ImGui::GetFontSize() * 2.9f;
		ImDrawList *dl = ImGui::GetWindowDrawList();
		for (int p = 0; p <= GFX_PRESET_N; p++) {
			const int id = p < GFX_PRESET_N ? p : GFX_PRESET_CUSTOM; const bool on = cur == id;
			if (p) ImGui::SameLine(0, gap);
			ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
			ImGui::PushID(p);
			const bool clicked = ImGui::InvisibleButton("##preset", ImVec2(w, h), ImGuiButtonFlags_EnableNav) && id >= 0;
			const bool foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible, hov = ImGui::IsItemHovered();
			ImGui::PopID();
			gl::frame(dl, a, b, gl::col(on ? gl::L().select_fill : hov ? gl::L().box : gl::L().fill), h * 0.2f, on || foc ? gl::col(gl::L().select) : 0);
			if (on || foc) dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), gl::col(gl::L().select, foc ? 1.0f : 0.6f), 0, foc ? 2.0f : 1.0f);
			const float fs = ImGui::GetFontSize(); const ImU32 tc = gl::col(id < 0 && !on ? gl::L().muted : on ? gl::L().select : gl::L().text);
			dl->AddText(ImVec2(a.x + fs * 0.5f, a.y + fs * 0.35f), tc, gfx_preset_name(id));
			dl->PushClipRect(a, b, true);
			dl->AddText(nullptr, fs * 0.8f, ImVec2(a.x + fs * 0.5f, a.y + fs * 1.55f), gl::col(gl::L().muted), gfx_preset_note(id));
			dl->PopClipRect();
			if (clicked) gfx_preset_apply(id);
			if (hov || foc) gl::desc_offer(id >= 0 ? gfx_preset_name(id) : "Custom", id < 0 ? "Your own mix: any setting below changed by hand. Pick a preset to set them all again." :
				id == GFX_PRESET_LOW ? "The PS Vita's own picture: 960 \xc3\x97 544, no anti-aliasing, sharpening or texture filtering, the game's own hard shadow edges. Lightest on the GPU." :
				id == GFX_PRESET_MEDIUM ? "2\xc3\x97 the Vita's resolution (1920 \xc3\x97 1088) with the light effects: for laptops and older graphics cards." :
				id == GFX_PRESET_HIGH ? "4\xc3\x97 the Vita's resolution (3840 \xc3\x97 2176, 4K) with every effect: most PCs." :
				"6\xc3\x97 the Vita's resolution (5760 \xc3\x97 3264), softer shadows: fast graphics cards; on a 1440p or 4K screen.", "", foc);
		}
	}
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.15f));
	gpu_gauge();
	gl::group("In the preset");
	if (!gl::rows_begin("graphics")) return;
	gl::row("Resolution", "The game drawn at a multiple of the Vita's 960 \xc3\x97 544. Above your screen's size the extra is averaged down: fewer jagged edges, more GPU work. By far the biggest cost.", "high cost");
	{	int rs = gfx_gpu_render_scale_wanted(), mx = gfx_gpu_render_scale_max(), v = rs - 1;   /* (a pick shows at once: it applies at the game's next scene) */
		static char names[8][40]; const char *labels[8];
		for (int n = 1; n <= mx && n <= 8; n++) { std::snprintf(names[n - 1], sizeof names[0], "%d\xc3\x97   %d \xc3\x97 %d##rs", n, 960 * n, 544 * n); labels[n - 1] = names[n - 1]; }
		if (gl::choice(labels, mx < 8 ? mx : 8, &v)) gfx_gpu_render_scale_request(v + 1);
	}
	if (gfx_gpu_target_scale_supported()) {
		gl::row("Full-resolution world", "The game draws its 3D world below the screen's resolution; on, at the full resolution. Sharper, at a GPU cost.", "medium cost");
		{ bool on = settings_int("full_res_world", 1) != 0; if (gl::toggle("frw", &on)) { settings_set_int("full_res_world", on ? 1 : 0); settings_save(); } }
	}
	if (gfx_gpu_fsr_supported()) {   /* (this game's FSR is verified: the anti-aliasing is a choice) */
		gl::row("Anti-aliasing", "Smooths jagged edges. FXAA: a light pass on the finished frame. FSR 3.1 (experimental): AMD's temporal anti-aliasing on the 3D world, steadier and cleaner, at a GPU cost; some surfaces may still shimmer (F4 compares it live).", "free / medium");
		static const char *const names[3] = {"Off##aam", "FXAA##aam", "FSR 3.1##aam"};
		int v = settings_int("fsr", 0) ? 2 : settings_int("post_aa", 1) ? 1 : 0;
		if (gl::choice(names, 3, &v)) { settings_set_int("fsr", v == 2); settings_set_int("post_aa", v == 1); settings_save(); }
	} else {
		gl::row("Anti-aliasing", "Smooths jagged edges: a light pass (FXAA) over the finished picture. At 4\xc3\x97 and up the resolution already does most of this.", "free");
		{ bool aa = settings_int("post_aa", 1) != 0; if (gl::toggle("aa", &aa)) { settings_set_int("post_aa", aa ? 1 : 0); settings_save(); } }
	}
	gl::row("Sharpening", "Brings back detail lost to scaling and anti-aliasing. Mostly taste: too much and edges ring and thin lines flicker.", "small");
	{	float sh = (float)settings_float("sharpen", 0.35) * 100.0f;
		if (gl::slider("##sharp", &sh, 0.0f, 100.0f, sh <= 0.0f ? "Off" : "%.0f%%")) { settings_set_float("sharpen", sh / 100.0f); settings_save(); }
	}
	gl::row("Texture filtering", "Floors and walls seen at a slant stay sharp in the distance (anisotropic filtering).", "small");
	{	static const int an[5] = {1, 2, 4, 8, 16}; static const char *const names[5] = {"Off##af", "2\xc3\x97##af", "4\xc3\x97##af", "8\xc3\x97##af", "16\xc3\x97##af"};
		int cur = settings_int("anisotropy", 16), v = 4; for (int i = 0; i < 5; i++) if (an[i] == cur) v = i;
		if (gl::choice(names, 5, &v)) { settings_set_int("anisotropy", an[v]); settings_save(); }
	}
	gl::row("UI and text", "How the menus, HUD and text look at 2\xc3\x97 and up. HD: redrawn larger, sharp and smooth. Original: the game's own pictures enlarged (soft). Pixels: enlarged with hard pixel edges. 1\xc3\x97 always shows the original.", "free");
	{
		static const char *const names[3] = {"HD##uif", "Original##uif", "Pixels##uif"}; static const char *const keys[3] = {"hd", "smooth", "sharp"};
		char cur[16]; settings_str("ui_filter", gfx_gpu_ui_filter_default_hd() ? "hd" : "smooth", cur, sizeof cur);
		int v = !strcmp(cur, "sharp") || !strcmp(cur, "nearest") ? 2 : !strcmp(cur, "hd") ? 0 : 1;
		if (gl::choice(names, 3, &v)) { settings_set_str("ui_filter", keys[v]); settings_save(); }
	}
	gl::row("Shadow edges", "Original: the Vita's own hard, stair-stepped shadow edges. Soft and Softer average more samples of the shadow map.", "small");
	{	static const char *const names[3] = {"Original##sf", "Soft##sf", "Softer##sf"}; int v = settings_int("shadow_filter", 1);
		if (gl::choice(names, 3, &v)) { settings_set_int("shadow_filter", v); settings_save(); }
	}
	if (gfx_gpu_ssao_supported()) {
		gl::row("Ambient occlusion", "Soft shadows where surfaces meet: corners, crevices, under objects.", "medium cost");
		{ bool on = settings_int("ssao", 1) != 0; if (gl::toggle("ssao", &on)) { settings_set_int("ssao", on ? 1 : 0); settings_save(); } }
		gl::row("Occlusion strength", "How dark the occlusion is.");
		{	float st = (float)settings_float("ssao_strength", 1.0) * 100.0f;
			ImGui::BeginDisabled(settings_int("ssao", 1) == 0);
			if (gl::slider("##ssaost", &st, 0.0f, 200.0f, "%.0f%%")) { settings_set_float("ssao_strength", st / 100.0f); settings_save(); }
			ImGui::EndDisabled();
		}
	}
	gl::rows_end();
	if (gfx_bloom_supported()) gl::group("Picture", "not in presets: taste, not cost");
	if (gfx_bloom_supported() && gl::rows_begin("picture")) {
		if (gfx_bloom_composite_supported()) {   /* (the game's composite is known: a strength, and a brightness through its own curve) */
			gl::row("Bloom", "The glow around lights and bright surfaces. It also lights the whole picture, so less bloom is darker: raise Brightness to make up for it.", "free");
			{	float st = (float)gfx_bloom_strength() * 100.0f;
				if (gl::slider("##bloomst", &st, 0.0f, 100.0f, st <= 0.0f ? "Off" : "%.0f%%")) { settings_set_float("bloom_strength", st / 100.0f); settings_set_int("bloom", st > 0.0f); settings_save(); }
			}
			gl::row("Brightness", "Lights the 3D picture through the game's own colour curve: shadows and mid-tones come up, white stays white, menus and the HUD don't change. About 150% matches the default with bloom off.", "free");
			{	float b = (float)gfx_brightness() * 100.0f;
				if (gl::slider("##bright", &b, 50.0f, 200.0f, "%.0f%%")) { settings_set_float("brightness", b / 100.0f); settings_save(); }
			}
		} else {
			gl::row("Bloom", "The glow around lights and bright surfaces. Off: no glow, the rest of the picture as it was.", "free");
			{ bool on = gfx_bloom_strength() > 0.0; if (gl::toggle("bloom", &on)) { settings_set_int("bloom", on ? 1 : 0); settings_set_float("bloom_strength", on ? 1.0 : 0.0); settings_save(); } }
		}
		gl::rows_end();
	}
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
	if (ImGui::Button("Restore graphics defaults")) {   /* (High, the bloom and brightness as the game has them) */
		gfx_preset_apply(gfx_preset_default()); settings_set_int("bloom", 1); settings_set_float("bloom_strength", 1.0); settings_set_float("brightness", 1.0); settings_save();
	}
	if (ImGui::IsItemHovered()) gl::desc_offer("Restore graphics defaults", "The preset picked for this PC on the first start (High if none was), with Bloom and Brightness at 100%.", "", false);
}
static void page_audio(void) {
	prefs_load();
	if (!gl::rows_begin("audio")) return;
	gl::row("Volume", "Everything the game plays.");
	{ float pct = P.vol * 100.0f; if (gl::slider("##vol", &pct, 0.0f, 100.0f, "%.0f%%")) set_volume(pct / 100.0f); }
	gl::row("Mute in the background", "Silence while another window has the focus.");
	{ bool on = settings_int("focus_mute", 0) != 0; if (gl::toggle("fm", &on)) { settings_set_int("focus_mute", on ? 1 : 0); settings_save(); } }
	gl::row("Audio latency", "Low: the sound closest to the picture (the Vita's own double buffer). Raise it only if you hear crackling on a busy PC.");
	{	static const char *const names[3] = {"Low##al", "Medium##al", "High##al"};
		int v = settings_int("audio_buffers", 1) - 1; v = v < 0 ? 0 : v > 2 ? 2 : v;
		if (gl::choice(names, 3, &v)) { settings_set_int("audio_buffers", v + 1); settings_save(); }
	}
	gl::row("Sound delay trim", "For a TV or receiver that delays sound, or the opposite: moves the sound against the picture. The automatic sync stays on; this adds to it.");
	{	float ms = (float)settings_int("audio_sync_trim_ms", 0);
		if (gl::slider("##trim", &ms, -100.0f, 100.0f, "%+.0f ms")) { settings_set_int("audio_sync_trim_ms", (int)lroundf(ms / 5) * 5); settings_save(); }
	}
	gl::rows_end();
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
	if (ImGui::Button("Restore audio defaults")) {
		set_volume(1.0f); settings_set_int("focus_mute", 0); settings_set_int("audio_buffers", 1); settings_set_int("audio_sync_trim_ms", 0); settings_save();
	}
}
/* the last game frames' times as a line over the 60 fps mark (the frames before the menu paused the game) */
static void frame_graph(void) {
	static float ms[512]; const int n = metrics_frame_times(ms, 512);
	const float w = ImGui::GetContentRegionAvail().x, h = ImGui::GetFontSize() * 4.0f; ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
	ImDrawList *dl = ImGui::GetWindowDrawList();
	dl->AddRectFilled(a, b, gl::col(gl::L().gauge_bg)); dl->AddRect(a, b, gl::col(gl::L().rim));
	const float top = 50.0f;   /* ms at the top edge: 20 fps */
	auto Y = [&](float v) { return b.y - (v > top ? top : v) / top * h; };
	const float y60 = Y(1000.0f / 60.0f), y30 = Y(1000.0f / 30.0f);
	dl->AddLine(ImVec2(a.x, y60), ImVec2(b.x, y60), gl::col(gl::L().gauge, 0.5f)); dl->AddLine(ImVec2(a.x, y30), ImVec2(b.x, y30), gl::col(gl::L().select, 0.4f));
	dl->AddText(nullptr, ImGui::GetFontSize() * 0.75f, ImVec2(a.x + 4, y60 - ImGui::GetFontSize() * 0.8f), gl::col(gl::L().muted), "60 fps");
	dl->AddText(nullptr, ImGui::GetFontSize() * 0.75f, ImVec2(a.x + 4, y30 - ImGui::GetFontSize() * 0.8f), gl::col(gl::L().muted), "30 fps");
	float worst = 0, sum = 0;
	for (int i = 1; i < n; i++) dl->AddLine(ImVec2(b.x - w * (n - i) / 511.0f, Y(ms[i - 1])), ImVec2(b.x - w * (n - 1 - i) / 511.0f, Y(ms[i]))   /* (the newest at the right edge) */, gl::col(ms[i] > 1000.0f / 50 ? gl::L().red : gl::L().title), 1.5f);
	for (int i = 0; i < n; i++) { sum += ms[i]; if (ms[i] > worst) worst = ms[i]; }
	ImGui::Dummy(ImVec2(w, h));
	if (n) ImGui::TextDisabled("%d frames: average %.1f ms, worst %.1f ms", n, sum / n, worst);
}
static void page_performance(void) {
	gl::group("Frame times", "the last frames before the menu");
	frame_graph();
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
	if (!gl::rows_begin("perf")) return;
	gl::row("On-screen stats", "FPS: the frame rate, the frame time and the last frames as a graph. Full: also the 1% low and how busy this PC is. F1 changes it while you play.");
	{ static const char *const names[3] = {"Off##osd", "FPS##osd", "Full##osd"}; int lvl = metrics_osd_level(); if (lvl > 2) lvl = 2; if (gl::choice(names, 3, &lvl)) set_osd(lvl); }
	gl::row("Graphics for this PC", "Measures the GPU for 5 s of play (in a 3D scene: a field, the base) and picks the graphics preset that keeps 60 fps with room to spare, as on the first start.");
	if (gfx_preset_autopick_busy()) ImGui::TextDisabled("Measuring when the game is back in a 3D scene…");
	else if (ImGui::Button("Test this PC again")) { gfx_preset_autopick_again(); overlay_close(); }
	gl::row("Frame rate now");
	{ char b[32]; std::snprintf(b, sizeof b, "%.0f fps", metrics_fps()); ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.6f); ImGui::TextUnformatted(b); ImGui::PopFont(); }
	gl::rows_end();
}
/* the language overlays in <RECOMP_FS>/lang/<code>/ (io.c host_lang): their codes and names (the first line of each
 * folder's language.txt, else the code), scanned once; none = no Language row */
#include <dirent.h>
#include <sys/stat.h>
#define LANG_MAX 16
extern "C" const char *host_lang(void);   /* io.c: the language this session started with (the setting, else lang/default.txt) */
static int g_nlang = -1; static char g_lang_code[LANG_MAX][32], g_lang_name[LANG_MAX][64];
static void langs_scan(void) {
	if (g_nlang >= 0) return;
	g_nlang = 0;
	char d[1024]; std::snprintf(d, sizeof d, "%s/lang", std::getenv("RECOMP_FS") ? std::getenv("RECOMP_FS") : "fs");
	DIR *dir = opendir(d); if (!dir) return;
	struct dirent *e;
	while ((e = readdir(dir)) && g_nlang < LANG_MAX) {
		if (e->d_name[0] == '.' || std::strlen(e->d_name) >= sizeof g_lang_code[0]) continue;
		char p[1200]; struct stat st; std::snprintf(p, sizeof p, "%s/%s", d, e->d_name);
		if (stat(p, &st) || !S_ISDIR(st.st_mode)) continue;
		std::snprintf(g_lang_code[g_nlang], sizeof g_lang_code[0], "%s", e->d_name);
		std::snprintf(g_lang_name[g_nlang], sizeof g_lang_name[0], "%s", e->d_name);
		std::snprintf(p, sizeof p, "%s/%s/language.txt", d, e->d_name);
		if (FILE *f = std::fopen(p, "rb")) {
			char line[64] = {0};
			if (std::fgets(line, sizeof line, f)) { char *q = line; if (!std::strncmp(q, "\xEF\xBB\xBF", 3)) q += 3; q[std::strcspn(q, "\r\n")] = 0; if (*q) std::snprintf(g_lang_name[g_nlang], sizeof g_lang_name[0], "%s", q); }
			std::fclose(f);
		}
		g_nlang++;
	}
	closedir(dir);
	for (int i = 1; i < g_nlang; i++)   /* by code: a stable order whatever the folder listing's (insertion sort; a few entries) */
		for (int j = i; j > 0 && std::strcmp(g_lang_code[j - 1], g_lang_code[j]) > 0; j--) {
			char c[32], n[64];
			std::memcpy(c, g_lang_code[j], sizeof c); std::memcpy(g_lang_code[j], g_lang_code[j - 1], sizeof c); std::memcpy(g_lang_code[j - 1], c, sizeof c);
			std::memcpy(n, g_lang_name[j], sizeof n); std::memcpy(g_lang_name[j], g_lang_name[j - 1], sizeof n); std::memcpy(g_lang_name[j - 1], n, sizeof n);
		}
}
static void page_game(void) {
	prefs_load();
	if (!gl::rows_begin("game")) return;
	langs_scan();
	if (g_nlang > 0) {   /* the game's text (and movies) in another language: a file overlay picked at start (io.c host_lang) */
		gl::row("Language", "The game's text and movies. Original is the game as released. Applies the next time the game starts.");
		static char labels[LANG_MAX + 1][80]; static const char *names[LANG_MAX + 1];
		std::snprintf(labels[0], sizeof labels[0], "Original##lang"); names[0] = labels[0];
		for (int i = 0; i < g_nlang; i++) { std::snprintf(labels[i + 1], sizeof labels[0], "%s##lang%d", g_lang_name[i], i); names[i + 1] = labels[i + 1]; }
		char cur[32]; settings_str("language", "?", cur, sizeof cur);
		if (!std::strcmp(cur, "?")) std::snprintf(cur, sizeof cur, "%s", host_lang());   /* not chosen yet: show the default in use */
		int v = 0; for (int i = 0; i < g_nlang; i++) if (!std::strcmp(cur, g_lang_code[i])) v = i + 1;
		if (gl::choice(names, g_nlang + 1, &v)) { settings_set_str("language", v ? g_lang_code[v - 1] : "original"); settings_save(); }
	}
	if (game_option("fov")) {
		gl::row("Field of view", "A wider view. 1.00× is the game's own.");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##fov", &P.fov, 0.75f, 1.5f, "%.2f×")) set_fov(P.fov);
	}
	if (game_option("view_distance")) {
		gl::row("View distance", "How far fading scenery reaches. 1.00× is the game's own.");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##view", &P.view, 1.0f, 3.0f, "%.2f×")) set_view(P.view);
	}
	if (game_option("scenery_detail")) {
		gl::row("Scenery detail", "How far small scenery details stay visible. 1.00× is the game's own; walls and buildings keep the game's own detail switching.");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##scen", &P.scen, 1.0f, 8.0f, "%.1f×")) set_scen(P.scen);
	}
	if (game_option("character_detail")) {
		gl::row("Character detail", "How far characters and props keep their full detail. 1.00× is the game's own.");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##chr", &P.chr, 1.0f, 8.0f, "%.1f×")) set_chr(P.chr);
	}
	if (display_pstv_looked()) {   /* (display.c's PS TV mode: a game with a PS TV layout of its own) */
		gl::row("Controller layout", "How the touch screen's actions are done, chosen as the game starts and kept until you quit. Standard: the game as on a handheld, with keyboard, mouse or a controller (its touch cursor). PS TV: the game's own PS TV layout, every action on buttons and sticks, a controller only. Ask: a choice at each start while a controller is connected, Standard otherwise. Applies the next time the game starts.");
		static const char *const names[3] = {"Ask at start##cl", "Standard##cl", "PS TV##cl"};
		int v = settings_int("controller_layout", 0); if (v < 0 || v > 2) v = 0;   /* (the setting's values: 0 ask, 1 standard (touch), 2 PS TV) */
		if (gl::choice(names, 3, &v)) { settings_set_int("controller_layout", v); settings_save(); }
	}
	if (game_option("online")) {
		gl::row("Play online", "The game's online modes with other Phantasy Star Nova Recomp players, on your network and over the internet. They see your online name and your computer's IP address, as in any peer-to-peer game. Applies the next time the game starts.");
		if (net_online_needs()) { char t[128]; snprintf(t, sizeof t, "Needs update %s: this copy is another version, and rooms only match their own. Add the update in the launcher.", net_online_needs()); ImGui::TextWrapped("%s", t); }
		else { bool on = settings_int("online", net_online_default()) != 0; if (gl::toggle("online", &on)) { settings_set_int("online", on ? 1 : 0); settings_save(); } }
		/* what the switch says and what this game started with can differ until the next start: say so, and show the rows that go with
		 * the switch already (issue 32: Open a port was gone until a restart after Play online was turned off and on) */
		const bool online_set = !net_online_needs() && settings_int("online", net_online_default()) != 0, online_now = net_online() != 0;
		if (online_set != online_now) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextUnformatted(online_set ? "On from the next start of the game" : "Off from the next start of the game"); ImGui::PopStyleColor(); }
		if (net_online()) {   /* how it stands (status.c), every half second */
			static OnlineStatus st; static double at = -1; const double now = ImGui::GetTime();
			if (at < 0 || now - at > 0.5) { online_status(&st); at = now; }
			char a[160], b[160], c2[160];
			if (!st.started) { snprintf(a, sizeof a, "Starts when the game goes online"); b[0] = c2[0] = 0; }
			else {
				if (st.linked) snprintf(a, sizeof a, "Linked with %d other %s", st.linked, st.linked == 1 ? "copy" : "copies");
				else if (st.silent) snprintf(a, sizeof a, "Found %d other %s, no answer yet", st.silent, st.silent == 1 ? "player" : "players");
				else snprintf(a, sizeof a, "Looking for other players");
				snprintf(b, sizeof b, "%d %s open%s", st.rooms_heard + st.rooms_mine, st.rooms_heard + st.rooms_mine == 1 ? "room" : "rooms", st.rooms_mine ? " (yours among them)" : "");
				if (!st.port) snprintf(c2, sizeof c2, "Your network only (online_overlay is off)");
				else if (st.pub[0]) snprintf(c2, sizeof c2, "On the internet as %s (%d DHT nodes)", st.pub, st.dht_nodes);
				else snprintf(c2, sizeof c2, st.dht_nodes ? "Reaching the internet (%d DHT nodes)" : "Reaching the internet", st.dht_nodes);
			}
			const char *why = nullptr;   /* what stands in the way, and what helps */
			if (st.clash) why = "Another player in this game has your online name: you get two digits after it from the next start.";
			else if (st.started && !st.linked && st.nat == 2) why = "Your internet provider or router gives each connection another port, so others can't reach you directly. It works when your friend's port is open (Open a port, below, on their PC), or when you both join one VPN and type Friend's address.";
			else if (st.started && !st.linked && st.silent) why = "Someone in your group is listed, but nothing comes back. They may have just quit, or their network keeps you out: turn on Open a port, below, on both PCs, or type Friend's address.";
			gl::row("Online now", why);
			ImGui::TextUnformatted(a); if (b[0]) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextUnformatted(b); ImGui::TextUnformatted(c2); ImGui::PopStyleColor(); }
		}
		static char oid[32], srv[128]; static int loaded;
		if (!loaded) { loaded = 1; settings_str("online_id", "", oid, sizeof oid); for (const char *tag : {"nva_", "ntv_", "nativ_", "ativ_"}) if (!strncasecmp(oid, tag, strlen(tag))) { memmove(oid, oid + strlen(tag), strlen(oid) - strlen(tag) + 1); break; } oid[10] = 0; settings_str("private_server", "", srv, sizeof srv); }
		gl::row("Online name", "Others see nva_ and your name: up to 10 letters, digits, '-' or '_'. Empty: a tag of your own. Applies the next time the game starts.");
		{	ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("nva_"); ImGui::SameLine(0, 0);
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##oid", oid, 11);
			int ok = 1, n = (int)strlen(oid);
			for (int i = 0; i < n; i++) if (!isalnum((unsigned char)oid[i]) && oid[i] != '-' && oid[i] != '_') ok = 0;
			if (ImGui::IsItemDeactivatedAfterEdit() && ok) { settings_set_str("online_id", oid); settings_save(); }
			if (!ok) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextUnformatted("Not saved: letters, digits, '-' or '_' only"); ImGui::PopStyleColor(); }
		}
		if (online_set || online_now) {
			gl::row("Open a port", "Asks your router (UPnP) to let other players in while the game runs, and closes the port when you quit. It helps when a friend can't reach you. Some routers and most mobile internet can't do it.");
			bool up = settings_int("online_upnp", 0) != 0; if (gl::toggle("upnp", &up)) { settings_set_int("online_upnp", up ? 1 : 0); settings_save(); }
			OnlineStatus us; online_status(&us);
			const char *u = !up || !online_now ? nullptr : us.upnp == 2 ? "Open" : us.upnp == 1 ? "Asking the router" : us.upnp < 0 ? "The router didn't open one" : "Asked for when you next go online";
			if (u) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextUnformatted(u); ImGui::PopStyleColor(); }
		}
		if (game_option("adhoc")) {   /* (a game whose multiplayer is ad hoc: net.c's party code) */
			static char pc[33]; static int pc_loaded;
			if (!pc_loaded) { pc_loaded = 1; settings_str("party_code", "", pc, sizeof pc); }
			gl::row("Play with", "Nova Recomp: other copies of this game on your network and online (the party code below). Vita3K: copies of this game in the Vita3K emulator on your network (and copies here set the same way). Applies the next time the game starts.");
			{ static const char *const names[2] = {"Nova Recomp##aw", "Vita3K##aw"}; char aw[16]; settings_str("adhoc_with", "", aw, sizeof aw);
			  int v = !strcasecmp(aw, "vita3k"); if (gl::choice(names, 2, &v)) { settings_set_str("adhoc_with", v ? "vita3k" : ""); settings_save(); } }
			gl::row("Party code", "Empty: you meet every player online in this game, and the game lists all their parties. A code: you meet only the players who type the same code (your friends); capitals and spaces don't matter. Applies when you next go to the multiplayer counter.");
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##pcode", pc, sizeof pc);
			if (ImGui::IsItemDeactivatedAfterEdit()) { settings_set_str("party_code", pc); settings_save(); }
			static char fa[128]; static int fa_loaded;
			if (!fa_loaded) { fa_loaded = 1; settings_str("online_peers", "", fa, sizeof fa); }
			gl::row("Friend's address", "Only when you don't find each other. The address your friend's PC has in a VPN you both joined (Tailscale, ZeroTier, Radmin), or their internet address when their port is open. The party code must match too. Applies when you next go to the multiplayer counter.");
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##paddr", fa, sizeof fa);
			if (ImGui::IsItemDeactivatedAfterEdit()) { settings_set_str("online_peers", fa); settings_save(); }
		}
		if (game_option("private_server")) {   /* (a game whose online needs its makers' servers) */
			gl::row("Private server", "The community server that stands in for the game's own (host, or host:port). Empty: the game's own, long offline.");
			ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputText("##srv", srv, sizeof srv); if (ImGui::IsItemDeactivatedAfterEdit()) { settings_set_str("private_server", srv); settings_save(); }
		}
	}
	gl::rows_end();
}
extern "C" int camera_light(void); extern "C" void camera_light_set(int on);
static void section_label(const char *s) { gl::group(s); }
static void reference_table(const char *id, int (*count)(void), void (*row)(int, const char **, const char **, const char **)) {
	if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) return;
	ImGui::TableSetupColumn("Action"); ImGui::TableSetupColumn("Keyboard and mouse"); ImGui::TableSetupColumn("Controller");
	ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
	for (int i = 0, n = count(); i < n; i++) {
		const char *a, *k, *p; row(i, &a, &k, &p);
		ImGui::TableNextRow();
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", a);
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", k);
		ImGui::TableNextColumn(); ImGui::TextWrapped("%s", p);
	}
	ImGui::EndTable();
}
static int shortcuts_count(void) { return (int)(sizeof g_shortcuts / sizeof g_shortcuts[0]) - (window_test_keys() ? 0 : SHORTCUTS_TEST); }
static void shortcuts_row(int i, const char **a, const char **k, const char **p) { *a = g_shortcuts[i][0]; *k = g_shortcuts[i][1]; *p = g_shortcuts[i][2]; }
static void page_controls(void) {
	prefs_load();
	section_label("Input");
	if (gl::rows_begin("input")) {
		gl::row("Play with", window_kbm_active() ? "Keyboard and mouse in use. Hold Alt (Option) to free the cursor -- it is then the touch screen."
		                                          : "Controller in use. Automatic follows the last device you touch.");
		{	static const char *const ids[3] = {"auto", "pad", "kbm"}, *const names[3] = {"Automatic##in", "Controller##in", "Keyboard & mouse##in"};
			char cur[8]; settings_str("input_mode", "auto", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (gl::choice(names, 3, &v)) { settings_set_str("input_mode", ids[v]); settings_save(); }
		}
		gl::row("Mouse look", window_pc_layout() ? "The mouse turns the camera exactly; its buttons are the PC keys' weapon actions and lock-on (PC keys below). Outside the field it is a pointer in the menus."
		                                         : "The mouse turns the camera and aims; left button R, right button L.");
		{ bool look = settings_int("mouse_look", 1) != 0; if (gl::toggle("ml", &look)) { settings_set_int("mouse_look", look ? 1 : 0); settings_save(); } }
		gl::row("Mouse aim", "Direct: the game turns exactly as far as the mouse moves (games with direct aim; the others use Stick by themselves). Stick: the mouse moves the right stick. F8 switches.");
		{ static const char *const names[2] = {"Direct##ma", "Stick##ma"}; int v = window_raw_look() ? 0 : 1; if (gl::choice(names, 2, &v)) window_set_raw_look(v == 0); }
		gl::row("Mouse sensitivity");
		{ static float sens = -1; if (sens < 0) sens = (float)settings_float("mouse_sens", 1.0); ImGui::SetNextItemWidth(-FLT_MIN);
		  if (gl::slider("##ms", &sens, 0.1f, 5.0f, "%.2f×", ImGuiSliderFlags_Logarithmic)) { settings_set_float("mouse_sens", sens); settings_save(); } }
		gl::row("Invert vertical look");
		{ bool inv = settings_int("mouse_invert", 0) != 0; if (gl::toggle("mi", &inv)) { settings_set_int("mouse_invert", inv ? 1 : 0); settings_save(); } }
		gl::row("L and R buttons", window_ext_offered ? "The shoulder pair that is the game's L and R. The other pair is the item palette layer and the weapon wheel (Controller layout: Recommended), L2 and R2 (Vita TV) or the touch cursor (Classic)."
		                                              : "The shoulder pair that is the game's L and R (aim and fire in a shooter). The other pair holds the touch cursor, or is L2 and R2 in a PS TV layout.");
		{ static const char *const names[2] = {"Triggers (L2 / R2)##sb", "Bumpers (L1 / R1)##sb"}; char cur[16]; int v = !strcmp(settings_str("shoulder_buttons", "triggers", cur, sizeof cur), "bumpers");
		  if (gl::choice(names, 2, &v)) { settings_set_str("shoulder_buttons", v ? "bumpers" : "triggers"); settings_save(); } }
		if (game_option("confirm_button")) {   /* (a Japanese game's menus confirm with Circle: the hooks trade its confirm and back actions) */
			gl::row("Confirm button", "The button that confirms in the game's menus and prompts; the other goes back. Gameplay keeps the buttons the game's own Button Settings give it.");
			static const char *const ids[2] = {"circle", "cross"}, *const names[2] = {"Circle / B (the game's own)##cb", "Cross / A##cb"};
			char cur[16]; settings_str("confirm_button", "circle", cur, sizeof cur);
			int v = !strcmp(cur, "cross");
			if (gl::choice(names, 2, &v)) { settings_set_str("confirm_button", ids[v]); settings_save(); }
		}
		if (game_option("button_icons")) {
			gl::row("Button pictures", "The buttons the game shows. Automatic: your keys with keyboard and mouse, your controller's own with a controller.");
			static const char *const ids[3] = {"auto", "ps", "xbox"}, *const names[3] = {"Automatic##bi", "PlayStation##bi", "Xbox##bi"};
			char cur[8]; settings_str("button_icons", "auto", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (gl::choice(names, 3, &v)) { settings_set_str("button_icons", ids[v]); settings_save(); }
		}
		if (window_item_cursor_offered) {   /* (Phantasy Star Nova: its L also steps a cursor down the item palette; packs/PCSG00351/hooks.c) */
			gl::row("Item cursor", "Own button (the default): L only locks on, and the Item cursor key, the mouse wheel (Classic keyboard layout) or a controller's left stick click (Classic controller layout) moves the cursor on the item palette. With L: L does both, as the game has it. The PC and Recommended layouts use the slots directly and need no cursor.");
			static const char *const ids[2] = {"l", "own"}, *const names[2] = {"With L (the game's own)##ic", "Own button##ic"};
			char cur[8]; settings_str("item_cursor", "own", cur, sizeof cur);
			int v = !strcmp(cur, "own");
			if (gl::choice(names, 2, &v)) { settings_set_str("item_cursor", ids[v]); settings_save(); }
		}
		if (window_ext_offered) {   /* (Phantasy Star Nova: the PC keyboard layout, window.c pc_down; packs/PCSG00351/pcplay.c) */
			gl::row("Keyboard layout", "PC: the mouse turns the camera exactly; left / right button, Q / E (and mouse buttons 4 / 5) the four weapon actions, Left Shift dodge, F talk, middle button lock-on (the wheel switches targets, else turns the item palette's page), R next page, V centre the camera, Tab weapon wheel, G autorun, Esc menu; 1-0 the item slots, Left Ctrl the view, M the radar. In menus W A S D move, Q / E change tabs, Enter or a click confirms, Esc or a right click goes back. Classic: the keys of the earlier betas (keys for the Vita's buttons, left mouse R, right mouse L).");
			static const char *const ids[2] = {"pc", "classic"}, *const names[2] = {"PC##kl", "Classic##kl"};
			char cur[16]; settings_str("kb_layout", "pc", cur, sizeof cur);
			int v = !strcmp(cur, "classic");
			if (gl::choice(names, 2, &v)) { settings_set_str("kb_layout", ids[v]); settings_save(); }
		}
		if (window_wheel_request) {   /* (Phantasy Star Nova: packs/PCSG00351/wheel.c reads it as the wheel opens) */
			gl::row("Pause while the weapon wheel is open", "Playing alone, the game waits while you choose a weapon set. Off: it runs on. Co-op never pauses.");
			bool on = settings_int("wheel_pause", 1) != 0; if (gl::toggle("wp", &on)) { settings_set_int("wheel_pause", on ? 1 : 0); settings_save(); }
		}
		if (window_ext_offered) {   /* (Phantasy Star Nova: its PS TV buttons; packs/PCSG00351/hooks.c psn_cursor_pad, window.c window_ext_buttons) */
			gl::row("Controller layout", "Recommended: hold LB for the item palette -- Y, B, A, X, the D-pad and the stick clicks use its slots (hold to charge); RB with LB held turns its page. The left stick click switches the radar. In menus LB and RB are L and R. Classic: LB and RB hold the touch cursor, the left stick click moves the item cursor. Vita TV: the game's own layout for a PlayStation TV: LB shows and steps the item cursor, RB uses the item under it, the left stick click switches the radar. In every layout the right stick click switches the view.");
			static const char *const ids[3] = {"recommended", "classic", "vitatv"}, *const names[3] = {"Recommended##pl", "Classic##pl", "Vita TV##pl"};
			char cur[16]; settings_str("pad_layout", "recommended", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (gl::choice(names, 3, &v)) { settings_set_str("pad_layout", ids[v]); settings_save(); }
		}
		gl::row("Touch cursor speed", "Hold the shoulder pair that isn't L and R, and move a stick: the cursor is a finger on the touch screen (Cross, L or R presses). Move both sticks for two fingers.");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##tcs", &P.tcs, 0.25f, 3.0f, "%.2f×")) set_tcs(P.tcs);
		gl::row("Stick dead zone", "How far a stick moves before the game sees it. 0% is the game's own; raise it for a worn stick that drifts.");
		{	float dz = (float)settings_float("stick_deadzone", 0.0) * 100.0f;
			if (gl::slider("##sdz", &dz, 0.0f, 40.0f, "%.0f%%")) { settings_set_float("stick_deadzone", dz / 100.0f); settings_save(); }
		}
		gl::rows_end();
	}
	section_label("Motion");
	if (gl::rows_begin("motion")) {
		gl::row("Gyro", window_gyro_present() ? "This controller has one: it stands in for the Vita's motion sensor." : "This controller has no gyro. Tilt sections use the keys or the left stick.");
		{ bool on = P.gyro != 0; if (gl::toggle("gy", &on)) set_gyro(on); }
		gl::row("A level controller is a Vita held", "Upright, as in your hands, or flat on a table.");
		{ static const char *const names[2] = {"Upright##gp", "Flat##gp"}; int v = P.gyro_flat ? 1 : 0; if (gl::choice(names, 2, &v)) set_gyro_pose(v); }
		gl::row("Gyro sensitivity");
		ImGui::SetNextItemWidth(-FLT_MIN); if (gl::slider("##gs", &P.gyro_sens, 0.25f, 3.0f, "%.2f×")) set_gyro_sens(P.gyro_sens);
		gl::row("Recentre", "Makes the way the controller points now the centre. R3 does the same.");
		if (ImGui::Button("Recentre the gyro")) motion_recenter();
		gl::row("Rear camera", "What the Vita's camera sees -- Uncharted's parchment puzzles want a light. F7 switches the lamp.");
		{	static const char *const ids[3] = {"light", "webcam", "dark"}, *const names[3] = {"A lamp##cam", "This computer's camera##cam", "Darkness##cam"};
			char cur[16]; settings_str("camera", "light", cur, sizeof cur);
			int v = 0; for (int i = 0; i < 3; i++) if (!strcmp(cur, ids[i])) v = i;
			if (gl::choice(names, 3, &v)) { settings_set_str("camera", ids[v]); settings_save(); }
			if (v == 0) {   /* Keep the lamp controls inside the settings column. */
				bool lit = camera_light() != 0;
				ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Lamp"); ImGui::SameLine();
				if (gl::toggle("lamp", &lit)) camera_light_set(lit ? 1 : 0);
			}
		}
		gl::rows_end();
	}
	section_label("Keys");
	if (ImGui::BeginTable("kbbinds", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("Action"); ImGui::TableSetupColumn("Key"); ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
		for (int i = 0, n = window_kb_count(); i < n; i++) {
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(window_kb_label(i));
			ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding();
			const char *k = window_kb_key_name(i);
			if (g_rebind == i) ImGui::TextColored(gl::L().title, "Press a key…"); else ui::chip(k && *k ? k : "none", gl::L().text);
			ImGui::TableNextColumn(); ImGui::PushID(i); if (ImGui::Button("Change")) g_rebind = i; ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (ImGui::Button("Reset keys to the defaults")) { window_kb_reset(); g_rebind = -1; }
	if (window_ext_offered) {   /* (the PC keyboard layout's own keys, while you play: window.c pc_acts) */
		section_label("PC keys (Keyboard layout: PC)");
		ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextWrapped("While you play. A key or a mouse button: click Change, then press the key or click the button. Backspace clears it. Menus keep W A S D, Q / E, Enter, Esc, F, R and Tab."); ImGui::PopStyleColor();
		if (ImGui::BeginTable("pcbinds", 5, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
			ImGui::TableSetupColumn("Action"); ImGui::TableSetupColumn("Key"); ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("Second"); ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
			ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
			for (int i = 0, n = window_pc_count(); i < n; i++) {
				ImGui::TableNextRow();
				ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(window_pc_label(i));
				for (int slot = 0; slot < 2; slot++) {
					ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding();
					const char *k = window_pc_key_name(i, slot);
					if (g_pc_rebind == i * 2 + slot) ImGui::TextColored(gl::L().title, "Press a key or click…"); else ui::chip(k && *k ? k : "none", gl::L().text);
					ImGui::TableNextColumn(); ImGui::PushID(1000 + i * 2 + slot); if (ImGui::Button("Change")) { g_pc_rebind = i * 2 + slot; g_pc_mouse_up = !ImGui::IsAnyMouseDown(); g_rebind = -1; }   /* (a button fires as it is let go: the next click is the binding) */ ImGui::PopID();
				}
			}
			ImGui::EndTable();
		}
		if (ImGui::Button("Reset PC keys to the defaults")) { window_pc_reset(); g_pc_rebind = -1; }
	}
	section_label(window_ext_offered ? "The game's controls (Classic layouts)" : "The game's controls");
	reference_table("controls", window_controls_count, window_controls_row);
	section_label("Shortcuts");
	reference_table("shortcuts", shortcuts_count, shortcuts_row);
}
static void page_help(void) {
	section_label("Shortcuts");
	reference_table("shortcuts", shortcuts_count, shortcuts_row);
	if (gl::rows_begin("testkeys")) {
		gl::row("Test keys", "F12 saves everything a frame draws, F5 marks the log. Turn them on only when someone who helps you with a fault asks for them.");
		bool on = window_test_keys() != 0; if (gl::toggle("testkeys", &on)) { settings_set_int("test_keys", on ? 1 : 0); settings_save(); }
		gl::rows_end();
	}
	section_label("About");
	{	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.2f));
		ImVec2 p = ImGui::GetCursorScreenPos(); const float h = ImGui::GetFontSize() * 1.5f;
		ImGui::Dummy(ImVec2(ui::wordmark(ImGui::GetWindowDrawList(), p, h), h));
	}
	ImGui::TextWrapped("Phantasy Star Nova Recomp: the PS Vita game, statically recompiled to native code, running on this computer's own CPU and GPU.");
	const char *title = std::getenv("RECOMP_TITLE");
	int v = SDL_GetVersion();
	ImGui::TextDisabled("%s  ·  Dear ImGui %s  ·  SDL %d.%d.%d", title && *title ? title : "unknown title", IMGUI_VERSION, SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v), SDL_VERSIONNUM_MICRO(v));
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
	gl::muted_wrapped("The menu bar: move the mouse to the top edge of the window (or tap the tab there). This menu: F10, or the PS button; the game pauses while it's up, except in co-op.");
}

/* ---- the Saves page (save_backups.c has the why): copies of the game's own save, kept outside the game, to get back to
 * a place. Back up after the game saves; Restore puts a copy in place of the save (the one it replaces backed up first),
 * and the game plays it once it loads it. Restore and Delete ask first. Rescanned each time the page is opened. */
#define BACKUP_MAX 64
static SaveBackup g_bk[BACKUP_MAX], g_bk_cur;
static int g_nbk = -1, g_bk_have;             /* g_nbk -1: scan on the page's next frame */
static char g_bk_msg[512]; static bool g_bk_err;
static char g_bk_label[48];
static int g_bk_ask = -1, g_bk_ask_op;         /* the backup a Restore (op 1) or Delete (op 2) waits to confirm */
static void backups_rescan(void) { g_bk_have = save_backups_current(&g_bk_cur); g_nbk = save_backups_list(g_bk, BACKUP_MAX); }
static void save_words(const SaveBackup &b) {   /* the game's own words for a save (its slot's subtitle and detail), and when it saved */
	const bool en = nova_title() && nova_save_english();
	const auto subtitle = nova_save_subtitle(b.subtitle, en);
	ImGui::TextUnformatted(!subtitle.empty() ? subtitle.c_str() : b.title[0] ? b.title : "(the game gave no description)");
	char t[400]; t[0] = 0;
	if (b.detail[0]) std::snprintf(t, sizeof t, "%s", nova_save_detail(b.detail, en).c_str());
	if (b.year) { size_t k = std::strlen(t); std::snprintf(t + k, sizeof t - k, "%ssaved %04d-%02d-%02d %02d:%02d", k ? "  ·  " : "", b.year, b.month, b.day, b.hour, b.minute); }
	if (t[0]) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TextWrapped("%s", t); ImGui::PopStyleColor(); }
}
/* ---- Import a Vita save (save_import.c has the why): a save exported decrypted on the Vita (VitaShell's Open decrypted,
 * Vita Save Manager, Apollo), as its folder or a ZIP. Chosen with the system's file dialog (or a pasted path), checked
 * at once, then imported after a confirmation: the current save is backed up first. SDL calls the dialog's callback on
 * its own thread, so the path is handed over under a mutex and picked up by the next frame. */
static std::mutex g_imp_lock;
static char g_imp_picked[1024]; static bool g_imp_new;   /* (under g_imp_lock) */
static char g_imp_path[1024], g_imp_msg[512];
static int g_imp_state;          /* 0 nothing chosen, 1 checked and importable, -1 checked and refused */
static bool g_imp_ask;
static SaveImportInfo g_imp_info;
static void SDLCALL imp_dialog_done(void *, const char *const *files, int) {
	if (!files || !files[0]) return;   /* (canceled, or an error) */
	std::lock_guard<std::mutex> g(g_imp_lock);
	std::snprintf(g_imp_picked, sizeof g_imp_picked, "%s", files[0]); g_imp_new = true;
}
static void imp_check(void) {
	g_imp_state = save_import_check(g_imp_path, &g_imp_info, g_imp_msg, sizeof g_imp_msg) == 0 ? 1 : -1;
}
static void import_section(void) {
	const float em = ImGui::GetFontSize();
	{ std::lock_guard<std::mutex> g(g_imp_lock); if (g_imp_new) { g_imp_new = false; std::snprintf(g_imp_path, sizeof g_imp_path, "%s", g_imp_picked); imp_check(); } }
	section_label("Import a PS Vita save");
	gl::muted_wrapped("Bring your Phantasy Star Nova save over from a PS Vita. On the Vita, export the save decrypted (VitaShell: go to "
	                  "ux0:user/00/savedata, select PCSG00351, Triangle, Open decrypted, then copy the folder to the PC; or a decrypted "
	                  "backup from Vita Save Manager or Apollo Save Tool). Choose that folder or a ZIP of it here.");
	if (gl::rows_begin("saveimport")) {
		gl::row("Exported save");
		if (ImGui::Button("Choose folder...")) SDL_ShowOpenFolderDialog(imp_dialog_done, nullptr, g_window, nullptr, false);
		ImGui::SameLine();
		if (ImGui::Button("Choose ZIP...")) { static const SDL_DialogFileFilter zip[] = {{"ZIP files", "zip"}}; SDL_ShowOpenFileDialog(imp_dialog_done, nullptr, g_window, zip, 1, nullptr, false); }
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::InputTextWithHint("##imppath", "or paste the folder's path", g_imp_path, sizeof g_imp_path, ImGuiInputTextFlags_EnterReturnsTrue)) imp_check();
		if (ImGui::IsItemDeactivatedAfterEdit()) imp_check();
		if (g_imp_state) {
			ImGui::PushStyleColor(ImGuiCol_Text, g_imp_state > 0 ? gl::L().title : gl::L().red); ImGui::TextWrapped("%s", g_imp_msg); ImGui::PopStyleColor();
			if (g_imp_state > 0) {
				const bool en = nova_title() && nova_save_english();
				for (int i = 0; i < 3; i++) if ((g_imp_info.slots >> i) & 1) {
					const auto sub = nova_save_subtitle(g_imp_info.subtitle[i], en);
					ImGui::BulletText("Slot %d: %s", i + 1, !sub.empty() ? sub.c_str() : "(no description)");
				}
				if (gl::primary_button("Import")) g_imp_ask = true;
			}
		}
		gl::rows_end();
	}
	if (g_imp_ask && g_imp_state > 0) {
		if (!ImGui::IsPopupOpen("##impask")) ImGui::OpenPopup("##impask");
		ImGui::SetNextWindowSize(ImVec2(em * 26, 0));
		if (ImGui::BeginPopupModal("##impask", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
			gl::card_title("Import this Vita save?", em * 1.15f);
			gl::muted_wrapped("It replaces the game's save now, which is backed up first (you can restore it from the list below). "
			                  "Then quit and start the game again, and load it with Continue.");
			ImGui::Dummy(ImVec2(0, em * 0.3f));
			if (gl::primary_button("Import")) {
				const int rc = save_import_vita(g_imp_path, g_bk_msg, sizeof g_bk_msg);
				g_bk_err = rc != 0; g_imp_state = 0; g_imp_path[0] = 0;
				g_imp_ask = false; ImGui::CloseCurrentPopup(); backups_rescan();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) { g_imp_ask = false; ImGui::CloseCurrentPopup(); }
			ImGui::EndPopup();
		}
	} else g_imp_ask = false;
}
static void page_saves(void) {
	const float em = ImGui::GetFontSize();
	{ static int last = -10; const int f = ImGui::GetFrameCount(); if (f != last + 1) g_nbk = -1; last = f; }   /* not drawn last frame (the page or the menu just opened): scan again */
	if (g_nbk < 0) backups_rescan();
	/* Put the actions and current save above the backup history. */
	gl::muted_wrapped("Create a copy of your current game saves. Restoring a backup first copies the saves it replaces.");
	const bool busy = g_together;   /* (the game runs on behind the menu, and may be writing its save) */
	if (busy) gl::muted_wrapped("Not while you play with others: the game runs on behind this menu and may be saving. Leave the party first.");
	ImGui::BeginDisabled(busy);
	if (gl::rows_begin("savenow")) {
		gl::row("Current save");
		if (g_bk_have) save_words(g_bk_cur); else ImGui::TextDisabled("No save yet");
		gl::row("New backup");
		const float button = ImGui::CalcTextSize("Back up").x + ImGui::GetStyle().FramePadding.x * 2;
		const float input = ImGui::GetContentRegionAvail().x - button - ImGui::GetStyle().ItemSpacing.x;
		ImGui::SetNextItemWidth(input >= em * 8 ? input : -FLT_MIN);
		ImGui::InputTextWithHint("##bklabel", "Backup name (optional)", g_bk_label, sizeof g_bk_label);
		if (input >= em * 8) ImGui::SameLine();
		ImGui::BeginDisabled(!g_bk_have);
		if (gl::primary_button("Back up")) { g_bk_err = save_backups_create(g_bk_label, g_bk_msg, sizeof g_bk_msg) != 0; if (!g_bk_err) g_bk_label[0] = 0; backups_rescan(); }
		ImGui::EndDisabled();
		gl::rows_end();
	}
	import_section();
	section_label("Backups");
	if (g_nbk == 0) ImGui::TextDisabled("None yet");
	else if (ImGui::BeginTable("backups", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
		ImGui::TableSetupColumn("Backup", ImGuiTableColumnFlags_WidthStretch, 1.0f); ImGui::TableSetupColumn("The game's save", ImGuiTableColumnFlags_WidthStretch, 1.3f);
		ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
		ImGui::PushStyleColor(ImGuiCol_Text, gl::L().muted); ImGui::TableHeadersRow(); ImGui::PopStyleColor();
		for (int i = 0; i < g_nbk; i++) {
			ImGui::PushID(i);
			ImGui::TableNextRow();
			ImGui::TableNextColumn(); ImGui::TextWrapped("%s", g_bk[i].name);
			ImGui::TableNextColumn(); save_words(g_bk[i]);
			ImGui::TableNextColumn();
			if (ImGui::Button("Restore")) { g_bk_ask = i; g_bk_ask_op = 1; }
			ImGui::SameLine(); ImGui::PushStyleColor(ImGuiCol_Text, gl::L().red); if (ImGui::Button("Delete")) { g_bk_ask = i; g_bk_ask_op = 2; } ImGui::PopStyleColor();
			ImGui::PopID();
		}
		ImGui::EndTable();
	}
	if (g_bk_msg[0]) { ImGui::Dummy(ImVec2(0, em * 0.3f)); ImGui::PushStyleColor(ImGuiCol_Text, g_bk_err ? gl::L().red : gl::L().title); ImGui::TextWrapped("%s", g_bk_msg); ImGui::PopStyleColor(); }
	if (g_nbk > 0) {
		char path[1024]; save_backups_dir(path, sizeof path);
		ImGui::Dummy(ImVec2(0, em * 0.3f));
		ImGui::TextDisabled("Backup folder");
		gl::muted_wrapped(path);
	}
	if (g_bk_ask >= 0 && g_bk_ask < g_nbk) {   /* the confirmation, a modal over the menu */
		if (!ImGui::IsPopupOpen("##bkask")) ImGui::OpenPopup("##bkask");
		ImGui::SetNextWindowSize(ImVec2(em * 26, 0));
		if (ImGui::BeginPopupModal("##bkask", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
			const SaveBackup &b = g_bk[g_bk_ask];
			gl::card_title(g_bk_ask_op == 1 ? "Restore this backup?" : "Delete this backup?", em * 1.15f);
			ImGui::TextWrapped("%s", b.name); save_words(b);
			ImGui::Dummy(ImVec2(0, em * 0.3f));
			gl::muted_wrapped(g_bk_ask_op == 1 ? "It takes the place of the game's save now, which is backed up first. Then load it in the game."
			                                   : "This backup's files are removed. It can't be undone.");
			ImGui::Dummy(ImVec2(0, em * 0.3f));
			if (gl::primary_button(g_bk_ask_op == 1 ? "Restore" : "Delete")) {
				char name[128]; std::snprintf(name, sizeof name, "%s", b.name);
				g_bk_err = (g_bk_ask_op == 1 ? save_backups_restore(name, g_bk_msg, sizeof g_bk_msg) : save_backups_delete(name, g_bk_msg, sizeof g_bk_msg)) != 0;
				g_bk_ask = -1; ImGui::CloseCurrentPopup(); backups_rescan();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) { g_bk_ask = -1; ImGui::CloseCurrentPopup(); }
			ImGui::EndPopup();
		}
	} else g_bk_ask = -1;
	ImGui::EndDisabled();
}

/* ---- the full menu (build_ui): a panel over the paused, dimmed game -- the game's name and a Paused chip, the
 * sections down the side, the page, and Resume / Capture / Quit at the foot */
enum { TAB_DISPLAY, TAB_GRAPHICS, TAB_CONTROLS, TAB_AUDIO, TAB_GAME, TAB_SAVES, TAB_PERF, TAB_HELP, TAB_N };
static const char *const g_tab_names[TAB_N] = {"Display", "Graphics", "Controls", "Audio", "Game", "Saves", "Performance", "Help"};
static const char *const g_tab_subtitles[TAB_N] = {"Display settings", "Graphics settings", "Control settings", "Audio settings", "Game settings", "Save data", "Performance", "Help"};
static const char *const g_tab_help[TAB_N] = {   /* the description box with nothing under the pointer or the focus */
	"The window, the screen and how the picture fits it. Point at a setting, or move to it, to read what it does.",
	"Pick a preset, or change any setting by hand. The GPU line shows what the resolution costs on this PC.",
	"Keyboard, mouse and controller.", "The game's sound.", "The game's own options.",
	"Copies of the game's save, kept outside the game, and saves from a real Vita.", "What the game costs on this PC, live.",
	"Shortcuts, and what this is."};
static int g_select_tab = -1;   /* the bar asked for this page (open_page): selected on the menu's next frame, then -1 */
static int g_section = TAB_DISPLAY;
static void open_page(int tab) { g_select_tab = tab; overlay_open(); }

/* Size host panels from the usable viewport, including short
 * windows and fullscreen. The game renders its own UI at its usual scale. */
static float menu_k(void) { const float k = (float)settings_float("menu_size", 1.0); return k < 0.7f ? 0.7f : k > 1.5f ? 1.5f : k; }   /* settings "menu_size" (the Display page) */
static float panel_scale(float width, float height) {   /* times settings "menu_size" (0.85 small, 1 automatic, 1.2 large: the Display page) */
	return fmaxf(0.78f, fminf(1.55f, fminf(width / 960.0f, height / 544.0f))) * menu_k();
}
struct PanelStyle {
	explicit PanelStyle(float scale) {
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * scale, 16 * scale));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(11 * scale, 6 * scale));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10 * scale, 8 * scale));
		ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6 * scale);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12 * scale);
		ImGui::PushFont(nullptr, 15 * scale);
	}
	~PanelStyle() {
		ImGui::PopFont();
		ImGui::PopStyleVar(5);
	}
};

static void build_ui(void) {
	ImGuiIO &io = ImGui::GetIO();
	const float W = io.DisplaySize.x, H = io.DisplaySize.y, s = panel_scale(W, H);
	const gl::Look &L = gl::L();
	if (g_select_tab >= 0) { g_section = g_select_tab; g_select_tab = -1; }
	/* the game behind, dimmed, darker towards the bottom (the strip sits there) */
	{	ImDrawList *bg = ImGui::GetBackgroundDrawList();
		bg->AddRectFilled(ImVec2(0, 0), io.DisplaySize, gl::col(L.dim));
		bg->AddRectFilledMultiColor(ImVec2(0, H * 0.55f), io.DisplaySize, gl::col(L.dim, 0), gl::col(L.dim, 0), gl::col(L.dim, 0.8f), gl::col(L.dim, 0.8f));
	}
	ImGui::SetNextWindowPos(ImVec2(0, 0)); ImGui::SetNextWindowSize(io.DisplaySize);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0)); ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
	ImGui::Begin("##menu", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollWithMouse);
	ImGui::PopStyleVar(2);
	const float fs = (g_menu_font ? 18.0f : 15.0f) * s;
	ImGui::PushFont(g_menu_font, fs);
	const int ncol = gl::push_colors();
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * s, 5 * s)); ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * s, 5 * s));
	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(9 * s, 3 * s)); ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
	ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0); ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 7 * s); ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0);
	ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0); ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImDrawList *dl = ImGui::GetWindowDrawList();
	const float m = 14 * s, gap = 12 * s;

	/* the title tab, top left: "Options" over the section in small capitals; the game and PAUSED (or, in co-op, that it isn't) top right */
	const char *name = std::getenv("RECOMP_GAME_NAME");
	if (!name || !*name) name = nova_title() ? "Phantasy Star Nova" : std::getenv("RECOMP_TITLE");
	if (!name || !*name) name = "Phantasy Star Nova Recomp";
	const float tab_h = 56 * s, tab_w = fminf(W * 0.5f, 470 * s);
	dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(tab_w, tab_h), gl::col(L.band_b, 0.95f), gl::col(L.band_b, 0.0f), gl::col(L.band_b, 0.0f), gl::col(L.band_b, 0.95f));
	dl->AddLine(ImVec2(0, tab_h), ImVec2(tab_w, tab_h), gl::col(L.rim_lit));
	dl->AddRectFilledMultiColor(ImVec2(tab_w, 0), ImVec2(W, 22 * s), gl::col(L.band_b, 0.5f), gl::col(L.band_b, 0.15f), gl::col(L.band_b, 0.15f), gl::col(L.band_b, 0.5f));
	dl->AddLine(ImVec2(tab_w, 22 * s), ImVec2(W, 22 * s), gl::col(L.rim));
	{	const float ix = m, iy = tab_h * 0.5f, k = 9 * s;   /* the menu mark: three rails with stops, as the game's title icons */
		for (int i = -1; i <= 1; i++) { dl->AddLine(ImVec2(ix, iy + i * k), ImVec2(ix + 30 * s, iy + i * k), gl::col(L.title), 1.6f * s);
			const float sx = ix + (i == -1 ? 8 : i == 0 ? 20 : 12) * s; dl->AddLine(ImVec2(sx, iy + i * k - 4 * s), ImVec2(sx, iy + i * k + 4 * s), gl::col(L.title), 3.0f * s); }
		dl->AddText(nullptr, fs * 1.75f, ImVec2(ix + 42 * s, 2 * s), gl::col(L.title), "Options");
		char up[64]; size_t n = 0; for (const char *q = g_tab_subtitles[g_section]; *q && n < sizeof up - 1; q++) up[n++] = (char)((*q >= 'a' && *q <= 'z') ? *q - 32 : *q); up[n] = 0;
		dl->AddText(nullptr, fs * 0.72f, ImVec2(ix + 44 * s, 2 * s + fs * 1.75f - 2 * s), gl::col(L.subtitle), up);
		const ImVec2 ns = ImGui::CalcTextSize(name);
		dl->AddText(ImVec2(W - m - ns.x, 26 * s + (tab_h - 26 * s - ns.y) * 0.5f), gl::col(L.text), name);
		const float ps = fs * 0.72f; const char *state = g_together ? "ONLINE, NOT PAUSED" : "PAUSED"; const ImVec2 pz = ImGui::GetFont()->CalcTextSizeA(ps, FLT_MAX, 0, state);
		dl->AddText(nullptr, ps, ImVec2(W - m - ns.x - fs - pz.x, 26 * s + (tab_h - 26 * s - pz.y) * 0.5f), gl::col(g_together ? L.title : L.subtitle), state);
	}

	/* L1 / R1 (or Ctrl+Tab, Ctrl+Shift+Tab) step the sections from anywhere; the new page's first row takes the focus */
	static bool focus_page; static ImGuiID page_id; static int show_mark;   /* show_mark: frames the mark is made to show in (the focus alone shows none) */
	/* a mouse click takes over from the pad or the keys: what they had hold of is let go (a name being typed is not) */
	if ((ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)) && GImGui->ActiveId && GImGui->ActiveIdSource != ImGuiInputSource_Mouse && GImGui->ActiveId != GImGui->InputTextState.ID) ImGui::ClearActiveID();
	/* the first press of the D-pad, the stick or an arrow, with nothing on the page marked yet: the page's first row (issue 32:
	 * ImGui's own first pick was a place where no mark showed) */
	if (!GImGui->NavCursorVisible && !(GImGui->NavId && GImGui->NavWindow && GImGui->NavWindow->ID == page_id) && g_bk_ask < 0 && !ImGui::IsAnyItemActive()) {
		static const ImGuiKey dirs[] = {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickUp, ImGuiKey_GamepadLStickDown,
			ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight, ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_LeftArrow, ImGuiKey_RightArrow};
		for (ImGuiKey k : dirs) if (ImGui::IsKeyPressed(k, false)) { focus_page = true; show_mark = 3; }
	}
	if (!ImGui::IsAnyItemActive()) {
		const bool ctrl = io.KeyCtrl, shift = io.KeyShift; int step = 0;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false) || (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_Tab, false))) step = -1;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false) || (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_Tab, false))) step = 1;
		if (step && g_bk_ask < 0) { g_section = (g_section + step + TAB_N) % TAB_N; focus_page = true; show_mark = 3; }   /* (not under the Saves page's confirmation: it would stay in ImGui's popup stack) */
	}
	/* B goes back to the game, as the strip says (a dialog's B is its own) */
	if (window_gamepad_connected() && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && g_bk_ask < 0 && !g_imp_ask && g_rebind < 0 && g_pc_rebind < 0) overlay_close();
	if (show_mark > 0) { show_mark--; ImGui::SetNavCursorVisible(true); }
	static int shown_section = -1; if (shown_section != g_section) { shown_section = g_section; gl::desc_shown().any = false; }

	const float strip_h = ImGui::GetFrameHeight() + 10 * s, top = tab_h + 12 * s, bottom = H - strip_h - 8 * s;
	const bool compact = W < 760 * s;
	gl::show_inline() = compact;
	const float desc_w = compact ? 0 : fminf(fmaxf(W * 0.27f, 250 * s), 400 * s), nav_w = compact ? W - 2 * m : fminf(fmaxf(W * 0.18f, 160 * s), 230 * s);
	const float pill_h = ImGui::GetFrameHeight() + 8 * s;

	/* 1: the sections, as the game's list rows (a row of them across the top when narrow) */
	ImGui::SetCursorScreenPos(ImVec2(m, top));
	if (!compact) gl::pill(1, "Sections", nav_w);
	const float row_h = ImGui::GetFrameHeight() + 4 * s;
	ImGui::SetCursorScreenPos(ImVec2(m, top + (compact ? 0 : pill_h)));
	const float nav_h = compact ? row_h * 2 + 4 * s : bottom - top - pill_h;
	ImGui::BeginChild("nav", ImVec2(nav_w, nav_h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);   /* (flattened: the pad and the arrows go between the sections, the page and the strip) */
	{	ImDrawList *nl = ImGui::GetWindowDrawList();
		const int per = compact ? (TAB_N + 1) / 2 : 1; const float cw = compact ? (nav_w - (per - 1) * 4 * s) / per : nav_w;
		for (int i = 0; i < TAB_N; i++) {
			if (compact && i % per) ImGui::SameLine(0, 4 * s);
			ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + cw, a.y + row_h);
			ImGui::PushID(i);
			if (ImGui::InvisibleButton("##sec", ImVec2(cw, row_h), ImGuiButtonFlags_EnableNav)) { g_section = i; if (GImGui->NavActivateId == ImGui::GetItemID()) focus_page = true; }   /* (with a pad: on into its page) */
			const bool on = g_section == i, hov = ImGui::IsItemHovered(), foc = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
			ImGui::PopID();
			gl::frame(nl, a, b, gl::col(on ? L.band_b : hov ? L.box : L.fill), 0);
			if (on) nl->AddRectFilled(ImVec2(a.x, a.y + 5 * s), ImVec2(a.x + 3 * s, b.y - 5 * s), gl::col(L.title));
			if (foc) nl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), gl::col(L.select), 0, 2.0f);
			const ImVec2 ts = ImGui::CalcTextSize(g_tab_names[i]);
			nl->AddText(ImVec2(compact ? (a.x + b.x - ts.x) * 0.5f : a.x + 12 * s, a.y + (row_h - ts.y) * 0.5f), gl::col(on ? L.title : L.text), g_tab_names[i]);
			if (!compact) ImGui::Dummy(ImVec2(0, 1 * s));
		}
	}
	ImGui::EndChild();

	/* 2: the page */
	const float px = compact ? m : m + nav_w + gap, pw = W - px - m - (compact ? 0 : desc_w + gap), py = compact ? top + nav_h + 6 * s : top;
	ImGui::SetCursorScreenPos(ImVec2(px, py));
	gl::pill(2, g_tab_names[g_section], pw);
	ImGui::SetCursorScreenPos(ImVec2(px, py + pill_h));
	ImGui::BeginChild(g_tab_names[g_section], ImVec2(pw, bottom - py - pill_h), ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
	page_id = ImGui::GetCurrentWindow()->ID;
	if (focus_page) { if (g_section != TAB_SAVES) ImGui::SetKeyboardFocusHere(); focus_page = false; }   /* (the page's first control; not on Saves, whose first is the name field: focused it starts text editing, which holds L1/R1) */
	static void (*const pages[TAB_N])(void) = {page_display, page_graphics, page_controls, page_audio, page_game, page_saves, page_performance, page_help};
	pages[g_section]();
	ImGui::Dummy(ImVec2(0, 6 * s));
	ImGui::EndChild();
	gl::desc_frame_end();

	/* 3: the description box, as the creation screen's: a header strip, then the words */
	if (!compact) {
		const float dx = W - m - desc_w, dy = top, hh = ImGui::GetFrameHeight() + 2 * s;
		const gl::Desc &d = gl::desc_shown();
		const ImVec2 a(dx, dy), b(dx + desc_w, bottom);
		dl->AddRectFilled(a, b, gl::col(L.box));
		dl->AddRect(a, b, gl::col(L.rim));
		dl->AddLine(ImVec2(b.x - 1, a.y), ImVec2(b.x - 1, b.y), gl::col(L.rim_lit));
		dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + hh), gl::col(L.band_a), gl::col(L.band_b), gl::col(L.band_b), gl::col(L.band_a));
		dl->AddLine(ImVec2(a.x, a.y + 1), ImVec2(b.x, a.y + 1), gl::col(L.rim_hi), 2.0f * s);
		dl->AddLine(ImVec2(a.x, a.y + hh), ImVec2(b.x, a.y + hh), gl::col(L.rim_hi));
		const char *title = d.any ? d.label : g_tab_names[g_section];
		dl->AddText(ImVec2(a.x + 10 * s, a.y + (hh - ImGui::GetTextLineHeight()) * 0.5f), gl::col(L.text), title);
		if (d.any && d.cost[0]) { const ImVec2 cs = ImGui::CalcTextSize(d.cost); dl->AddText(ImVec2(b.x - 10 * s - cs.x, a.y + (hh - cs.y) * 0.5f), gl::col(L.muted), d.cost); }
		ImGui::SetCursorScreenPos(ImVec2(a.x + 12 * s, a.y + hh + 10 * s));
		ImGui::PushTextWrapPos(b.x - 12 * s);
		ImGui::TextUnformatted(d.any ? d.text : g_tab_help[g_section]);
		ImGui::PopTextWrapPos();
	}

	/* the hint line, bottom left; the button strip, bottom right (each label also a button) */
	{	const bool pad = window_gamepad_connected();
		const float sy = H - strip_h, sx = fmaxf(W * 0.32f, compact ? 0 : m + nav_w);
		dl->AddRectFilledMultiColor(ImVec2(sx, sy), ImVec2(W, H), gl::col(L.strip, 0), gl::col(L.strip, 0.95f), gl::col(L.strip, 0.95f), gl::col(L.strip, 0));
		dl->AddLine(ImVec2(sx + 40 * s, sy), ImVec2(W, sy), gl::col(L.strip_lit));
		if (!compact) { ImGui::SetCursorScreenPos(ImVec2(m, sy + (strip_h - ImGui::GetTextLineHeight()) * 0.5f)); ImGui::TextUnformatted("Choose a setting. Changes apply at once."); }
		struct Item { const char *glyph, *label; int act; } items[4] = {{pad ? "LB RB" : "Ctrl+Tab", "Section", 0}, {pad ? nullptr : "F12", "Capture frame", 1}, {nullptr, quit_label(), 2}, {pad ? "B" : "Esc", "Resume", 3}};
		float x = W - m; const float gy = sy + (strip_h - ImGui::GetFrameHeight()) * 0.5f;
		for (int i = 3; i >= 0; i--) {
			if (items[i].act == 1 && !window_test_keys()) continue;
			const Item &it = items[i]; const float gs = fs * 0.72f;
			const ImVec2 lz = ImGui::CalcTextSize(it.label), gz = it.glyph ? ImGui::GetFont()->CalcTextSizeA(gs, FLT_MAX, 0, it.glyph) : ImVec2(0, 0);
			const float gw = it.glyph ? gz.x + 10 * s : 0, iw = gw + (it.glyph ? 6 * s : 0) + lz.x + 12 * s;
			x -= iw;
			ImGui::SetCursorScreenPos(ImVec2(x, gy));
			ImGui::PushID(i);
			const bool hit = ImGui::InvisibleButton("##strip", ImVec2(iw, ImGui::GetFrameHeight()));
			const bool hov = ImGui::IsItemHovered();
			ImGui::PopID();
			float tx = x + 6 * s; const float cy = gy + ImGui::GetFrameHeight() * 0.5f;
			if (it.glyph) { dl->AddRectFilled(ImVec2(tx, cy - gz.y * 0.5f - 2 * s), ImVec2(tx + gw, cy + gz.y * 0.5f + 2 * s), gl::col(L.btn), 4 * s);
				dl->AddText(nullptr, gs, ImVec2(tx + 5 * s, cy - gz.y * 0.5f), gl::col(L.btn_ink), it.glyph); tx += gw + 6 * s; }
			dl->AddText(ImVec2(tx, cy - lz.y * 0.5f), gl::col(it.act == 2 ? L.red : hov ? L.title : L.text), it.label);
			if (hit) { if (it.act == 1) g_want_capture = true; else if (it.act == 2) overlay_quit_confirm(); else if (it.act == 3) overlay_close(); else { g_section = (g_section + 1) % TAB_N; focus_page = true; } }
			x -= 10 * s;
		}
	}
	ImGui::PopStyleVar(9);
	ImGui::PopStyleColor(ncol);
	ImGui::PopFont();
	ImGui::End();
}

/* ---- the menu bar and everything else the closed state shows (build_closed). All of it runs on the
 * window thread (window.c's present loop), like the full menu. Times are ImGui's own clock (GetTime:
 * io.DeltaTime summed), so the headless path's fixed 1/60 s steps work the same way. */
enum {
	HOT_PX = 4,          /* the top-edge zone: the pointer resting within this many points of the edge opens the bar */
	TAB_NEAR_PX = 48,    /* the pull tab shows while the pointer is within this of the top */
};
static const float HOT_DWELL_S = 0.18f, HIDE_S = 1.0f, SLIDE_S = 0.16f, PIN_S = 4.0f, TOAST_S = 4.5f, CURSOR_HIDE_S = 3.0f;
static float g_bar_vis;                 /* 0 hidden (parked above the window's top edge) .. 1 fully down */
static bool g_bar_want;                 /* where it's heading */
static double g_hot_since = -1;         /* when the pointer entered the top-edge zone (-1: it isn't there) */
static bool g_hot_block;                /* Escape hid the bar: the pointer must leave the zone before it can re-open it */
static double g_bar_active_t = -1e9;    /* the last moment the pointer was over the bar, a menu was open, or the tab pinned it */
static double g_bar_pin_until = -1e9;   /* the pull tab was tapped: the bar stays at least until then */
static float g_tab_a;                   /* the pull tab's alpha */
static double g_toast_until = -1e9; static bool g_toast_checked;   /* the first-launch menu hint's end (the pull tab shows with it) */
static double g_idle_since; static ImVec2 g_last_mouse(-1, -1);
static bool g_dismiss_req;              /* overlay_bar_dismiss (Escape in window.c): close the menus, hide the bar */
static bool g_mouse_captured;           /* io.WantCaptureMouse as of this thread's last ImGui frame (overlay_mouse_captured) */
static const char *g_force_menu; static bool g_force_bar, g_force_toast;   /* RECOMP_OVERLAY_DUMP_UI (overlay_render_forced) */
static bool g_touch_cursor;             /* overlay_touch_cursor: the pointer is a touch mark this frame -- no arrow */
static bool g_skip_draw;                /* overlay_render_forced's warm-up frames: built (ImGui sizes its windows) but not drawn */
static float g_bar_h;                   /* the bar's height this frame, in points (0: none drawn) -- the HUD moves down by it */

int overlay_bar_dismiss(void) {   /* (Escape: the touch card skipped, else the bar away, else the bar's pause over) */
	if (!g_ctx) return 0;
	if (g_intro) { intro_end(); return 0; }
	if (g_paused && !g_open && !g_pad_lost && !g_bar_want && g_bar_vis <= 0.01f) { overlay_set_paused(0); return 1; }
	g_dismiss_req = true; return 0;
}
int overlay_mouse_captured(void) { return g_ctx && g_has_window && g_mouse_captured; }

static void menu_game(void) {
	if (ImGui::MenuItem(g_paused ? "Resume" : g_together ? "Pause (not in co-op)" : "Pause", nullptr, false, g_paused || !g_together)) overlay_set_paused(!g_paused);
	ImGui::TextUnformatted("Volume"); ImGui::SameLine(); volume_slider();
	if (window_test_keys() && ImGui::MenuItem("Capture frame", "F12")) g_want_capture = true;
	if (ImGui::MenuItem("Full menu…", "F10")) overlay_open();
	ImGui::Separator();
	if (ImGui::MenuItem(quit_label())) overlay_quit_confirm();
}
static void menu_view(void) {
	if (ImGui::BeginMenu("Resolution")) {
		int rs = gfx_gpu_render_scale_wanted();
		for (int n = 1; n <= gfx_gpu_render_scale_max(); n++) { char l[48]; scale_label(l, sizeof l, n); if (ImGui::MenuItem(l, nullptr, rs == n)) gfx_gpu_render_scale_request(n); }
		ImGui::Separator();
		int mw = scale_for_window();
		if (mw) { char l[48]; std::snprintf(l, sizeof l, "Match window (%dx)", mw); if (ImGui::MenuItem(l)) gfx_gpu_render_scale_request(mw); }
		if (ImGui::MenuItem("Cycle", "F2")) gfx_gpu_render_scale_cycle();
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("Picture fit")) {
		int am = window_get_aspect();
		for (int i = 0; i < 3; i++) if (ImGui::MenuItem(g_aspect_names[i], nullptr, am == i)) window_set_aspect(i);
		ImGui::EndMenu();
	}
	bool fs = window_get_fullscreen() != 0;
	if (ImGui::MenuItem("Fullscreen", nullptr, &fs)) window_set_fullscreen(fs ? 1 : 0);
	ImGui::Separator();
	prefs_load();
	if (game_option("fov")) { ImGui::TextDisabled("Field of view"); ImGui::SetNextItemWidth(170); if (ImGui::SliderFloat("##fov", &P.fov, 0.75f, 1.5f, "%.2fx")) set_fov(P.fov); }
	if (game_option("view_distance")) { ImGui::TextDisabled("View distance"); ImGui::SetNextItemWidth(170); if (ImGui::SliderFloat("##view", &P.view, 1.0f, 3.0f, "%.2fx")) set_view(P.view); }
	if (game_option("scenery_detail")) { ImGui::TextDisabled("Scenery detail"); ImGui::SetNextItemWidth(170); if (ImGui::SliderFloat("##scen", &P.scen, 1.0f, 8.0f, "%.1fx")) set_scen(P.scen); }
	if (game_option("character_detail")) { ImGui::TextDisabled("Character detail"); ImGui::SetNextItemWidth(170); if (ImGui::SliderFloat("##chr", &P.chr, 1.0f, 8.0f, "%.1fx")) set_chr(P.chr); }
	if (ImGui::BeginMenu("Frame rate")) {
		static const char *const labels[7] = {"30", "60", "120", "144", "165", "240", "Unlimited"};
		const int cur = fr_index(P.fr);
		for (int i = 0; i < fr_count(); i++) if (ImGui::MenuItem(labels[i], nullptr, i == cur)) set_frame_rate(g_fr_vals[i]);
		ImGui::EndMenu();
	}
	if (ImGui::BeginMenu("On-screen stats")) {
		static const char *const names[3] = {"Off", "FPS", "Full"};
		int lvl = metrics_osd_level();
		for (int i = 0; i < 3; i++) if (ImGui::MenuItem(names[i], nullptr, lvl == i)) set_osd(i);
		ImGui::Separator();
		if (ImGui::MenuItem("Cycle", "F1")) metrics_osd_cycle();
		ImGui::EndMenu();
	}
}
static void menu_controls(void) {
	prefs_load();
	ImGui::TextDisabled("Touch cursor speed (hold L1/R1, either stick)");
	ImGui::SetNextItemWidth(170);
	if (ImGui::SliderFloat("##tcs", &P.tcs, 0.25f, 3.0f, "%.2fx")) set_tcs(P.tcs);
	ImGui::Separator();
	bool gy = P.gyro != 0;
	if (ImGui::MenuItem("Gyro as the Vita's motion sensor", nullptr, &gy)) set_gyro(gy);
	if (ImGui::BeginMenu("A level pad is a Vita held")) {
		if (ImGui::MenuItem("upright", nullptr, !P.gyro_flat)) set_gyro_pose(0);
		if (ImGui::MenuItem("flat", nullptr, P.gyro_flat != 0)) set_gyro_pose(1);
		ImGui::EndMenu();
	}
	ImGui::TextDisabled("Gyro sensitivity");
	ImGui::SetNextItemWidth(170);
	if (ImGui::SliderFloat("##gs", &P.gyro_sens, 0.25f, 3.0f, "%.2fx")) set_gyro_sens(P.gyro_sens);
	if (ImGui::MenuItem("Recentre the gyro", "R3")) motion_recenter();
	ImGui::Separator();
	if (ImGui::MenuItem("Controls reference…")) open_page(TAB_CONTROLS);   /* (the full menu: pauses) */
}
static void menu_help(void) {
	if (ImGui::MenuItem("Shortcuts…")) open_page(TAB_HELP);
	if (ImGui::MenuItem("About…")) open_page(TAB_HELP);
}
/* the bar: a window the width of the display, exactly one menu-bar high, parked above the top edge by
 * (1 - vis) of its height -- the slide. Its menus are ImGui popups below it. */
static void build_bar(float w) {
	const gl::Scope gs(g_menu_font, menu_k() * ImGui::GetFontSize() * (g_menu_font ? 1.15f : 1.0f));   /* (the game's font, colours and square frames: game_look.h) */
	const float h = ImGui::GetFrameHeight();
	g_bar_h = h;
	const float e = g_bar_vis * g_bar_vis * (3.0f - 2.0f * g_bar_vis);   /* smoothstep: eases in and out */
	ImGui::SetNextWindowPos(ImVec2(0, -(1.0f - e) * (h + 1)));
	ImGui::SetNextWindowSize(ImVec2(w, h));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	const ImVec4 bg = gl::alpha(gl::L().band_a, 0.97f);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, bg);
	ImGui::PushStyleColor(ImGuiCol_MenuBarBg, bg);
	const ImGuiWindowFlags fl = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
		ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing;
	const bool open = ImGui::Begin("##menubar", nullptr, fl);
	ImGui::PopStyleVar(4);   /* (the bar window's own: the menus it opens get the theme's padding, a little tighter) */
	if (open && ImGui::BeginMenuBar()) {
		const float em = ImGui::GetFontSize();
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 0.7f, em * 0.55f));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(em * 0.6f, em * 0.45f));
		/* (headless dump: a menu forced open -- OpenPopup here shares BeginMenu's ID scope, so the ids match) */
		if (g_force_menu) { ImGui::OpenPopup(g_force_menu); g_force_menu = nullptr; }
		if (ImGui::BeginMenu("Game")) { menu_game(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu("View")) { menu_view(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu("Controls")) { menu_controls(); ImGui::EndMenu(); }
		if (ImGui::BeginMenu("Help")) { menu_help(); ImGui::EndMenu(); }
		ImGui::PopStyleVar(2);
		ImGui::EndMenuBar();
	}
	if (open) { ImGuiWindow *bw = ImGui::GetCurrentWindow(); bw->DrawList->AddLine(ImVec2(0, bw->Pos.y + h - 1), ImVec2(w, bw->Pos.y + h - 1), gl::col(gl::L().rim_lit)); }
	ImGui::End();
	ImGui::PopStyleColor(2);
}
/* the pull tab: a small rounded tongue at the top centre with a chevron, in a window of its own size so
 * it's hoverable and tappable (touch has no top-edge hover); a tap brings the bar down and pins it a while */
static void build_tab(float w, double t) {
	const float tw = 72, th = 14;
	ImGui::SetNextWindowPos(ImVec2(w * 0.5f - tw * 0.5f, 0));
	ImGui::SetNextWindowSize(ImVec2(tw, th));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav |
		ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollWithMouse;
	if (ImGui::Begin("##pulltab", nullptr, fl)) {
		if (ImGui::InvisibleButton("tab", ImVec2(tw, th))) { g_bar_want = true; g_bar_pin_until = t + PIN_S; g_bar_active_t = t; }
		const bool hov = ImGui::IsItemHovered();
		/* the window is the hit area; the picture goes on the foreground list, over anything else (the HUD
		 * panel sits at the top-left on the background list). NB ImGui 1.92.8+ takes AddRect(..., rounding,
		 * THICKNESS, flags): flags passed in the thickness slot draw a 192-px-thick outline (a star burst). */
		ImDrawList *dl = ImGui::GetForegroundDrawList();
		const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
		dl->AddRectFilled(p0, p1, gl::col(hov ? gl::L().select_fill : gl::L().box, g_tab_a), 0.0f);
		dl->AddRect(p0, p1, gl::col(gl::L().rim_lit, g_tab_a), 0.0f, 1.0f);
		const ImU32 c = gl::col(gl::L().title, g_tab_a);
		const float cx = (p0.x + p1.x) * 0.5f, cy = p0.y + th * 0.3f;
		dl->AddLine(ImVec2(cx - 6, cy), ImVec2(cx, cy + 5), c, 2.0f);
		dl->AddLine(ImVec2(cx, cy + 5), ImVec2(cx + 6, cy), c, 2.0f);
	}
	ImGui::End();
	ImGui::PopStyleVar(3);
}
extern "C" void overlay_touch_cursor(int on) { g_touch_cursor = on != 0; }
/* ---- the messages over the game (game_look.h's Msg: Phantasy Star Nova's own forms). A line at the left edge says a small
 * thing and goes; a band across the middle says what holds the game or needs you; a window asks (ask_window). One line at a time:
 * the newest takes the place of the one before, which gets a moment to be read first. "[F10]" in a text is a key's picture, and a
 * controller's buttons while you play with one; "\n" breaks a line. Any thread may post; the window's thread draws */
struct Line { char text[256]; double start, until; };
static std::mutex g_msg_mx;
static Line g_line, g_line_q[8], g_note, g_note_q[4]; static int g_line_qn, g_note_qn; static bool g_line_on, g_note_on;
static char g_busy[64]; static bool g_busy_on;   /* something that goes on (overlay_busy): the line's place while no line is up */
static const double LINE_MIN_S = 1.5, NOTE_MIN_S = 1.5;
static const char *g_force_msg;   /* RECOMP_OVERLAY_DUMP_UI=line|band|paused|unplugged */
static int msg_mode(void) { return settings_int("messages", 0); }   /* settings "messages": 0 the usual time, 1 three times as long, 2 no lines (the band and the windows always show) */
static void line_post(Line *q, int *n, int max, const char *msg, double seconds) {
	std::lock_guard<std::mutex> l(g_msg_mx);
	if (*n == max) { std::memmove(q, q + 1, sizeof *q * (size_t)(max - 1)); --*n; }   /* (a burst: the oldest unseen goes) */
	Line &e = q[(*n)++]; std::snprintf(e.text, sizeof e.text, "%s", msg ? msg : ""); e.start = 0; e.until = seconds;   /* (a duration until taken in) */
}
extern "C" void overlay_toast(const char *msg, double seconds) { line_post(g_line_q, &g_line_qn, 8, msg, seconds); }
extern "C" void overlay_toast_titled(const char *title, const char *body, double seconds) {
	if (!title || !*title) { overlay_toast(body, seconds); return; }
	char b[256]; std::snprintf(b, sizeof b, "%s: %s", title, body ? body : ""); overlay_toast(b, seconds);
}
extern "C" void overlay_band(const char *msg, double seconds) { line_post(g_note_q, &g_note_qn, 4, msg, seconds); }
extern "C" int overlay_band_up(void) {   /* a posted band is up, for long enough to have been read: a press closes it (window.c) */
	std::lock_guard<std::mutex> l(g_msg_mx); return g_ctx && g_note_on && !g_open && ImGui::GetTime() - g_note.start >= NOTE_MIN_S;
}
extern "C" void overlay_band_close(void) { std::lock_guard<std::mutex> l(g_msg_mx); g_note_on = false; }
extern "C" void overlay_busy(const char *msg) {
	std::lock_guard<std::mutex> l(g_msg_mx);
	g_busy_on = msg != nullptr; if (msg) std::snprintf(g_busy, sizeof g_busy, "%s", msg);
}
static bool same_topic(const char *a, const char *b) {   /* "Mouse aim: direct" and "Mouse aim: stick" */
	const char *c = std::strstr(a, ": "); return c && !std::strncmp(a, b, (size_t)(c - a) + 2);
}
static void msgs_take(double t) {
	std::lock_guard<std::mutex> l(g_msg_mx);
	const int mode = msg_mode();
	if (mode == 2) { g_line_qn = 0; g_line_on = false; g_busy_on = false; }
	while (g_line_qn) {
		Line q = g_line_q[0]; const double dur = q.until * (mode == 1 ? 3 : 1);
		const bool same = g_line_on && !std::strcmp(q.text, g_line.text), topic = g_line_on && same_topic(q.text, g_line.text);
		if (g_line_on && !same && !topic && t - g_line.start < LINE_MIN_S) break;
		if (same || topic) q.start = fmin(g_line.start, t - 0.15); else q.start = t;   /* (the same thing again, or its new state: no new fade) */
		q.until = t + dur; g_line = q; g_line_on = true;
		std::memmove(g_line_q, g_line_q + 1, sizeof g_line_q[0] * (size_t)--g_line_qn);
	}
	if (g_line_on && t >= g_line.until) g_line_on = false;
	if (g_note_on && g_note.until > 0 && t >= g_note.until) g_note_on = false;
	if (!g_note_on && g_note_qn) {
		g_note = g_note_q[0]; g_note.start = t; if (g_note.until > 0) g_note.until += t; g_note_on = true;   /* (0 seconds: until a press) */
		std::memmove(g_note_q, g_note_q + 1, sizeof g_note_q[0] * (size_t)--g_note_qn);
	}
}
/* the game's picture in the window, in points, and its own unit (1/960 of its width at its own shape) */
struct Pic { float x0, y0, x1, y1, k; };
static Pic pic_rect(void) {
	const ImVec2 ds = ImGui::GetIO().DisplaySize; Pic p = {0, 0, ds.x, ds.y, 1};
	if (g_has_window) { window_touch_to_point(0, 0, &p.x0, &p.y0); window_touch_to_point(1920, 1088, &p.x1, &p.y1); }
	p.k = fminf((p.x1 - p.x0) / 960.0f, (p.y1 - p.y0) / 544.0f); if (!(p.k > 0.2f)) p.k = 0.2f;
	return p;
}
/* the F10 menu's keys as this player has them: F10, or the first controller's two buttons by their own names */
static const char *menu_keys(void) {
	if (!g_has_window || window_kbm_active()) return "[F10]";
	int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n); const SDL_GamepadType t = ids && n > 0 ? SDL_GetGamepadTypeForID(ids[0]) : SDL_GAMEPAD_TYPE_UNKNOWN; SDL_free(ids);
	switch (t) {
	case SDL_GAMEPAD_TYPE_XBOXONE: return "[View] [Menu]";
	case SDL_GAMEPAD_TYPE_PS3: return "[Select] [Start]";
	case SDL_GAMEPAD_TYPE_PS4: return "[Share] [Options]";
	case SDL_GAMEPAD_TYPE_PS5: return "[Create] [Options]";
	case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO: case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return "[-] [+]";
	default: return "[Back] [Start]";
	}
}
static void msg_keys(const char *in, char *out, size_t n) {
	const char *f = std::strstr(in, "[F10]");
	if (f) std::snprintf(out, n, "%.*s%s%s", (int)(f - in), in, menu_keys(), f + 5); else std::snprintf(out, n, "%s", in);
}
/* a text laid out in lines: words and key pictures left to right, a new line at "\n" or where the next would pass maxw */
struct MsgTok { const char *s; int n; bool key; float x, w; int line; };
struct MsgText { char text[320]; MsgTok tok[64]; int n, lines; float lw[8], widest, size, k; };
static ImFont *msg_font(void) { return g_menu_font ? g_menu_font : ImGui::GetFont(); }
static ImFont *key_font(void) { return g_bold_font ? g_bold_font : msg_font(); }
static void msg_layout(MsgText &m, const char *s, float k, float maxw, float px = 18.4f) {   /* px: the game's letters are 18.4 units, counted as ImGui does (a line's height) */
	msg_keys(s, m.text, sizeof m.text); m.n = 0; m.lines = 1; m.k = k; m.size = px * k; m.widest = 0; m.lw[0] = 0;
	const float sp = msg_font()->CalcTextSizeA(m.size, FLT_MAX, 0.0f, " ").x;
	const auto nl = [&]() { if (m.lines < 8) { m.lw[m.lines] = 0; m.lines++; return true; } return false; };
	for (const char *p = m.text; *p && m.n < 64; ) {
		if (*p == '\n') { if (!nl()) break; p++; continue; }
		if (*p == ' ') { p++; continue; }
		const char *e = *p == '[' ? std::strchr(p, ']') : nullptr; const bool key = e && e - p > 1 && e - p <= 9;   /* (a longer one is a name in brackets, not a key) */
		MsgTok &t = m.tok[m.n]; t.key = key;
		if (key) { t.s = p + 1; t.n = (int)(e - p - 1); t.w = fmaxf(17 * k, key_font()->CalcTextSizeA(14 * k, FLT_MAX, 0.0f, t.s, t.s + t.n).x + 9 * k); p = e + 1; }
		else { e = p + 1; while (*e && *e != ' ' && *e != '\n') e++; t.s = p; t.n = (int)(e - p); t.w = msg_font()->CalcTextSizeA(m.size, FLT_MAX, 0.0f, t.s, t.s + t.n).x; p = e; }
		float gap = m.lw[m.lines - 1] > 0 ? sp + (key || m.tok[m.n - 1].key ? k : 0) : 0;
		if (gap > 0 && key && m.tok[m.n - 1].key) gap = 3 * k;   /* (two buttons pressed together) */
		if (gap > 0 && m.lw[m.lines - 1] + gap + t.w > maxw) { if (!nl()) break; gap = 0; }
		t.line = m.lines - 1; t.x = m.lw[t.line] + gap; m.lw[t.line] = t.x + t.w; m.widest = fmaxf(m.widest, m.lw[t.line]); m.n++;
	}
}
static void msg_draw(ImDrawList *dl, const MsgText &m, float x, float cy, float lh, bool centre, const ImVec4 &c, float a) {   /* cy: the first line's middle; x: the left edge, or the middle */
	for (int i = 0; i < m.n; i++) {
		const MsgTok &t = m.tok[i]; const float tx = floorf((centre ? x - m.lw[t.line] * 0.5f : x) + t.x + 0.5f), ty = cy + t.line * lh;
		if (t.key) gl::key_cap(dl, key_font(), 14 * m.k, ImVec2(tx, roundf(ty - 8.5f * m.k)), ImVec2(tx + t.w, roundf(ty + 8.5f * m.k)), t.s, t.s + t.n, m.k, a);
		else gl::text_edge(dl, msg_font(), m.size, ImVec2(tx, roundf(ty - m.size * 0.5f)), t.s, t.s + t.n, gl::M().text.x == c.x ? gl::M().text : c, m.k, a);
	}
}
/* the line: one row above the place where Phantasy Star Nova names what you picked up (its pickups start 123 units down), under
 * the enemy's panel, away from the map, the palettes and the HP; below the F1 panel when that is there */
static float g_panel_end;   /* the F1 panel's lower edge this frame, in points; 0 none */
static void build_line(double t) {
	static float busy_a; static char busy[64];
	char text[256]; float a;
	{
		std::lock_guard<std::mutex> l(g_msg_mx);
		const float dt = ImGui::GetIO().DeltaTime, step = dt > 0.1f ? 1.0f : dt / 0.15f; const bool on = g_busy_on && !g_line_on;
		if (on) std::snprintf(busy, sizeof busy, "%s", g_busy);
		busy_a += on ? fminf(step, 1 - busy_a) : -fminf(step, busy_a);
		if (g_line_on) { std::snprintf(text, sizeof text, "%s", g_line.text); a = (float)fmin(g_has_window ? fmin(1.0, (t - g_line.start) / 0.15) : 1.0, (g_line.until - t) / 0.4); busy_a = 0; }
		else if (busy_a > 0) { std::snprintf(text, sizeof text, "%s", busy); a = busy_a; }
		else return;
	}
	if (a <= 0) return;
	const Pic p = pic_rect(); const float k = p.k * menu_k();
	float x = fmaxf(p.x0, 0) + 8 * p.k, y = fmaxf(p.y0, 0) + 103 * p.k;
	if (g_has_window) { float hx, hy; window_hud_to_point(16, 206, &hx, &hy); if (hx >= 0 && hx < p.x1 && hy >= 0 && hy < p.y1) { x = fmaxf(hx, 8 * p.k); y = hy; } }   /* (a wide picture: with the HUD's own left edge) */
	static MsgText m; msg_layout(m, text, k, (p.x1 - p.x0) * 0.6f);
	if (g_panel_end > 0) y = fmaxf(y, g_panel_end + 17 * k);
	ImDrawList *dl = ImGui::GetForegroundDrawList(); const float lh = 21 * k;
	gl::line_shade(dl, x - 8 * k, x + m.widest, x + m.widest + 75 * k, y + (m.lines - 1) * lh * 0.5f, 15 * k + (m.lines - 1) * lh * 0.5f, a * 0.63f);
	msg_draw(dl, m, x, y, lh, false, gl::M().text, a);
}
/* the band: what holds the game now (a controller gone, a pause of yours), else what was posted. It opens from a thin line and
 * closes into one, as the game's own does */
static const char PAD_LOST[] = "Controller disconnected.\nPlug it back in, or press any key to play with the keyboard.";
static void build_band(float w) {
	static char shown[320]; static float open;
	char want[320] = "";
	if (g_force_msg) std::snprintf(want, sizeof want, "%s", g_force_msg);
	else if (g_paused && g_held && !g_intro) {
		if (g_pad_lost) std::snprintf(want, sizeof want, "%s", PAD_LOST);
		else std::snprintf(want, sizeof want, "Paused\n[Esc] to continue");   /* (overlay_bar_dismiss) */
	} else { std::lock_guard<std::mutex> l(g_msg_mx); if (g_note_on) std::snprintf(want, sizeof want, "%s", g_note.text); }
	const float dt = ImGui::GetIO().DeltaTime, step = !g_has_window || dt > 0.1f ? 1.0f : dt / 0.16f;
	if (want[0]) { std::memcpy(shown, want, sizeof shown); open = fminf(1, open + step); } else open = fmaxf(0, open - step);
	if (open <= 0) return;
	const Pic p = pic_rect(); const float k = p.k * menu_k(), lh = 22 * k, cy = (fmaxf(p.y0, 0) + fminf(p.y1, ImGui::GetIO().DisplaySize.y)) * 0.5f;
	static MsgText m; msg_layout(m, shown, k, w * 0.86f);
	const float half = fmaxf(45 * k, m.lines * lh * 0.5f + 23 * k);
	ImDrawList *dl = ImGui::GetBackgroundDrawList();   /* (under the bar's menus and the save list, like the HUD) */
	gl::band(dl, 0, w, cy, fmaxf(k, half * open), k);
	if (open > 0.6f) msg_draw(dl, m, w * 0.5f, cy - (m.lines - 1) * lh * 0.5f, lh, true, gl::M().text, (open - 0.6f) / 0.4f);
}
/* the item slot keys' names over a game's slots (window_slot_label: the keyboard in use, the game in play), a small key cap at
 * each slot's top left corner, sized to the picture (Phantasy Star Nova's Subpalette: its slots are 46 points of 544 high) */
extern "C" int window_slot_label(int slot, float *x, float *y, const char **name);
static void build_slot_labels(float hgt) {
	ImDrawList *dl = ImGui::GetBackgroundDrawList(); ImFont *font = ImGui::GetFont();
	for (int i = 0; i < 10; i++) {
		float x, y; const char *name;
		if (!window_slot_label(i, &x, &y, &name)) continue;
		const float u = hgt / 544.0f, fs = fmaxf(ImGui::GetFontSize(), 9.0f * u), off = 19.0f * u;
		const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, name), p0(x - off, y - off), pad(fs * 0.3f, fs * 0.1f);
		dl->AddRectFilled(p0, ImVec2(p0.x + ts.x + pad.x * 2, p0.y + ts.y + pad.y * 2), IM_COL32(12, 16, 24, 210), fs * 0.25f);
		dl->AddRect(p0, ImVec2(p0.x + ts.x + pad.x * 2, p0.y + ts.y + pad.y * 2), IM_COL32(150, 200, 230, 220), fs * 0.25f);
		dl->AddText(font, fs, ImVec2(p0.x + pad.x, p0.y + pad.y), IM_COL32(240, 240, 240, 255), name);
	}
}
/* a game's weapon wheel while it is open (game_wheel.h): six sectors around the picture's centre, the set in use ringed in
 * gold, the one pointed at in blue with its name below, the pointer a dot. The look follows PSNova PC Overhaul's wheel by
 * caesarnothere (GPL-2.0, nova_wheel_hud.inc); names only, no weapon icons yet */
static void build_wheel(float w, float hgt) {
	WindowWheel ww;
	if (!window_wheel_get || !window_wheel_get(&ww)) return;
	ImDrawList *dl = ImGui::GetForegroundDrawList(); ImFont *font = ImGui::GetFont();
	const ImVec2 c(w * 0.5f, hgt * 0.5f);
	const float k = fminf(w / 960.0f, hgt / 544.0f), outer = 138.0f * k, inner = 32.0f * k, sa = 6.2831853f / 6.0f;
	dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, hgt), IM_COL32(7, 13, 22, 110));
	dl->AddCircleFilled(c, inner, IM_COL32(12, 22, 33, 243), 40);
	for (int i = 0; i < WHEEL_SETS; i++) {
		const int has = ww.occupied >> i & 1, sel = ww.selected == i;
		const float a = i * sa - 1.5707963f, a0 = a - sa * 0.5f + 0.025f, a1 = a + sa * 0.5f - 0.025f;
		dl->PathArcTo(c, outer, a0, a1, 12); dl->PathArcTo(c, inner, a1, a0, 12);
		dl->PathFillConcave(sel ? IM_COL32(25, 117, 155, 247) : has ? IM_COL32(20, 41, 57, 243) : IM_COL32(21, 28, 33, 223));
		if (ww.equipped == i || sel) { dl->PathArcTo(c, outer + 1.0f, a0, a1, 12); dl->PathStroke(sel ? IM_COL32(153, 231, 255, 255) : IM_COL32(232, 183, 93, 255), ImDrawFlags_None, 2.0f * k); }
		const float r = (inner + outer) * 0.5f, fs = 13.0f * k;
		const ImVec2 p(c.x + cosf(a) * r, c.y + sinf(a) * r);
		char num[4]; snprintf(num, sizeof num, "%d", i + 1);
		const ImU32 ink = has || sel ? IM_COL32(239, 248, 255, 255) : IM_COL32(120, 132, 146, 255);
		const ImVec2 ns = font->CalcTextSizeA(fs * 1.3f, FLT_MAX, 0.0f, num);
		dl->AddText(font, fs * 1.3f, ImVec2(p.x - ns.x * 0.5f, p.y - ns.y), ink, num);
		const char *name = has ? ww.name[i] : "--";
		const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, name); const float maxw = 78.0f * k, tf = fs * fminf(1.0f, maxw / fmaxf(1.0f, ts.x));
		const ImVec2 t2 = font->CalcTextSizeA(tf, FLT_MAX, 0.0f, name);
		dl->AddText(font, tf, ImVec2(p.x - t2.x * 0.5f, p.y + 2.0f * k), ink, name);
	}
	if (ww.selected >= 0 && (ww.occupied >> ww.selected & 1)) {
		const float fs = 17.0f * k; const ImVec2 ts = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, ww.name[ww.selected]);
		dl->AddText(font, fs, ImVec2(c.x - ts.x * 0.5f, c.y + outer + 10.0f * k), IM_COL32(239, 248, 255, 255), ww.name[ww.selected]);
	}
	dl->AddCircleFilled(ImVec2(c.x + ww.x * 104.0f * k, c.y + ww.y * 104.0f * k), fmaxf(2.0f, 3.0f * k), IM_COL32(241, 253, 255, 255), 14);
}
/* ---- a game's title screen on a PC (game_title.h): the rows the game has no pictures for, in the look of its own (Phantasy
 * Star Nova: wide square letters with cut corners, white over a dark shadow, on a circuit-board bar, blue or gold). Measured
 * off the game's rows at 960 x 544: capitals 14.3 high and 14.2 wide, upright strokes 3.3, level ones 2.4, 1.7 between
 * letters, 7.8 between words; the bar from 2 above the words' centre to 11 below it. Drawn as strokes, so it is sharp at
 * every size, and no picture of the game's is copied. */
struct TitlePen { ImDrawList *dl; ImVec2 at; float k, t; ImU32 col; };   /* at: a letter's top left on the screen */
static void title_stroke(const TitlePen &p, const float (*v)[3], int n) {   /* points in the letter's box (0..1) and how much each corner is rounded */
	const float SX = 3.3f / 2.4f, w = (14.2f - 3.3f) / SX, h = 14.3f - 2.4f, r = 2.7f;   /* (drawn with the level strokes' width, then widened) */
	auto pt = [&](int i) { return ImVec2(v[i][0] * w, v[i][1] * h); };
	const int first = p.dl->VtxBuffer.Size;
	p.dl->PathClear();
	for (int i = 0; i < n; i++) {
		const ImVec2 c = pt(i);
		if (i == 0 || i == n - 1 || v[i][2] <= 0) { p.dl->PathLineTo(ImVec2(c.x * p.k, c.y * p.k)); continue; }
		const ImVec2 a = pt(i - 1), b = pt(i + 1);
		auto off = [&](ImVec2 q) { const float dx = q.x - c.x, dy = q.y - c.y, l = sqrtf(dx * dx + dy * dy), m = fminf(r * v[i][2], l * 0.5f) / l; return ImVec2((c.x + dx * m) * p.k, (c.y + dy * m) * p.k); };
		p.dl->PathLineTo(off(a)); p.dl->PathBezierQuadraticCurveTo(ImVec2(c.x * p.k, c.y * p.k), off(b), 6);
	}
	p.dl->PathStroke(p.col, ImDrawFlags_None, p.t * p.k);
	for (int i = first; i < p.dl->VtxBuffer.Size; i++) { ImVec2 &q = p.dl->VtxBuffer[i].pos; q = ImVec2(p.at.x + (q.x + 1.2f * p.k) * SX, p.at.y + q.y + 1.2f * p.k); }
}
static void title_letter(const TitlePen &p, char c) {
	#define ST(...) do { static const float v[][3] = {__VA_ARGS__}; title_stroke(p, v, (int)(sizeof v / sizeof v[0])); } while (0)
	switch (c) {
	case 'A': ST({0, 1.1f, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1.1f, 0}); ST({0, .58f, 0}, {1, .58f, 0}); break;
	case 'E': ST({1.1f, 0, 0}, {0, 0, 0}, {0, 1, 0}, {1.1f, 1, 0}); ST({0, .5f, 0}, {1.1f, .5f, 0}); break;
	case 'G': ST({1, 0, 0}, {0, 0, 1}, {0, 1, 1}, {1, 1, 1}, {1, .55f, 0}, {.55f, .55f, 0}); break;
	case 'I': ST({0, -.1f, 0}, {0, 1.1f, 0}); break;
	case 'M': ST({0, 1.1f, 0}, {0, 0, 0}, {.1f, 0, 0}, {.5f, .8f, 0}, {.9f, 0, 0}, {1, 0, 0}, {1, 1.1f, 0}); break;
	case 'N': ST({0, 1.1f, 0}, {0, 0, 0}, {.12f, 0, 0}, {.88f, 1, 0}, {1, 1, 0}, {1, -.1f, 0}); break;
	case 'P': ST({0, 1.1f, 0}, {0, 0, 0}, {1, 0, 1}, {1, .6f, 1}, {0, .6f, 0}); break;
	case 'Q': ST({.5f, 0, 0}, {0, 0, 1}, {0, 1, 1}, {1, 1, 1}, {1, 0, 1}, {.48f, 0, 0}); ST({.6f, .62f, 0}, {1.1f, 1.18f, 0}); break;
	case 'R': ST({0, 1.1f, 0}, {0, 0, 0}, {1, 0, 1}, {1, .55f, 1}, {0, .55f, 0}); ST({.6f, .55f, 0}, {1, .55f, .8f}, {1, 1.1f, 0}); break;
	case 'S': ST({1, 0, 0}, {0, 0, 1}, {0, .5f, 1}, {1, .5f, 1}, {1, 1, 1}, {0, 1, 0}); break;
	case 'T': ST({-.1f, 0, 0}, {1.1f, 0, 0}); ST({.5f, 0, 0}, {.5f, 1.1f, 0}); break;
	case 'U': ST({0, -.1f, 0}, {0, 1, 1}, {1, 1, 1}, {1, -.1f, 0}); break;
	default: break;
	}
	#undef ST
}
static float title_words(ImDrawList *dl, const char *s, ImVec2 at, float k, float t, ImU32 col, bool draw) {   /* its width, at 960 x 544 */
	float x = 0;
	for (const char *c = s; *c; c++) {
		if (*c == ' ') { x += 7.8f - 1.7f; continue; }
		if (draw) title_letter(TitlePen{dl, ImVec2(at.x + x * k, at.y), k, t, col}, *c);
		x += (*c == 'I' ? 3.3f : 14.2f) + (c[1] ? 1.7f : 0);
	}
	return x;
}
static void title_bar(ImDrawList *dl, ImVec2 c, float k, bool lit, float a) {   /* c: the words' centre */
	const auto P = [&](float x, float y) { return ImVec2(c.x + x * k, c.y + y * k); };
	const auto C = [&](int r, int g, int b, float al) { return IM_COL32(r, g, b, (int)(al * a)); };
	const auto fill = [&](float x0, float y0, float x1, float y1, ImU32 tl, ImU32 tr, ImU32 br, ImU32 bl) { dl->AddRectFilledMultiColor(P(x0, y0), P(x1, y1), tl, tr, br, bl); };
	const ImU32 body = lit ? C(196, 188, 92, 172) : C(38, 128, 190, 84), none = lit ? C(196, 188, 92, 0) : C(38, 128, 190, 0);
	if (lit) {   /* the glow around it */
		const ImU32 g = C(150, 150, 110, 105), z = C(150, 150, 110, 0);
		fill(-180, -2.5f, 178, 11, g, g, g, g); fill(-180, -13, 178, -2.5f, z, z, g, g); fill(-180, 11, 178, 17, g, g, z, z); fill(-236, -2.5f, -180, 11, z, g, g, z); fill(178, -2.5f, 234, 11, g, z, z, g);
		fill(-236, -13, -180, -2.5f, z, z, g, z); fill(178, -13, 234, -2.5f, z, z, z, g); fill(-236, 11, -180, 17, z, g, z, z); fill(178, 11, 234, 17, g, z, z, z);
	}
	fill(-206, -2.5f, -120, 11, none, body, body, none); fill(-120, -2.5f, 150, 11, body, body, body, body);
	fill(150, -2.5f, 197, 11, body, lit ? C(196, 188, 92, 46) : C(38, 128, 190, 22), lit ? C(196, 188, 92, 46) : C(38, 128, 190, 22), body);
	static const float lines[][8] = {   /* the circuit: up to four points each */
		{-206, -2, -111, -2, -109, -3, -96, -3}, {66, -3, 72, -1, 146, -1, 150, -3}, {150, -3, 197, -3, 197, -3, 197, -3},
		{-206, 11, -156, 11, -154, 9, -77, 9}, {-77, 9, -73, 11, 104, 11, 106, 9.6f}, {106, 9.6f, 197, 9.6f, 197, 9.6f, 197, 9.6f},
		{-204, 1, -184, 1, -179, 5, -172, 5}, {-204, 4, -188, 4, -184, 7, -150, 7}, {-190, -.3f, -150, -.3f, -146, 2, -112, 2},
		{150, 1.5f, 165, 1.5f, 170, 5, 194, 5}, {146, 3.5f, 160, 3.5f, 166, 7, 194, 7}, {195, -1, 195, 8, 195, 8, 195, 8},
	};
	for (const auto &l : lines) for (int i = 0; i < 3; i++) {
		const float x0 = l[2 * i], y0 = l[2 * i + 1], x1 = l[2 * i + 2], y1 = l[2 * i + 3]; if (x0 == x1 && y0 == y1) continue;
		for (int s = 0, n = fabsf(x1 - x0) > 24 ? 4 : 1; s < n; s++) {   /* (a long one in pieces, fading to the ends) */
			const float f0 = (float)s / n, f1 = (float)(s + 1) / n, xm = x0 + (x1 - x0) * (f0 + f1) * 0.5f, e = fminf(1.0f, fminf((xm + 210) / 70, (215 - xm) / 40));
			dl->AddLine(P(x0 + (x1 - x0) * f0, y0 + (y1 - y0) * f0), P(x0 + (x1 - x0) * f1, y0 + (y1 - y0) * f1), lit ? C(245, 235, 140, 210 * e) : C(70, 170, 225, 120 * e), fmaxf(1.0f, 0.8f * k));
		}
	}
}
/* the title screen's key legend, as the game's menus have theirs: how to reach the settings, for as long as the title is up */
static void title_legend(ImDrawList *dl) {
	static float a; const bool on = window_title_live && window_title_live() == 2; const float dt = ImGui::GetIO().DeltaTime, step = dt > 0.1f ? 1.0f : dt / 0.25f;
	a = on ? fminf(1, a + step) : fmaxf(0, a - step);
	if (a <= 0) return;
	const Pic p = pic_rect(); const float k = p.k * menu_k();
	static MsgText m; msg_layout(m, "[F10] Settings", k, p.x1 - p.x0);
	msg_draw(dl, m, fmaxf(p.x0, 0) + 17 * p.k, fminf(p.y1, ImGui::GetIO().DisplaySize.y) - 15 * k, 0, false, gl::M().text, a);
}
static void build_title(ImDrawList *dl) {
	title_legend(dl);
	WindowTitleRow r[2]; const int n = window_title_get ? window_title_get(r, 2) : 0;
	for (int i = 0; i < n; i++) {
		float x0, y0, x1, y1; window_touch_to_point(0, 0, &x0, &y0); window_touch_to_point(1920, 1088, &x1, &y1);
		const float k = (x1 - x0) / 960.0f; if (!(k > 0) || r[i].alpha <= 0) continue;
		const ImVec2 c(x0 + r[i].x * k, y0 + r[i].y * k);
		const bool waits = !strncmp(r[i].words, "PRESS", 5);   /* (the game's own such row breathes) */
		title_bar(dl, c, k, r[i].lit, r[i].alpha * (waits ? 0.72f + 0.28f * (float)sin(ImGui::GetTime() * 3.0) : 1.0f));
		const ImVec2 at(c.x - title_words(dl, r[i].words, c, k, 0, 0, false) * 0.5f * k, c.y - 14.3f * 0.5f * k);
		title_words(dl, r[i].words, ImVec2(at.x + 1.7f * k, at.y + 1.6f * k), k, 2.7f, r[i].lit ? IM_COL32(60, 58, 20, (int)(185 * r[i].alpha)) : IM_COL32(4, 34, 66, (int)(205 * r[i].alpha)), true);
		title_words(dl, r[i].words, at, k, 2.4f, IM_COL32(243, 245, 248, (int)(255 * r[i].alpha)), true);
	}
}
/* the HUD while the menu is closed: the touch markers (window.c's gamepad touch) and the performance overlay
 * (metrics.c's numbers, F1) -- no window, no input, the foreground draw list only */
static const OverlayMark *g_marks; static int g_nmarks;
static float g_rear[4];   /* the rear panel's rows on the picture, in window points (x, y, w, h); w 0: none */
static char g_osd[9][40]; static int g_nosd;   /* the text level's lines this frame (metrics_osd_lines) */
static int g_panel; static MetricsPanel g_mp;     /* the F1 panel's level this frame (0 none) and its numbers */
int overlay_draws_hud(void) { return g_ctx && g_has_window; }
static void hud_read(void) {   /* what the performance overlay shows this frame */
	static const bool pixels = std::getenv("RECOMP_OSD_CPU") != nullptr;   /* (window.c draws the text into the frame instead) */
	g_panel = pixels ? 0 : metrics_panel(&g_mp); g_nosd = pixels ? 0 : metrics_osd_lines(g_osd, 9);
}
/* ---- the F1 panel, in the picture's top left corner, the one place Phantasy Star Nova keeps nothing during play. F1 once: the
 * frame rate, the frame time and the last frames as bars. F1 twice: also the 1% low and what the PC is doing. Its size follows
 * the window's height, every number is right-aligned in a place of its own, so nothing moves as the numbers change, and what
 * this PC doesn't tell is left out. The arrangement and the colours follow TOTK-recomp's panel (runtime/ui/menu.cpp's perf_*,
 * MIT, Copyright (c) 2026 Valiantsin Dzerakh: third_party/f1-panel/LICENSE.txt). */
#define PANEL_WHITE IM_COL32(245, 243, 236, 255)
#define PANEL_DIM IM_COL32(158, 164, 160, 255)
#define PANEL_GOOD IM_COL32(104, 214, 120, 255)
#define PANEL_MID IM_COL32(245, 190, 72, 255)
#define PANEL_BAD IM_COL32(240, 96, 84, 255)
#define PANEL_GPU IM_COL32(140, 212, 79, 255)
#define PANEL_CPU IM_COL32(76, 170, 226, 255)
#define PANEL_RAM IM_COL32(214, 125, 186, 255)
#define PANEL_PICTURE IM_COL32(158, 178, 242, 255)
#define PANEL_TIME IM_COL32(237, 194, 84, 255)
static void build_panel(ImDrawList *dl) {
	const ImVec2 ds = ImGui::GetIO().DisplaySize; const bool full = g_panel == 2; const MetricsPanel &m = g_mp;
	const float k = fmaxf(0.7f, fminf(ds.y / 1080.0f, ds.x / 1280.0f));
	auto S = [k](float v) { return floorf(v * k + 0.5f); };
	ImFont *plain = ImGui::GetFont(), *bold = g_bold_font ? g_bold_font : plain;
	auto F = [&](float size) { return S(size * 1.33f); };   /* a letter size as ImGui counts it: the height of a line, a third more in these faces */
	auto wide = [&](ImFont *f, float size, const char *t) { return f->CalcTextSizeA(F(size), FLT_MAX, 0.0f, t).x; };
	auto text = [&](ImFont *f, float size, float x, float baseline, ImU32 c, const char *t, bool right = false) {
		const float px = F(size); if (right) x -= wide(f, size, t);
		dl->AddText(f, px, ImVec2(floorf(x), floorf(baseline - f->GetFontBaked(px)->Ascent)), c, t);
	};
	char b[64];

	/* the frame rate to compare with is the limit you chose, so 30 is as good at 30 as 120 at 120. Unlimited has none: a frame is
	 * then slow against the average */
	int limit = display_frame_rate(); if (limit > 60 && fps_max() <= 60) limit = 60;
	const bool limited = limit > 0 && limit < 1000; const float target = limited ? 1000.0f / limit : m.frame_ms > 0 ? (float)m.frame_ms : 1000.0f / 60;
	/* red is for what you'd feel: with a limit above 60, a steady 60 is only yellow (the title and the loads run at 60 whatever the limit) */
	auto rate = [&](double fps, double good, double mid) { const double want = limited ? limit : 60; return fps >= want * good ? PANEL_GOOD : fps >= fmin(want * mid, 60 * good) ? PANEL_MID : PANEL_BAD; };
	const float slow = fmaxf(target * 1.8f, 18.5f);

	/* the rows: a number this PC has given once keeps its row */
	static bool has_gpu, has_cpu, has_vram, has_ram, has_ms; const PlatLoad &pc = m.pc;
	if (full && m.pc_known) { has_gpu |= pc.gpu_pct >= 0 || pc.gpu_temp_c >= 0; has_cpu |= pc.cpu_pct >= 0; has_vram |= pc.vram_mb >= 0; has_ram |= pc.ram_mb >= 0; }
	has_ms |= m.gpu_ms >= 0;
	const bool wait = full && !m.pc_known && !(has_gpu || has_cpu || has_vram || has_ram);   /* (nothing read yet: every row, empty, for a moment) */
	const int rows = !full ? 0 : wait ? 4 : has_gpu + has_cpu + has_vram + has_ram, lines = (m.picture_w > 0) + has_ms;
	const float x = S(12), y = S(12) + floorf(g_bar_h * g_bar_vis), w = S(full ? 392 : 262), h = S(full ? 142 + 32 * rows + (lines ? 10 + 25 * lines : 0) + 10 : 92);
	dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), IM_COL32(13, 16, 21, 189), S(12));
	const float L = x + S(full ? 18 : 16), R = x + w - S(full ? 18 : 16), base = y + S(full ? 58 : 50), big = full ? 54 : 46;

	/* the frame rate, in a place as wide as the limit's digits */
	const int fps = (int)(m.fps + 0.5), digits = fps >= 1000 ? 4 : fps >= 100 || !limited || limit >= 100 ? 3 : 2;
	const float num = wide(bold, big, digits == 4 ? "0000" : digits == 3 ? "000" : "00");
	const ImU32 fps_col = rate(m.fps, 0.93, 0.55);
	snprintf(b, sizeof b, "%d", fps); text(bold, big, L + num, base, fps_col, b, true);
	text(plain, full ? 20 : 18, L + num + S(7), base, PANEL_WHITE, "FPS");
	snprintf(b, sizeof b, m.frame_ms < 99.95 ? "%.1f ms" : "%.0f ms", m.frame_ms);
	text(plain, full ? 19 : 20, R, full ? y + S(32) : base, PANEL_WHITE, m.frame_ms > 0 ? b : "-", true);
	if (full) {
		if (m.low_fps > 0) snprintf(b, sizeof b, "%.0f", m.low_fps); else snprintf(b, sizeof b, "-");
		const float low = wide(plain, 19, digits == 2 ? "00" : "000"); const ImU32 c = m.low_fps > 0 ? rate(m.low_fps, 0.8, 0.55) : PANEL_DIM;
		text(plain, 19, R, base, c, b, true); text(plain, 19, R - low - S(8), base, c, "1% low", true);
	}

	/* the last frames, the newest at the right: whole pixels, so every bar is as wide as the next */
	const float top = target * 2.4f, gy = y + S(full ? 126 : 80), gh = S(full ? 54 : 20), step = fmaxf(2.0f, S(3)), gap = step >= 3 ? fmaxf(1.0f, S(1)) : 0.0f;
	static float ms[512]; int nb = (int)((R - L) / step); if (nb > 512) nb = 512; const int n = metrics_frame_times(ms, nb);
	for (int i = 0; i < n; i++) {
		const float t = ms[i], bx = R - (n - i) * step; const ImU32 c = t < target * 1.25f ? PANEL_GOOD : t < slow ? PANEL_MID : PANEL_BAD;
		dl->AddRectFilled(ImVec2(bx, gy - fmaxf(1.0f, floorf(fminf(t, top) / top * gh))), ImVec2(bx + step - gap, gy), c);
	}
	g_panel_end = y + h;
	if (!full) return;
	if (limited) {
		const float ty = gy - floorf(target / top * gh), dash = S(5), pitch = S(9), lw = fmaxf(1.0f, S(1));
		for (float d = L; d < R; d += pitch) dl->AddRectFilled(ImVec2(d, ty), ImVec2(fminf(d + dash, R), ty + lw), PANEL_WHITE);
		snprintf(b, sizeof b, "%d FPS", limit); const float tw = wide(plain, 16, b);
		dl->AddRectFilled(ImVec2(R - tw - S(5), ty - S(24)), ImVec2(R, ty - S(2)), IM_COL32(13, 16, 21, 215), S(3));   /* (readable over a slow frame's tall bar too) */
		text(plain, 16, R, ty - S(8), PANEL_WHITE, b, true);
	}

	/* what the PC is doing: a name, a bar, the number, and what goes with it */
	float ry = y + S(142);
	auto row = [&](const char *name, ImU32 c, double part, const char *value, const char *more) {
		const float bl = ry + S(17), gx = L + S(66), gt = ry + S(6), gw = S(94), gb = S(10);
		text(bold, 19, L, bl, c, name);
		dl->AddRectFilled(ImVec2(gx, gt), ImVec2(gx + gw, gt + gb), IM_COL32(52, 58, 66, 255), gb * 0.5f);
		if (part > 0) dl->AddRectFilled(ImVec2(gx, gt), ImVec2(gx + fmaxf(gb, floorf(gw * (float)(part > 1 ? 1 : part))), gt + gb), c, gb * 0.5f);
		text(plain, 19, L + S(238), bl, *value == '-' ? PANEL_DIM : PANEL_WHITE, value, true);
		if (*more) text(plain, 16, R, bl, PANEL_DIM, more, true);
		ry += S(32);
	};
	auto percent = [&](double v) { if (m.pc_known && v >= 0) snprintf(b, sizeof b, "%.0f%%", v); else snprintf(b, sizeof b, "-"); return b; };
	auto memory = [&](const char *name, ImU32 c, double used, double total) {
		char of[32] = ""; const bool ok = m.pc_known && used >= 0;
		if (ok) snprintf(b, sizeof b, "%.1f GB", used / 1024); else snprintf(b, sizeof b, "-");
		if (ok && total > 0) snprintf(of, sizeof of, "of %.1f", total / 1024);
		row(name, c, ok && total > 0 ? used / total : 0, b, of);
	};
	if (wait || has_gpu) {
		char t[16] = "", p[16] = "", more[40];
		if (m.pc_known && pc.gpu_temp_c >= 0) snprintf(t, sizeof t, "%.0f \xC2\xB0""C", pc.gpu_temp_c);
		if (m.pc_known && pc.gpu_power_w >= 0) snprintf(p, sizeof p, "%.0f W", pc.gpu_power_w);
		snprintf(more, sizeof more, "%s%s%s", t, *t && *p ? "   " : "", p);
		row("GPU", PANEL_GPU, m.pc_known ? pc.gpu_pct / 100 : 0, percent(pc.gpu_pct), more);
	}
	if (wait || has_cpu) row("CPU", PANEL_CPU, m.pc_known ? pc.cpu_pct / 100 : 0, percent(pc.cpu_pct), "");
	if (wait || has_vram) memory("VRAM", PANEL_GPU, pc.vram_mb, pc.vram_total_mb);
	if (wait || has_ram) memory("RAM", PANEL_RAM, pc.ram_mb, pc.ram_total_mb);

	if (!lines) return;
	dl->AddRectFilled(ImVec2(L, ry + S(2)), ImVec2(R, ry + S(2) + fmaxf(1.0f, S(1))), IM_COL32(60, 66, 76, 255));
	ry += S(10);
	if (m.picture_w > 0) {
		if (m.render_scale > 0) snprintf(b, sizeof b, "%dx, %dx%d", m.render_scale, m.picture_w, m.picture_h); else snprintf(b, sizeof b, "%dx%d", m.picture_w, m.picture_h);
		text(plain, 16, L, ry + S(17), PANEL_PICTURE, "Picture"); text(plain, 16, R, ry + S(17), PANEL_WHITE, b, true); ry += S(25);
	}
	if (has_ms) {
		if (m.gpu_ms >= 0) snprintf(b, sizeof b, "%.1f ms", m.gpu_ms); else snprintf(b, sizeof b, "-");
		text(plain, 16, L, ry + S(17), PANEL_TIME, "GPU per frame"); text(plain, 16, R, ry + S(17), PANEL_WHITE, b, true);
	}
}
static void build_marks(void) {
	ImDrawList *dl = g_intro ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList();   /* over the game's frame (LOAD), under the bar and its menus; over the touch card */
	g_panel_end = 0;
	if (g_panel) build_panel(dl);
	if (g_nosd) {   /* RECOMP_OSD=3, the technical lines: plain text on a dark panel in the same corner */
		ImFont *font = ImGui::GetFont(); const float k = fmaxf(0.7f, ImGui::GetIO().DisplaySize.y / 1080.0f), fs = floorf(20 * k), pad = floorf(8 * k), lh = floorf(24 * k), x = floorf(12 * k), y = x + g_bar_h * g_bar_vis; float wmax = 0;
		for (int i = 0; i < g_nosd; i++) { ImVec2 sz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, g_osd[i]); if (sz.x > wmax) wmax = sz.x; }
		g_panel_end = y + g_nosd * lh + 2 * pad;
		dl->AddRectFilled(ImVec2(x, y), ImVec2(x + wmax + 2 * pad, g_panel_end), IM_COL32(13, 16, 21, 189));
		for (int i = 0; i < g_nosd; i++) dl->AddText(font, fs, ImVec2(x + pad, y + pad + i * lh), IM_COL32(255, 255, 255, 255), g_osd[i]);
	}
	if (g_rear[2] > 0) dl->AddRect(ImVec2(g_rear[0], g_rear[1]), ImVec2(g_rear[0] + g_rear[2], g_rear[1] + g_rear[3]), IM_COL32(255, 170, 60, 140), 0.0f, 2.0f);   /* (rounding 0, thickness 2: ImGui 1.92.8+ argument order -- the old (0, 0, 2.0f) put 2 in `flags`, an ImGui user-error assert) */
	for (int i = 0; i < g_nmarks; i++) {
		const OverlayMark &m = g_marks[i];
		ImU32 col = m.rear ? IM_COL32(255, 170, 60, 230) : IM_COL32(80, 200, 255, 230);   /* rear orange, front blue */
		float r = m.cursor ? 14.f : 10.f;
		if (m.pressed) dl->AddCircleFilled(ImVec2(m.x, m.y), r, (col & 0x00ffffff) | IM_COL32(0, 0, 0, 120));
		dl->AddCircle(ImVec2(m.x, m.y), r, col, 0, 2.5f);
		if (m.cursor) { dl->AddLine(ImVec2(m.x - r - 4, m.y), ImVec2(m.x + r + 4, m.y), col, 1.5f); dl->AddLine(ImVec2(m.x, m.y - r - 4), ImVec2(m.x, m.y + r + 4), col, 1.5f); }
	}
}
/* the save-data dialog (apputil.c through savedlg.h): the game's save / load / delete list, a yes/no question,
 * or a card the game closes itself (Saving..., a progress bar) -- over the picture while the game waits on it,
 * the game running underneath (it polls the dialog every frame; nothing pauses). The pad: up/down (left/right
 * on a question), Cross to choose, Circle to go back; the keyboard: arrows, Enter or Space, Escape or
 * Backspace; the mouse: hover and click. window.c hands this the keys and the pad while overlay_dialog_active
 * (ImGui's SDL backend polls the pad itself, so its buttons arrive whatever the routing). */
static int g_sd_seq = -1, g_sd_sel; static bool g_sd_armed;
/* A local confirmation stays on the same guest list step. */
static int g_sd_delete_id = -1;
static bool g_sd_delete_accept;
int overlay_dialog_active(void) {
	if (!g_ctx || !g_has_window) return 0;
	if (ime_active()) return 1;
	SaveDlgView v; const int k = savedlg_view(&v); savedlg_release();
	return k == SAVEDLG_LIST || k == SAVEDLG_YESNO;
}
static const ImGuiKey K_UP[] = {ImGuiKey_UpArrow, ImGuiKey_W, ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp};
static const ImGuiKey K_DOWN[] = {ImGuiKey_DownArrow, ImGuiKey_S, ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown};
static const ImGuiKey K_SIDE[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_A, ImGuiKey_D, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight};
static const ImGuiKey K_OK[] = {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space, ImGuiKey_GamepadFaceDown};
static const ImGuiKey K_BACK[] = {ImGuiKey_Escape, ImGuiKey_Backspace, ImGuiKey_GamepadFaceRight};
static const ImGuiKey K_DELETE[] = {ImGuiKey_Delete, ImGuiKey_GamepadFaceLeft};
template <size_t N> static bool keys_pressed(const ImGuiKey (&k)[N], bool repeat = true) { for (ImGuiKey x : k) if (ImGui::IsKeyPressed(x, repeat)) return true; return false; }
template <size_t N> static bool keys_down(const ImGuiKey (&k)[N]) { for (ImGuiKey x : k) if (ImGui::IsKeyDown(x)) return true; return false; }

/* the window that asks: a sentence, a softer one under it, maybe a gauge, and the choices one under another. *sel is the choice you
 * are on: Up and Down, the D-pad, the left stick or the mouse. A key or button still down from before it opened answers nothing.
 * On a controller the button that confirms is the game's own (settings "confirm_button"). Returns the choice picked, or: */
enum { ASK_NONE = -1, ASK_BACK = -2 };
static int ask_window(const char *text, const char *soft, const char *const *rows, int n, int *sel, float gauge = -1, const char *under = nullptr) {
	const Pic p = pic_rect(); float k = p.k * menu_k();
	static MsgText m, s, u; float h, wide, ty, sy = 0, gy = 0, uy = 0, ry;
	for (int pass = 0; ; pass++) {   /* (its height is known once its words are laid out; too big for the window: smaller) */
		wide = 280 * k; msg_layout(m, text, k, wide - 40 * k); ty = 28 * k; float y = ty + (m.lines - 1) * 21 * k;
		if (soft) { msg_layout(s, soft, k, wide - 36 * k, 17); sy = y + 20 * k; y = sy + (s.lines - 1) * 19 * k; }
		if (gauge >= 0) { gy = y + 21 * k; y = gy; }
		if (under) { msg_layout(u, under, k, wide - 36 * k, 17); uy = y + 18 * k; y = uy + (u.lines - 1) * 19 * k; }
		ry = y + 24 * k; h = ry + n * 31.5f * k - 5.5f * k + 27 * k;
		const float fit = fminf((ImGui::GetIO().DisplaySize.y - 16) / h, (ImGui::GetIO().DisplaySize.x - 16) / wide);
		if (fit >= 1 || pass) break;
		k *= fit;
	}
	const float cx = roundf((fmaxf(p.x0, 0) + fminf(p.x1, ImGui::GetIO().DisplaySize.x)) * 0.5f), cy = (fmaxf(p.y0, 0) + fminf(p.y1, ImGui::GetIO().DisplaySize.y)) * 0.5f, edge = 6 * k;
	const ImVec2 a(roundf(cx - wide * 0.5f), roundf(cy - h * 0.5f)), b(roundf(cx + wide * 0.5f), roundf(cy + h * 0.5f));
	ImGui::SetNextWindowPos(ImVec2(a.x - edge, a.y - edge), ImGuiCond_Always); ImGui::SetNextWindowSize(ImVec2(b.x - a.x + 2 * edge, b.y - a.y + 2 * edge), ImGuiCond_Always);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0)); ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0); ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
	ImGui::Begin("##ask", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBackground);
	char cb[16]; const bool circle = nova_title() && std::strcmp(settings_str("confirm_button", "circle", cb, sizeof cb), "cross") != 0;
	const ImGuiKey OK[] = {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space, circle ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown};
	const ImGuiKey BACK[] = {ImGuiKey_Escape, ImGuiKey_Backspace, circle ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight};
	static bool armed; static const char *last; if (ImGui::IsWindowAppearing() || last != text) { *sel = 0; armed = false; last = text; }   /* (one window right after another counts as a new one) */
	if (!armed && !keys_down(OK) && !keys_down(BACK)) armed = true;
	int picked = ASK_NONE;
	if (keys_pressed(K_UP)) *sel = (*sel + n - 1) % n;
	if (keys_pressed(K_DOWN)) *sel = (*sel + 1) % n;
	ImDrawList *dl = ImGui::GetWindowDrawList();
	gl::ask_frame(dl, a, b, k);
	msg_draw(dl, m, cx, a.y + ty, 21 * k, true, gl::M().text, 1);
	if (soft) msg_draw(dl, s, cx, a.y + sy, 19 * k, true, gl::M().soft, 1);
	if (gauge >= 0) {
		const float gx = 86 * k, gh = fmaxf(2.0f, 2.5f * k), y = roundf(a.y + gy);
		dl->AddRectFilled(ImVec2(cx - gx, y - gh), ImVec2(cx + gx, y + gh), gl::col(gl::L().gauge_bg)); dl->AddRect(ImVec2(cx - gx, y - gh), ImVec2(cx + gx, y + gh), gl::col(gl::M().row));
		dl->AddRectFilled(ImVec2(cx - gx, y - gh), ImVec2(cx - gx + 2 * gx * fminf(1, gauge), y + gh), gl::col(gl::L().gauge));
	}
	if (under) msg_draw(dl, u, cx, a.y + uy, 19 * k, true, gl::M().soft, 1);
	const bool moved = ImGui::GetIO().MouseDelta.x || ImGui::GetIO().MouseDelta.y;
	for (int i = 0; i < n; i++) {
		const ImVec2 r0(roundf(cx - 86 * k), roundf(a.y + ry + i * 31.5f * k)), r1(roundf(cx + 86 * k), roundf(a.y + ry + i * 31.5f * k + 26 * k));
		ImGui::SetCursorScreenPos(r0); ImGui::PushID(i);
		if (ImGui::InvisibleButton("##row", ImVec2(r1.x - r0.x, r1.y - r0.y))) { *sel = i; picked = i; }
		if (ImGui::IsItemHovered() && moved) *sel = i;
		ImGui::PopID();
	}
	for (int i = 0; i < n; i++) {   /* (after the mouse has moved the choice: only one is lit) */
		const ImVec2 r0(roundf(cx - 86 * k), roundf(a.y + ry + i * 31.5f * k)), r1(roundf(cx + 86 * k), roundf(a.y + ry + i * 31.5f * k + 26 * k));
		gl::ask_row(dl, r0, r1, i == *sel, k);
		static MsgText r; msg_layout(r, rows[i], k, 160 * k); msg_draw(dl, r, cx, (r0.y + r1.y) * 0.5f, 0, true, gl::M().text, 1);
	}
	if (picked == ASK_NONE && armed) { if (keys_pressed(OK, false)) picked = *sel; else if (keys_pressed(BACK, false)) picked = ASK_BACK; }
	ImGui::End(); ImGui::PopStyleVar(3);
	return picked;
}

/* The game keeps polling SceIme while this independent editor
 * holds input. The window only submits an answer to the current guest request. */
struct NameEditor {
	unsigned seq = 0;
	unsigned limit = 0;
	bool open = false, pad = false, armed = false, answered = false;
	bool upper = false, symbols = false;
	int row = 0, col = 0;
	char text[sizeof(ImeView::text)] = {};
	std::string accepted;
};

static unsigned name_units(const char *text) {
	unsigned units = 0;
	while (*text) {
		unsigned ch;
		text += ImTextCharFromUtf8(&ch, text, nullptr);
		units += ch > 0xffff ? 2 : 1;
	}
	return units;
}

static int name_edited(ImGuiInputTextCallbackData *data) {
	NameEditor &editor = *static_cast<NameEditor *>(data->UserData);
	if (name_units(data->Buf) <= editor.limit) {
		editor.accepted.assign(data->Buf, data->BufTextLen);
	} else {
		int caret = data->CursorPos;
		data->DeleteChars(0, data->BufTextLen);
		data->InsertChars(0, editor.accepted.c_str());
		if (caret > data->BufTextLen) caret = data->BufTextLen;
		while (caret > 0 && (static_cast<unsigned char>(data->Buf[caret]) & 0xc0) == 0x80) --caret;
		data->CursorPos = data->SelectionStart = data->SelectionEnd = caret;
	}
	return 0;
}

static void name_backspace(NameEditor &editor) {
	size_t n = std::strlen(editor.text);
	if (!n) return;
	do { --n; } while (n && (static_cast<unsigned char>(editor.text[n]) & 0xc0) == 0x80);
	editor.text[n] = 0;
}

static bool name_key_grid(NameEditor &editor, bool select) {
	static const char *const letters[] = {"qwertyuiop", "asdfghjkl-", "zxcvbnm.'_"};
	static const char *const symbols[] = {"1234567890", "@#$%&*+=?!", "()[]{}:;,/"};
	static const char *const actions[] = {"Case", "Symbols", "Space", "Erase", "Done"};
	static const ImGuiKey left[] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft};
	static const ImGuiKey right[] = {ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight};
	static const ImGuiKey up[] = {ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp};
	static const ImGuiKey down[] = {ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown};
	if (editor.armed) {
		if (keys_pressed(up)) editor.row = (editor.row + 3) % 4;
		if (keys_pressed(down)) editor.row = (editor.row + 1) % 4;
		const int step = editor.row == 3 ? 2 : 1;
		if (keys_pressed(left)) editor.col = (editor.col + 10 - step) % 10;
		if (keys_pressed(right)) editor.col = (editor.col + step) % 10;
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, true)) name_backspace(editor);
		if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) editor.upper = !editor.upper;
	}
	const float gap = ImGui::GetStyle().ItemSpacing.x;
	const float width = (ImGui::GetContentRegionAvail().x - 9 * gap) / 10;
	bool done = false;
	for (int row = 0; row < 4; ++row) {
		const bool action = row == 3;
		for (int i = 0; i < (action ? 5 : 10); ++i) {
			if (i) ImGui::SameLine();
			const bool focused = editor.row == row && (action ? editor.col / 2 : editor.col) == i;
			ImGui::PushID(row * 10 + i);
			if (focused) {
				ImGui::PushStyleColor(ImGuiCol_Button, gl::L().select);
				ImGui::PushStyleColor(ImGuiCol_ButtonHovered, gl::L().select);
				ImGui::PushStyleColor(ImGuiCol_ButtonActive, gl::L().select);
				ImGui::PushStyleColor(ImGuiCol_Text, gl::L().btn_ink);
			}
			char ch = action ? 0 : (editor.symbols ? symbols : letters)[row][i];
			if (!editor.symbols && editor.upper && ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
			char key[] = {ch, 0};
			const bool clicked = ImGui::Button(action ? actions[i] : key,
				ImVec2(action ? 2 * width + gap : width, ImGui::GetFrameHeight() + 5));
			if (focused) ImGui::PopStyleColor(4);
			ImGui::PopID();
			if (!clicked && !(focused && select)) continue;
			if (action) {
				switch (i) {
				case 0: editor.upper = !editor.upper; break;
				case 1: editor.symbols = !editor.symbols; break;
				case 2: ch = ' '; break;
				case 3: name_backspace(editor); break;
				case 4: done = true; break;
				}
			}
			const size_t n = std::strlen(editor.text);
			if (ch && n + 1 < sizeof editor.text && name_units(editor.text) < editor.limit) {
				editor.text[n] = ch;
				editor.text[n + 1] = 0;
			}
		}
	}
	return done;
}

static void build_name_editor(float w, float h) {
	static NameEditor editor;
	ImeView v;
	if (!ime_view(&v)) { editor.open = false; return; }
	const bool opened = !editor.open || v.seq != editor.seq;
	if (opened) {
		editor = NameEditor{};
		editor.open = true;
		editor.seq = v.seq;
		editor.limit = v.max_utf16;
		char mode[8]; settings_str("input_mode", "auto", mode, sizeof mode);
		editor.pad = !std::strcmp(mode, "pad") ||
			(std::strcmp(mode, "kbm") && window_gamepad_connected() && !window_kbm_active());
		std::snprintf(editor.text, sizeof editor.text, "%s", v.text);
		editor.accepted = editor.text;
	}
	if (editor.answered) return;
	static const ImGuiKey opening[] = {ImGuiKey_C, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space,
		ImGuiKey_Escape, ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadStart};
	if (!editor.armed && !keys_down(opening) && !ImGui::IsAnyMouseDown()) editor.armed = true;
	/* Match the other host dialogs and keep the name above the keys. */
	const float scale = panel_scale(w, h);
	const PanelStyle style(scale);
	const gl::Scope gs(g_menu_font, ImGui::GetFontSize() * (g_menu_font ? 1.2f : 1.0f));   /* (the game's font, colours and square frames: game_look.h) */
	ImGui::SetNextWindowPos(ImVec2(w / 2, h / 2), ImGuiCond_Always, ImVec2(.5f, .5f));
	ImGui::SetNextWindowSize(ImVec2(fminf(w - 16, (editor.pad ? 600 : 460) * scale), 0), ImGuiCond_Always);
	if (opened) ImGui::SetNextWindowFocus();
	ImGui::Begin("##character-name-dialog", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
		ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
	gl::card_title("Character name", 22 * scale);
	bool confirm = false, cancel = false;
	if (editor.pad) {
		gl::card_title(editor.text[0] ? editor.text : "Enter a name", 19 * scale);
		ImGui::TextDisabled("%u / %u", name_units(editor.text), editor.limit);
		const bool select = editor.armed && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5 * scale, 6 * scale));
		ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3 * scale, 4 * scale));
		confirm = name_key_grid(editor, select);
		ImGui::PopStyleVar(2);
		confirm |= editor.armed && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false);
		cancel = editor.armed && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
		gl::muted_wrapped("D-pad Move   |   A / Cross Select   |   Start Confirm   |   B / Circle Cancel");
	} else {
		if (opened) ImGui::SetKeyboardFocusHere();
		ImGui::PushFont(nullptr, 18 * scale);
		ImGui::SetNextItemWidth(-1);
		confirm = ImGui::InputText("##character-name", editor.text, sizeof editor.text,
			ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll |
			ImGuiInputTextFlags_CallbackEdit, name_edited, &editor) && editor.armed;
		ImGui::PopFont();
		cancel = editor.armed && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
		ImGui::TextDisabled("%u / %u", name_units(editor.text), editor.limit);
	}
	ImGui::Separator();
	ImGui::BeginDisabled(!editor.armed);
	cancel |= ImGui::Button("Cancel");
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!editor.armed || !editor.text[std::strspn(editor.text, " ")]);
	confirm |= gl::primary_button("Confirm");
	ImGui::EndDisabled();
	ImGui::End();
	if (cancel) ime_cancel(editor.seq);
	else if (confirm && editor.armed && editor.text[std::strspn(editor.text, " ")]) ime_submit(editor.seq, editor.text);
	else return;
	editor.answered = true;
}

/* Nova stores name/classLvN/playtime in one metadata field.
 * The last two slashes are separators even when a player's name has slashes. */
static void save_card_text(const SaveDlgRow &row, bool english, std::string &name, std::string &progress) {
	name = row.title;
	progress = nova_save_subtitle(row.sub, english);
	const size_t time = progress.rfind('/');
	const size_t player = time == std::string::npos || time == 0 ? std::string::npos : progress.rfind('/', time - 1);
	if (player == std::string::npos || player == 0 || player + 1 >= time || time + 1 >= progress.size()) return;
	const size_t level = progress.rfind("Lv", time);
	if (level == std::string::npos || level <= player + 1 || level + 2 >= time ||
	    progress.find_first_not_of("0123456789", level + 2) != time) return;
	name = progress.substr(0, player);
	progress = progress.substr(player + 1, level - player - 1) + "  ·  Lv. " +
		progress.substr(level + 2, time - level - 2) + "  ·  " + progress.substr(time + 1);
}

static void build_save_dialog(float w, float hgt) {
	SaveDlgView v; const int kind = savedlg_view(&v);
	if (kind == SAVEDLG_NONE) { savedlg_release(); g_sd_seq = -1; return; }
	const bool nova = nova_title(), en = nova && nova_save_english();
	const bool mouse_keys = window_kbm_active() || !window_gamepad_connected();
	const bool new_step = v.seq != g_sd_seq;
	if (new_step) {
		g_sd_seq = v.seq; g_sd_sel = kind == SAVEDLG_LIST ? v.focus : 0; g_sd_armed = false;
		g_sd_delete_id = -1;
	}
	/* a key already down as the step appeared (the press that asked the game to save) answers nothing */
	if (!g_sd_armed && !keys_down(K_OK) && !keys_down(K_BACK) && (!nova || !keys_down(K_DELETE))) g_sd_armed = true;
	const bool ok = g_sd_armed && !keys_down(K_BACK) && keys_pressed(K_OK);
	const bool back = g_sd_armed && keys_pressed(K_BACK);
	int answer = 0; bool answered = false, moved = new_step;
	int ask_delete = -1, delete_id = -1;
	const float s = panel_scale(w, hgt);
	const PanelStyle style(s);
	const gl::Scope gs(g_menu_font, ImGui::GetFontSize() * (g_menu_font ? 1.2f : 1.0f));   /* (the game's font, colours and square frames: game_look.h) */
	const bool confirming_delete = kind == SAVEDLG_LIST && g_sd_delete_id >= 0;
	ImGui::SetNextWindowPos(ImVec2(w * 0.5f, hgt * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(fminf(w - 24, (kind == SAVEDLG_LIST && !confirming_delete ? 672 : 464) * s), 0), ImGuiCond_Always);
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ImVec2(w, hgt), gl::col(gl::L().dim));
	ImGui::Begin("##savedlg", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
	const ImU32 dim = ImGui::GetColorU32(ImGuiCol_TextDisabled), txt = ImGui::GetColorU32(ImGuiCol_Text);
	const char *heading = v.disp == 2 ? "Load saved data" : v.disp == 3 ? "Delete saved data" : "Save game";
	if (nova) {
		gl::card_title(confirming_delete ? "Delete saved data?" : heading, 23 * s);
	}
	if (confirming_delete) {
		for (int i = 0; i < v.nrows; i++) {
			const SaveDlgRow &r = v.rows[i];
			if (r.id != (uint32_t)g_sd_delete_id) continue;
			std::string name, progress;
			save_card_text(r, en, name, progress);
			ImGui::TextWrapped("Slot %u  ·  %s", r.id + 1, name.c_str());
			if (!progress.empty()) gl::muted_wrapped(progress.c_str());
			break;
		}
		gl::muted_wrapped("This save will move to the deleted saves folder.");
		ImGui::Spacing();
		if (g_sd_armed && (keys_pressed(K_SIDE, false) || keys_pressed(K_UP, false) || keys_pressed(K_DOWN, false)))
			g_sd_delete_accept = !g_sd_delete_accept;
		bool cancel = (g_sd_delete_accept ? ImGui::Button("Cancel") : gl::primary_button("Cancel")) || back;
		ImGui::SameLine();
		if (g_sd_delete_accept) {
			ImGui::PushStyleColor(ImGuiCol_Button, gl::L().red);
			ImGui::PushStyleColor(ImGuiCol_Text, gl::L().btn_ink);
		}
		bool remove = ImGui::Button("Delete");
		if (g_sd_delete_accept) ImGui::PopStyleColor(2);
		if (ok) {
			cancel |= !g_sd_delete_accept;
			remove |= g_sd_delete_accept;
		}
		if (cancel || remove) {
			if (!cancel) delete_id = g_sd_delete_id;
			g_sd_delete_id = -1;
			g_sd_armed = false;
		}
	} else if (kind == SAVEDLG_LIST) {
		const bool manage = nova && (v.disp == 1 || v.disp == 2);
		if (!nova) { ImGui::TextUnformatted(v.title[0] ? v.title : "Saved data"); ImGui::Separator(); }
		if (g_sd_armed && v.nrows) {
			if (keys_pressed(K_UP) && g_sd_sel > 0) { g_sd_sel--; moved = true; }
			if (keys_pressed(K_DOWN) && g_sd_sel < v.nrows - 1) { g_sd_sel++; moved = true; }
		}
		if (g_sd_sel >= v.nrows) { g_sd_sel = v.nrows ? v.nrows - 1 : 0; moved = true; }
		if (!v.nrows) gl::muted_wrapped("There are no saves to show.");
		else {
			const float lh = ImGui::GetTextLineHeight(), rowh = 3 * lh + (nova ? 24 : 12) * s;
			const float gap = ImGui::GetStyle().ItemSpacing.y;
			const float list_height = rowh * v.nrows + gap * (v.nrows - 1);
			ImGui::BeginChild("rows", ImVec2(0, fminf(list_height, fmaxf(rowh, hgt - 164 * s))));
			ImFont *font = ImGui::GetFont(); const float fs = ImGui::GetFontSize();
			if (nova) {
				const ImVec4 clear(0, 0, 0, 0);
				ImGui::PushStyleColor(ImGuiCol_Header, clear);
				ImGui::PushStyleColor(ImGuiCol_HeaderHovered, clear);
				ImGui::PushStyleColor(ImGuiCol_HeaderActive, clear);
			}
			for (int i = 0; i < v.nrows; i++) {
				const SaveDlgRow &r = v.rows[i];
				ImGui::PushID(i);
				const ImVec2 p = ImGui::GetCursorScreenPos(); const float rw = ImGui::GetContentRegionAvail().x;
				/* The secondary action has a hit area of its own. */
				const bool can_delete = manage && r.can_delete;
				const float delete_w = can_delete ? ImGui::CalcTextSize("Delete…").x + 2 * ImGui::GetStyle().FramePadding.x : 0;
				const float select_w = can_delete ? fmaxf(1, rw - delete_w - 20 * s) : 0;
				if (ImGui::Selectable("##row", i == g_sd_sel, 0, ImVec2(select_w, rowh))) { answer = i; answered = true; }
				const bool hovered = ImGui::IsItemHovered();
				if (hovered && (ImGui::GetIO().MouseDelta.x || ImGui::GetIO().MouseDelta.y)) g_sd_sel = i;
				if (moved && i == g_sd_sel) ImGui::SetScrollHereY(0.5f);
				ImDrawList *dl = ImGui::GetWindowDrawList();
				if (nova) {
					/* Character and progress get the left column.
					 * Date and the row action stay on the right. */
					const bool selected = i == g_sd_sel;
					const ImVec2 end(p.x + rw, p.y + rowh);
					dl->AddRectFilled(p, end, gl::col(selected ? gl::L().select_fill : hovered ? gl::L().box : gl::L().fill));
					dl->AddRect(p, end, gl::col(selected ? gl::L().select : gl::L().rim), 0, selected ? 2.0f : 1.0f);
						dl->AddLine(ImVec2(p.x + 0.5f, p.y), ImVec2(p.x + 0.5f, end.y), gl::col(gl::L().rim_lit));
					char slot[24]; std::snprintf(slot, sizeof slot, "Slot %u", r.id + 1);
					const float pad = 12 * s, right = end.x - pad;
					const float slot_w = font->CalcTextSizeA(fs, FLT_MAX, 0, slot).x;
					const float date_w = font->CalcTextSizeA(fs, FLT_MAX, 0, r.date).x;
					const float text_end = right - fmaxf(slot_w, fmaxf(date_w, delete_w)) - pad;
					float text_x = p.x + pad;
					if (r.exists && g_save_icon && rw >= 310 * s) {
						const float icon_size = rowh - 2 * pad;
						const ImVec2 a(text_x, p.y + pad), b(a.x + icon_size, a.y + icon_size);
						dl->AddImageRounded((ImTextureID)(intptr_t)g_save_icon, a, b, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 5 * s);
						text_x = b.x + pad;
					}
					const ImVec4 clip(text_x, p.y, fmaxf(text_x, text_end), end.y);
					std::string name, progress;
					save_card_text(r, en, name, progress);
					const auto detail = nova_save_detail(r.detail, en);
					dl->AddText(font, 19 * s, ImVec2(text_x, p.y + 7 * s), txt, name.c_str(), nullptr, 0, &clip);
					dl->AddText(font, fs, ImVec2(text_x, p.y + 12 * s + lh), dim, progress.c_str(), nullptr, 0, &clip);
					dl->AddText(font, fs, ImVec2(text_x, p.y + 14 * s + 2 * lh), dim, detail.c_str(), nullptr, 0, &clip);
					dl->AddText(font, fs, ImVec2(right - slot_w, p.y + 5 * s), gl::col(selected ? gl::L().select : gl::L().title), slot);
					dl->AddText(font, fs, ImVec2(right - date_w, p.y + 5 * s + lh), dim, r.date);
				} else {
					const float text_x = p.x + 6 * s;
					dl->AddText(font, fs, ImVec2(text_x, p.y + 4 * s), txt, r.title);
					dl->AddText(font, fs, ImVec2(text_x, p.y + 6 * s + lh), txt, r.exists ? r.sub : "(empty)");
					if (r.exists) {
						dl->AddText(font, fs, ImVec2(text_x, p.y + 8 * s + 2 * lh), dim, r.detail);
						const float date_w = font->CalcTextSizeA(fs, FLT_MAX, 0, r.date).x;
						dl->AddText(font, fs, ImVec2(p.x + rw - date_w - 6 * s, p.y + 4 * s), dim, r.date);
					}
				}
				if (can_delete) {
					ImGui::SameLine(0, 0);
					ImGui::SetCursorScreenPos(ImVec2(p.x + rw - delete_w - 12 * s, p.y + rowh - ImGui::GetFrameHeight() - 5 * s));
					ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
					ImGui::PushStyleColor(ImGuiCol_Button, gl::L().box);
					if (ImGui::Button("Delete…", ImVec2(delete_w, 0))) { g_sd_sel = i; ask_delete = (int)r.id; }
					ImGui::PopStyleColor();
					ImGui::PopStyleVar();
				}
				ImGui::PopID();
			}
			if (nova) ImGui::PopStyleColor(3);
			ImGui::EndChild();
		}
		if (manage && v.nrows && v.rows[g_sd_sel].can_delete && g_sd_armed && keys_pressed(K_DELETE, false))
			ask_delete = (int)v.rows[g_sd_sel].id;
		if (ok && v.nrows) { answer = g_sd_sel; answered = true; }
		ImGui::Separator();
		if (ImGui::Button("Back") || back) { answer = SAVEDLG_CANCEL; answered = true; }
		const bool can_delete = manage && v.nrows && v.rows[g_sd_sel].can_delete;
		const char *hint = !nova ? "Cross or Enter  Select   |   Circle or Esc  Back" :
			mouse_keys ? (can_delete ? "Enter  Select   |   Del  Delete" : "Enter  Select") :
			(can_delete ? "A / Cross  Select   |   X / Square  Delete" : "A / Cross  Select");
		if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(hint).x <=
		    ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		gl::muted_wrapped(hint);
	} else if (kind == SAVEDLG_YESNO) {
		ImGui::PushTextWrapPos(0); ImGui::TextUnformatted(v.msg[0] ? v.msg : "Continue?"); ImGui::PopTextWrapPos();
		ImGui::Spacing();
		if (g_sd_armed && (keys_pressed(K_SIDE) || keys_pressed(K_UP) || keys_pressed(K_DOWN))) g_sd_sel ^= 1;
		static const char *const names[2] = {"Yes", "No"};
		for (int b = 0; b < 2; b++) {
			if (b) ImGui::SameLine();
			const bool sel = g_sd_sel == b;
			const ImVec2 size(90 * s, 0);
			if (sel ? gl::primary_button(names[b], size) : ImGui::Button(names[b], size)) {
				answer = b ? SAVEDLG_NO : SAVEDLG_YES; answered = true;
			}
			if (ImGui::IsItemHovered() && (ImGui::GetIO().MouseDelta.x || ImGui::GetIO().MouseDelta.y)) g_sd_sel = b;
		}
		if (ok) { answer = g_sd_sel ? SAVEDLG_NO : SAVEDLG_YES; answered = true; }
		if (back) { answer = SAVEDLG_CANCEL; answered = true; }
		gl::muted_wrapped(mouse_keys ? "Enter  Confirm   |   Esc  Back" : "A / Cross  Confirm   |   B / Circle  Back");
	} else {   /* SAVEDLG_WAIT: the game closes it */
		ImGui::PushTextWrapPos(0); ImGui::TextUnformatted(v.msg[0] ? v.msg : "Please wait..."); ImGui::PopTextWrapPos();
		if (v.percent >= 0) ImGui::ProgressBar(v.percent / 100.0f, ImVec2(-1, 0));
	}
	ImGui::End();
	const int seq = v.seq;
	savedlg_release();   /* (before answering: savedlg_answer takes the same lock) */
	if (delete_id >= 0) {
		char message[256];
		const int result = savedlg_delete_nova_slot(seq, (uint32_t)delete_id, message, sizeof message);
		if (result) {   /* (deleted: it is gone from the list, no more to say) */
			std::fprintf(stderr, "    saves: slot %d not deleted: %s\n", delete_id, message);
			overlay_toast(std::strstr(message, "The save file is in") ? message : "The save couldn't be deleted.", 7.0);
		}
		return;
	}
	if (ask_delete >= 0 && !(answered && answer == SAVEDLG_CANCEL)) {
		g_sd_delete_id = ask_delete;
		g_sd_delete_accept = false;
		g_sd_armed = false;
		return;
	}
	if (answered) savedlg_answer(seq, answer);
}
/* everything the closed state shows, and the bar's state machine (see the file's header comment) */
static void build_closed(void) {
	ImGuiIO &io = ImGui::GetIO();
	const float w = io.DisplaySize.x, hgt = io.DisplaySize.y, dt = io.DeltaTime;
	const double t = ImGui::GetTime();
	g_bar_h = 0;
	const bool popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
	if (g_dismiss_req) {   /* Escape: the menus close, the bar leaves, and the pointer sitting in the top zone doesn't bring it straight back */
		g_dismiss_req = false;
		if (popup_open) ImGui::ClosePopupsExceptModals();
		g_bar_want = false; g_bar_pin_until = -1e9; g_bar_active_t = -1e9; g_hot_since = -1; g_hot_block = true;
	}
	if (g_has_window) {
		if (!g_toast_checked) {   /* the hint, once per game, on this overlay's first windowed frame */
			g_toast_checked = true;
			if (nova_title()) {   /* (Phantasy Star Nova is played without the touch screen: no card about it, and its title screen names the settings' key: title_legend) */
			} else if (!settings_has("touch_intro_shown")) {   /* the player's first game: the touch card first (it says where the menu is too) */
				g_intro = true; settings_set_int("menu_hint_shown", 1); settings_save(); g_paused = true; apply_pause();
			} else if (!settings_has("menu_hint_shown")) { g_toast_until = t + TOAST_S; overlay_toast("Menu: move the mouse to the top, or press [F10]", TOAST_S); settings_set_int("menu_hint_shown", 1); settings_save(); }
		}
		const ImVec2 m = io.MousePos;
		const bool inside = ImGui::IsMousePosValid(&m) && m.x >= 0 && m.x < w && m.y >= 0 && m.y < hgt;   /* (focused but outside the window, e.g. on the title bar: the backend reports a position there too) */
		const float bar_h = ImGui::GetFrameHeight();
		const bool in_hot = inside && m.y <= HOT_PX;
		if (!in_hot) { g_hot_since = -1; g_hot_block = false; }
		else if (g_hot_since < 0) g_hot_since = t;
		if (in_hot && !g_hot_block && t - g_hot_since >= HOT_DWELL_S) { g_bar_want = true; g_bar_active_t = t; }
		const bool over_bar = inside && g_bar_vis > 0 && m.y <= bar_h * g_bar_vis + 2;
		if (over_bar || popup_open || io.WantCaptureMouse || t < g_bar_pin_until) g_bar_active_t = t;
		if (g_bar_want && t - g_bar_active_t > HIDE_S) g_bar_want = false;
		/* the pull tab: with the pointer near the top while the bar is away, and with the hint */
		const bool near_top = inside && m.y < TAB_NEAR_PX;
		const float tab_target = (near_top || t < g_toast_until) && g_bar_vis <= 0.01f ? 1.0f : 0.0f;
		g_tab_a += (tab_target - g_tab_a) * (dt > 0.1f ? 1.0f : dt * 8.0f);
		if ((tab_target == 0.0f && g_tab_a < 0.02f) || g_bar_vis > 0.01f) g_tab_a = 0;   /* (gone at once as the bar arrives: the two never overlap) */
		/* the OS cursor: hidden after a few seconds still over the picture, back the moment it moves */
		const bool moved = m.x != g_last_mouse.x || m.y != g_last_mouse.y; g_last_mouse = m;
		if (moved || ImGui::IsAnyMouseDown()) g_idle_since = t;
		if (g_bar_vis <= 0 && !popup_open && !io.WantCaptureMouse && !g_paused && t - g_idle_since > CURSOR_HIDE_S) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
		if (g_touch_cursor && g_bar_vis <= 0 && !popup_open && !io.WantCaptureMouse) ImGui::SetMouseCursor(ImGuiMouseCursor_None);   /* (the touch mark stands in for it) */
	} else {   /* headless (the dump): no pointer; RECOMP_OVERLAY_DUMP_UI says what to show */
		if (g_force_bar) { g_bar_vis = 1; g_bar_want = true; }
		if (g_force_toast) { g_toast_until = t + TOAST_S; g_tab_a = 1; g_force_toast = false; overlay_toast("Menu: move the mouse to the top, or press [F10]", TOAST_S); }
	}
	{	/* the slide, at a fixed rate either way */
		const float target = g_bar_want ? 1.0f : 0.0f, step = dt > 0.1f ? 1.0f : dt / SLIDE_S;
		g_bar_vis += target > g_bar_vis ? fminf(step, target - g_bar_vis) : -fminf(step, g_bar_vis - target);
	}
	if (g_has_window) {   /* the shader prep (gfx_gpu.c): the card when it asks (after the touch card), how far it is while skipped */
		int done, total; double eta; const int ps = gfx_gpu_shader_prep(&done, &total, &eta);
		if (g_layout_ask && !g_layout_card && !g_intro && !g_open) { g_layout_card = true; g_open = true; apply_pause(); }   /* (the game waits for it: before the prep card) */
		else if (ps == 1 && g_together) gfx_gpu_shader_prep_skip();   /* (in co-op the shaders build behind the game: the card would only cover it) */
		else if (ps == 1 && !g_intro && !g_open && !g_layout_card) { g_prep_card = true; g_open = true; apply_pause(); }
		static bool behind; const bool now = ps == 2 && total > 0;   /* (the builds go on behind the game: the line says how far) */
		if (now) { char b[48]; std::snprintf(b, sizeof b, "Building shaders %d%%", (int)(100.0 * done / total)); overlay_busy(b); } else if (behind) overlay_busy(nullptr);
		behind = now;
	}
	if (g_bar_vis > 0) build_bar(w);
	if (g_tab_a > 0) build_tab(w, t);
	if (g_intro) build_intro();   /* (the touch card in place of the pause band; the markers drawn over it) */
	build_marks();
	if (g_has_window) {
		build_save_dialog(w, hgt);
		build_name_editor(w, hgt);
	}
	build_slot_labels(hgt);
	build_wheel(w, hgt);
	build_title(ImGui::GetBackgroundDrawList());
	msgs_take(t);   /* (last: a message lies over the keys' names on the HUD) */
	build_band(w);
	build_line(t);
}

/* shared by overlay_frame, overlay_marks and overlay_render_forced: builds one ImGui frame and renders
 * it into `target` with LOAD (never CLEAR -- the game's own frame, or the dump path's copy of it, is
 * already there and must show through everywhere the overlay doesn't draw). `have_window` picks
 * whether the SDL3 platform backend supplies DisplaySize/DeltaTime/mouse (interactive) or this
 * function sets them itself from the caller's w/h/dt_s (headless: see this file's own header
 * comment on the render paths). A frame that drew nothing (the bar away, no HUD) costs no render pass. */
static void render_frame(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s, bool have_window, void (*build)(void) = build_ui) {
	if (!g_ctx || !w || !h) return;
	ImGui::SetCurrentContext(g_ctx);
	ImGuiIO &io = ImGui::GetIO();
	/* Save and name dialogs read the backend's key state directly.
	 * ImGui's automatic widget navigation belongs to the full menu. */
	io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad);
	if (g_open) io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
	ImGui_ImplSDLGPU3_NewFrame();
	if (have_window) {
		ImGui_ImplSDL3_NewFrame(); stick_as_dpad();
	} else {
		io.DisplaySize = ImVec2((float)w, (float)h);
		io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
		io.DeltaTime = dt_s > 0 ? (float)dt_s : 1.0f / 60.0f;
	}
	ImGui::NewFrame();
	g_mouse_captured = io.WantCaptureMouse;   /* (computed by NewFrame from where the pointer was: the bar, a menu, the tab) */
	build();
	ImGui::Render();
	ImDrawData *dd = ImGui::GetDrawData();
	if (g_skip_draw || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0 || dd->TotalVtxCount == 0) return;
	/* RECOMP_OVERLAY_DEBUG=1: what ImGui handed the backend this frame -- per draw command, the vertices it
	 * indexes: their position box, how many are not finite, the first one's colour (a verification aid
	 * for the headless dump, where the picture can't be watched being drawn) */
	static int dbg = -1; if (dbg < 0) dbg = std::getenv("RECOMP_OVERLAY_DEBUG") != nullptr;
	if (dbg) {
		std::fprintf(stderr, "    overlay frame: %d lists, %d vtx, %d idx\n", dd->CmdListsCount, dd->TotalVtxCount, dd->TotalIdxCount);
		for (int l = 0; l < dd->CmdListsCount; l++) {
			const ImDrawList *dl = dd->CmdLists[l];
			for (int c = 0; c < dl->CmdBuffer.Size; c++) {
				const ImDrawCmd &pc = dl->CmdBuffer[c];
				if (!pc.ElemCount) continue;
				float x0 = FLT_MAX, y0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX; int bad = 0;
				for (unsigned i = 0; i < pc.ElemCount; i++) {
					const ImDrawVert &v = dl->VtxBuffer[dl->IdxBuffer[pc.IdxOffset + i] + pc.VtxOffset];
					if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.uv.x) || !std::isfinite(v.uv.y)) { bad++; continue; }
					x0 = fminf(x0, v.pos.x); y0 = fminf(y0, v.pos.y); x1 = fmaxf(x1, v.pos.x); y1 = fmaxf(y1, v.pos.y);
				}
				const ImDrawVert &v0 = dl->VtxBuffer[dl->IdxBuffer[pc.IdxOffset] + pc.VtxOffset];
				std::fprintf(stderr, "      list %d '%s' cmd %d: %u idx (vtx off %u, idx off %u) clip (%.0f,%.0f)-(%.0f,%.0f) pos box (%.1f,%.1f)-(%.1f,%.1f) nonfinite %d first col %08x uv (%.4f,%.4f) texdata %p (status %d, %dx%d)\n",
					l, dl->_OwnerName ? dl->_OwnerName : "?", c, pc.ElemCount, pc.VtxOffset, pc.IdxOffset, pc.ClipRect.x, pc.ClipRect.y, pc.ClipRect.z, pc.ClipRect.w, x0, y0, x1, y1, bad, v0.col, v0.uv.x, v0.uv.y,
					(void *)pc.TexRef._TexData, pc.TexRef._TexData ? (int)pc.TexRef._TexData->Status : -1, pc.TexRef._TexData ? pc.TexRef._TexData->Width : 0, pc.TexRef._TexData ? pc.TexRef._TexData->Height : 0);
			}
		}
	}
	/* mandatory before the render pass below: uploads the vertex/index buffers. It also acquires and
	 * submits a command buffer of its own whenever ImGui has a texture to create or update (the font
	 * atlas: the first frame, and any frame a new glyph is rasterised), with SDL's plain
	 * SDL_SubmitGPUCommandBuffer -- the backend is third_party code built without gpulock.h's renames
	 * -- so the whole call runs under the host's submit lock, as every submit must (gpulock.h) */
	gpu_lock(); ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd); gpu_unlock();
	SDL_GPUColorTargetInfo ti = {};
	ti.texture = target; ti.load_op = SDL_GPU_LOADOP_LOAD; ti.store_op = SDL_GPU_STOREOP_STORE; ti.cycle = false;
	SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ti, 1, nullptr);
	ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
	SDL_EndGPURenderPass(rp);
}
/* ---- the touch card (this file's header): the three ways to touch, the device last used highlighted */
enum { DEV_KBM, DEV_PAD, DEV_TOUCH };
static int g_intro_dev = -1; static double g_intro_done = -1;   /* the device highlighted (-1: not yet chosen); when the touch was made */
static double g_intro_at = -1;   /* headless (RECOMP_OVERLAY_DUMP_UI=intro@<seconds>): the moment of the loops drawn */
extern "C" int window_touch_contacts(int port, int *keys, int *xs, int *ys, int max);
/* the card's input icons: Kenney's Input Prompts (CC0), third_party/kenney-prompts/make.py's ICONS in this order, white
 * masks the card tints. Each pad family has seven from P_PAD: the left and right bumpers held and up, the south button
 * pressed and up, the left stick */
enum { P_OPTION, P_OPTION_UP, P_ALT, P_ALT_UP, P_MOUSE, P_MOUSE_LEFT, P_MOUSE_RIGHT, P_FINGER, P_PAD, P_N = P_PAD + 3 * 7 };
enum { PAD_L, PAD_L_UP, PAD_R, PAD_R_UP, PAD_A, PAD_A_UP, PAD_STICK };
enum { FAM_PS, FAM_XBOX, FAM_SWITCH };
static const int P_COLS = 8;
static ImFontAtlasRectId g_prompts[3] = {ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid, ImFontAtlasRectId_Invalid};   /* 128, 64 and 32 pixels a cell */
static void prompts_load(void) {   /* once, in a frame: the masks into ImGui's own font texture, which every path already draws from */
	static bool tried; if (tried) return; tried = true;
	int w, h, n; unsigned char *px = stbi_load_from_memory(prompts_png, (int)sizeof prompts_png, &w, &h, &n, 1);
	if (!px) return;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts;
	for (int l = 0; l < 3; l++) {
		if (l) {   /* each level half the one before, a pixel the mean of four (in place: a write never passes a read) */
			for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) { const unsigned char *s = px + 2 * y * w + 2 * x; px[y * (w / 2) + x] = (unsigned char)((s[0] + s[1] + s[w] + s[w + 1] + 2) / 4); }
			w /= 2; h /= 2;
		}
		ImFontAtlasRect r; g_prompts[l] = atlas->AddCustomRect(w, h, &r);   /* (queues its upload: the pixels are written before the frame renders) */
		if (g_prompts[l] == ImFontAtlasRectId_Invalid) break;
		ImTextureData *tex = atlas->TexData;   /* (after the add: it may have grown the texture) */
		ImFontAtlasTextureBlockConvert(px, ImTextureFormat_Alpha8, w, (unsigned char *)tex->GetPixelsAt(r.x, r.y), tex->Format, tex->GetPitch(), w, h);
	}
	stbi_image_free(px);
}
static void prompt(ImDrawList *dl, int k, ImVec2 c, float size, ImU32 col) {   /* icon k, size across, centred on c */
	const float fb = ImGui::GetIO().DisplayFramebufferScale.y, px = size * fb;
	int l = px > 70 ? 0 : px > 35 ? 1 : 2;   /* the smallest level about as big as the size drawn: drawn down, sharp, never up */
	while (l > 0 && g_prompts[l] == ImFontAtlasRectId_Invalid) l--;
	ImFontAtlas *atlas = ImGui::GetIO().Fonts; ImFontAtlasRect r;
	if (g_prompts[l] == ImFontAtlasRectId_Invalid || !atlas->GetCustomRect(g_prompts[l], &r)) return;
	const int rows = (P_N + P_COLS - 1) / P_COLS;
	const ImVec2 d((r.uv1.x - r.uv0.x) / P_COLS, (r.uv1.y - r.uv0.y) / rows), uv(r.uv0.x + k % P_COLS * d.x, r.uv0.y + k / P_COLS * d.y);
	const ImVec2 p(roundf((c.x - size * 0.5f) * fb) / fb, roundf((c.y - size * 0.5f) * fb) / fb);   /* (on whole pixels: sharp) */
	dl->AddImage(atlas->TexRef, p, ImVec2(p.x + size, p.y + size), uv, ImVec2(uv.x + d.x, uv.y + d.y), col);
}
static void pad_names(const char **l, const char **r, const char **a, bool *touchpad, int *fam) {   /* the first pad's own button names and icons */
	*l = "L1"; *r = "R1"; *a = "Cross"; *touchpad = true; *fam = FAM_PS;   /* (the Vita's own names, and a DualShock 4's or DualSense's: unless the pad says otherwise) */
	int n = 0; SDL_JoystickID *ids = SDL_GetGamepads(&n);
	if (ids && n > 0) {
		const SDL_GamepadType t = SDL_GetGamepadTypeForID(ids[0]);
		if (t == SDL_GAMEPAD_TYPE_XBOX360 || t == SDL_GAMEPAD_TYPE_XBOXONE) { *l = "LB"; *r = "RB"; *a = "A"; *touchpad = false; *fam = FAM_XBOX; }
		else if (t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || t == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR) { *l = "L"; *r = "R"; *a = "B"; *touchpad = false; *fam = FAM_SWITCH; }
		else if (t == SDL_GAMEPAD_TYPE_PS3) *touchpad = false;
	}
	SDL_free(ids);
}
static float ease(float x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
/* one device's demonstration at p (its top-left), w x h: its buttons doing the touch, beside a small Vita screen whose
 * marker is the one play draws (build_marks: front blue, rear orange). Played on a loop for the highlighted device,
 * the others at rest with their buttons down; the keyboard's and the pad's loops alternate the front and the rear */
static void intro_demo(ImDrawList *dl, int dev, bool on, int fam, ImVec2 p, float w, float h, double t) {
	const float em = ImGui::GetFontSize(), H = h * 0.74f, sw = h * 1.12f, sh = sw * 544 / 960;
	const ImVec2 s0(p.x + w - sw, p.y + (h - sh) * 0.5f - em * 0.35f), s1(s0.x + sw, s0.y + sh);   /* the screen; its caption below */
	const ImU32 idle = on ? gl::col(gl::L().text, 0.92f) : gl::col(gl::L().muted, 0.7f), lit = on ? gl::col(gl::L().select) : gl::col(gl::L().text, 0.6f);
	const float cy = (s0.y + s1.y) * 0.5f, step = H * 0.8f;   /* the icons' centre line, the screen's; their spacing (cells have margins) */
	const double period = dev == DEV_PAD ? 3.6 : dev == DEV_KBM ? 3.0 : 2.0;
	const float u = on ? (float)fmod(t, period) : dev == DEV_PAD ? 2.1f : dev == DEV_KBM ? 1.3f : 0.7f;   /* (at rest: the moment the touch lands) */
	const bool rear = on && dev != DEV_TOUCH && ((long)(t / period) & 1);
	dl->AddRectFilled(s0, s1, gl::col(gl::L().dim), em * 0.25f);
	dl->AddRect(s0, s1, on ? gl::col(gl::L().text, 0.35f) : gl::col(gl::L().muted, 0.3f), em * 0.25f, 0, 1.0f);
	if (dev != DEV_TOUCH) {
		const char *cap = rear ? "rear" : "front"; const float fs = em * 0.78f;
		const ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fs, FLT_MAX, 0.0f, cap);
		dl->AddText(ImGui::GetFont(), fs, ImVec2((s0.x + s1.x - ts.x) * 0.5f, s1.y + em * 0.15f), gl::col(gl::L().muted, on ? 1.0f : 0.7f), cap);
	}
	ImVec2 m(s0.x + sw * 0.62f, s0.y + sh * 0.45f); bool shown = false, pressed = false, cursor = false; float since = -1;   /* the marker; seconds since it pressed */
	const float ex = s0.x - H * 0.3f;   /* where the icons end */
	if (dev == DEV_KBM) {
#ifdef __APPLE__
		const int key = P_OPTION;
#else
		const int key = P_ALT;
#endif
		const bool held = u >= 0.35f && u < 2.5f, click = held && u >= 1.2f && u < 1.55f;
		const ImVec2 kc(ex - step - H * 0.5f, cy + (held ? H * 0.03f : 0)), mc(ex - H * 0.5f, cy);
		prompt(dl, held ? key : key + 1, kc, H, held ? lit : idle);
		prompt(dl, P_MOUSE, mc, H, idle);
		if (click) prompt(dl, rear ? P_MOUSE_RIGHT : P_MOUSE_LEFT, mc, H, lit);
		if (held) { shown = true; const float k = ease((u - 0.35f) / 0.75f); m = ImVec2(s0.x + sw * (0.3f + 0.32f * k), s0.y + sh * (0.62f - 0.17f * k)); }
		pressed = click; since = u >= 1.2f && held ? u - 1.2f : -1;
	} else if (dev == DEV_PAD) {
		const int base = P_PAD + fam * 7;
		const bool held = u >= 0.3f && u < 3.0f, press = held && u >= 2.0f && u < 2.35f;
		const float mv = u >= 0.7f && u < 1.7f ? sinf((u - 0.7f) * 3.14159f) : 0;   /* the stick pushed, up and to the right, and let go */
		const ImVec2 bc(ex - 2 * step - H * 0.5f, cy + (held ? H * 0.03f : 0)), sc(ex - step - H * 0.5f + mv * H * 0.07f, cy - mv * H * 0.04f), ac(ex - H * 0.5f, cy);
		prompt(dl, base + (rear ? (held ? PAD_R : PAD_R_UP) : (held ? PAD_L : PAD_L_UP)), bc, H, held ? lit : idle);
		prompt(dl, base + PAD_STICK, sc, H, idle);
		prompt(dl, base + (press ? PAD_A : PAD_A_UP), ac, press ? H * 0.92f : H, press ? lit : idle);
		if (held) { shown = cursor = true; const float k = ease((u - 0.7f) / 1.0f); m = ImVec2(s0.x + sw * (0.5f + 0.14f * k), s0.y + sh * (0.5f - 0.08f * k)); }
		pressed = press; since = held && u >= 2.0f ? u - 2.0f : -1;
	} else {   /* a finger over the screen, coming down onto it */
		const float down = u < 0.6f ? ease(u / 0.6f) : u < 0.95f ? 1 : 1 - ease((u - 0.95f) / 0.4f);
		pressed = u >= 0.6f && u < 0.95f; shown = pressed; since = u >= 0.6f ? u - 0.6f : -1;
		const float fh = H * 1.45f * (1.12f - 0.12f * down);   /* (the finger's icon is small in its cell; it shrinks as it comes down) */
		prompt(dl, P_FINGER, ImVec2(m.x + fh * 0.02f, m.y + fh * 0.07f + (1 - down) * H * 0.18f), fh, idle);   /* (the fingertip sits at 0.48, 0.43 of the cell) */
	}
	const ImU32 mc = rear ? IM_COL32(255, 170, 60, 230) : IM_COL32(80, 200, 255, 230);
	const float r = sh * (cursor ? 0.15f : 0.11f);
	if (on && since >= 0 && since < 0.6f) dl->AddCircle(m, r * (1 + since * 3.0f), (mc & 0x00ffffff) | ((ImU32)(200 * (1 - since / 0.6f)) << 24), 0, 1.5f);   /* the touch's ripple */
	if (shown) {
		if (pressed) dl->AddCircleFilled(m, r, (mc & 0x00ffffff) | IM_COL32(0, 0, 0, 120));
		dl->AddCircle(m, r, mc, 0, 1.6f);
		if (cursor) { dl->AddLine(ImVec2(m.x - r * 1.5f, m.y), ImVec2(m.x + r * 1.5f, m.y), mc, 1.0f); dl->AddLine(ImVec2(m.x, m.y - r * 1.5f), ImVec2(m.x, m.y + r * 1.5f), mc, 1.0f); }
	}
}
static void build_intro(void) {
	const double t = g_intro_at >= 0 ? g_intro_at : ImGui::GetTime();
	prompts_load();
	if (g_has_window && (g_intro_dev < 0 || g_intro_done < 0)) g_intro_dev = window_kbm_active() ? DEV_KBM : DEV_PAD;   /* (the device last used, as play sees it; headless, the one asked for) */
	if (g_intro_done < 0 && g_has_window) {   /* a real touch on either panel, through the in-game path: done (its input says which device) */
		int keys[8], xs[8], ys[8];
		for (int port = 0; port < 2 && g_intro_done < 0; port++) {
			const int n = window_touch_contacts(port, keys, xs, ys, 8);
			if (n > 0) { const int k = keys[0]; g_intro_dev = k == 1 ? DEV_KBM : k >= 20 ? DEV_TOUCH : (k >= 4 && k <= 6) ? (window_kbm_active() ? DEV_KBM : DEV_PAD) : DEV_PAD; g_intro_done = t; }
		}
	} else if (g_has_window && g_intro_done >= 0 && t - g_intro_done > 1.2) intro_end();   /* (a moment to see it worked, then the game) */
	const char *pl, *pr, *pa; bool tp; int fam; pad_names(&pl, &pr, &pa, &tp, &fam);
#ifdef __APPLE__
	const char *alt = "Option";
#else
	const char *alt = "Alt";
#endif
	char kbm[200], padb[240];
	snprintf(kbm, sizeof kbm, "Hold %s and click to touch the screen. Right-click instead to touch the rear pad.", alt);
	snprintf(padb, sizeof padb, "Hold %s and steer the cursor with a stick, then press %s to touch. %s does the same on the rear pad.%s", pl, pa, pr, tp ? " The touchpad works too." : "");
	const struct { const char *name, *how; } devs[3] = {{"Keyboard and mouse", kbm}, {"Controller", padb}, {"Touch screen", "Touch the picture, as you would the Vita's own screen."}};
	const gl::Scope gs(g_menu_font, menu_k() * ImGui::GetFontSize());   /* (at the system face's size: the card's three rows fill a 544-high window) */
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), gl::col(gl::L().dim));   /* (the paused game, dimmed behind it) */
	const float cw = fminf(vp->Size.x - 2 * em, 38 * em);
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(cw, 0), ImVec2(cw, vp->Size.y - 2 * em));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##touchcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs);   /* (a click anywhere, the card too, is a touch) */
	gl::card_title(g_intro_done < 0 ? "Touching the screen" : "That's it", em * 1.35f);
	gl::muted_wrapped("Vita games are played with the touch screen as well as buttons. Here's how to touch it:");
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	const float dh = em * 3.8f, dw = dh * 3.3f;   /* each row's demonstration strip (intro_demo), at its right */
	for (int d = 0; d < 3; d++) {
		const bool on = d == g_intro_dev;
		ImGui::PushStyleColor(ImGuiCol_ChildBg, on ? gl::L().select_fill : gl::L().fill);
		ImGui::PushStyleColor(ImGuiCol_Border, on ? gl::L().select : gl::L().rim);
		ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
		char id[16]; snprintf(id, sizeof id, "##dev%d", d);
		ImGui::BeginChild(id, ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
		const ImVec2 at = ImGui::GetCursorScreenPos(); const float avail = ImGui::GetContentRegionAvail().x;
		ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + avail - dw - em);
		ImGui::BeginGroup();
		ImGui::PushStyleColor(ImGuiCol_Text, on ? gl::L().select : gl::L().text); ImGui::TextUnformatted(devs[d].name); ImGui::PopStyleColor();
		ImGui::PushStyleColor(ImGuiCol_Text, on ? gl::L().text : gl::L().muted); ImGui::TextWrapped("%s", devs[d].how); ImGui::PopStyleColor();
		ImGui::EndGroup(); ImGui::PopTextWrapPos();
		const float th = ImGui::GetItemRectSize().y;
		if (th < dh) ImGui::Dummy(ImVec2(0, fmaxf(0, dh - th - ImGui::GetStyle().ItemSpacing.y)));
		intro_demo(ImGui::GetWindowDrawList(), d, on, fam, ImVec2(at.x + avail - dw, at.y + (fmaxf(th, dh) - dh) * 0.5f), dw, dh, t);
		ImGui::EndChild();
		ImGui::PopStyleVar(); ImGui::PopStyleColor(2);
	}
	ImGui::Dummy(ImVec2(0, em * 0.2f));
	if (g_intro_done < 0) { ImGui::PushStyleColor(ImGuiCol_Text, gl::L().select); ImGui::TextUnformatted("Try it now to continue."); ImGui::PopStyleColor(); }
	else ImGui::TextUnformatted("Back to the game.");
	gl::muted_wrapped("F10 opens the menu, with every control. Esc skips this.");
	ImGui::End();
	ImGui::PopStyleVar();
}
/* ---- the shader prep window (this file's header) */
static void build_prep(void) {
	int done, total; double eta; int ps = 1;
	if (g_prep_demo[0] >= 0) { done = g_prep_demo[0]; total = g_prep_demo[1]; eta = g_prep_demo[2]; }
	else ps = gfx_gpu_shader_prep(&done, &total, &eta);
	if (ps != 1) {   /* the builds are done (or the window was never meant): back to the game */
		g_prep_card = false; g_open = false; g_paused = false; apply_pause();
		return;
	}
	const int pct = total ? (int)(100.0 * done / total) : 0, min = (int)ceil(eta / 60); char left[96];
	if (eta < 0) snprintf(left, sizeof left, "%d%%", pct);
	else if (eta < 60) snprintf(left, sizeof left, "%d%%, less than a minute left", pct);
	else snprintf(left, sizeof left, "%d%%, about %d minute%s left", pct, min, min > 1 ? "s" : "");
	char under[200]; snprintf(under, sizeof under, "%s\nStarting now can bring short pauses while you play.", left);
	static const char *const rows[1] = {"Start now"}; static int sel;
	if (ask_window("Building shaders for this PC", "Only the first start takes this long.", rows, 1, &sel, total ? (float)done / (float)total : 0.0f, under) != ASK_NONE) overlay_close();   /* (closing is Skip: overlay_close) */
}
/* ---- the layout card (overlay_layout_ask): Killzone 1.12 decides at boot whether it plays as a PS TV (every touch action on
 * buttons and sticks, a controller only) or a handheld (touch, with keyboard, mouse or a controller's touch cursor), and
 * keeps it. Touch is the default; the PS TV layout is the player's choice, offered before the title */
static void layout_choose(int v) {
	if (g_layout_remember) { settings_set_int("controller_layout", v); settings_save(); }
	g_layout_card = false; g_layout_ask = 0; g_layout_answer = v;
	g_open = false; g_paused = false; apply_pause();
}
static void build_layout(void) {
	const gl::Scope gs(g_menu_font, menu_k() * ImGui::GetFontSize() * (g_menu_font ? 1.2f : 1.0f));   /* (the game's font, colours and square frames: game_look.h) */
	const ImGuiViewport *vp = ImGui::GetMainViewport(); const float em = ImGui::GetFontSize();
	ImGui::GetBackgroundDrawList()->AddRectFilled(vp->Pos, ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y), gl::col(gl::L().dim));
	const float cw = fminf(vp->Size.x - 2 * em, 34 * em);
	ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSizeConstraints(ImVec2(cw, 0), ImVec2(cw, vp->Size.y - 2 * em));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 1.2f));
	ImGui::Begin("##layoutcard", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
	gl::card_title("Controller layout", em * 1.35f);
	const char *game = std::getenv("RECOMP_GAME_NAME"); char body[320];
	snprintf(body, sizeof body, "A controller is connected. %s can also play with its own PS TV layout, which puts every touch action on buttons and sticks. It keeps the layout it starts with until you quit.", game && *game ? game : "This game");
	ImGui::TextWrapped("%s", body);
	ImGui::Dummy(ImVec2(0, em * 0.4f));
	const float bw = (ImGui::GetContentRegionAvail().x - em * 0.6f) * 0.5f;
	int chosen = 0;
	ImGui::BeginGroup();
	if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
	if (gl::primary_button("Standard##lc", ImVec2(bw, em * 2.4f))) chosen = 1;
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw); gl::muted_wrapped("The game as on a handheld. Keyboard, mouse and controller (its touch cursor) all work."); ImGui::PopTextWrapPos();
	ImGui::EndGroup();
	ImGui::SameLine(0, em * 0.6f);
	ImGui::BeginGroup();
	if (ImGui::Button("PS TV##lc", ImVec2(bw, em * 2.4f))) chosen = 2;
	ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw); gl::muted_wrapped("Controller only: every action on buttons and sticks. Keyboard and mouse don't play the game in it."); ImGui::PopTextWrapPos();
	ImGui::EndGroup();
	ImGui::Dummy(ImVec2(0, em * 0.4f));
	ImGui::Checkbox("Remember my choice##lc", &g_layout_remember);
	gl::muted_wrapped("Change it later in the menu: Game > Controller layout.");
	ImGui::End();
	ImGui::PopStyleVar();
	if (chosen) layout_choose(chosen);
}
extern "C" int overlay_layout_ask(void) {   /* (the game's thread) */
	if (!g_ctx || !g_has_window) return 1;
	g_layout_answer = 0; g_layout_ask = 1;
	int a; while (!(a = g_layout_answer.load())) { struct timespec ts = {0, 10000000}; nanosleep(&ts, nullptr); }
	return a;
}
/* ---- the quit card (this file's header) */
static void build_quit(void) {
	if (g_has_window) build_title(ImGui::GetBackgroundDrawList());   /* (behind the window, as the game's own rows are) */
	const bool end = g_quit_kind == QUIT_END, at_title = window_title_live && window_title_live();
	const char *rows[3]; int n = 0; static int sel;
	rows[n++] = "Keep playing"; if (end) rows[n++] = "Title screen"; rows[n++] = std::getenv("ATIV_LAUNCHER") ? "Back to the library" : "Quit to desktop";
	const int p = ask_window("Quit the game?", at_title ? nullptr : "Anything after your last save will be lost.", rows, n, &sel);
	if (p == ASK_NONE) return;
	if (p == n - 1) g_want_quit = true;
	else { if (p == 1) g_quit_answer = QUIT_TITLE; overlay_close(); }
}
void overlay_frame(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s) {
	if (!overlay_is_open()) return;
	render_frame(cmd, target, w, h, dt_s, g_has_window, g_quit_card ? build_quit : g_layout_card ? build_layout : g_prep_card ? build_prep : build_ui);
}
void overlay_marks(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, uint32_t w, uint32_t h, double dt_s, const OverlayMark *marks, int n, const float rear_rect[4]) {
	if (overlay_is_open()) return;   /* the menu has its own fps line (page_performance) */
	hud_read();
	/* headless (the dump's HUD check): only with something to show. Windowed: every present -- the bar's
	 * hover and timers, the cursor and the capture flag live in this frame (a frame that draws nothing is
	 * a few microseconds of CPU and no render pass: render_frame) */
	if (!g_has_window && !n && !g_nosd && !g_panel && !(rear_rect && rear_rect[2] > 0)) return;
	g_marks = marks; g_nmarks = n;
	for (int i = 0; i < 4; i++) g_rear[i] = rear_rect ? rear_rect[i] : 0;
	render_frame(cmd, target, w, h, dt_s, g_has_window, build_closed);
}
/* RECOMP_OVERLAY_DUMP (window.c): deliberately bypasses overlay_is_open() -- this must never be the
 * thing that makes the rest of the host think the menu is open (display.c's pause gate, window.c's
 * input routing and audio mute all key off that flag, not off anything here). `ui` (overlay.h): NULL
 * or "menu" the full menu; "bar" the menu bar down; "Game"/"View"/"Controls"/"Help" the bar with that
 * menu open; "toast" the first-launch hint and the pull tab; "line", "band", "paused", "unplugged" the messages; "hud" only what play shows (the F1 panel). */
/* one headless frame of `build`, on a command buffer of its own when drawn (the SDLGPU3 backend keeps one
 * vertex/index buffer set and one texture-upload path per frame: one drawn frame per command buffer, as
 * the interactive present loop does, keeps a later frame's uploads out of an earlier frame's draws) */
static void forced_frame(SDL_GPUDevice *device, SDL_GPUTexture *target, uint32_t w, uint32_t h, bool draw, void (*build)(void)) {
	g_skip_draw = !draw;
	SDL_GPUCommandBuffer *cmd = draw ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
	if (draw && !cmd) { g_skip_draw = false; return; }
	render_frame(cmd, target, w, h, 0, false, build);
	if (cmd) SDL_SubmitGPUCommandBuffer(cmd);
	g_skip_draw = false;
}
void overlay_render_forced(SDL_GPUDevice *device, SDL_GPUTexture *target, uint32_t w, uint32_t h, const char *ui) {
	if (!g_ctx || !device) return;
	g_nmarks = 0; g_rear[2] = 0; g_nosd = g_panel = 0;
	if (!ui || !*ui || !strncmp(ui, "menu", 4)) {
		/* "menu:<tab>" opens the full menu on that page (the tab bar applies a selection on its next layout) */
		if (ui && ui[4] == ':') for (int i = 0; i < TAB_N; i++) if (!strcmp(ui + 5, g_tab_names[i])) g_select_tab = i;
		/* three frames, the last one drawn: a window ImGui has never seen before (every window here, this
		 * context's first and only frame otherwise) renders nothing on its own first Begin/End -- auto-fit
		 * sizing and the font atlas's GPU texture both need one full frame to settle before anything is
		 * visible -- and a tab selection takes one more. The interactive path (overlay_frame) never needs
		 * this: it runs every loop iteration while the menu is open, so the same one-frame blank
		 * self-corrects at ~60 Hz, imperceptibly, on its own. */
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_ui);
		return;
	}
	if (!strcmp(ui, "quit") || !strcmp(ui, "quit:end")) { g_quit_kind = ui[4] ? QUIT_END : QUIT_GAME; for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_quit); return; }   /* (the quit card) */
	if (!strcmp(ui, "layout")) { for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_layout); return; }   /* (the layout card: RECOMP_GAME_NAME names the game) */
	if (!strcmp(ui, "prep")) { g_prep_demo[0] = 1240; g_prep_demo[1] = 5837; g_prep_demo[2] = 372; for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_prep); g_prep_demo[0] = -1; return; }   /* (the shader prep card, example numbers) */
	if (!strncmp(ui, "intro", 5)) {   /* "intro", "intro:pad", "intro:touch": the touch card with that device highlighted; "@<seconds>" after it, that moment of its loop */
		const char *at = strchr(ui, '@');
		g_intro_dev = !strncmp(ui, "intro:pad", 9) ? DEV_PAD : !strncmp(ui, "intro:touch", 11) ? DEV_TOUCH : DEV_KBM; g_intro_done = -1; g_intro_at = at ? atof(at + 1) : 0;
		for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_intro);
		g_intro_dev = -1; g_intro_at = -1;
		return;
	}
	if (!strcmp(ui, "toast")) g_force_toast = true;
	else if (!strcmp(ui, "line")) overlay_toast("Graphics set to High for this PC. [F10] to change", 7.0);
	else if (!strcmp(ui, "band")) g_force_msg = "Another player is called Nova too.\nYou will be Nova37 after a restart; until then you can host but not join.";
	else if (!strcmp(ui, "paused")) g_force_msg = "Paused\n[Esc] to continue";
	else if (!strcmp(ui, "unplugged")) g_force_msg = PAD_LOST;
	else if (strcmp(ui, "hud")) { g_force_bar = true; if (strcmp(ui, "bar")) g_force_menu = ui; }
	hud_read();   /* the HUD too (RECOMP_OSD), in the same frame as the bar so it layers as it does live: under it */
	/* three frames: the bar's first, its menu popup's auto-fit on the second, and only the settled third
	 * drawn (the texture is LOADed into, so drawing all three would stack the bar's translucency) */
	for (int i = 0; i < 3; i++) forced_frame(device, target, w, h, i == 2, build_closed);
	g_nosd = g_panel = 0;
	/* then put the closed state back the way a run finds it, inside one more (undrawn) frame so an open
	 * menu popup is closed through ImGui itself, not left in its popup stack */
	g_force_msg = nullptr; { std::lock_guard<std::mutex> l(g_msg_mx); g_line_on = false; }
	g_force_bar = false; g_force_menu = nullptr; g_bar_vis = 0; g_bar_want = false; g_toast_until = -1e9; g_tab_a = 0; g_dismiss_req = true;
	forced_frame(device, target, w, h, false, build_closed);
}
