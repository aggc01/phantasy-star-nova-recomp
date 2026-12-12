/* Build with win32_compat.c and -I runtime/platform on Windows. Stub the timer
 * so scheduling jitter can't hide a lost delay or make this test flaky. */
#include "win32_compat.h"

static uint64_t requested;
void plat_sleep_ns(uint64_t ns) { requested = ns; }

int main(void) {
	struct timespec ts = {0, 8000000}, rem = {1, 1};
	if (nanosleep(&ts, &rem) || requested != 8000000 || rem.tv_sec || rem.tv_nsec) return 1;
	ts.tv_sec = 1;
	if (nanosleep(&ts, NULL) || requested != 1008000000) return 2;

	/* sceKernelDelayThread retries interrupted sleeps with the same object. */
	ts.tv_sec = 0;
	if (nanosleep(&ts, &ts)) return 3;
	printf("8 ms with aliased arguments requested %llu ns\n", (unsigned long long)requested);
	return requested == 8000000 ? 0 : 4;
}
