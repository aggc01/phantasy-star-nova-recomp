"""made_files_test.py <work folder> [<toolchain folder>]

Checks how a build keeps an earlier one's finished files (pipeline/made.py, `vitarecomp analyze`, `recompile`, `build` and `made`,
runtime/build.py): only a file that is the listed one byte for byte is kept, or a part a build noted as compiled from the
listed C; every other one is made, a part from the earlier build's C when that is the listed one; a list for another
translator, compiler or game is not used; nothing is kept but in a build of Setup's, which may be older than the list. With a release's toolchain folder: also that
packs/PCSG00351/made.json is the list for these sources.

No game data: the tools the pipeline runs are stand-ins that write small files. <work folder> is emptied first. Prints
PASS/FAIL per check; exit 1 on any failure."""
import json
import os
import shutil
import subprocess
import sys
import types
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve()
shutil.rmtree(work, ignore_errors=True)
library = work / "new library é"
os.environ["ATIV_DUMP"] = str(library)
for name in ("RECOMP_EARLIER_BUILDS", "RECOMP_MADE", "RECOMP_PY_FLAGS", "RECOMP_CFLAGS", "ATIV_WIN_TOOLCHAIN"):
    os.environ.pop(name, None)
os.environ["RECOMP_CPU"] = "generic"
sys.path.insert(0, str(REPO / "pipeline"))
sys.path.insert(0, str(REPO / "runtime"))
import build as B  # noqa: E402
import made  # noqa: E402
import vitarecomp as V  # noqa: E402

T = "PCSG00351"
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)


# ---- made.py
obj = lambda time, rest=b"code": b"\x64\x86\x09\x00" + time.to_bytes(4, "little") + rest  # noqa: E731
put(work / "a.o", obj(1))
put(work / "b.o", obj(2))
put(work / "c.o", obj(1, b"cod3"))
put(work / "a.img", obj(1))
put(work / "b.img", obj(2))
digest = lambda name: made.digest(str(work / name))  # noqa: E731
check(digest("a.o") == digest("b.o") != digest("c.o"), "two compiles of the same code are the same file; other code is not")
check(digest("a.img") != digest("b.img"), "    and only in object files")
put(work / "short.o", b"abc")
check(not made.same(str(work / "short.o"), digest("a.o")) and not made.same(str(work / "none.o"), digest("a.o")), "a torn or missing file is not the listed one")
pack = work / "pack"
good = {"schema": made.SCHEMA, "game": {"eboot": "x"}, "compile": "c", "files": {"analysis/a.json": "0"}, "code": {"recomp/a.c": "0"}}
put(pack / made.NAME, json.dumps(good).encode())
check(made.load(str(pack)) == good, "a list")
for broken in ({"schema": 2}, {"files": {}}, {"files": {"../x": "0"}}, {"files": {"recomp/../../x": "0"}}, {"files": {"recomp/C:/x": "0"}},
               {"files": {"other/x": "0"}}, {"files": {"recomp/a\\..\\x": "0"}}, {"files": {"recomp/x": 1}}, {"game": 1}, {"code": None}, {"code": {"recomp/../x": "0"}}, {"compile": None}):
    put(pack / made.NAME, json.dumps({**good, **broken}).encode())
    check(made.load(str(pack)) is None, f"not a list: {broken}")
put(pack / made.NAME, b"{torn")
check(made.load(str(pack)) is None and made.load(str(work / "nothing")) is None, "a torn or missing list: none")

# ---- the pipeline, with stand-ins for the tools
shutil.copytree(REPO / "packs" / T, work / "packs" / T, ignore=shutil.ignore_patterns("english", made.NAME))
V.PACKS = str(work / "packs")
real_run = subprocess.run
ran, compiler = [], ["clang one"]
MODS = ["libc", "libgxm_es4", "libgpu_es4", "libscemp4", "libsceavplayer"]


def tool(argv, *_, **__):
    """What the analysis, the translation and the image maker write: small files made of their own names and the hooks."""
    argv = [str(a) for a in argv]
    script, out = Path(argv[1]).name, Path(argv[3])
    ran.append((script, out.name))
    hooks = argv[argv.index("--hooks") + 1] if "--hooks" in argv else ""
    if script == "recomp.py":
        for part in ("", "_part0", "_part1"):
            put(out.with_name(out.stem + part + ".c"), f"{out.stem}{part} {'extra' if part == '_part1' and 'extra' in hooks else ''}".encode())
        put(out.with_suffix(".h"), b"h")
    else:
        put(out, script.encode() + out.name.encode())


