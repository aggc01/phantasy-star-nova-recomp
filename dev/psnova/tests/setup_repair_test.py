"""setup_repair_test.py <work folder>

Checks what Setup does when it is run again over a finished build: a file that is damaged or gone is found (by the hash taken
when it was built) and only the stages that made it, and what came from it, are done again; an undamaged build does nothing
again. Also a build copied from an earlier one, which has no generated code, whose program must be built again; an update whose
code an earlier build already has compiled (what the progress bar is told then, and that each step still comes); add-ons copied
by hand into the build before; Build and install without the game files and the firmware, which takes the game from the
installed build (issue 28); Stop, and going on from there; and the support report's redaction for an account called "User".

No game data: the stages are stand-ins that write small files. <work folder> is emptied first. Prints PASS/FAIL per check;
exit 1 on any failure."""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import types
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_generations as G  # noqa: E402
import setup_reports as R  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


sha = lambda data: hashlib.sha256(data).hexdigest()  # noqa: E731
for name in ("DATA", "PLAYER", "ADDONS"):
    setattr(S, name, work / "NovaData" / {"DATA": "", "PLAYER": "Player", "ADDONS": "Addons"}[name])
S.ROOT = work
S.GAME_EXE, S.BRIDGE = work / "game.exe", work / "bridge.exe"
S.PLAYER.mkdir(parents=True)
S.BRIDGE.write_bytes(b"bridge")
BASE_DATA = {"eboot.bin.elf": b"base elf", S.BASE: b"base cpk", S.MOVIE: b"movie cpk"}
PATCH_DATA = {"eboot.bin.elf": b"patch elf", S.PATCH: b"patch cpk"}
S.BASE_FILES = {n: sha(d) for n, d in BASE_DATA.items()}
S.PATCH_FILES = {n: sha(d) for n, d in PATCH_DATA.items()}
S.LAYERED_FILES = {"disc1/f00000.bin": sha(b"disc")}
S.free_bytes = lambda path: 10**12
S.R.release_info = lambda root: {"version": "test", "release": 1}
ran = []
keeps = {}       # what the stand-in for `vitarecomp made look` answers; empty: an engine without that command. With "translate" false, recompile keeps the parts
given = []       # RECOMP_EARLIER_BUILDS of every analyze


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.unlink(missing_ok=True)
    path.write_bytes(data)


def fake_run(argv, cwd=None, env=None, stdout=None, stderr=None, creationflags=0):
    library = Path(env["ATIV_DUMP"])
    title = library / "decrypted" / S.TITLE
    recomp = title / "recomp"
    script, rest = next((Path(a).name, argv[i + 1:]) for i, a in enumerate(argv) if str(a).endswith(".py"))
    step = {"build_text.py": "english-text", "build_movies.py": "english-movies", "check_labels.py": "labels"}.get(script, rest[0])
    if step == "add":
        step = "base" if "base" in str(rest[1]) else "update"
        folder, files = (title / "app0", BASE_DATA) if step == "base" else (title / "patch0", PATCH_DATA)
        for n, d in files.items():
            put(folder / n, d)
        if step == "base":
            put(folder / "disc1/f00000.bin", b"disc")
    elif step == "firmware":
        for n in S.FIRMWARE_MODULES:
            put(library / "firmware/3.74" / n, n.encode())
    elif step == "import":
        put(title / "version", b"1.05")
        put(recomp / "fs/app0/disc1/f00000.bin", b"disc")
        for folder, n in ((title / "app0", S.BASE), (title / "app0", S.MOVIE), (title / "patch0", S.PATCH)):
            (recomp / "fs/app0" / n).unlink(missing_ok=True)
            os.link(folder / n, recomp / "fs/app0" / n)
    elif step == "made":
        if not keeps:
            return types.SimpleNamespace(returncode=1)
        stdout.write("a line before\n" + json.dumps(keeps) + "\n")
    elif step == "analyze":
        given.append([Path(p) for p in env["RECOMP_EARLIER_BUILDS"].split("|") if p])
        stdout.write("Finished files of the game's code: 3 of 4 are here, 3 of them from an earlier build\nmore\n")
        put(title / "analysis/eboot.data.json", b'{"functions": {"module_start": 4097}}')
    elif step == "recompile":
        for n in ["game"] + [Path(n).name.split(".")[0] for n in S.FIRMWARE_MODULES]:
            put(recomp / f"{n}.img", n.encode())
        put(recomp / ".recompile_inputs", b"inputs")
        parts = [recomp / "obj_win" / f"{n}.o" for n in ("game", "game_part99")]
        if keeps and not keeps["translate"]:
            for path in parts:
                put(path, b"part")
        elif not all(path.is_file() for path in parts):
            for n in ("game", "game_part99"):
                put(recomp / f"{n}.c", b"code")
    elif step == "build":
        if not (recomp / "game_part99.c").is_file() and not (recomp / "obj_win/game_part99.o").is_file():
            stdout.write("no code to build\n")
            return types.SimpleNamespace(returncode=1)
        for n in ("game_host.exe", "SDL3.dll", ".built_version", "obj_win/game.o", "obj_win/game_part99.o", "obj_win/compiled.json", "obj_win/imgui/imgui.o", "obj_win/.part_inputs"):
            put(recomp / n, n.encode())
    elif step == "english-text":
        put(recomp / "fs/lang/en" / S.PATCH, b"english text")
    elif step == "english-movies":
        put(recomp / "fs/lang/en" / S.MOVIE, b"english movies")
    if step not in ("labels", "made"):
        ran.append(step)
    return types.SimpleNamespace(returncode=0)


