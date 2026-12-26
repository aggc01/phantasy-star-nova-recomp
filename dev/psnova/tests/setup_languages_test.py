"""setup_languages_test.py <work folder> [<the release's engine\\toolchain folder>]

Checks the translations you can add in Setup (setup_languages.py, issue 27): what is recognised in a ZIP, a folder or a .cpk,
what is refused and with which words, where they are kept, how a build gets them and loses them, a second version under the
same name, folders put there by hand, and the language line in the game's settings. With the toolchain: the game's own side
too (runtime/core/io.c), compiled from the source as it is: "en-fan" takes its own files first, then English's, then the
game's. No game data: the archives are small CPK files written here. <work folder> is emptied first. Prints PASS/FAIL per
check; exit 1 on any failure."""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve()
toolchain = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_generations as G  # noqa: E402
import setup_languages as L  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def refused(words, what, call):
    try:
        call()
        check(False, f"{what}: not refused")
    except S.SetupError as error:
        check(all(word in str(error) for word in words), f"{what}: {error}")


def write(path, data=b""):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


# ---- a small CPK: a header table and a file table (the layout pipeline/cri/cpk.py describes)

def table(name, columns, rows):
    strings = bytearray(b"<NULL>\0")
    places = {}

    def text(value):
        if value not in places:
            places[value] = len(strings)
            strings.extend(value.encode() + b"\0")
        return places[value]

    kinds = {"text": (0x5A, ">I"), "u32": (0x54, ">I"), "u64": (0x56, ">Q")}
    head = b"".join(struct.pack(">BI", kinds[kind][0], text(column)) for column, kind in columns)
    body = b"".join(struct.pack(kinds[kind][1], text(row[column]) if kind == "text" else row[column]) for row in rows for column, kind in columns)
    width = sum(struct.calcsize(kinds[kind][1]) for _column, kind in columns)
    title = text(name)
    rows_at = 0x18 + len(head)
    strings_at = rows_at + len(body)
    data_at = strings_at + len(strings)
    inside = struct.pack(">HHIIIHHI", 1, rows_at, strings_at, data_at, title, len(columns), width, len(rows)) + head + body + strings
    return b"@UTF" + struct.pack(">I", len(inside)) + inside


def archive(files):
    """A CPK holding {name: bytes}."""
    content_at = 0x8000
    rows, data = [], bytearray()
    for name, value in files.items():
        folder, _, file = name.rpartition("/")
        rows.append({"DirName": folder, "FileName": file, "FileSize": len(value), "ExtractSize": len(value), "FileOffset": content_at + len(data) - 0x800})
        data += value
    toc = b"TOC " + bytes(12) + table("CpkTocInfo", [("DirName", "text"), ("FileName", "text"), ("FileSize", "u32"), ("ExtractSize", "u32"), ("FileOffset", "u64")], rows)
    head = b"CPK " + bytes(12) + table("CpkHeader", [("ContentOffset", "u64"), ("TocOffset", "u64"), ("Files", "u32")], [{"ContentOffset": content_at, "TocOffset": 0x800, "Files": len(rows)}])
    assert len(head) <= 0x800 and len(toc) <= content_at - 0x800
    return head.ljust(0x800, b"\0") + toc.ljust(content_at - 0x800, b"\0") + bytes(data)


def content(kind, count, mark, more=0):
    return {f"{kind}/{i:03}.bin": f"{mark} {kind} {i}".encode() for i in range(count)} | {f"{kind}/new{i}.bin": b"added" for i in range(more)}


# ---- an installed game, small
LABEL = "DQST000000000001"
S.ROOT = work / "release"
S.DATA = S.ROOT / "NovaData"
S.PLAYER, S.LANGUAGES, S.LANGUAGE_SCRATCH = S.DATA / "Player", S.DATA / "Languages", S.DATA / "scratch-language"
S.ENGINE = REPO
one, two = "a" * 24, "b" * 24


