/*
 * The runtime's small interface to the operating system: what differs between POSIX (macOS, Linux, Android) and
 * Windows in more than spelling. Two implementations, platform_posix.c and platform_win32.c; build.sh compiles
 * the one for its target. (What only differs in spelling -- mkdir's mode argument, pread, localtime_r -- the
 * Windows build gets from win32_compat.h instead, force-included, so the POSIX call sites stay as they are.)
 *
 * Guest memory: the Vita's 4 GB address space is one host reservation (main.c, recomp_mem), read-write and
 * backed by memory only where touched. Texture write tracking (guestwatch.c) makes pages of it read-only and
 * catches the first write to each: a write fault the runtime handles and retries, where any other fault is a
 * crash to report.
 */
#ifndef ATIV_PLATFORM_H
#define ATIV_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* memory */
void *plat_reserve(size_t bytes);                       /* zeroed, read-write, backed on first touch; 0 on failure */
void plat_thread_name(char *buf, size_t n);   /* this thread's name ("" when it has none): kernel.c names host threads after guest threads -- diagnostics say which */
int plat_protect(void *p, size_t bytes, int writable);  /* whole pages, read-only (0), read-write (1) or no access (-1); 0 on success */
size_t plat_page_size(void);

/* faults. A write-fault hook gets every access fault first (newest hook first) and returns 1 when it made the
 * access valid -- the access then runs again -- else 0. A fault no hook takes, or an illegal instruction, goes
 * to the crash handler, which reports; the process then dies the platform's default way (a core, the debugger,
 * Windows Error Reporting). */
typedef int (*PlatFaultHook)(void *addr);
void plat_add_fault_hook(PlatFaultHook hook);
typedef void (*PlatCrashFn)(const char *what, void *addr);
void plat_set_crash_handler(PlatCrashFn fn);
void plat_backtrace(FILE *f);                            /* this thread's native stack, best effort */

/* time and processors */
int plat_cpu_count(void);                                /* online logical processors */
double plat_cpu_seconds(void);                           /* this process's CPU time so far, user + system */
uint64_t plat_now_us(void);                              /* a monotonic microsecond clock for intervals, the platform's cheapest (not one to
                                                          * compare with another module's clock: macOS counts uptime, without sleep) */
void plat_random(void *buf, size_t n);                   /* n unpredictable bytes (an install's own ids: apputil.c's console id) */
void plat_sleep_ns(uint64_t ns);                         /* as precise as the platform allows (Windows: a high-resolution waitable timer, not Sleep's 1-16 ms) */
/* memory and GPU load for the F1 stats, as the system's own task manager counts them; each can take tens of ms (Windows' GPU
 * counters enumerate every engine of every process), so metrics.c reads them on a thread of its own, once a second */
int plat_mem_stats(double *proc_mb, double *total_mb);   /* this process's resident memory and the machine's physical memory, MB; 0 if unknown */
int plat_gpu_stats(double *busy_pct, double *vram_mb, double *vram_total_mb);   /* this process's GPU load (the busiest engine type, as
                                                          * Task Manager shows it), its video memory and the GPU's own; 0 where the system has no counters */
int plat_thread_count(void);                             /* this process's threads; 0 if unknown */
/* how busy the whole machine is, for the F1 panel: every program's share, not only the game's. -1: this machine doesn't give the
 * number. `gpu`: the name of the GPU the game draws on, so with two the right one answers (none yet: its numbers wait). Loads are what happened since the
 * call before, so the first call has none. It can take tens of ms: one thread calls it (metrics.c's sampler). */
typedef struct { double cpu_pct, ram_mb, ram_total_mb, gpu_pct, gpu_temp_c, gpu_power_w, vram_mb, vram_total_mb; } PlatLoad;
void plat_machine_load(const char *gpu, PlatLoad *out);

/* the GPU driver's shader disk cache in a folder of this build's own, before the first Vulkan call (Windows: NVIDIA keeps one
 * 1 GiB cache per exe NAME and every game's program is game_host.exe; elsewhere nothing) */
void plat_gpu_cache_private(void);
/* a borderless fullscreen window (an HWND) made one pixel row taller than its screen, the row below the screen's edge; 1 when it
 * is (Windows; window.c apply_mode has the why) */
int plat_window_overscan(void *hwnd);

#endif