class FakeTool:
    """subprocess.Popen as setup uses it. `stuck` names a step that never ends by itself."""
    stuck, ended = None, []

    def __init__(self, argv, **how):
        self.pid, self.argv = 0, [str(a) for a in argv]
        self.returncode = None if FakeTool.stuck in self.argv else fake_run(argv, **how).returncode

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return None

    def wait(self, timeout=None):
        if self.returncode is None:
            raise subprocess.TimeoutExpired(self.argv, timeout)
        return self.returncode

    def kill(self):
        FakeTool.ended.append(FakeTool.stuck)
        self.returncode = 1


S.subprocess = types.SimpleNamespace(run=lambda *_a, **_k: None, Popen=FakeTool, TimeoutExpired=subprocess.TimeoutExpired, STDOUT=subprocess.STDOUT,
                                     DEVNULL=subprocess.DEVNULL, CREATE_NO_WINDOW=0, BELOW_NORMAL_PRIORITY_CLASS=subprocess.BELOW_NORMAL_PRIORITY_CLASS)
S.free_memory = lambda: 0        # one step after another (side by side: setup_lanes_test.py)
source = types.SimpleNamespace
sources = source(base=source(path="base.pkg", form="pkg", label="base", role="base"),
                 update=source(path="update.pkg", form="pkg", label="update", role="update"), license=None)
sourceset = source(roots={k: REPO for k in ("engine", "text", "movies")}, release=1, hashes={k: "0" for k in S.U.KINDS},
                   origins={k: "release" for k in S.U.KINDS}, releases={k: 1 for k in S.U.KINDS})
steps, usual = [], []       # what the window's progress bar is told: (the steps being done, the ones still to come), and the seconds of the quicker steps
attempt = source(set=lambda **k: None, stage=lambda *_a: None, ended=lambda n: None,
                 progress=lambda now, later, seconds, together: (steps.append((now, later)), usual.append(seconds)))
said = []


def build(tag="a", **changes):
    ran.clear()
    said.clear()
    steps.clear()
    usual.clear()
    options = dict(mode="setup", sourceset=sourceset, ids={"full": sha(tag.encode()), "native": "n", "text": tag, "movies": "m", "inputs": "i"},
                   font=Path("font"), font_sha="f", fallback_sha="g", ffmpeg_sha="h", report=said.append, attempt=attempt,
                   sources=sources, firmware=Path("PSVUPDAT.PUP"))
    options.update(changes)
    return S.run_build(S.Build(**options))


