"""setup_windows_language_test.py <work folder> [<base cpk> <update cpk>]

Setup on a Windows in another language. A step of Setup's must be able to print every English text whatever Windows' own
encoding is: until 0.3.8 the English text ran without UTF-8, and on a Russian Windows, whose encoding has no "×", the install
stopped at the first label with one. Checks, with a Python that takes this Windows for a Russian, a Greek and a Thai one (a copy
with that language in its manifest; Windows 11): that the fault is there without the setting, that a step started the way
Setup starts it prints all labels and messages, and that the text scripts do so under an older Setup too. With your copy's two
archives also the labels step itself: the texture that stopped, drawn and logged.

<work folder> is emptied first. Prints PASS/FAIL per check; exit 1 on any failure."""
import ctypes
import re
import shutil
import subprocess
import sys
from ctypes import wintypes as w
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
RELEASE, PACK = REPO / "dev/psnova/release", REPO / "packs/PCSG00351/english"
work = Path(sys.argv[1]).resolve()
archives = [Path(a).resolve() for a in sys.argv[2:4]]
shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
sys.path[:0] = [str(RELEASE), str(REPO / "decrypt")]
import setup as S  # noqa: E402

LANGUAGES = {"ru-RU": 1251, "el-GR": 1253, "th-TH": 874}
MANIFEST = """<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0"><compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
<application><supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/></application></compatibility>
<application xmlns="urn:schemas-microsoft-com:asm.v3"><windowsSettings><activeCodePage xmlns="http://schemas.microsoft.com/SMI/2019/WindowsSettings">%s</activeCodePage>
</windowsSettings></application></assembly>"""
fails = 0


def check(ok, what):
    global fails
    fails += not ok
    print(("PASS  " if ok else "FAIL  ") + what, flush=True)


def set_language(exe, language):
    """the program `exe` takes Windows for one in `language` from now on (its manifest's activeCodePage)"""
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    each = ctypes.WINFUNCTYPE(w.BOOL, w.HMODULE, w.LPVOID, w.LPVOID, w.WORD, w.LPARAM)
    k.LoadLibraryExW.restype = w.HMODULE
    k.LoadLibraryExW.argtypes = [w.LPCWSTR, w.HANDLE, w.DWORD]
    k.FreeLibrary.argtypes = [w.HMODULE]
    k.EnumResourceLanguagesW.argtypes = [w.HMODULE, w.LPVOID, w.LPVOID, each, w.LPARAM]
    k.BeginUpdateResourceW.restype = w.HANDLE
    k.BeginUpdateResourceW.argtypes = [w.LPCWSTR, w.BOOL]
    k.UpdateResourceW.argtypes = [w.HANDLE, w.LPVOID, w.LPVOID, w.WORD, w.LPVOID, w.DWORD]
    k.EndUpdateResourceW.argtypes = [w.HANDLE, w.BOOL]
    found = []
    module = k.LoadLibraryExW(str(exe), None, 2)   # (as data)
    k.EnumResourceLanguagesW(module, 24, 1, each(lambda _m, _t, _n, lang, _p: found.append(lang) or True), 0)   # (24: a manifest, 1: a program's)
    k.FreeLibrary(module)
    data = (MANIFEST % language).encode()
    handle = k.BeginUpdateResourceW(str(exe), False)
    done = handle and all([k.UpdateResourceW(handle, 24, 1, lang, data, len(data)) for lang in found or [1033]])
    if not (k.EndUpdateResourceW(handle, not done) and done):
        raise ctypes.WinError(ctypes.get_last_error())


def python_for(language):
    """a copy of this Python that takes Windows for one in `language`"""
    base = Path(sys._base_executable).parent
    folder = work / language
    folder.mkdir()
    for name in [base / "python.exe", *base.glob("python3*.dll"), *base.glob("vcruntime*.dll")]:
        shutil.copy2(name, folder)
    (folder / "pyvenv.cfg").write_text(f"home = {base}\n", encoding="utf-8")
    set_language(folder / "python.exe", language)
    return folder / "python.exe"


def run(argv, log):
    """a step as Setup runs one (run_logged): its environment, its log read as UTF-8. (exit code, the log's lines)"""
    with log.open("w", encoding="utf-8") as output:
        code = subprocess.run([str(a) for a in argv], env=S.stage_environment(work, S.ENGINE), stdout=output, stderr=subprocess.STDOUT).returncode
    return code, log.read_text(encoding="utf-8", errors="replace").splitlines()


