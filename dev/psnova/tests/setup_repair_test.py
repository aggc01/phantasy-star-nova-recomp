"""setup_repair_test.py <work folder>

Checks what Setup does when it is run again over a finished build: a file that is damaged or gone is found (by the hash taken
when it was built) and only the stages that made it, and what came from it, are done again; an undamaged build does nothing
again. Also a build copied from an earlier one, which has no generated code, whose program must be built again; add-ons copied
by hand into the build before; and the support report's redaction for an account called "User".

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
S.R.release_info = lambda root: {"version": "test"}
ran = []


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
    elif step == "firmware":
        for n in S.FIRMWARE_MODULES:
            put(library / "firmware/3.74" / n, n.encode())
    elif step == "import":
        put(title / "version", b"1.05")
        put(recomp / "fs/app0/disc1/f00000.bin", b"disc")
        for folder, n in ((title / "app0", S.BASE), (title / "app0", S.MOVIE), (title / "patch0", S.PATCH)):
            (recomp / "fs/app0" / n).unlink(missing_ok=True)
            os.link(folder / n, recomp / "fs/app0" / n)
    elif step == "analyze":
        put(title / "analysis/eboot.data.json", b'{"functions": {"module_start": 4097}}')
    elif step == "recompile":
        for n in ["game"] + [Path(n).name.split(".")[0] for n in S.FIRMWARE_MODULES]:
            put(recomp / f"{n}.img", n.encode())
        put(recomp / ".recompile_inputs", b"inputs")
        put(recomp / "game_part99.c", b"code")
    elif step == "build":
        if not (recomp / "game_part99.c").is_file():
            stdout.write("no code to build\n")
            return types.SimpleNamespace(returncode=1)
        for n in ("game_host.exe", "SDL3.dll", ".built_version"):
            put(recomp / n, n.encode())
    elif step == "english-text":
        put(recomp / "fs/lang/en" / S.PATCH, b"english text")
    elif step == "english-movies":
        put(recomp / "fs/lang/en" / S.MOVIE, b"english movies")
    if step != "labels":
        ran.append(step)
    return types.SimpleNamespace(returncode=0)


S.subprocess = types.SimpleNamespace(run=fake_run, STDOUT=subprocess.STDOUT, CREATE_NO_WINDOW=0)
source = types.SimpleNamespace
sources = source(base=source(path="base.pkg", form="pkg", label="base", role="base"),
                 update=source(path="update.pkg", form="pkg", label="update", role="update"), license=None)
sourceset = source(roots={k: REPO for k in ("engine", "text", "movies")}, release=1, hashes={k: "0" for k in S.U.KINDS},
                   origins={k: "release" for k in S.U.KINDS}, releases={k: 1 for k in S.U.KINDS})
steps = []       # what the window's progress bar is told: (step, the steps still to come)
attempt = source(set=lambda **k: None, stage=lambda n: None, progress=lambda step, later: steps.append((step, later)))
said = []


def build(tag="a", **changes):
    ran.clear()
    said.clear()
    steps.clear()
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
check(steps == [(s, whole[i + 1:]) for i, s in enumerate(whole)], "    and tells the progress bar each one and what is left")
build()
check(ran == [], "run again over an undamaged build: nothing is done again")
check(steps == [("finishing", [])], "    and the progress bar has only the finishing step")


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
check(steps == [("copy", ["english-text", "finishing"]), ("english-text", ["finishing"]), ("finishing", [])], "    and the progress bar counts only that")
other = S.DATA / "installs" / second / "library/decrypted" / S.TITLE / "recomp"
check(not (other / "game_part99.c").exists() and (other / "fs/addcont0/HANDPLACED000000/data.cpk").is_file(), "    without the code, with the add-on placed by hand")
(other / "game_host.exe").write_bytes(b"damaged")
build("b")
check(ran == ["recompile", "build"], "    its damaged program: the code first, then the program")
third = build("c", donor=second, seeded={"reuse": {"native": False, "text": False, "movies": False}})
other = S.DATA / "installs" / third / "library/decrypted" / S.TITLE / "recomp"
check(ran == list(S.STAGES[3:]) and (other / "fs/addcont0/HANDPLACED000000/data.cpk").read_bytes() == b"dlc",
      "an update that remakes the program keeps the add-on placed by hand")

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