first = build()
library = S.DATA / "installs" / first / "library"
title = library / "decrypted" / S.TITLE
recomp = title / "recomp"
check(ran == list(S.STAGES), "a new build does every stage")
whole = [*S.STAGES, "finishing"]
check(steps == [([s], whole[i + 1:]) for i, s in enumerate(whole)], "    and tells the progress bar each one and what is left")
build()
check(ran == [], "run again over an undamaged build: nothing is done again")
check(steps == [(["finishing"], [])], "    and the progress bar has only the finishing step")


def damage(path, expected, what, gone=False):
    good = path.read_bytes()
    os.chmod(path, 0o644)
    path.unlink() if gone else path.write_bytes(good[:-1] + b"X")
    build()
    check(ran == expected and path.read_bytes() == good and not S.damaged_files(library, G.read_provenance(S.DATA, first)["outputs"]), f"{what}: {', '.join(expected)}")
    build()
    check(ran == [], "    and nothing the next time")


damage(recomp / "game_host.exe", ["build"], "damaged program")
damage(recomp / "SDL3.dll", ["build"], "missing SDL3.dll", gone=True)
damage(recomp / "fs/lang/en" / S.PATCH, ["english-text"], "damaged English text")
damage(recomp / "fs/lang/en" / S.MOVIE, ["english-movies"], "damaged English movies")
damage(recomp / "game.img", ["recompile", "build"], "damaged image")
damage(recomp / "fs/app0/disc1/f00000.bin", ["import", "analyze", "recompile", "build"], "damaged game file")
damage(title / "app0" / S.BASE, ["base", "import", "analyze", "recompile", "build"], "damaged base archive")
damage(library / "firmware/3.74" / S.FIRMWARE_MODULES[0], ["firmware", "analyze", "recompile", "build"], "damaged firmware module")

journal = json.loads((library.parent / "progress.json").read_text())
check(journal["stages"] == list(S.STAGES), "the record keeps the stages in order")

(title / "patch0" / S.PATCH).write_bytes(b"torn")
try:
    build(sources=None, firmware=None)
    check(False, "damaged game archive without the player's files: an error")
except S.SetupError as error:
    check("needed again" in str(error) and (title / "patch0" / S.PATCH).exists(), "damaged game archive without the player's files: says so, removes nothing")
build()
check(ran[:1] == ["update"], "    and with them it is repaired")

# a build copied from this one: no code in it
put(recomp / "fs/addcont0/HANDPLACED000000/data.cpk", b"dlc")
second = build("b", donor=first, seeded={"reuse": {"native": True, "text": False, "movies": True}})
check(ran == ["english-text"], "a build copied from an earlier one does only its own part")
check(steps == [(["copy"], ["english-text", "finishing"]), (["english-text"], ["finishing"]), (["finishing"], [])], "    and the progress bar counts only that")
other = S.DATA / "installs" / second / "library/decrypted" / S.TITLE / "recomp"
check(not (other / "game_part99.c").exists() and (other / "fs/addcont0/HANDPLACED000000/data.cpk").is_file(), "    without the code, with the add-on placed by hand")
check(sorted(p.name for p in (other / "obj_win").rglob("*")) == ["compiled.json", "game.o", "game_part99.o"], "    with the code's finished parts, the note on them, and nothing else from their folder")
(other / "game_host.exe").write_bytes(b"damaged")
build("b")
check(ran == ["recompile", "build"], "    its damaged program: the code first, then the program")
third = build("c", donor=second, seeded={"reuse": {"native": False, "text": False, "movies": False}})
other = S.DATA / "installs" / third / "library/decrypted" / S.TITLE / "recomp"
check(ran == list(S.STAGES[3:]) and (other / "fs/addcont0/HANDPLACED000000/data.cpk").read_bytes() == b"dlc",
      "an update that remakes the program keeps the add-on placed by hand")