def title(where):
    folder = where / "decrypted" / T
    put(folder / "version", b"1.05\n")
    put(folder / "elf/eboot.bin.elf", b"the game")
    for m in MODS:
        put(where / "firmware/3.74/os0/us" / f"{m}.suprx.elf", m.encode())
    return folder


V.run = V.run_filtered = tool
V.compile_inputs = lambda g: compiler[0]
said = []
V.say = lambda *a: said.append(" ".join(map(str, a)))


def go(where, *commands, earlier=None, hooks=None):
    """Run commands of vitarecomp on a library, as separate programs would (what one looked up is not known to the next)."""
    V.DUMP = str(where)
    os.environ.pop("RECOMP_EARLIER_BUILDS", None)
    if earlier is not None:
        os.environ["RECOMP_EARLIER_BUILDS"] = "|".join(str(p) for p in earlier)
    ran.clear()
    said.clear()
    result = None
    for command in commands:
        V._made_list = None
        g = V.Game(T, command)
        if hooks:
            g.c["HOOKS"] = hooks
        result = {"analyze": V.cmd_analyze, "recompile": V.cmd_recompile}[command](g) if command in ("analyze", "recompile") else V.cmd_made(g, command)
    return result


def compile_all(folder):
    """What the build leaves: an object for each C file."""
    for c in (folder / "recomp").glob("*.c"):
        put(folder / "recomp/obj_win" / f"{c.stem}.o", obj(len(ran) + 7, c.read_bytes()))


first = title(work / "first")
go(work / "first", "analyze", "recompile")
everything = list(ran)
compile_all(first)
check(len(ran) == 6 + 12, "without an earlier build: every module and the game analysed and translated")
check(go(work / "first", "write") is not None and (work / "packs" / T / made.NAME).is_file(), "the list is written from that build")
listed = json.loads((work / "packs" / T / made.NAME).read_text())
check(len(listed["files"]) == 6 + 6 + 18 and not [n for n in listed["files"] if str(work) in n], f"    {len(listed['files'])} files: the analysis, the images and the parts")
check(go(work / "first", "check") == 0 and go(work / "first", "current") == 0, "    and that build is what it says")
go(work / "first", "analyze", "recompile")
check(ran == everything, "developer builds never use it: everything is made")

second = title(library)
go(library, "look", earlier=[first])
answer = json.loads(said[-1])
check(answer == {"files": 30, "analyze": False, "translate": False, "compile": 0, "parts": 18}, f"a look before an update: {said[-1]}")
go(library, "analyze", "recompile", earlier=[first])
check(ran == [] and not list((second / "recomp").glob("*.c")) and (second / "recomp/.recompile_inputs").is_file(), "an update with the same code: nothing is analysed or translated")
check(go(library, "check") == 0, "    and it has every listed file")
check(all(os.stat(second / n).st_nlink == 1 for n in listed["files"]), "    copies of its own, not links")
check(not list(second.rglob("*.tmp")), "    and nothing half written")


def lose_code(donor):
    """As a build that kept its parts from an earlier one: no C."""
    for f in [*(donor / "recomp").glob("*.c"), *(donor / "recomp").glob("*.h")]:
        f.unlink()


def again(change, earlier=None):
    shutil.rmtree(library)
    folder = title(library)
    shutil.rmtree(work / "damaged", ignore_errors=True)
    shutil.copytree(work / "first", work / "damaged")
    donor = work / "damaged/decrypted" / T
    change(donor)
    go(library, "analyze", "recompile", earlier=[donor] + (earlier or []))
    return folder


def torn_part(donor):
    lose_code(donor)
    put(donor / "recomp/obj_win/game_part1.o", obj(1, b"torn"))


folder = again(lambda d: put(d / "recomp/obj_win/game_part1.o", obj(1, b"torn")))
check(ran == [] and sorted(p.name for p in (folder / "recomp").glob("*.[ch]")) == ["game.h", "game_part1.c"] and not (folder / "recomp/obj_win/game_part1.o").exists(),
      "one part that is not the listed file, in a build that has its C: only that C comes along, nothing is translated")
