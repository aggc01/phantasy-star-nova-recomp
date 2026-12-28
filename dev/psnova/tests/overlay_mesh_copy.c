/* overlay_mesh_copy <port> <folder> <seconds> [port to say hello to ...]: one copy of the online overlay without a game, for
 * overlay_mesh_test.py. It links to the copies at those ports of this computer and to whoever they tell it about, sends every
 * linked copy it hears of a datagram ten times a second, and prints "got <virtual address> <n> <bytes>" at the end: what came
 * from each. Built like servers/nova-node: the overlay, its crypto and nothing of the runtime. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include "overlay.h"
static int port; static const char *folder;
int settings_int(const char *key, int def) { return !strcmp(key, "online_port") ? port : def; }
const char *settings_str(const char *key, const char *def, char *buf, int n) { (void)key; snprintf(buf, (size_t)n, "%s", def ? def : ""); return buf; }
int settings_shared_dir(char *buf, int n) { return snprintf(buf, (size_t)n, "%s/", folder) < n; }
void plat_random(void *buf, size_t n) { if (BCryptGenRandom(0, buf, (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG)) exit(3); }
void plat_sleep_ns(uint64_t ns) { Sleep((DWORD)(ns / 1000000u)); }
int m2_log(void) { const char *e = getenv("RECOMP_M2_LOG"); return e ? atoi(e) : 0; }
void dht_start(const char comm[12], uint16_t p) { (void)comm; (void)p; }
void dht_input(const uint8_t *b, size_t n, const struct sockaddr_in *from) { (void)b; (void)n; (void)from; }
void dht_tick(void) {}
void dht_regroup(const char comm[12]) { (void)comm; }
void upnp_start(uint16_t p) { (void)p; }
void bmsg_input(const uint8_t *b, size_t n) { (void)b; (void)n; }

/* the copies linked, by the discovery packets they send each other (discovery.c's part here: "I am here") */
static struct { volatile uint32_t vip; volatile long n, bytes; volatile uint64_t heard; } who[16];
static int slot(uint32_t vip) { for (int i = 0; i < 16; i++) { if (who[i].vip == vip) return i; if (!who[i].vip) { who[i].vip = vip; return i; } } return 0; }
void disc_input(const uint8_t *b, size_t n, uint32_t vip) { (void)b; (void)n; who[slot(vip)].heard = GetTickCount64(); }
static void sink(uint32_t vip, uint16_t sp, uint16_t dp, const uint8_t *d, size_t n) {
	(void)sp; (void)dp; for (size_t i = 0; i < n; i++) if (d[i] != (uint8_t)(i * 7)) { printf("spoiled\n"); return; }
	const int i = slot(vip); who[i].n++; who[i].bytes = (long)n;
}
int main(int argc, char **argv) {
	if (argc < 4) return 2;
	WSADATA w; WSAStartup(0x202, &w); port = atoi(argv[1]); folder = argv[2];
	setvbuf(stdout, 0, _IONBF, 0); setvbuf(stderr, 0, _IONBF, 0);
	char comm[12] = "AHmesh-test"; ov_set_dgram_sink(sink);
	struct in_addr me = { .S_un.S_addr = ov_self_vip() }; printf("me %s\n", inet_ntoa(me));
	if (ov_start(comm) != port) { printf("port %d is taken\n", port); return 1; }
	for (int i = 4; i < argc; i++) ov_probe(htonl(INADDR_LOOPBACK), htons((uint16_t)atoi(argv[i])));
	uint8_t d[1024]; for (int i = 0; i < 1024; i++) d[i] = (uint8_t)(i * 7);
	const uint64_t end = GetTickCount64() + (uint64_t)atoi(argv[3]) * 1000;
	for (int t = 0; GetTickCount64() < end; t++) {
		if (t % 5 == 0) ov_broadcast_disc((const uint8_t *)"here", 4);
		for (int i = 0; i < 16; i++) if (who[i].vip && GetTickCount64() - who[i].heard < 5000) ov_send_dgram(who[i].vip, 3658, 3658, d, sizeof d);
		Sleep(100);
	}
	for (int i = 0; i < 16; i++) if (who[i].vip) {
		struct in_addr a = { .S_un.S_addr = who[i].vip };
		printf("got %s %ld %ld %s\n", inet_ntoa(a), who[i].n, who[i].bytes, GetTickCount64() - who[i].heard < 5000 ? "linked" : "gone");
	}
	return 0;
}
