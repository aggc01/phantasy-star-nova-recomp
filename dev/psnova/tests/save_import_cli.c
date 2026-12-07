/* save_import_cli check|import <exported save folder or ZIP>: runtime/ui/save_import.c from a command prompt, on the save
 * in RECOMP_SAVE_ROOT (or RECOMP_FS). Prints the message; exit 0 when it worked. save_import_test.py drives it.
 * Build: bash dev/psnova/tests/build_save_import_cli.sh */
#include "save_import.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
int main(int argc, char **argv) {
	if (argc != 3 || (strcmp(argv[1], "check") && strcmp(argv[1], "import"))) { fprintf(stderr, "usage: %s check|import <folder or zip>\n", argv[0]); return 2; }
	char path[2048]; snprintf(path, sizeof path, "%s", argv[2]);
#ifdef _WIN32
	{   /* the path as UTF-8, as the menu's file dialog gives it (argv is in the ANSI code page) */
		int wn = 0; wchar_t **wv = CommandLineToArgvW(GetCommandLineW(), &wn);
		if (wv && wn == 3) WideCharToMultiByte(CP_UTF8, 0, wv[2], -1, path, sizeof path, 0, 0);
		LocalFree(wv); SetConsoleOutputCP(CP_UTF8);
	}
#endif
	char msg[1024]; SaveImportInfo info;
	int rc = !strcmp(argv[1], "check") ? save_import_check(path, &info, msg, sizeof msg) : save_import_vita(path, msg, sizeof msg);
	printf("%s\n", msg);
	if (rc == 0 && !strcmp(argv[1], "check")) {
		printf("root: %s\n", info.root);
		for (int i = 0; i < 3; i++) if ((info.slots >> i) & 1) printf("slot %d: %s\n", i, info.subtitle[i]);
	}
	return rc ? 1 : 0;
}