check("30" in said[0] and "29 of 30" in said[0] and "1 more only to be compiled" in said[0], f"    {said[0]}")
folder = again(lambda d: (put(d / "recomp/obj_win/game_part1.o", obj(1, b"torn")), put(d / "recomp/game_part1.c", b"changed")))
check(ran == [("recomp.py", "game.c"), ("mkimage.py", "game.img")], "    its C is not the listed one either: translated")
folder = again(lambda d: (put(d / "recomp/obj_win/game_part1.o", obj(1, b"torn")), (d / "recomp/game.h").unlink()))
check(ran == [("recomp.py", "game.c"), ("mkimage.py", "game.img")], "    the header it includes is gone: translated")
folder = again(torn_part)
check([r for r in ran] == [("recomp.py", "game.c"), ("mkimage.py", "game.img")], "    no C there: only the game's own code is translated again")
check((folder / "recomp/game_part1.c").is_file() and not (folder / "recomp/obj_win/game_part1.o").exists() and (folder / "recomp/obj_win/game_part0.o").is_file(),
      "    the damaged part is not taken, the others are")
again(torn_part, earlier=[first])
check(ran == [], "    with a second build that has it whole: taken from there")
again(lambda d: (lose_code(d), (d / "recomp/obj_win/mod_libc.o").unlink()))
check(ran == [("recomp.py", "mod_libc.c"), ("mkimage.py", "libc.img")], "a module's part missing: that module alone")
again(lambda d: put(d / "analysis/eboot.data.json", b"other"))
check(ran == [("analyze.py", "eboot.data.json")], "a damaged analysis: made again, the finished parts stay")
again(lambda d: put(d / "recomp/game.img", b"other"))
check(ran == [("recomp.py", "game.c"), ("mkimage.py", "game.img")], "a damaged image: translated again")
again(lambda d: (lose_code(d), shutil.rmtree(d / "recomp/obj_win")))
check(len(ran) == 12 and ran[0][0] == "recomp.py", "an earlier build without its parts and its C: all translated, nothing analysed")
again(lambda d: shutil.rmtree(d / "recomp/obj_win"))
check(ran == [], "    with its C: all to be compiled")
again(lambda d: shutil.rmtree(d))
check(ran == everything, "an earlier build with nothing: everything")


def everything_made(what):
    check(ran == everything, f"{what}: the list is not used, everything is made")


def fresh():
    shutil.rmtree(library, ignore_errors=True)
    return title(library)


# an older Setup, which does not say where the earlier builds are: they are found where Setup keeps them
installs = work / "NovaData/installs"
theirs_before, mine = installs / ("a" * 24) / "library", installs / ("b" * 24) / "library"
shutil.copytree(work / "first", theirs_before)
put(installs / "notes/library/x", b"not a build")
folder = title(mine)
go(mine, "analyze", "recompile")
check(ran == [] and go(mine, "check") == 0, "under a Setup from before the list: the build beside this one is found")
stub = folder / "recomp/game_part1.c"
check(sorted(p.name for p in (folder / "recomp").glob("*.c")) == [stub.name] and stub.read_text().startswith("#error"), "    and the last C file it looks for is there, one that never compiles")
V.DUMP, V._made_list = str(mine), None
V.build_command = lambda g, mode="", _real=V.build_command: (["the build"], {})
ran_build = []
real_tool, V.run = V.run, lambda argv, *_, **k: ran_build.append(k["env"].get("RECOMP_MADE")) if argv == ["the build"] else tool(argv)
V.tools_version = lambda: "1"
ran.clear()
V.cmd_build(V.Game(T, "build"), "")
check(ran == [] and ran_build == [str(work / "packs" / T / made.NAME)], "    the build gets the list and translates nothing")
put(folder / "recomp/obj_win/game_part0.o", obj(3, b"torn"))
V._made_list = None
V.cmd_build(V.Game(T, "build"), "")
check(ran == [("recomp.py", "game.c"), ("mkimage.py", "game.img")] and not stub.read_text().startswith("#error"), "    a part torn since: the game is translated before the build, and the stand-in file is replaced")
V.run = real_tool
shutil.rmtree(installs)
title(mine)
go(mine, "analyze", "recompile")
check(ran == everything, "    no other build there: everything")
shutil.copytree(work / "first", work / "NovaData/other" / ("a" * 24) / "library")
folder = title(work / "NovaData/other" / ("b" * 24) / "library")
go(work / "NovaData/other" / ("b" * 24) / "library", "analyze", "recompile")
check(ran == everything, "    another folder than Setup's: nothing is looked for")