check(given[-1][0] == S.DATA / "installs" / second / "library/decrypted" / S.TITLE and len(given[-1]) == 2 and third not in map(str, given[-1]),
      "    and is told where the other builds are, the one it is copied from first")
check(usual[0] == {}, "    an engine without the list: the usual times")
check(any(line.startswith("Finished files of the game's code: 3 of 4") for line in said) and "more" not in said, "    what the engine kept is in the log")

# an update whose code is in an earlier build
keeps.update(analyze=False, translate=False, compile=0, parts=100)
put(other / "fs/lang/en/addcont0/HANDPLACED000000/HANDPLACED000000.cpk", b"its english")
fourth = build("d", donor=third, seeded={"reuse": {"native": False, "text": True, "movies": True}})
other = S.DATA / "installs" / fourth / "library/decrypted" / S.TITLE / "recomp"
check(ran == list(S.STAGES[3:7]) and not (other / "game_part99.c").exists() and (other / "game_host.exe").is_file(), "an update with the code in an earlier build: the same steps, no code translated")
check((other / "fs/lang/en/addcont0/HANDPLACED000000/HANDPLACED000000.cpk").read_bytes() == b"its english", "    the add-ons' English comes along with the English text")
check(S.skip_for_seed("data", {"native": False, "text": False, "movies": True})(f"decrypted/{S.TITLE}/recomp/fs/lang/en/addcont0/A/A.cpk"), "    but not when the text is another one")
check(all(u == S.KEPT_SECONDS for u in usual) and steps[0][0] == ["copy"], "    and the progress bar knows they are short")
build("d")
check(ran == [], "    run again: nothing is done again")
put(other / "game.img", b"torn")
build("d")
check(ran == ["recompile", "build"], "    a damaged image: made again")
keeps.update(translate=True, compile=10)
build("e", donor=fourth, seeded={"reuse": {"native": False, "text": True, "movies": True}})
check(usual[0] == {"analyze": S.KEPT_SECONDS["analyze"], "build": S.KEPT_SECONDS["build"] + S.ONE_PART_SECONDS}, "    a tenth of the parts to compile: the translation takes its whole time, the build a part of it")
for answer in ({"analyze": False}, {"analyze": False, "translate": False, "compile": 0, "parts": 0}, []):
    found = S.shorter_steps(S.Build("setup", sourceset, {"full": "f" * 64}, None, "", "", "", None, None, donor=third),
                            lambda *_a, **_k: (S.DATA / "made.log").write_text(json.dumps(answer)), S.DATA)
    check(found == {}, f"    an answer it does not understand: the usual times ({answer})")
keeps.clear()

# the room an update asks for
plan, record = {"download_bytes": 10}, {"library_bytes": 1000}
check(S.update_space(plan, record, "none") == 1010 + S.UPDATE_HEADROOM, "an update asks for room for its download and a whole build")
half = S.DATA / "installs/half"
put(half / "library/file", b"x" * 400)
check(S.update_space(plan, record, "half") == 1010 + S.UPDATE_HEADROOM, "    also when only a copy was begun, which starts again")
put(half / "progress.json", b"{}")
check(S.update_space(plan, record, "half") == 610 + S.UPDATE_HEADROOM, "    stopped in the middle: only for what is still missing")

# Build and install when the game files and the firmware are not there any more: the whole of setup.install, with stand-ins
# for the packages and the tools
shutil.rmtree(S.DATA)
S.PLAYER.mkdir(parents=True)
S.ENGINE, S.LOCALIZATION = work / "engine", work / "localization"
S.PYTHON, S.FFMPEG, S.FALLBACK_FONT = S.ENGINE / "python.exe", S.ENGINE / "ffmpeg.exe", work / "segoeuib.ttf"
S.DEFAULT_FONT = work / "noto.ttf"
for path in (S.PYTHON, S.FFMPEG, S.FALLBACK_FONT, S.DEFAULT_FONT, S.ENGINE / "pipeline/vitarecomp.py", S.ENGINE / "version.txt",
             S.LOCALIZATION / "build_text.py", S.LOCALIZATION / "build_movies.py"):
    put(path, path.name.encode())