# ---- Setup's own commands, and the programs that start Setup
sources = {p.name: p.read_text(encoding="utf-8") for p in RELEASE.glob("setup*.py")}
check(S.ISOLATED[0] == "-I" and "utf8" in S.ISOLATED, "a step that runs by itself gets UTF-8 on its command line")
check(all('"-I"' not in t.replace('ISOLATED = ("-I", "-X", "utf8")', "") for t in sources.values()), "no step is started with -I alone")
check(len(re.findall(r"\[PYTHON, \*ISOLATED,", sources["setup.py"])) == 3, "    the English text, the add-ons' text and the label check use it")
starts = {n: (RELEASE / "engine/release" / n).read_text(encoding="utf-8") for n in ("setup_launcher.c", "play_nova.c")}
check(all("-X utf8" in line for t in starts.values() for line in t.splitlines() if "-E -s -B" in line), "Setup itself is started with UTF-8")

# ---- every text the English has, printed by a step
say = work / "say.py"      # every label's line, as apply_spec's log has it, and every message
say.write_text(f"""import json, sys
from pathlib import Path
sys.path.insert(0, {str(PACK / 'text')!r})
if "old-setup" in sys.argv:
    import helpers
    helpers.utf8_output()
def texts(o):
    if isinstance(o, dict):
        for v in o.values(): yield from texts(v)
    elif isinstance(o, list):
        for v in o: yield from texts(v)
    elif isinstance(o, str): yield o
n = 0
for name in sorted(Path({str(PACK / 'text')!r}).glob("*.json")):
    for t in texts(json.loads(name.read_text(encoding="utf-8"))):
        print("  %-28s" % t.replace("\\n", " / "), flush=False); n += 1
print(n, "texts", flush=True)
""", encoding="utf-8", newline="\n")
one = 'print("Monster Flesh \\xd7 3")'
pythons = {}
for language, page in LANGUAGES.items():
    exe = python_for(language)
    got = subprocess.run([exe, "-I", "-c", "import ctypes, locale; print(ctypes.windll.kernel32.GetACP(), locale.getencoding())"], capture_output=True, text=True)
    if got.stdout.split() != [str(page), f"cp{page}"]:
        check(got.returncode == 0, f"{language}: not tried, this Windows gives a program no language of its own ({got.stdout.strip()}{got.stderr.strip()[-200:]})")
        continue
    pythons[language] = exe
    code, lines = run([exe, "-I", "-B", "-c", one], work / f"{language}-0.log")
    check(code == 1 and "UnicodeEncodeError" in lines[-1], f"{language} (cp{page}): the fault is there when a step starts with -I alone")
    code, lines = run([exe, *S.ISOLATED, "-B", "-u", say], work / f"{language}-1.log")
    check(code == 0 and any("\u00d7" in line for line in lines), f"    started as Setup does it now, it prints every text ({lines[-1]})")
    code, lines = run([exe, "-I", "-B", "-u", say, "old-setup"], work / f"{language}-2.log")
    check(code == 0 and any("\u00d7" in line for line in lines), "    and under an older Setup, with these text files")
for name in ("build_text.py", "text/build_dlc.py"):
    text = (PACK / name).read_text(encoding="utf-8")
    check("def main():\n    helpers.utf8_output()\n" in text, f"{name} does that before anything else")

# ---- the step itself, on the texture that stopped
if archives and pythons:
    draw = work / "draw.py"
    draw.write_text(f"""import sys
from pathlib import Path
sys.path.insert(0, {str(PACK)!r})
import build_text as T
recipe = T.recipe
T.recipe = lambda name: {{k: v for k, v in recipe(name).items() if name != "textures" or k == "ui_tut_7008_0001.aif"}}
if "main" in sys.argv:
    T.helpers.utf8_output()
archives = {{"base": T.Archive(T.Cpk(Path(sys.argv[1]))), "patch": T.Archive(T.Cpk(Path(sys.argv[2])))}}
print(len(T.build_textures(archives, Path({str(PACK / 'fonts/NotoSans-ExtraCondensedMedium.ttf')!r}))), "drawn")
""", encoding="utf-8", newline="\n")
    exe = next(iter(pythons.values()))
    # (this Python's own packages: -I leaves them out of a copy)
    paths = [p for p in sys.path if p.endswith("site-packages")]
    draw.write_text(f"import sys; sys.path += {paths!r}\n" + draw.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    code, lines = run([exe, "-I", "-B", "-u", draw, *archives], work / "draw-0.log")
    check(code == 1 and "\\xd7" in lines[-1], "the texture ui_tut_7008_0001.aif stops the step started the old way, as reported")
    code, lines = run([exe, *S.ISOLATED, "-B", "-u", draw, *archives], work / "draw-1.log")
    check(code == 0 and any("Monster Flesh \u00d7 3" in line for line in lines), "    and is drawn and logged by a step started as now")
    code, lines = run([exe, "-I", "-B", "-u", draw, *archives, "main"], work / "draw-2.log")
    check(code == 0 and any("Monster Flesh \u00d7 3" in line for line in lines), "    and under an older Setup with these text files")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(bool(fails))
