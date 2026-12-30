/* plat_machine_load on Windows (platform.h): how busy the whole PC is, for the F1 panel -- processor, memory, and the GPU the
 * game draws on: load, temperature, power and video memory.
 *
 * Processor and memory: GetSystemTimes and GlobalMemoryStatusEx. The GPU: its driver's own library first, loaded while
 * the game runs and only when it is there -- NVML with NVIDIA's driver, ADL's PM log with AMD's. What they don't give (another
 * vendor's GPU, an older AMD card) comes from Windows' counters, as Task Manager reads them: load and video memory, no
 * temperature and no power. A number nothing gives stays -1, and the panel leaves it out.
 *
 * RECOMP_GPU_SENSORS=0 leaves the driver libraries alone, so any PC shows what a GPU without them gets.
 *
 * Ported from TOTK-recomp's runtime/perfmon.c and runtime/platform/win32.c (https://github.com/valentderah/totk-pc-recomp @
 * ab1dee5, MIT, Copyright (c) 2026 Valiantsin Dzerakh), whose NVML calls come from SavageWindRecomp's runtime/perfmon.c
 * (https://github.com/Revivedx/SavageWindRecomp @ 575ad88e02f9a89a9a885d90039d48af33c982f4, MIT, Copyright (c) 2026 Revivedx
 * and the Savage Wind Recomp contributors, Copyright (c) 2026 Peiikai). The ADL declarations (AdapterInfo,
 * ADLSingleSensorData, ADLPMLogDataOutput, the ADL_PMLOG_* sensor numbers and the ADL2_* signatures) are copied from AMD's
 * display-library, include/adl_structures.h, adl_defines.h and adl_sdk.h (https://github.com/GPUOpen-LibrariesAndSDKs/display-library
 * @ 84c881cb2136f04287eb3af12de00a9e2867aa9e, MIT, Copyright (c) 2016 - 2022 Advanced Micro Devices, Inc.). The MIT licence's
 * text and these notices: third_party/f1-panel/LICENSE.txt. */
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <dxgi1_4.h>
#include <tlhelp32.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "platform.h"

int plat_thread_count(void) {
	const DWORD me = GetCurrentProcessId(); int n = 0;
	HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); if (s == INVALID_HANDLE_VALUE) return 0;
	PROCESSENTRY32W e; e.dwSize = sizeof e;
	for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e)) if (e.th32ProcessID == me) { n = (int)e.cntThreads; break; }
	CloseHandle(s); return n;
}

