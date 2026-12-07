/*
 * Import a PS Vita save of Phantasy Star Nova (the menu's Saves page, overlay.cpp). docs/psnova/save-import.md has the
 * findings; in short:
 *
 * - On the Vita the game's save folder (savedata0:, ux0:user/00/savedata/PCSG00351/) is encrypted by the system. The
 *   game itself never sees that: it writes plain files through sceAppUtilSaveDataDataSave, the same call the recomp
 *   answers in apputil.c by writing the bytes as they are. So a save the Vita owner exported decrypted with their own
 *   tools (VitaShell's "Open decrypted", Vita Save Manager, Apollo Save Tool) holds the same files, byte for byte, that
 *   the recomp keeps in <save root>/savedata0: savedata0.bin..savedata2.bin (one per save slot, 569,108 bytes in 1.05),
 *   system.bin (slot 255, the options), and the system's slot list. Encrypted copies (a raw copy of the folder, a
 *   Content Manager backup) are refused: this file decrypts nothing.
 * - The game asks for no console or account id (no sceKernelGetOpenPsId, no NP identity, no system user name in its
 *   imports), so nothing in a save ties it to a console and nothing needs rewriting.
 * - Each savedata<N>.bin starts with a u32 the game checks on load (0x81424712): version << 20 | (file size + 8);
 *   1.05 writes 0x08c8af1c and accepts that or anything lower. The same test here tells Nova's file from another
 *   game's or an encrypted one.
 * - The slot list: the Vita keeps every slot's SceAppUtilSaveDataSlotParam (0x34c bytes: title, subtitle, detail, time)
 *   in sce_sys/sdslot.dat ("SDSL" magic; a byte per slot at 0x200 + N saying it exists; slot N's param at
 *   0x400 + N * 0x400). The recomp keeps the same 0x34c bytes in a file .slot<N> per slot. When the export has no
 *   sdslot.dat (only the .bin files were copied), a plain param is made for each slot; the game writes its own at the
 *   next save.
 *
 * An import backs up the current save first (save_backups.c, "<date> before Vita import"), then the save folder is
 * replaced by the export's files. When the export has no system.bin, the current one and its .slot255 are kept.
 * The export may be the save folder itself, a folder above it (PCSG00351, a tool's backup folder), or a ZIP of either
 * (stored or deflated, read with zlib).
 */
#include "save_import.h"
#include "save_backups.h"
#include "player_paths.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#ifdef _WIN32
#include <windows.h>
#endif

#define SLOT_PARAM 0x34c
#define NOVA_HEADER_MAX 0x08c8af1cu   /* what 1.05 writes; the game loads this or lower */
#define MAX_SLOT 3                     /* savedata0.bin..savedata2.bin: the game's three save slots */
#define FILE_MAX (8u << 20)
#define CM_BACKUP "That is a Content Manager backup, which is encrypted for the console's account. Export the save decrypted on the Vita instead (VitaShell: Open decrypted)."

/* ---- source files: plain paths are UTF-8 (SDL's file dialog gives UTF-8); Windows opens them as UTF-16 */
#ifdef _WIN32
static wchar_t *wide(const char *s) {
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, 0, 0); if (n <= 0) return 0;
	wchar_t *w = malloc((size_t)n * sizeof *w); if (!w) return 0;
	MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n); return w;
}
static FILE *src_open(const char *p) { wchar_t *w = wide(p); FILE *f = w ? _wfopen(w, L"rb") : 0; free(w); return f; }
static int src_stat(const char *p, int *is_dir, long long *size) {
	wchar_t *w = wide(p); if (!w) return -1;
	struct _stat64 st; int r = _wstat64(w, &st); free(w);
	if (r) return -1;
	*is_dir = (st.st_mode & _S_IFDIR) != 0; *size = st.st_size; return 0;
}
typedef struct { _WDIR *d; char name[1024]; } SrcDir;
static int src_dir_open(SrcDir *s, const char *p) { wchar_t *w = wide(p); s->d = w ? _wopendir(w) : 0; free(w); return s->d ? 0 : -1; }
static const char *src_dir_next(SrcDir *s) {
	struct _wdirent *e = _wreaddir(s->d); if (!e) return 0;
	if (!WideCharToMultiByte(CP_UTF8, 0, e->d_name, -1, s->name, sizeof s->name, 0, 0)) s->name[0] = 0;
	return s->name;
}
static void src_dir_close(SrcDir *s) { _wclosedir(s->d); }
#else
static FILE *src_open(const char *p) { return fopen(p, "rb"); }
static int src_stat(const char *p, int *is_dir, long long *size) {
	struct stat st; if (stat(p, &st)) return -1;
	*is_dir = S_ISDIR(st.st_mode); *size = st.st_size; return 0;
}
typedef struct { DIR *d; } SrcDir;
static int src_dir_open(SrcDir *s, const char *p) { s->d = opendir(p); return s->d ? 0 : -1; }
static const char *src_dir_next(SrcDir *s) { struct dirent *e = readdir(s->d); return e ? e->d_name : 0; }
static void src_dir_close(SrcDir *s) { closedir(s->d); }
#endif

