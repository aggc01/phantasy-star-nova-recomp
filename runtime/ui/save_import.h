/* Import a PS Vita save of Phantasy Star Nova, exported decrypted on the Vita (save_import.c has the why). */
#ifndef SAVE_IMPORT_H
#define SAVE_IMPORT_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	int slots;               /* bit N: savedataN.bin is in the export */
	int has_system;          /* system.bin (the options, slot 255) */
	int has_slot_list;       /* sce_sys/sdslot.dat, the slots' descriptions */
	char subtitle[3][128];   /* each slot's description from the slot list (UTF-8, the game's words), or empty */
	char root[1024];         /* where in the export the save folder was found */
} SaveImportInfo;

/* path: the exported save folder (or a folder above it), or a ZIP of it; UTF-8. 0: it is a Nova save, info filled;
 * -1: not, msg says why. Nothing is written. */
int save_import_check(const char *path, SaveImportInfo *info, char *msg, size_t n);
/* the check, then the current save backed up and replaced by the export. 0 ok, -1 failed; msg says what happened. */
int save_import_vita(const char *path, char *msg, size_t n);

#ifdef __cplusplus
}
#endif
#endif
