/* f1_panel_test.py's programs, without a game. FRAMES: metrics.c's frame rate, 1% low and pauses on a clock this test moves by hand.
 * Else load_win32.c, the whole PC's load: "real" as this PC gives it; "amd", "old-amd", "nvidia-other" with a pretend driver library. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#ifdef FRAMES
#include <pthread.h>
static uint64_t clock_us = 50000000;
static int fake_clock(int id, struct timespec *t) { (void)id; t->tv_sec = (time_t)(clock_us / 1000000); t->tv_nsec = (long)(clock_us % 1000000) * 1000; return 0; }
#define clock_gettime fake_clock
#include "../../../runtime/core/metrics.c"
#undef clock_gettime
static uint64_t watch_us; static uint32_t watch_fr; static int watching = -1, reads;
void gfx_gpu_busy_watch(int on) { watching = on; }
void gfx_gpu_busy_total(uint64_t *us, uint32_t *fr) { *us = watch_us; *fr = watch_fr; }
void gfx_gpu_get_counts(uint32_t *a, uint32_t *b) { *a = *b = 0; }
const char *gfx_gpu_name(void) { return "Test GPU"; }
uint64_t guest_time_us_peek(void) { return clock_us; }
int settings_has(const char *k) { (void)k; return 0; }
int settings_int(const char *k, int d) { (void)k; return d; }
double plat_cpu_seconds(void) { return 0; }
int plat_mem_stats(double *a, double *b) { *a = 1000; *b = 48000; return 1; }
int plat_gpu_stats(double *a, double *b, double *c) { *a = 7; *b = 500; *c = 16000; return 1; }
int plat_thread_count(void) { return 41; }
void plat_machine_load(const char *g, PlatLoad *o) { (void)g; reads++; memset(o, 0, sizeof *o); o->cpu_pct = 9; }
__declspec(dllimport) void __stdcall Sleep(unsigned long ms);
void plat_sleep_ns(uint64_t ns) { Sleep((unsigned long)(ns / 100000000)); }   /* (a hundredth) */
static void frame(double ms, double gpu) { clock_us += (uint64_t)(ms * 1000); watch_us += (uint64_t)(gpu * 1000); watch_fr++; metrics_game_frame(); }
static void show(const char *what) { MetricsPanel p; int l = metrics_panel(&p); if (l) printf("%s level %d fps %.1f ms %.1f low %.1f gpu %.2f pc %d\n", what, l, p.fps, p.frame_ms, p.low_fps, p.gpu_ms, p.pc_known); else printf("%s level 0\n", what); fflush(stdout); }
static void rest(void) { Sleep(200); }
int main(void) {
	for (int i = 0; i < 300; i++) frame(16.67, 2.2);
	show("off"); printf("off sampler %d watching %d reads %d\n", smp_alive, watching, reads);
	metrics_osd_cycle(); show("first"); printf("first sampler %d watching %d\n", smp_alive, watching);
	metrics_osd_cycle(); for (int i = 0; i < 300; i++) frame(16.67, 2.2); rest(); show("steady60"); printf("full sampler %d watching %d read %d\n", smp_alive, watching, reads > 1);
	for (int i = 0; i < 600; i++) frame(i % 50 == 49 ? 33.3 : 16.67, 2.2); show("stutter2%");      /* two frames of every hundred are slow: the 1% low says so */
	for (int i = 0; i < 700; i++) frame(16.67, 2.2); show("steady-again");
	frame(2500, 2.2); for (int i = 0; i < 240; i++) frame(16.67, 2.2); show("one-load");           /* one long frame in ten seconds is not one in a hundred */
	for (int i = 0; i < 60; i++) frame(16.67, 2.2);
	clock_us += 30000000; metrics_frame_gap(); metrics_window_frame(0); show("paused30s"); for (int i = 0; i < 20; i++) frame(16.67, 2.2); clock_us += 600000; show("after-pause");
	{ float ms[8]; int n = metrics_frame_times(ms, 8); float worst = 0; for (int i = 0; i < n; i++) if (ms[i] > worst) worst = ms[i]; printf("graph after the pause: worst %.1f ms\n", worst); }
	for (int i = 0; i < 90; i++) frame(33.33, 4); show("thirty-90"); for (int i = 0; i < 400; i++) frame(33.33, 4); show("thirty");
	for (int i = 0; i < 4000; i++) frame(4.17, 1); show("rate240");
	clock_us += 5000000; metrics_window_frame(0); show("hung");
	metrics_osd_cycle(); show("off-again"); rest(); printf("off-again sampler %d watching %d level %d\n", smp_alive, watching, metrics_osd_level());
	return 0;
}
#else
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#include <windows.h>
static const char *mode;
static HMODULE fake_load(const char *n) {
	if (!strcmp(mode, "real")) return LoadLibraryExA(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!strcmp(mode, "nvidia-other")) return !strcmp(n, "nvml.dll") ? LoadLibraryExA(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32) : 0;
	return !strcmp(n, "atiadlxx.dll") ? (HMODULE)1 : 0;
}
static FARPROC fake_sym(HMODULE m, const char *n);
#define LoadLibraryExA(n, h, f) fake_load(n)
#define GetProcAddress fake_sym
#include "../../../runtime/platform/load_win32.c"
#undef GetProcAddress
static int f_create(AdlAlloc a, int all, void **ctx) { void *p = a(16); (void)all; *ctx = p; return p ? 0 : -1; }
static int f_count(void *c, int *n) { (void)c; *n = 4; return 0; }
static int f_info(void *c, AdlAdapterInfo *a, int bytes) {   /* another vendor's, a Radeon output without a log, then the one that answers */
	(void)c; if (bytes != 4 * (int)sizeof *a) return -1;
	for (int i = 0; i < 4; i++) { a[i].iAdapterIndex = 10 + i; a[i].iVendorID = i ? 1002 : 4318; strcpy(a[i].strAdapterName, i == 1 ? "AMD Radeon(TM) Graphics" : "AMD Radeon RX 7800 XT"); }
	return 0;
}
static int f_log(void *c, int index, AdlPmLog *l) {
	(void)c; if (index < 13 || l->size != sizeof *l || !strcmp(mode, "old-amd")) return -8;
	l->sensors[19] = (AdlSensor){1, 63}; l->sensors[8] = (AdlSensor){1, 58}; l->sensors[27] = (AdlSensor){1, 77}; l->sensors[23] = (AdlSensor){1, 180}; if (!strcmp(mode, "amd-board")) l->sensors[73] = (AdlSensor){1, 214};
	return 0;
}
static FARPROC fake_sym(HMODULE m, const char *n) {
	if (m != (HMODULE)1) return GetProcAddress(m, n);
	return !strcmp(n, "ADL2_Main_Control_Create") ? (FARPROC)f_create : !strcmp(n, "ADL2_Adapter_NumberOfAdapters_Get") ? (FARPROC)f_count : !strcmp(n, "ADL2_Adapter_AdapterInfo_Get") ? (FARPROC)f_info : !strcmp(n, "ADL2_New_QueryPMLogData_Get") ? (FARPROC)f_log : 0;
}
static double now_ms(void) { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return 1000.0 * c.QuadPart / f.QuadPart; }
int main(int argc, char **argv) {   /* <mode> <GPU's name> */
	mode = argc > 1 ? argv[1] : "real"; const char *gpu = argc > 2 ? argv[2] : ""; PlatLoad o; double first = 0, worst = 0, sum = 0; const int n = 6;
	plat_machine_load("", &o); printf("no GPU yet: gpu %.0f ram %.0f\n", o.gpu_pct, o.ram_mb); Sleep(250);
	for (int i = 0; i < n; i++) {
		double t = now_ms(); plat_machine_load(gpu, &o); t = now_ms() - t; if (!i) first = t; else { sum += t; if (t > worst) worst = t; }
		printf("cpu %.1f ram %.0f/%.0f gpu %.0f temp %.0f power %.1f vram %.0f/%.0f\n", o.cpu_pct, o.ram_mb, o.ram_total_mb, o.gpu_pct, o.gpu_temp_c, o.gpu_power_w, o.vram_mb, o.vram_total_mb);
		Sleep(250);
	}
	printf("read: first %.2f ms, then %.3f ms on average, %.3f at most\n", first, sum / (n - 1), worst);
	double t = now_ms(); int threads = plat_thread_count(); printf("threads %d in %.2f ms\n", threads, now_ms() - t);
	return 0;
}
#endif