def install(generation):
    base = G.recomp_dir(S.DATA, generation)
    for name in ("game_host.exe", "game.img", "SDL3.dll", *G.MODULES):
        write(base / name, b"x")
    write(base / "entry.txt", b"81000000\n")
    for name, kind in zip(L.ARCHIVES, ("base", "patch", "movie")):
        write(base / "fs/app0" / name, archive(content(kind, 60, "jp")))
    write(base / "fs/addcont0" / LABEL / f"{LABEL}.cpk", archive(content("quest", 5, "jp")))
    write(base / "fs/lang/en" / L.ARCHIVES[1], archive(content("patch", 60, "ours")))
    write(base / "fs/lang/en/language.txt", b"English\n")
    write(base / "fs/lang/default.txt", b"en\n")
    return base / "fs"


refused(["Install the game first"], "no game installed", lambda: S.look_at_translation(work, print))
fs = install(one)
write(S.DATA / "current.txt", one.encode() + b"\n")
check(G.launchable(S.DATA, one)[0], "a small installed game")
SETTINGS = S.PLAYER / "settings.ini"
write(SETTINGS, b"# my settings\r\ninput_mode = auto\r\nframe_rate = 60\r\n")
quiet = lambda text: None  # noqa: E731
check([i["code"] for i in S.languages()["list"]] == ["en", "original"] and S.languages()["use"] == "en", "at first: English and the original")

# 1. a fan translation's ZIP, as its makers pack it
patch, movie = archive(content("patch", 60, "fan", more=40)), archive(content("movie", 60, "fan"))
quest = archive(content("quest", 5, "fan"))
zipped = work / "Nova_ENPatch-v1.1.0.zip"
with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("rePatch/PCSG00351/NOVA_FileList_Vita_patch.cpk", patch)
    z.writestr("rePatch/PCSG00351/NOVA_FileList_Vita_movie.cpk", movie)
    z.writestr(f"reAddcont/PCSG00351/{LABEL}/{LABEL}.cpk", quest)
    z.writestr("readme.txt", b"thanks")
found = S.look_at_translation(zipped, quiet)
check((found.name, found.english, found.contents, found.notes) == ("Nova ENPatch v1.1.0", True, "texts and menus, movies and 1 add-on", []),
      f"a ZIP: {found.name!r}, English {found.english}, {found.contents}")
code = S.add_translation(found, "Fan patch", True, quiet)
lang = fs / "lang" / code
check(code == "en-fan-patch" and (lang / L.ARCHIVES[1]).read_bytes() == patch and (lang / L.ARCHIVES[2]).read_bytes() == movie
      and (lang / f"addcont0/{LABEL}/{LABEL}.cpk").read_bytes() == quest, "added to the game, byte for byte as it was packed")
check((lang / "language.txt").read_text() == "Fan patch\n" and not S.LANGUAGE_SCRATCH.exists(), "with its name, and nothing left behind")
check(SETTINGS.read_bytes() == b"# my settings\r\ninput_mode = auto\r\nframe_rate = 60\r\nlanguage = en-fan-patch\r\n", "the game's language is set; the other settings stay")
check(S.languages()["use"] == code and S.languages()["list"][1]["about"] == "Added by you: texts and menus, movies and 1 add-on", "and the list says so")
check((fs / "lang/en" / L.ARCHIVES[1]).read_bytes() == archive(content("patch", 60, "ours")) and
      (fs / "app0" / L.ARCHIVES[1]).read_bytes() == archive(content("patch", 60, "jp")), "Setup's English and the game's own files are as before")
check(os.stat(lang / L.ARCHIVES[1]).st_nlink == 2, "its files take their space once")

# 2. a newer version of it, one file, under the same name
newer = archive(content("patch", 60, "fan 2"))
S.add_translation(S.look_at_translation(write(work / "NOVA_FileList_Vita_patch.cpk", newer), quiet), "fan patch", True, quiet)
check([p.name for p in S.LANGUAGES.iterdir()] == [code] and (lang / L.ARCHIVES[1]).read_bytes() == newer and not (lang / L.ARCHIVES[2]).exists(),
      "added again under the same name: it replaces the first")