S.check_font = lambda font: ("Test", "Regular")
mine = {"game": work / "mine/base.pkg", "update": work / "mine/update.pkg", "license": work / "mine/work.bin",
        "firmware": work / "mine/PSVUPDAT.PUP"}
S.PUP_SHA256 = sha(b"firmware")


def put_files():
    for key, path in mine.items():
        put(path, key.encode())


def resolve(game, update, license_path):
    for path in (game, update):
        if not path or not path.is_file():
            raise S.SetupError(f"{path} was not found.")
    packages = [source(path=path, form="pkg", label=path.name, role=role, member="", version="1") for role, path in (("base", game), ("update", update))]
    return source(base=packages[0], update=packages[1], license=license_path, license_sha256=sha(license_path.read_bytes()), notes=[])


S.setup_sources = source(resolve=resolve, classify=lambda path, field: "pkg", find_addons=lambda *chosen: ({}, []),
                         fingerprint=lambda package, report: sha(package.path.read_bytes()), GAME_FIELD="")


def release(engine):
    """The release folder's sources, as after a new ZIP was extracted over the old one."""
    now = source(**{**vars(sourceset), "hashes": {k: engine if k == "engine" else "0" for k in S.U.KINDS}})
    S.U.sources_from_provenance = lambda root, data, record: now


def setup(cli=True, **given):
    """Build and install: the command line (remembered paths that are gone are left out) or the window (they are passed on)."""
    ran.clear()
    said.clear()
    options = {**dict.fromkeys(S.INPUT_KEYS), **({} if cli else {k: Path(v) for k, v in S.remembered_inputs().items()}), **given}
    args = S.argparse.Namespace(**options)
    S.install(S.fill_remembered(args, said.append) if cli else args, said.append)
    return G.read_generation(S.DATA / "current.txt")


def refused(words, what, **given):
    active = G.read_generation(S.DATA / "current.txt")
    try:
        setup(**given)
        check(False, what)
    except S.SetupError as error:
        check(all(w in str(error) for w in words) and G.read_generation(S.DATA / "current.txt") == active and ran == [], f"{what}: {str(error).splitlines()[0]}")


refused(["Choose the Japanese"], "no game installed and no files: setup asks for them")
put_files()
release("e1")
one = setup(**mine)
check(ran == list(S.STAGES), "installed from the game files")
for engine, cli in (("e2", True), ("e3", False)):
    shutil.rmtree(work / "mine")
    release(engine)
    new = setup(cli=cli)
    check(new != one and ran == list(S.STAGES[3:7]) and any("does not need them" in line for line in said),
          f"new release, no game files or firmware ({'command line' if cli else 'window'}): the program is made again from the installed game")
    check(S.remembered_inputs() == {k: str(p) for k, p in mine.items()}, "    and the paths stay remembered")
    put_files()
    check(setup() == new and ran == [], "    the same build as with the files")
    one = new
release("e3 with files")
new = setup(**mine)
check(new != one and ran == list(S.STAGES[3:7]) and any(line.startswith("Copying the prepared game") for line in said),
      "new release, the game files are there: the prepared game is copied from the installed build, not read again")
disc = S.DATA / "installs" / new / "library/decrypted" / S.TITLE / "app0/disc1/f00000.bin"
for name in G.generations(S.DATA):
    (S.DATA / "installs" / name / disc.relative_to(S.DATA / "installs" / new)).write_bytes(b"torn")
release("e3 torn")
one = setup(**mine)
check(ran == list(S.STAGES), "    unless one of its files is damaged: then it is read again")
for key in mine:
    mine[key].unlink()
    release("only " + key)
    setup(cli=False)
    check(ran == list(S.STAGES[3:7]) and any(line.startswith("Not there: the " + key + ".") for line in said), f"only the {key} gone (window): the same")
    release("only " + key + " cli")
    setup()
    check(ran == list(S.STAGES[3:7]), "    and from the command line")
    put_files()