fresh()
compiler[0] = "clang two"
go(library, "analyze", earlier=[first])
note = list(said)
go(library, "analyze", "recompile", earlier=[first])
everything_made("another compiler, or another rt.h")
check("The list of finished files is for another compiler: everything is made here" in note, "    and the log says so")
check(go(work / "first", "current") == 1, "    and `made current` fails")
compiler[0] = "clang one"
put(fresh() / "elf/eboot.bin.elf", b"another game")
go(library, "analyze", "recompile", earlier=[first])
everything_made("another game program")
put(fresh() / "analysis/seeds.txt", b"0x81000000 thumb\n")
go(library, "analyze", "recompile", earlier=[first])
everything_made("functions found on this PC to add")
fresh()
go(library, "analyze", "recompile", earlier=[first], hooks="0x81000000:extra")
everything_made("another hook")

# the list of the next version, which has one more hook: the game's second part differs, the rest is the earlier build's
newer = title(work / "newer")
hook = V.Game(T, "analyze").HOOKS + " 0x81000000:extra"
go(work / "newer", "analyze", "recompile", hooks=hook)
compile_all(newer)
go(work / "newer", "write", hooks=hook)
fresh()
go(library, "look", earlier=[first], hooks=hook)
check(json.loads(said[-1]) == {"files": 30, "analyze": False, "translate": True, "compile": 1, "parts": 18}, f"a new version with one more hook, a look: {said[-1]}")
go(library, "analyze", "recompile", earlier=[first], hooks=hook)
check(ran == [("recomp.py", "game.c"), ("mkimage.py", "game.img")] and not (library / "decrypted" / T / "recomp/obj_win/game_part1.o").exists()
      and (library / "decrypted" / T / "recomp/obj_win/game_part0.o").is_file(), "    the game is translated again, and only the part that differs is missing")

# ---- runtime/build.py, with a stand-in for the compiler
tools = work / "toolchain"
for f in ("llvm-mingw/bin/x86_64-w64-mingw32-clang.exe", "llvm-mingw/bin/x86_64-w64-mingw32-clang++.exe", "SDL3/x86_64-w64-mingw32/bin/SDL3.dll"):
    put(tools / f, b"x")
os.environ["ATIV_WIN_TOOLCHAIN"], os.environ["TARGET"] = str(tools), "windows"
compiled, another = [], b""      # (another: what the compiler adds to one part, as clang may write other code for the same C)


def fake_compiler(argv, **_):
    argv = [str(a) for a in argv]
    if "--version" in argv:
        return types.SimpleNamespace(returncode=0, stdout="clang version 1\nTarget: x\nInstalledDir: " + str(tools), stderr="")
    if "-c" in argv:
        source, target = Path(argv[argv.index("-o") - 1]), Path(argv[argv.index("-o") + 1])     # (several run at once)
        compiled.append(source.stem)
        put(target, obj(99, source.read_bytes() + (another if source.stem == "game_part1" else b"")))
    return types.SimpleNamespace(returncode=0, stdout="", stderr="")


B.say = lambda s: None
B.subprocess = types.SimpleNamespace(**{**vars(subprocess), "run": fake_compiler})
folder = library / "decrypted" / T / "recomp"
modules = [str(folder / f"mod_{m}") for m in MODS]


def build(use_list=True):
    compiled.clear()
    os.environ.pop("RECOMP_MADE", None)
    if use_list:
        os.environ["RECOMP_MADE"] = str(work / "packs" / T / made.NAME)
    try:
        B.main([str(folder / "game"), str(folder / "game_host")] + modules)
    except SystemExit as error:
        return error.code
    return 0