# 3. another language, from a folder, with the archive under another name
folder = work / "focuslite Korean"
write(folder / "PCSG00351" / "patch_kr.cpk", archive(content("patch", 60, "kr")))
write(folder / "PCSG00351" / "eboot.bin", b"SCE\0")
found = S.look_at_translation(folder, quiet)
check(not found.english and found.parts[0].target == L.ARCHIVES[1] and "eboot.bin" in found.notes[0], f"a folder: recognised by its contents ({found.name!r}, {found.notes})")
korean = S.add_translation(found, "한국어 (focuslite)", False, quiet)
check(korean == "focuslite" and (fs / "lang" / korean / "language.txt").read_text(encoding="utf-8") == "한국어 (focuslite)\n", f"a name in another script ({korean})")
check(L.code_for(S.LANGUAGES, "En español", False).startswith("x-en"), "a name that begins with En is not taken for English")
check(L.code_for(S.LANGUAGES, "日本", True) == "en-translation" and len(L.cut("가" * 80).encode()) <= 60, "names without a letter for a folder, and long ones")
refused(["another name"], "the name of Setup's own English", lambda: S.add_translation(S.look_at_translation(folder, quiet), "English", True, quiet))

# 4. a new build, a hand-made folder, roll back, and taking one out
write(fs / "lang/ar/language.txt", b"Arabic\n")
second = install(two)
check(L.sync(S.LANGUAGES, second) == 2 and L.keep_placed(fs, second) == 1 and sorted(p.name for p in (second / "lang").iterdir() if p.is_dir()) == ["ar", "en", "en-fan-patch", "focuslite"],
      "a new build gets the added ones, and a folder put there by hand")
write(S.DATA / "previous.txt", one.encode())
write(S.DATA / "current.txt", two.encode())
S.remove_translation(code, quiet)
check(not (S.LANGUAGES / code).exists() and not (second / "lang" / code).exists() and not lang.exists(), "removed: from Setup and from both builds")
check((second / "lang/en").is_dir() and (second / "lang/ar").is_dir() and (second / "lang" / korean).is_dir(), "the others stay")
check(S.languages()["use"] == korean, "the one in use stays in use")
S.use_language("original", quiet)
check(S.languages()["use"] == "original" and b"language = original" in SETTINGS.read_bytes(), "back to Japanese")
S.use_language(korean, quiet)
S.remove_translation(korean, quiet)
check(S.languages()["use"] == "en", "the one in use removed: Setup's English again")
SETTINGS.write_bytes(b"language=gone\nlanguage = twice\nx = 1\n")
check(S.languages()["use"] == "original", "a language that is not there: the original, as the game does it")
S.use_language("en", quiet)
check(SETTINGS.read_bytes() == b"language = en\nx = 1\n", "one language line is left")

# 5. what cannot be used
refused(["none of the files", "version 1.05"], "an archive of something else", lambda: S.look_at_translation(write(work / "bad/NOVA_FileList_Vita_patch.cpk", archive(content("other", 9, "x"))), quiet))
refused(["holds 50% of the files"], "one made for another version", lambda: S.look_at_translation(write(work / "half/NOVA_FileList_Vita_patch.cpk", archive(content("patch", 30, "x"))), quiet))
refused(["not complete"], "half a download", lambda: S.look_at_translation(write(work / "torn/NOVA_FileList_Vita_patch.cpk", patch[:-20]), quiet))
refused(["not a game archive"], "no archive at all", lambda: S.look_at_translation(write(work / "text.cpk", b"hello there"), quiet))
refused(["7z file", "extract it first"], "a 7z", lambda: S.look_at_translation(write(work / "nova.7z", b"7z"), quiet))
refused(["holds no .cpk", "nova.xdelta", "difference file"], "a difference file in a ZIP", lambda: (zipfile.ZipFile(work / "x.zip", "w").writestr("nova.xdelta", b"x"), S.look_at_translation(work / "x.zip", quiet)))
refused(["not installed"], "for an add-on that is not there", lambda: S.look_at_translation(write(work / "DQST000000000009.cpk", quest), quiet))
two_same = work / "both"
write(two_same / "a" / L.ARCHIVES[1], patch)
write(two_same / "b" / L.ARCHIVES[1], newer)
refused(["Two files", "a\\NOVA", "b\\NOVA", "on its own"], "two for the same thing", lambda: S.look_at_translation(two_same, quiet))
with zipfile.ZipFile(work / "leave.zip", "w") as z:
    z.writestr("../../NOVA_FileList_Vita_patch.cpk", patch)