static int read_whole(const char *p, uint8_t **out, size_t *n) {
	FILE *f = src_open(p); if (!f) return -1;
	uint8_t *b = 0; size_t len = 0, cap = 0; int err = 0;
	for (;;) {
		if (len == cap) { cap = cap ? cap * 2 : 65536; if (cap > FILE_MAX + 1) { err = 1; break; } uint8_t *g = realloc(b, cap); if (!g) { err = 1; break; } b = g; }
		size_t k = fread(b + len, 1, cap - len, f); len += k;
		if (k == 0) { err = ferror(f) != 0; break; }
	}
	fclose(f);
	if (err) { free(b); return -1; }
	*out = b; *n = len; return 0;
}

/* ---- what an export holds: the game's files by their names in the save folder */
enum { F_SYSTEM = MAX_SLOT, F_SDSLOT, F_SFO, F_N };
typedef struct { uint8_t *data[F_N]; size_t size[F_N]; char root[1024]; int roots, psvimg; char other[1024]; } Export;
static int file_index(const char *rel) {   /* the save folder's relative path ("savedata1.bin", "sce_sys/sdslot.dat") -> F_*, or -1 */
	if (!strcasecmp(rel, "system.bin")) return F_SYSTEM;
	if (!strcasecmp(rel, "sce_sys/sdslot.dat") || !strcasecmp(rel, "sce_sys\\sdslot.dat")) return F_SDSLOT;
	if (!strcasecmp(rel, "sce_sys/param.sfo") || !strcasecmp(rel, "sce_sys\\param.sfo")) return F_SFO;
	for (int i = 0; i < MAX_SLOT; i++) { char n[32]; snprintf(n, sizeof n, "savedata%d.bin", i); if (!strcasecmp(rel, n)) return i; }
	return -1;
}
static int is_marker(const char *name) { return file_index(name) >= 0 && file_index(name) <= F_SYSTEM; }   /* a file that makes its folder a save folder */
static void export_free(Export *x) { for (int i = 0; i < F_N; i++) free(x->data[i]); memset(x, 0, sizeof *x); }

/* a folder: the save folder is the one (at most 4 levels down) holding system.bin or a savedata<N>.bin */
static void find_roots(const char *dir, int depth, Export *x) {
	SrcDir d; if (src_dir_open(&d, dir)) return;
	int here = 0; const char *n;
	char subs[16][256]; int nsub = 0;
	while ((n = src_dir_next(&d))) {
		if (!strcmp(n, ".") || !strcmp(n, "..")) continue;
		char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, n);
		int isd = 0; long long sz = 0; if (src_stat(p, &isd, &sz)) continue;
		if (!isd && is_marker(n)) here = 1;
		if (!isd && strlen(n) > 7 && !strcasecmp(n + strlen(n) - 7, ".psvimg")) x->psvimg = 1;
		else if (isd && strcasecmp(n, "sce_sys") && strcasecmp(n, "sce_pfs") && nsub < 16 && strlen(n) < sizeof subs[0]) snprintf(subs[nsub++], sizeof subs[0], "%s", n);
	}
	src_dir_close(&d);
	if (here) { if (!x->roots++) snprintf(x->root, sizeof x->root, "%s", dir); else if (!x->other[0]) snprintf(x->other, sizeof x->other, "%s", dir); return; }
	if (depth < 4) for (int i = 0; i < nsub; i++) { char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, subs[i]); find_roots(p, depth + 1, x); }
}
static int load_folder(const char *path, Export *x, char *msg, size_t n) {
	find_roots(path, 0, x);
	if (!x->roots && x->psvimg) { snprintf(msg, n, "%s", CM_BACKUP); return -1; }
	if (!x->roots) { snprintf(msg, n, "No Phantasy Star Nova save files (system.bin, savedata0.bin...) in that folder."); return -1; }
	if (x->roots > 1) { snprintf(msg, n, "That folder holds more than one save (%s and %s). Choose the one you want.", x->root, x->other); return -1; }
	static const char *const names[F_N] = {"savedata0.bin", "savedata1.bin", "savedata2.bin", "system.bin", "sce_sys/sdslot.dat", "sce_sys/param.sfo"};
	for (int i = 0; i < F_N; i++) {
		char p[2048]; snprintf(p, sizeof p, "%s/%s", x->root, names[i]);
		int isd = 0; long long sz = 0;
		if (src_stat(p, &isd, &sz) || isd) continue;
		if (sz > FILE_MAX || read_whole(p, &x->data[i], &x->size[i])) { snprintf(msg, n, "Couldn't read %s.", p); return -1; }
	}
	return 0;
}