theirs = lambda: sorted(c for c in compiled if c.startswith(("game", "mod_")))  # noqa: E731
inputs = B.part_inputs(str(tools / "llvm-mingw/bin/x86_64-w64-mingw32-clang.exe"), ["-O2", "-I", str(REPO / "runtime")], ((str(tools), "<toolchain>"), (str(REPO), "<root>")))
moved = B.part_inputs("another/clang", ["-O2", "-I", "<root>" + os.sep + "runtime"], ())
check(inputs == moved and len(inputs) == 64, "the compiler's hash is the same wherever the folders are")
now = json.loads((work / "packs" / T / made.NAME).read_text())
printed = []
B.print = printed.append
B.main([str(folder / "game"), str(folder / "game_host"), "--part-inputs"] + modules)
del B.print
made.write(str(work / "packs" / T), {**now, "compile": printed[0]})
check(build() == 0 and theirs() == ["game_part1"], f"the build compiles the one part that differs ({theirs()})")
parts = {p.name: made.digest(str(p)) for p in (folder / "obj_win").glob("*.o")}
check(all(parts[n.split("/")[-1]] == h for n, h in now["files"].items() if n.endswith(".o")), "    and then has every listed part")
put(folder / "obj_win/mod_libc.o", obj(5, b"torn"))
check(build() == 1, "a finished part torn, and no translated code for it: the build stops instead of linking without it")
put(folder / "mod_libc.c", b"mod_libc ")
check(build() == 0 and theirs() == ["mod_libc"], "    with its code: compiled again")
made.write(str(work / "packs" / T), {**now, "compile": "another"})
put(folder / "game.c", b"game ")
for m in MODS:
    put(folder / f"mod_{m}.c", b"x")
(folder / "obj_win/.part_inputs").unlink()
build()
check(len(theirs()) == 8 and theirs() == sorted(p.stem for p in folder.glob("*.c")), "a list for another compiler: every part whose code is here is compiled")
build(use_list=False)
check(theirs() == [], "without the list: parts are reused by date, as before")

# a compiler that does not always write the same: game_part1 comes out as another file than the listed one
made.write(str(work / "packs" / T), {**now, "compile": printed[0]})
compiler[0], another = printed[0], b" in another order"
part = "recomp/obj_win/game_part1.o"
put(newer / part, obj(4, b"changed game_part1, as this PC's compiler wrote it"))


def update_from(donor):
    fresh()
    go(library, "analyze", "recompile", earlier=[donor], hooks=hook)
    steps = list(ran)
    return steps, build(), theirs()


check(update_from(newer) == ([], 0, ["game_part1"]), "a part this PC compiled to another file: only that part is compiled, from the earlier build's C")
noted = json.loads((folder / "obj_win/compiled.json").read_text())
check(list(noted["parts"]) == [part] and made.digest(str(library / "decrypted" / T / part)) != now["files"][part], "    it is another file than the listed one again, and the build notes it")
check(go(library, "check", hooks=hook) == 0 and any("another file of here: " + part in s for s in said), "    `made check` says so and accepts it")
check(build() == 0 and theirs() == [], "    built again: it stays")
shutil.rmtree(work / "second", ignore_errors=True)
shutil.copytree(library, work / "second")
second = work / "second/decrypted" / T
lose_code(second)
check(update_from(second) == ([], 0, []) and (folder / "obj_win/compiled.json").is_file() and go(library, "check", hooks=hook) == 0, "    the next update keeps it: nothing is translated or compiled")
put(second / part, obj(4, b"torn"))
steps, code, parts = update_from(second)
check(steps == [("recomp.py", "game.c"), ("mkimage.py", "game.img")] and code == 0 and parts == ["game_part1"], "    torn since: not taken")
put(second / "recomp/obj_win/compiled.json", b"{torn")
check(made.compiled(str(second), made.load(str(work / "packs" / T))) == {}, "    a torn note: none")
for wrong in ({"compile": "another"}, {"parts": {part: {"code": "0", "object": "1"}}}, {"parts": {part: 1}}, {"parts": {"recomp/obj_win/none.o": {"code": "none", "object": "1"}}}):
    put(second / "recomp/obj_win/compiled.json", json.dumps({**noted, **wrong}).encode())
    check(made.compiled(str(second), made.load(str(work / "packs" / T))) == {}, f"    a note for other code or another compiler does not count: {wrong}")

# ---- the list this repository ships
if len(sys.argv) > 2:
    env = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_")}
    shutil.rmtree(library)
    put(library / "decrypted" / T / "version", b"1.05\n")
    r = real_run([sys.executable, str(REPO / "pipeline/vitarecomp.py"), "made", T, "current"], capture_output=True, text=True, encoding="utf-8",
                 env={**env, "ATIV_WIN_TOOLCHAIN": str(Path(sys.argv[2]).resolve()), "RECOMP_CPU": "generic", "ATIV_DUMP": str(library)})
    check(r.returncode == 0, f"packs/{T}/made.json: {(r.stdout + r.stderr).strip()}")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
