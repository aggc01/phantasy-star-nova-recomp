/* The locked SDL_GPU submit/fence calls: see gpulock.h for why they exist. */
#define GPULOCK_IMPL
#include "gpulock.h"
#include <pthread.h>
#include <sched.h>
#include <unistd.h>

static pthread_mutex_t gpu_m = PTHREAD_MUTEX_INITIALIZER;
void gpu_lock(void) { pthread_mutex_lock(&gpu_m); }
void gpu_unlock(void) { pthread_mutex_unlock(&gpu_m); }
bool gpu_submit(SDL_GPUCommandBuffer *cmd) { gpu_lock(); bool r = SDL_SubmitGPUCommandBuffer(cmd); gpu_unlock(); return r; }
SDL_GPUFence *gpu_submit_fence(SDL_GPUCommandBuffer *cmd) { gpu_lock(); SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd); gpu_unlock(); return f; }
void gpu_release_fence(SDL_GPUDevice *dev, SDL_GPUFence *f) { if (!f) return; gpu_lock(); SDL_ReleaseGPUFence(dev, f); gpu_unlock(); }
bool gpu_query_fence(SDL_GPUDevice *dev, SDL_GPUFence *f) { gpu_lock(); bool r = SDL_QueryGPUFence(dev, f); gpu_unlock(); return r; }
/* SDL_WaitForGPUFences's contract (all of them, or any one) as a poll of locked queries: a few yields
 * for a wait that is about to end, then 100 us sleeps (macOS's timer leeway makes those ~150 us; a
 * 10 ms readback wait is ~70 wakes). A null fence counts as signaled, as the callers' checks assume. */
bool gpu_wait_fences(SDL_GPUDevice *dev, bool wait_all, SDL_GPUFence *const *fences, Uint32 n) {
	for (int k = 0;; k++) {
		int done = wait_all;
		gpu_lock();
		for (Uint32 i = 0; i < n; i++) { int q = !fences[i] || SDL_QueryGPUFence(dev, fences[i]); done = wait_all ? done && q : done || q; }
		gpu_unlock();
		if (done || !n) return true;
		if (k < 16) sched_yield(); else usleep(100);
	}
}
/* a locked empty submit: its cleanup loop retires every command buffer the GPU has finished, so a
 * fence another thread is about to look at or release outside this lock (SDL's own swapchain in-flight
 * fence: window.c's present loop) is referenced by nothing in SDL's submitted list any more */
void gpu_sweep(SDL_GPUDevice *dev) {
	SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
	if (cmd) gpu_submit(cmd);
}
/* Vulkan, while the window presents nothing (minimized): SDL's Vulkan submit retires finished command buffers, and frees
 * what the host released, only when the submit asked for a swapchain image (VULKAN_Submit's performCleanups). With no
 * present for a while every frame's command buffers, upload buffers and textures stayed: 5.8 to 14.4 GB of memory in 21 s
 * (a mission at 6x, 2026-12-22), 35.8 GB in an older log. SDL's own fence wait does the same retiring, and gpu_wait_fences
 * above never calls it. So: SDL's wait on a fence that has long signaled, which returns at once and then retires. One empty
 * submit makes that fence; it is never released, so it stays signaled. Nothing here blocks: the first calls only make the
 * fence and look at it. The caller holds the renderer's lock, as for this thread's other SDL calls. */
void gpu_collect(SDL_GPUDevice *dev) {
	static SDL_GPUFence *signaled; static int ready;
	if (!signaled) { SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev); if (cmd) signaled = gpu_submit_fence(cmd); return; }
	if (!ready && !(ready = gpu_query_fence(dev, signaled))) return;
	gpu_lock(); SDL_WaitForGPUFences(dev, true, &signaled, 1); gpu_unlock();
}