/* a GPU driver's library: from Windows' own folder only, where both drivers put theirs (never one lying beside the game) */
static HMODULE driver_library(const char *name) {
	const char *e = getenv("RECOMP_GPU_SENSORS"); if (e && *e == '0') return 0;
	return LoadLibraryExA(name, 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
}
#define SYM(lib, var, name) (*(FARPROC *)&(var) = GetProcAddress(lib, name))
static int same_gpu(const char *a, const char *b) { return a[0] && b[0] && (strstr(a, b) || strstr(b, a)); }   /* ("NVIDIA GeForce RTX 5060 Ti" and "GeForce RTX 5060 Ti") */

/* ---- NVML (NVIDIA) */
typedef struct { unsigned gpu, memory; } NvmlUtil;
typedef struct { unsigned long long total, free, used; } NvmlMem;
static struct {
	void *dev;
	int (*util)(void *, NvmlUtil *); int (*temp)(void *, int, unsigned *); int (*mem)(void *, NvmlMem *); int (*power)(void *, unsigned *);
} nv;
static void nvml_open(const char *gpu) {   /* the device the game draws on, by its name: with two GPUs the other one's numbers would be wrong */
	HMODULE lib = driver_library("nvml.dll"); if (!lib) return;
	int (*init)(void), (*count)(unsigned *), (*handle)(unsigned, void **), (*name)(void *, char *, unsigned); unsigned n = 0;
	SYM(lib, init, "nvmlInit_v2"); SYM(lib, count, "nvmlDeviceGetCount_v2"); SYM(lib, handle, "nvmlDeviceGetHandleByIndex_v2"); SYM(lib, name, "nvmlDeviceGetName");
	SYM(lib, nv.util, "nvmlDeviceGetUtilizationRates"); SYM(lib, nv.temp, "nvmlDeviceGetTemperature");
	SYM(lib, nv.mem, "nvmlDeviceGetMemoryInfo"); SYM(lib, nv.power, "nvmlDeviceGetPowerUsage");
	if (!init || !count || !handle || !name || init() || count(&n)) return;
	for (unsigned i = 0; i < n && !nv.dev; i++) {
		void *d = 0; char nm[96] = "";
		if (!handle(i, &d) && !name(d, nm, sizeof nm) && same_gpu(gpu, nm)) nv.dev = d;
	}
}
static void nvml_read(PlatLoad *o) {
	NvmlUtil u; NvmlMem m; unsigned v;
	if (nv.util && !nv.util(nv.dev, &u)) o->gpu_pct = u.gpu;
	if (nv.mem && !nv.mem(nv.dev, &m) && m.total) { o->vram_mb = m.used / 1048576.0; o->vram_total_mb = m.total / 1048576.0; }
	if (nv.temp && !nv.temp(nv.dev, 0 /* NVML_TEMPERATURE_GPU */, &v)) o->gpu_temp_c = v;
	if (nv.power && !nv.power(nv.dev, &v)) o->gpu_power_w = v / 1000.0;   /* (milliwatts) */
}

/* ---- ADL (AMD): the PM log the driver keeps for Radeon RX 5000 and later, the numbers Adrenalin's own overlay shows; an older
 * card answers with an error */
#define ADL_MAX_PATH 256
#define ADL_PMLOG_MAX_SENSORS 256
enum { ADL_PMLOG_TEMPERATURE_EDGE = 8, ADL_PMLOG_INFO_ACTIVITY_GFX = 19, ADL_PMLOG_ASIC_POWER = 23, ADL_PMLOG_TEMPERATURE_HOTSPOT = 27, ADL_PMLOG_BOARD_POWER = 73 };
typedef struct {   /* AdapterInfo, the Windows layout */
	int iSize, iAdapterIndex; char strUDID[ADL_MAX_PATH]; int iBusNumber, iDeviceNumber, iFunctionNumber, iVendorID;
	char strAdapterName[ADL_MAX_PATH], strDisplayName[ADL_MAX_PATH]; int iPresent, iExist;
	char strDriverPath[ADL_MAX_PATH], strDriverPathExt[ADL_MAX_PATH], strPNPString[ADL_MAX_PATH]; int iOSDisplayIndex;
} AdlAdapterInfo;
typedef struct { int supported, value; } AdlSensor;
typedef struct { int size; AdlSensor sensors[ADL_PMLOG_MAX_SENSORS]; } AdlPmLog;
typedef void *(__stdcall *AdlAlloc)(int);
static struct { int ok, index; void *ctx; int (*pmlog)(void *, int, AdlPmLog *); AdlPmLog log; } adl;
static void *__stdcall adl_alloc(int n) { return malloc((size_t)n); }
static int adl_log(int index) { memset(&adl.log, 0, sizeof adl.log); adl.log.size = sizeof adl.log; return !adl.pmlog(adl.ctx, index, &adl.log); }
static void adl_open(const char *gpu) {   /* ADL lists one adapter for each of a GPU's display outputs: the first whose log answers */
	HMODULE lib = driver_library("atiadlxx.dll"); if (!lib) return;
	int (*create)(AdlAlloc, int, void **), (*count)(void *, int *), (*info)(void *, AdlAdapterInfo *, int), n = 0;
	SYM(lib, create, "ADL2_Main_Control_Create"); SYM(lib, count, "ADL2_Adapter_NumberOfAdapters_Get");
	SYM(lib, info, "ADL2_Adapter_AdapterInfo_Get"); SYM(lib, adl.pmlog, "ADL2_New_QueryPMLogData_Get");
	if (!create || !count || !info || !adl.pmlog || create(adl_alloc, 1, &adl.ctx) || count(adl.ctx, &n) || n <= 0 || n > 256) return;
	AdlAdapterInfo *a = calloc((size_t)n, sizeof *a); if (!a) return;
	for (int i = 0; i < n; i++) a[i].iSize = sizeof *a;
	if (!info(adl.ctx, a, n * (int)sizeof *a))
		for (int i = 0; i < n && !adl.ok; i++)
			if (a[i].iVendorID == 1002 /* the PCI vendor id 0x1002, which ADL writes in decimal */ && same_gpu(gpu, a[i].strAdapterName) && adl_log(a[i].iAdapterIndex)) {
				adl.index = a[i].iAdapterIndex; adl.ok = 1;
			}
	free(a);
}
static void adl_read(PlatLoad *o) {
	if (!adl_log(adl.index)) return;
	const AdlSensor *v = adl.log.sensors;
	if (v[ADL_PMLOG_INFO_ACTIVITY_GFX].supported) o->gpu_pct = v[ADL_PMLOG_INFO_ACTIVITY_GFX].value;
	if (v[ADL_PMLOG_TEMPERATURE_EDGE].supported) o->gpu_temp_c = v[ADL_PMLOG_TEMPERATURE_EDGE].value;
	else if (v[ADL_PMLOG_TEMPERATURE_HOTSPOT].supported) o->gpu_temp_c = v[ADL_PMLOG_TEMPERATURE_HOTSPOT].value;
	/* the whole card's draw where the driver reports it (RDNA 4 gives no chip power), else the chip's */
	if (v[ADL_PMLOG_BOARD_POWER].supported) o->gpu_power_w = v[ADL_PMLOG_BOARD_POWER].value;
	else if (v[ADL_PMLOG_ASIC_POWER].supported) o->gpu_power_w = v[ADL_PMLOG_ASIC_POWER].value;
}

/* ---- Windows' counters: every program's GPU engines, and each GPU's memory in use. Reading the engines takes tens of
 * milliseconds, so only when no driver library gave the load. */
static wchar_t luid[40]; static double dxgi_total = -1;   /* the game's GPU as the counters name it, "luid_0x<high>_0x<low>", and its own memory in MB */
static void dxgi_find(const char *gpu) {   /* the adapter of that name, else the one with the most memory */
	static const GUID iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
	IDXGIFactory1 *f = 0; IDXGIAdapter1 *a; SIZE_T best = 0; int named = 0;
	if (FAILED(CreateDXGIFactory1(&iid_factory1, (void **)&f)) || !f) return;
	for (UINT i = 0; !named && f->lpVtbl->EnumAdapters1(f, i, &a) != DXGI_ERROR_NOT_FOUND; i++) {
		DXGI_ADAPTER_DESC1 d; char nm[192] = "";
		if (SUCCEEDED(a->lpVtbl->GetDesc1(a, &d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
			WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, nm, sizeof nm, 0, 0);
			named = same_gpu(gpu, nm);
			if (named || !luid[0] || d.DedicatedVideoMemory > best) {
				best = d.DedicatedVideoMemory; dxgi_total = best / 1048576.0;
				swprintf(luid, sizeof luid / sizeof *luid, L"luid_0x%08lx_0x%08lx", (unsigned long)d.AdapterLuid.HighPart, (unsigned long)d.AdapterLuid.LowPart);
			}
		}
		a->lpVtbl->Release(a);
	}
	f->lpVtbl->Release(f);
}
static PDH_HQUERY q_engines, q_memory; static PDH_HCOUNTER c_engines, c_memory;
static void counter_open(PDH_HQUERY *q, PDH_HCOUNTER *c, const wchar_t *path) {
	if (PdhOpenQueryW(0, 0, q) != ERROR_SUCCESS) { *q = 0; return; }
	if (PdhAddEnglishCounterW(*q, path, 0, c) != ERROR_SUCCESS) { PdhCloseQuery(*q); *q = 0; }
}
static PDH_FMT_COUNTERVALUE_ITEM_W *counter_read(PDH_HQUERY q, PDH_HCOUNTER c, DWORD *n) {   /* (free it) */
	DWORD bytes = 0; *n = 0;
	if (!q || PdhCollectQueryData(q) != ERROR_SUCCESS || PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, n, 0) != (PDH_STATUS)PDH_MORE_DATA || !bytes) return 0;
	PDH_FMT_COUNTERVALUE_ITEM_W *it = malloc(bytes);
	if (it && PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &bytes, n, it) == ERROR_SUCCESS) return it;
	free(it); *n = 0; return 0;
}
static int counter_ours(const PDH_FMT_COUNTERVALUE_ITEM_W *it) {   /* a valid number of the game's GPU */
	if (it->FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && it->FmtValue.CStatus != PDH_CSTATUS_NEW_DATA) return 0;
	wchar_t nm[256]; wcsncpy(nm, it->szName, 255); nm[255] = 0; _wcslwr(nm);
	return !luid[0] || wcsstr(nm, luid) != 0;
}
static void counters_read(PlatLoad *o) {
	DWORD n; PDH_FMT_COUNTERVALUE_ITEM_W *it;
	if (o->gpu_pct < 0) {
		if (!q_engines) { counter_open(&q_engines, &c_engines, L"\\GPU Engine(*)\\Utilization Percentage"); if (q_engines) PdhCollectQueryData(q_engines); }   /* (a rate: the next call has it) */
		else if ((it = counter_read(q_engines, c_engines, &n))) {   /* per kind of engine (3D, copy, video), the sum over every program; the busiest kind, as Task Manager shows it */
			struct { wchar_t kind[32]; double sum; } k[24]; int nk = 0; double top = 0;
			for (DWORD i = 0; i < n; i++) {
				const wchar_t *e = wcsstr(it[i].szName, L"engtype_"); int j = 0; if (!e || !counter_ours(&it[i])) continue;
				for (e += 8; j < nk && wcsncmp(k[j].kind, e, 31); j++) ;
				if (j == nk) { if (nk == 24) continue; wcsncpy(k[nk].kind, e, 31); k[nk].kind[31] = 0; k[nk++].sum = 0; }
				if ((k[j].sum += it[i].FmtValue.doubleValue) > top) top = k[j].sum;
			}
			free(it); o->gpu_pct = top > 100 ? 100 : top;
		}
	}
	if (o->vram_mb < 0) {
		if (!q_memory) counter_open(&q_memory, &c_memory, L"\\GPU Adapter Memory(*)\\Dedicated Usage");
		if ((it = counter_read(q_memory, c_memory, &n))) {
			double b = -1; for (DWORD i = 0; i < n; i++) if (counter_ours(&it[i])) b = (b < 0 ? 0 : b) + it[i].FmtValue.doubleValue;
			free(it); if (b >= 0) { o->vram_mb = b / 1048576.0; o->vram_total_mb = dxgi_total; }
		}
	}
}