/* ---- a ZIP: the central directory, then each wanted member stored (0) or deflated (8) */
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static int load_zip(const uint8_t *z, size_t zn, Export *x, char *msg, size_t n) {
	size_t eocd = 0; int found = 0;
	for (size_t i = zn >= 22 ? zn - 22 : 0, stop = zn > 22 + 65535 ? zn - 22 - 65535 : 0; ; i--) {
		if (zn >= 22 && le32(z + i) == 0x06054b50) { eocd = i; found = 1; break; }
		if (i == stop) break;
	}
	if (!found) { snprintf(msg, n, "That file isn't a ZIP this can read."); return -1; }
	uint32_t count = le16(z + eocd + 10), cd = le32(z + eocd + 16);
	if (cd >= zn) { snprintf(msg, n, "That ZIP is damaged (or a ZIP64, which isn't read)."); return -1; }
	/* first pass: the save folder's prefix ("" or "PCSG00351/" ...), from the members named system.bin / savedata<N>.bin */
	char prefix[512] = ""; int roots = 0, psvimg = 0; char other[512] = "";
	for (int pass = 0; pass < 2; pass++) {
		size_t p = cd;
		for (uint32_t k = 0; k < count; k++) {
			if (p + 46 > zn || le32(z + p) != 0x02014b50) { snprintf(msg, n, "That ZIP is damaged."); return -1; }
			uint32_t method = le16(z + p + 10), csize = le32(z + p + 20), usize = le32(z + p + 24), nlen = le16(z + p + 28), elen = le16(z + p + 30), clen = le16(z + p + 32), loc = le32(z + p + 42);
			if (p + 46 + nlen > zn) { snprintf(msg, n, "That ZIP is damaged."); return -1; }
			char name[1024]; size_t L = nlen < sizeof name - 1 ? nlen : sizeof name - 1; memcpy(name, z + p + 46, L); name[L] = 0;
			for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
			p += 46 + nlen + elen + clen;
			const char *base = strrchr(name, '/'); base = base ? base + 1 : name;
			const size_t dirlen = (size_t)(base - name);
			if (pass == 0) {
				const size_t bl = strlen(base);
				if (bl > 7 && !strcasecmp(base + bl - 7, ".psvimg")) psvimg = 1;
				if (!is_marker(base) || dirlen >= sizeof prefix) continue;
				if (!roots) { memcpy(prefix, name, dirlen); prefix[dirlen] = 0; roots = 1; }
				else if (strlen(prefix) != dirlen || strncmp(prefix, name, dirlen)) { if (!other[0]) { memcpy(other, name, dirlen < sizeof other ? dirlen : sizeof other - 1); } roots++; }
				continue;
			}
			const size_t pl = strlen(prefix);
			if (strncmp(name, prefix, pl)) continue;
			const int idx = file_index(name + pl); if (idx < 0 || x->data[idx]) continue;
			if (usize > FILE_MAX || loc + 30 > zn || le32(z + loc) != 0x04034b50) { snprintf(msg, n, "That ZIP is damaged (%s).", name); return -1; }
			size_t data = loc + 30 + le16(z + loc + 26) + le16(z + loc + 28);
			if (data + csize > zn) { snprintf(msg, n, "That ZIP is damaged (%s).", name); return -1; }
			uint8_t *out = malloc(usize ? usize : 1); if (!out) { snprintf(msg, n, "Out of memory."); return -1; }
			if (method == 0 && csize == usize) memcpy(out, z + data, usize);
			else if (method == 8) {
				z_stream s; memset(&s, 0, sizeof s);
				if (inflateInit2(&s, -MAX_WBITS) != Z_OK) { free(out); snprintf(msg, n, "Couldn't unpack the ZIP."); return -1; }
				s.next_in = (Bytef *)(z + data); s.avail_in = csize; s.next_out = out; s.avail_out = usize;
				int r = inflate(&s, Z_FINISH); inflateEnd(&s);
				if (r != Z_STREAM_END || s.total_out != usize) { free(out); snprintf(msg, n, "That ZIP is damaged (%s).", name); return -1; }
			} else { free(out); snprintf(msg, n, "%s is packed with a method this can't read (use Store or Deflate, no password).", name); return -1; }
			x->data[idx] = out; x->size[idx] = usize;
		}
		if (pass == 0) {
			if (!roots && psvimg) { snprintf(msg, n, "%s", CM_BACKUP); return -1; }
			if (!roots) { snprintf(msg, n, "No Phantasy Star Nova save files (system.bin, savedata0.bin...) in that ZIP."); return -1; }
			if (roots > 1) { snprintf(msg, n, "That ZIP holds more than one save (\"%s\" and \"%s\"). Make a ZIP of the one you want.", prefix[0] ? prefix : "/", other[0] ? other : "/"); return -1; }
		}
	}
	snprintf(x->root, sizeof x->root, "%s", prefix);
	return 0;
}