S.look_at_translation(work / "leave.zip", quiet)
check(not (work / L.ARCHIVES[1]).samefile(S.LANGUAGE_SCRATCH) and all(S.LANGUAGE_SCRATCH in p.parents for p in S.LANGUAGE_SCRATCH.rglob("*")), "a ZIP cannot write outside its place")
with G.game_lock(S.PLAYER):
    refused(["is running"], "while the game runs", lambda: S.add_translation(S.look_at_translation(zipped, quiet), "Fan patch", True, quiet))
    refused(["is running"], "and changing the language", lambda: S.use_language("en", quiet))
check(not S.LANGUAGE_SCRATCH.exists() and not S.LANGUAGES.exists() or not any(S.LANGUAGES.iterdir()), "nothing is left behind")

# 6. the game's side
if toolchain:
    source = (REPO / "runtime/core/io.c").read_text(encoding="utf-8")
    part = source[source.index("const char *host_lang(void) {"):source.index("const char *host_path_s(")]
    readonly = re.search(r"static char ro_pre.*?\nstatic int readonly_refused", source, re.S).group(0).rsplit("static int", 1)[0]
    probe = write(work / "probe.c", ("""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <pthread.h>
#include <sys/stat.h>
#undef PATH_MAX
#define PATH_MAX 1024
static char *realpath(const char *p, char *out) {
	struct stat st; if (stat(p, &st) || !_fullpath(out, p, PATH_MAX)) return 0;
	for (char *q = out; *q; q++) if (*q == '\\\\') *q = '/';
	return out;
}
void host_path_fold(char *p, size_t n) { (void)p; (void)n; }
const char *settings_str(const char *k, const char *d, char *b, int n) { snprintf(b, n, "%s", d); return b; }
""" + part + readonly + """
int main(int argc, char **argv) {
	printf("%d\\n", host_lang_english());
	for (int i = 1; i < argc; i++) {
		char b[1024]; snprintf(b, sizeof b, "%s/%s", getenv("RECOMP_FS"), argv[i]);
		host_path_lang(b, sizeof b, strlen(getenv("RECOMP_FS")));
		printf("%s %d\\n", b + strlen(getenv("RECOMP_FS")) + 1, guest_path_readonly(b));
	}
	return 0;
}
""").encode())
    clang = next(toolchain.rglob("x86_64-w64-mingw32-clang.exe"), None) or next(toolchain.rglob("clang.exe"))
    made = subprocess.run([str(clang), "-std=gnu11", "-O1", "-Wall", "-Wno-unused-function", str(probe), "-o", str(work / "probe.exe"), "-static", "-lpthread"], capture_output=True, text=True)
    check(made.returncode == 0 and "warning" not in made.stderr, "the game's language code compiles" + made.stderr[-600:])
    root = work / "fs"
    for name in ("app0/a.cpk", "app0/b.cpk", "app0/c.cpk", "lang/en/a.cpk", "lang/en/b.cpk", "lang/en-fan/a.cpk", "lang/ko/a.cpk", "addcont0/X/X.cpk", "lang/en/addcont0/X/X.cpk"):
        write(root / name, b"x")

    def game(language):
        out = subprocess.run([str(work / "probe.exe"), "app0/a.cpk", "app0/b.cpk", "app0/c.cpk", "addcont0/X/X.cpk"], capture_output=True, text=True,
                             env={**os.environ, "RECOMP_FS": root.as_posix(), "RECOMP_LANGUAGE": language}).stdout.split("\n")
        return [out[0]] + [line.split(" ")[0] for line in out[1:5]] + ["".join(line.split(" ")[1] for line in out[1:5])]

    check(game("en-fan") == ["1", "lang/en-fan/a.cpk", "lang/en/b.cpk", "app0/c.cpk", "lang/en/addcont0/X/X.cpk", "1111"], f"en-fan: its own, then English's, then the game's, all of them read-only ({game('en-fan')})")
    check(game("en")[:5] == ["1", "lang/en/a.cpk", "lang/en/b.cpk", "app0/c.cpk", "lang/en/addcont0/X/X.cpk"], "en: as before")
    check(game("ko")[:5] == ["0", "lang/ko/a.cpk", "app0/b.cpk", "app0/c.cpk", "addcont0/X/X.cpk"], "ko: its own, then the game's")
    check(game("original")[:3] == ["0", "app0/a.cpk", "app0/b.cpk"], "original: the game's own")
    check(game("en-gone")[1] == "app0/a.cpk", "a translation that is not there: the game's own")
print("\nsetup_languages_test:", "all passed" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