shutil.rmtree(work / "mine")
put(work / "other.ttf", b"other font")
setup(font=work / "other.ttf")
check(ran == ["english-text", "english-movies"], "another font without the files: only the English is made again")
current = setup()
check(ran == [], "run again without the files: nothing is done again")
here = S.DATA / "installs" / current / "library/decrypted" / S.TITLE
(here / "recomp/game_host.exe").write_bytes(b"damaged")
setup()
check(ran == ["recompile", "build"], "    a damaged program is made again without them")

refused(["was not found"], "another game that is not there: setup names it, it does not use the installed one", game=work / "typo.pkg", firmware=S.PYTHON)

release("e4")
wanted = S.make_ids(S.active_context()[2], sha(b"other font"), sha(b"segoeuib.ttf"), G.read_provenance(S.DATA, current)["ids"]["inputs"])[0]["full"]
half = S.DATA / "installs" / wanted[:24]
put(half / "progress.json", json.dumps({"inputs": wanted, "stages": ["firmware"]}).encode())
check(setup() == wanted[:24] and ran == list(S.STAGES[3:7]), "a setup that stopped before it had read the files: begun again from the installed build")

release("e5")
now, before = (G.read_generation(S.DATA / f"{name}.txt") for name in ("current", "previous"))
archive = {g: S.DATA / "installs" / g / "library/decrypted" / S.TITLE / "app0" / S.BASE for g in (now, before)}
archive[now].write_bytes(b"torn")
setup()
check(ran == list(S.STAGES[3:7]) and any(f"from build {before[:8]}" in line for line in said), "the installed build's archive is damaged: the build before it is used")
for name in ("current", "previous"):
    path = S.DATA / "installs" / G.read_generation(S.DATA / f"{name}.txt") / "library/decrypted" / S.TITLE / "app0" / S.BASE
    path.write_bytes(b"torn")
release("e6")
refused(["not there: the game", "have changed"], "both damaged: setup asks for the files")
record = S.DATA / "installs" / G.read_generation(S.DATA / "current.txt") / G.PROVENANCE
record.unlink()
refused(["build records"], "an installed build without a record: setup asks for the files")
check(S.update_status()["needs_files"], "    and the window says they are needed")

# Stop: the running tool is ended, what is finished stays, and the next setup goes on from there
put_files()
release("e7")
FakeTool.stuck = "recompile"
waited = FakeTool.wait


def stop_while_it_runs(self, timeout=None):
    """Stop is pressed once the tool that never ends is running (not after a fixed time: a busy PC is slower to get there)."""
    if self.returncode is None:
        S.stop()
    return waited(self, timeout)


FakeTool.wait = stop_while_it_runs
was = G.read_generation(S.DATA / "current.txt")
try:
    setup(**mine)
    check(False, "Stop while the code is recompiled")
except S.Stopped as error:
    check(ran[-1] == "analyze" and "kept" in str(error), f"Stop while the code is recompiled: {error}")
check(FakeTool.ended == ["recompile"], "    the tool was ended")
check(G.read_generation(S.DATA / "current.txt") == was, "    the installed game is still the one before")
FakeTool.stuck, FakeTool.wait = None, waited
setup(**mine)
check(ran[0] == "recompile" and "analyze" not in ran and G.read_generation(S.DATA / "current.txt") != was, f"    the next setup goes on from there ({ran})")

# the report's redaction
os.environ["USERNAME"] = "User"
os.environ["COMPUTERNAME"] = "PATH"
redact = R.Redactor(work, private_names=["home"])
text = "C:\\Users\\User\\Desktop\\x.log\nby User on PATH, file Home; user=User; password: hunter2\n\\\\PATH\\share\\a"
clean = redact(text)
check(redact.leaks(clean) == [], f"account 'User', computer 'PATH': the report passes its check ({clean!r})")
check("hunter2" not in clean and "User" not in clean.replace("<user>", ""), "    and holds neither")
check(redact.leaks("signed in as User") == ["the user or computer name"], "    and a name left in is still found")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