/* ---- checks */
static const uint8_t *find_bytes(const uint8_t *h, size_t hn, const char *needle) {
	size_t nn = strlen(needle);
	for (size_t i = 0; i + nn <= hn; i++) if (!memcmp(h + i, needle, nn)) return h + i;
	return 0;
}
static int nova_save_ok(const uint8_t *d, size_t n) {   /* the game's own load test (0x81424712), plus the size it records */
	if (n < 8 || n > 0xfffff) return 0;
	const uint32_t w = le32(d);
	return w <= NOVA_HEADER_MAX && (w >> 20) != 0 && (w & 0xfffff) == n + 8;
}
static int sdslot_param(const Export *x, int slot, uint8_t *p) {   /* slot's param from sce_sys/sdslot.dat: 1, or 0 when it has none */
	const uint8_t *s = x->data[F_SDSLOT]; const size_t n = x->size[F_SDSLOT];
	if (!s || n < 0x400 || memcmp(s, "SDSL", 4)) return 0;
	const size_t at = 0x400 + (size_t)slot * 0x400;
	if (!s[0x200 + slot] || at + SLOT_PARAM > n) return 0;
	memcpy(p, s + at, SLOT_PARAM);
	return 1;
}
static void plain_param(uint8_t *p, int slot, time_t when) {   /* a slot param for a slot the export gave no sdslot.dat entry for */
	memset(p, 0, SLOT_PARAM);
	memcpy(p + 4, "PHANTASY STAR NOVA", 18);
	if (slot == 255) memcpy(p + 0x44, "SYSTEM DATA", 11);
	else { static const char sub[] = "Imported from PS Vita"; memcpy(p + 0x44, sub, sizeof sub - 1); }
	memcpy(p + 0x2c4, "app0:/saveicon.png", 18);
	struct tm tm; localtime_r(&when, &tm);
	uint16_t dt[6] = {(uint16_t)(tm.tm_year + 1900), (uint16_t)(tm.tm_mon + 1), (uint16_t)tm.tm_mday, (uint16_t)tm.tm_hour, (uint16_t)tm.tm_min, (uint16_t)tm.tm_sec};
	memcpy(p + 0x30c, dt, sizeof dt);
}