void plat_machine_load(const char *gpu, PlatLoad *o) {
	static int opened; static uint64_t idle0, busy0;
	o->cpu_pct = o->ram_mb = o->ram_total_mb = o->gpu_pct = o->gpu_temp_c = o->gpu_power_w = o->vram_mb = o->vram_total_mb = -1;
	FILETIME i, k, u;
	if (GetSystemTimes(&i, &k, &u)) {   /* over every processor; the kernel's time includes the idle time */
		#define T(f) (((uint64_t)(f).dwHighDateTime << 32) | (f).dwLowDateTime)
		const uint64_t idle = T(i), all = T(k) + T(u), di = idle - idle0, da = all - busy0;
		#undef T
		if (busy0 && da) o->cpu_pct = di >= da ? 0 : 100.0 * (double)(da - di) / (double)da;
		idle0 = idle; busy0 = all;
	}
	MEMORYSTATUSEX ms; ms.dwLength = sizeof ms;
	if (GlobalMemoryStatusEx(&ms)) { o->ram_total_mb = ms.ullTotalPhys / 1048576.0; o->ram_mb = (ms.ullTotalPhys - ms.ullAvailPhys) / 1048576.0; }
	if (!gpu || !gpu[0]) return;   /* (no GPU device yet) */
	if (!opened) {
		opened = 1; nvml_open(gpu); if (!nv.dev) adl_open(gpu); dxgi_find(gpu);
		fprintf(stderr, "    stats: %s\n", nv.dev ? "NVIDIA's driver gives this GPU's load, temperature and power" : adl.ok ? "AMD's driver gives this GPU's load, temperature and power"
		        : "no driver library for this GPU: Windows' counters give its load and memory");
	}
	if (nv.dev) nvml_read(o); else if (adl.ok) adl_read(o);
	if (o->gpu_pct < 0 || o->vram_mb < 0) counters_read(o);
}