static int load_export(const char *path, Export *x, char *msg, size_t n) {
	memset(x, 0, sizeof *x);
	if (!path || !*path) { snprintf(msg, n, "Choose the exported save folder or ZIP first."); return -1; }
	int isd = 0; long long sz = 0;
	if (src_stat(path, &isd, &sz)) { snprintf(msg, n, "Can't find %s.", path); return -1; }
	int rc;
	if (isd) rc = load_folder(path, x, msg, n);
	else {
		if (sz > (256LL << 20)) { snprintf(msg, n, "That file is too large to be a save ZIP."); return -1; }
		uint8_t *z = 0; size_t zn = 0;
		FILE *f = src_open(path); if (!f) { snprintf(msg, n, "Couldn't open %s.", path); return -1; }
		z = malloc((size_t)sz + 1); zn = z ? fread(z, 1, (size_t)sz, f) : 0; fclose(f);
		if (!z || zn != (size_t)sz) { free(z); snprintf(msg, n, "Couldn't read %s.", path); return -1; }
		if (zn >= 4 && !memcmp(z, "PK", 2)) rc = load_zip(z, zn, x, msg, n);
		else if (find_bytes(z, zn < 64 ? zn : 64, "PSVIMG") || strstr(path, ".psvimg") || strstr(path, ".PSVIMG")) { snprintf(msg, n, "%s", CM_BACKUP); rc = -1; }
		else { snprintf(msg, n, "Choose the exported save folder (with savedata0.bin, system.bin...) or a ZIP of it."); rc = -1; }
		free(z);
	}
	if (rc) { export_free(x); return -1; }
	/* whose save: the folder's param.sfo, when there is one, names the game */
	if (x->data[F_SFO] && !find_bytes(x->data[F_SFO], x->size[F_SFO], "PCSG00351")) {
		const uint8_t *id = 0; static const char *const pre[] = {"PCS", "NPX"};
		for (int i = 0; i < 2 && !id; i++) id = find_bytes(x->data[F_SFO], x->size[F_SFO], pre[i]);
		char who[16] = "another game"; if (id && id + 9 <= x->data[F_SFO] + x->size[F_SFO]) { memcpy(who, id, 9); who[9] = 0; }
		snprintf(msg, n, "This save belongs to %s, not Phantasy Star Nova (PCSG00351).", who); export_free(x); return -1;
	}
	int slots = 0;
	for (int i = 0; i < MAX_SLOT; i++) if (x->data[i]) {
		if (!nova_save_ok(x->data[i], x->size[i])) {
			if (x->size[i] >= 8 && le32(x->data[i]) > NOVA_HEADER_MAX && (le32(x->data[i]) & 0xfffff) == x->size[i] + 8)
				snprintf(msg, n, "savedata%d.bin is from a newer game version than 1.05, which the game can't load.", i);
			else snprintf(msg, n, "savedata%d.bin isn't a plain Phantasy Star Nova save. If you copied the save folder straight off the Vita it is still encrypted: export it decrypted (VitaShell: Open decrypted, then copy).", i);
			export_free(x); return -1;
		}
		slots++;
	}
	if (x->data[F_SYSTEM] && (x->size[F_SYSTEM] == 0 || x->size[F_SYSTEM] > 65536)) { snprintf(msg, n, "system.bin doesn't look like Phantasy Star Nova's (%zu bytes).", x->size[F_SYSTEM]); export_free(x); return -1; }
	if (!slots) { snprintf(msg, n, "There is no save slot (savedata0.bin, savedata1.bin or savedata2.bin) in the export, only system.bin."); export_free(x); return -1; }
	/* a slot list of another game */
	uint8_t p[SLOT_PARAM];
	for (int i = 0; i < MAX_SLOT; i++) if (x->data[i] && sdslot_param(x, i, p) && p[4] && memcmp(p + 4, "PHANTASY STAR NOVA", 18)) {
		snprintf(msg, n, "The export's slot list (sce_sys/sdslot.dat) names another game."); export_free(x); return -1;
	}
	return 0;
}

static void describe(const Export *x, SaveImportInfo *info) {
	memset(info, 0, sizeof *info);
	info->has_system = x->data[F_SYSTEM] != 0;
	info->has_slot_list = x->data[F_SDSLOT] && x->size[F_SDSLOT] >= 0x400 && !memcmp(x->data[F_SDSLOT], "SDSL", 4);
	uint8_t p[SLOT_PARAM];
	for (int i = 0; i < MAX_SLOT; i++) {
		if (!x->data[i]) continue;
		info->slots |= 1 << i;
		if (sdslot_param(x, i, p)) { size_t k = 0; while (k < 127 && p[0x44 + k]) k++; memcpy(info->subtitle[i], p + 0x44, k); info->subtitle[i][k] = 0; }
	}
	snprintf(info->root, sizeof info->root, "%s", x->root);
}

int save_import_check(const char *path, SaveImportInfo *info, char *msg, size_t n) {
	Export x;
	if (load_export(path, &x, msg, n)) return -1;
	describe(&x, info);
	int k = 0; for (int i = 0; i < MAX_SLOT; i++) k += (info->slots >> i) & 1;
	snprintf(msg, n, "Phantasy Star Nova save: %d slot%s%s%s.", k, k == 1 ? "" : "s", info->has_system ? " and the system data" : "", info->has_slot_list ? "" : " (no slot list: the saves get plain descriptions)");
	export_free(&x);
	return 0;
}

/* ---- writing */
static int write_file(const char *p, const uint8_t *d, size_t n) {
	FILE *f = fopen(p, "wb"); if (!f) return -1;
	int err = fwrite(d, 1, n, f) != n; if (fclose(f)) err = 1;
	return err ? -1 : 0;
}
static int read_small(const char *p, uint8_t *d, size_t cap, size_t *got) {
	FILE *f = fopen(p, "rb"); if (!f) return -1;
	*got = fread(d, 1, cap, f); fclose(f); return 0;
}

int save_import_vita(const char *path, char *msg, size_t n) {
	Export x;
	if (load_export(path, &x, msg, n)) return -1;
	char dir[1024]; snprintf(dir, sizeof dir, "%s/savedata0", player_save_root());
	/* the system data kept when the export has none (read before anything changes) */
	uint8_t *keep_sys = 0; size_t keep_sys_n = 0; uint8_t keep_slot[SLOT_PARAM]; size_t keep_slot_n = 0; int have_keep = 0;
	if (!x.data[F_SYSTEM]) {
		char p[2048]; snprintf(p, sizeof p, "%s/system.bin", dir);
		static uint8_t buf[65536]; size_t got = 0;
		if (!read_small(p, buf, sizeof buf, &got) && got && (keep_sys = malloc(got))) {
			memcpy(keep_sys, buf, got); keep_sys_n = got; have_keep = 1;
			snprintf(p, sizeof p, "%s/.slot255", dir);
			if (read_small(p, keep_slot, sizeof keep_slot, &keep_slot_n)) keep_slot_n = 0;
		}
	}
	/* the current save, backed up first */
	char kept[128] = "", m2[384] = "";
	SaveBackup cur;
	if (save_backups_current(&cur) && save_backups_create_as("before Vita import", kept, sizeof kept, m2, sizeof m2)) {
		snprintf(msg, n, "Not imported: the current save couldn't be backed up first (%s).", m2);
		free(keep_sys); export_free(&x); return -1;
	}
	/* the save folder emptied, then the export's files and their slot params written */
	mkdir(dir, 0755);
	int err = 0;
	{
		DIR *d = opendir(dir);
		if (d) {
			struct dirent *e;
			while ((e = readdir(d))) {
				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
				char p[2048]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
				struct stat st; if (!stat(p, &st) && S_ISDIR(st.st_mode)) continue;   /* (the game makes no folders here) */
				if (unlink(p)) err = 1;
			}
			closedir(d);
		} else err = 1;
	}
	const time_t now = time(0);
	uint8_t p[SLOT_PARAM];
	for (int i = 0; i <= F_SYSTEM && !err; i++) {
		const int slot = i == F_SYSTEM ? 255 : i;
		char fp[2048], sp[2048];
		snprintf(fp, sizeof fp, i == F_SYSTEM ? "%s/system.bin" : "%s/savedata%d.bin", dir, i);
		snprintf(sp, sizeof sp, "%s/.slot%d", dir, slot);
		if (x.data[i]) {
			if (!sdslot_param(&x, slot, p)) plain_param(p, slot, now);
			memset(p, 0, 4);   /* status: OK */
			if (write_file(fp, x.data[i], x.size[i]) || write_file(sp, p, SLOT_PARAM)) err = 1;
		} else if (i == F_SYSTEM && have_keep) {
			if (keep_slot_n == 0) plain_param(p, 255, now); else { memset(p, 0, sizeof p); memcpy(p, keep_slot, keep_slot_n); }
			if (write_file(fp, keep_sys, keep_sys_n) || write_file(sp, p, SLOT_PARAM)) err = 1;
		}
	}
	free(keep_sys);
	SaveImportInfo info; describe(&x, &info);
	export_free(&x);
	if (err) {
		snprintf(msg, n, "The import failed while writing to %s.%s%s%s", dir, kept[0] ? " Your previous save is in the backup \"" : "", kept, kept[0] ? "\": restore it below." : "");
		return -1;
	}
	int k = 0; for (int i = 0; i < MAX_SLOT; i++) k += (info.slots >> i) & 1;
	snprintf(msg, n, "Imported the Vita save (%d slot%s%s). Quit and start the game again, then load it with Continue.%s%s%s",
	         k, k == 1 ? "" : "s", info.has_system ? " and the system data" : "",
	         kept[0] ? " Your previous save is kept as the backup \"" : "", kept, kept[0] ? "\"." : "");
	return 0;
}
