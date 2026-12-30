"""setup_addon_text_test.py <work folder> [<a build's fs folder> <font>]

Checks that Setup gives the add-ons (DLC) their English text: setup.english_addons runs the text component's
text/build_dlc.py on the add-ons in a build's fs/addcont0 and puts the result in fs/lang/en/addcont0, where the runtime
reads it in place of each add-on's own archive. It builds again only when the add-ons or what the English is made from
change, leaves no English copy of an add-on that is gone, keeps the English built before when a build fails, and never
stops setup. The rollback runs it too, for the build it makes active.

No game data: a stand-in build_dlc.py and stand-in add-ons are made here, and the real build_dlc.py is only started in
Python's isolated mode (as Setup runs it) to check that it finds its modules. The optional arguments are a real build's
fs folder (app0 with the game's archives, addcont0 with the add-ons; only read: they are linked into the work folder) and
the English font: then the real build_dlc.py makes the English add-ons, and every message in them is English.
<work folder> is emptied first. Run it with the release's Python (Pillow and numpy). Prints PASS/FAIL per check; exit 1 on
any failure."""
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
PACK = REPO / "packs" / "PCSG00351" / "english"
work = Path(sys.argv[1]).resolve()
real_fs = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
real_font = Path(sys.argv[3]).resolve() if len(sys.argv) > 3 else PACK / "fonts" / "NotoSans-ExtraCondensedMedium.ttf"
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as SU  # noqa: E402
import setup_generations as G  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
SU.PYTHON = Path(sys.executable)
SU.DATA = work / "NovaData"
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


# A stand-in for text/build_dlc.py: the same arguments; each add-on's English archive is "EN " + its bytes. It counts its
# runs in <work>/stand-in/runs.txt (not beside it: that would change the text component's hash), and fails after writing
# one archive when fail.txt is there.
STAND_IN = r'''
import sys
from pathlib import Path
here = Path(HERE)
here.mkdir(exist_ok=True)
runs = here / "runs.txt"
runs.write_text(str(int(runs.read_text()) + 1 if runs.is_file() else 1))
(here / "args.txt").write_text("\n".join(sys.argv[1:]) + "\nisolated %d\n" % sys.flags.isolated)
base, update, addons, output = map(Path, sys.argv[1:5])
assert sys.argv[5] == "--font" and Path(sys.argv[6]).is_file() and base.is_file() and update.is_file()
for folder in sorted(p for p in addons.iterdir() if p.is_dir()):
    source = folder / (folder.name + ".cpk")
    if not source.is_file():
        continue
    target = output / folder.name / source.name
    if source.read_bytes().startswith(b"BAD"):
        with open(output / "skipped.txt", "a") as f:
            f.write(folder.name + "\\n")
        continue
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(b"EN " + source.read_bytes())
    if (here / "fail.txt").is_file():
        sys.exit("English add-on setup failed: stand-in failure")
'''

text_root = work / "localization"
STATE = work / "stand-in"
STAND_IN = STAND_IN.replace("HERE", repr(str(STATE)))
write(text_root / "text" / "build_dlc.py", STAND_IN.encode())
font = write(work / "font.ttf", b"a font")
fs = work / "build" / "fs"
write(fs / "app0" / SU.BASE, b"base")
write(fs / "app0" / SU.PATCH, b"patch")
english = fs / "lang" / "en"
english.mkdir(parents=True)
BASIS = ("inputs", "text", "font", "fallback")


def runs():
    path = STATE / "runs.txt"
    return int(path.read_text()) if path.is_file() else 0


def addon(label, data=None):
    write(fs / "addcont0" / label / f"{label}.cpk", data or b"CPK " + label.encode())
    write(fs / "addcont0" / label / "sce_sys" / "param.sfo", b"sfo")


def command(name, argv):
    SU.run_logged(work / f"{name}.log", argv, dict(os.environ), work)


def text_of(label):
    path = english / "addcont0" / label / f"{label}.cpk"
    return path.read_bytes() if path.is_file() else None


def build(basis=BASIS):
    said = []
    count = SU.english_addons(fs, text_root, basis, font, command, said.append)
    return count, said


# 1. no add-ons: nothing is made
count, said = build()
check(count == 0 and not said and runs() == 0 and not (english / "addcont0").exists(), "no add-ons: nothing is built")

# 2. the first build
labels = ["DITM000000000027", "DQST000000000001", "DQST000000000005"]
for label in labels:
    addon(label)
write(fs / "addcont0" / ".DQST000000000006.new" / "DQST000000000006.cpk", b"half copied")   # (sync_addons mid-copy)
count, said = build()
args = (STATE / "args.txt").read_text().splitlines()
check(count == 3 and runs() == 1 and all(text_of(n) == b"EN CPK " + n.encode() for n in labels),
      f"every add-on gets its English archive in lang/en/addcont0 ({count})")
check(any("Building English text for the add-ons (3)" in s for s in said) and any("Add-ons with English text: 3 of 3" in s for s in said),
      "the log says what it builds and how many add-ons have English")
check(args[:4] == [str(fs / "app0" / SU.BASE), str(fs / "app0" / SU.PATCH), str(fs / "addcont0"), str(SU.DATA / "scratch-addon-text")]
      and args[4:6] == ["--font", str(font)] and args[-1] == "isolated 1",
      "it runs text/build_dlc.py in isolated mode with the game's archives, the add-ons and the font")
check(sorted(p.name for p in english.iterdir()) == ["addcont0"] and (english / "addcont0" / SU.ADDON_TEXT_MARK).is_file(),
      "nothing is left beside it, and its record is written")
check((work / "english-addons.log").is_file(), "its output is in the english-addons log")

# 3. Setup again: nothing changed, nothing is built
count, said = build()
check(count == 3 and runs() == 1 and any("already complete (3 add-ons)" in s for s in said), "Setup again: already complete")

# 4. what makes it build again
addon("DQST000000000002")
count, said = build()
check(count == 4 and runs() == 2 and text_of("DQST000000000002") == b"EN CPK DQST000000000002",
      "an add-on added later gets its English (all are built again)")
addon("DQST000000000001", b"CPK QTSD000000000001")   # (the same size, other bytes)
count, said = build()
check(runs() == 3 and text_of("DQST000000000001") == b"EN CPK QTSD000000000001", "a changed add-on of the same size: built again")
count, said = build(("inputs", "text 2", "font", "fallback"))
check(runs() == 4, "changed text recipes (or inputs or fonts): built again")
build(("inputs", "text 2", "font 2", "fallback"))
check(runs() == 5, "another font: built again")
(english / "addcont0" / "DQST000000000005" / "DQST000000000005.cpk").write_bytes(b"short")
count, said = build(("inputs", "text 2", "font 2", "fallback"))
check(runs() == 6 and text_of("DQST000000000005") == b"EN CPK DQST000000000005", "an English archive that changed size: built again")
(english / "addcont0" / "DITM000000000027" / "DITM000000000027.cpk").unlink()
build(("inputs", "text 2", "font 2", "fallback"))
check(runs() == 7 and text_of("DITM000000000027") is not None, "an English archive that is missing: built again")
shutil.rmtree(fs / "addcont0" / "DQST000000000002")
count, said = build(("inputs", "text 2", "font 2", "fallback"))
check(count == 3 and runs() == 8 and text_of("DQST000000000002") is None, "an add-on removed by hand leaves no English copy behind")

# 5. a failed build never stops setup, and keeps the English built before
before = {p.relative_to(english).as_posix(): p.read_bytes() for p in english.rglob("*") if p.is_file()}
write(STATE / "fail.txt", b"")
addon("DQST000000000003")
count, said = build(("inputs", "text 2", "font 2", "fallback"))
check(count == 0 and any("could not be built, so they show in Japanese" in s and "stand-in failure" in s for s in said),
      "a failed build: the log says so, with the builder's own message, and setup goes on")
check({p.relative_to(english).as_posix(): p.read_bytes() for p in english.rglob("*")
       if p.is_file()} == before and text_of("DQST000000000003") is None,
      "the English built before stays as it was")
(STATE / "fail.txt").unlink()
count, said = build(("inputs", "text 2", "font 2", "fallback"))
check(count == 4 and text_of("DQST000000000003") is not None and not (SU.DATA / "scratch-addon-text").exists(),
      "the next Setup builds it, and nothing of the failed build is left")
(text_root / "text" / "build_dlc.py").rename(text_root / "text" / "build_dlc.off")
addon("DQST000000000004")
count, said = build(("inputs", "text 2", "font 2", "fallback"))
check(count == 0 and any("could not be built" in s and "build_dlc.py" in s for s in said) and text_of("DQST000000000003") is not None,
      "no build_dlc.py in the text: noted, and the English built before stays")
(text_root / "text" / "build_dlc.off").rename(text_root / "text" / "build_dlc.py")

# 5b. a damaged add-on is left out and named; the others get their English
BASE2 = ("inputs", "text 2", "font 2", "fallback")
addon("DQST000000000006", b"BAD")
count, said = build(BASE2)
names = sorted(p.parent.name for p in (english / "addcont0").glob("*/*.cpk"))
check(count == len(names) == 5 and "DQST000000000006" not in names, f"a damaged add-on: the others get their English ({count})")
check(any("stay in Japanese" in s and "DQST000000000006" in s for s in said) and not (english / "addcont0" / "skipped.txt").exists(),
      "it is named in the log, and the list of it isn't left behind")
before_runs = runs()
count, said = build(BASE2)
check(runs() == before_runs and any("DQST000000000006" in s for s in said), "Setup again: nothing is built, and it is named again")
real_digest = SU.digest
def locked(path):
    if Path(path).stem == "DQST000000000005":
        raise PermissionError("locked")
    return real_digest(path)
SU.digest = locked
count, said = build(BASE2)
check(count == 5 and runs() == before_runs + 1, "an add-on Setup can't read doesn't stop the others")
SU.digest = real_digest
addon("DQST000000000006")
count, said = build(BASE2)
check(count == 6 and not any("stay in Japanese" in s for s in said), "the damaged add-on replaced: all have English")
shutil.rmtree(fs / "addcont0" / "DQST000000000006")

# 6. the rollback builds it for the build it makes active, from that build's provenance
root = work / "release"
for name in ("build_text.py", "text/build_dlc.py"):
    write(root / "localization" / name, (text_root / "text" / "build_dlc.py").read_bytes() if name.endswith("dlc.py") else b"")
(root / "engine").mkdir()
SU.ROOT, SU.DATA, SU.ENGINE, SU.DEFAULT_FONT = root, root / "NovaData", root / "engine", font
generation = "a" * 24
rfs = G.recomp_dir(SU.DATA, generation) / "fs"
shutil.copytree(fs / "app0", rfs / "app0")
shutil.copytree(fs / "addcont0", rfs / "addcont0")
(rfs / "lang" / "en").mkdir(parents=True)
said = []
check(SU.english_addons_after_rollback(generation, said.append) == 0 and not said and not (rfs / "lang/en/addcont0").exists(),
      "rollback to a build with no record: left as it is")
SU.atomic_text(SU.DATA / "installs" / generation / G.PROVENANCE, json.dumps({
    "schema": G.PROVENANCE_SCHEMA, "generation": generation, "ids": {"inputs": "i"}, "sources": {}, "outputs": {}}))
fallback = SU.FALLBACK_FONT
SU.FALLBACK_FONT = font
count = SU.english_addons_after_rollback(generation, said.append)
check(count == 5 and (rfs / "lang/en/addcont0/DQST000000000004/DQST000000000004.cpk").is_file()
      and (SU.DATA / "installs" / generation / "logs" / "english-addons.log").is_file(),
      f"rollback: the build it makes active gets the add-ons' English, logged with that build ({count})")
count = SU.english_addons_after_rollback(generation, said.append)
check(count == 5 and any("already complete (5 add-ons)" in s for s in said), "and a second rollback finds it complete")
SU.FALLBACK_FONT = fallback

# 7. the real build_dlc.py, started as Setup starts it, finds its modules
probe = subprocess.run([sys.executable, "-I", "-B", PACK / "text" / "build_dlc.py", "--help"], capture_output=True, text=True)
check(probe.returncode == 0 and "--font" in probe.stdout, "text/build_dlc.py runs in isolated mode (finds build_text.py and text/)")

# 8. the real add-ons, when a build's fs folder is given (only read: linked into the work folder)
if real_fs:
    import _winapi
    sys.path[:0] = [str(PACK / "text"), str(PACK)]
    from cpk import Cpk, read_entry  # noqa: E402
    lfs = work / "real" / "fs"
    lfs.mkdir(parents=True)
    listing = lambda: {p: (p.stat().st_size, p.stat().st_mtime_ns) for p in real_fs.rglob("*") if p.is_file()}  # noqa: E731
    before = listing()
    for name in ("app0", "addcont0"):
        _winapi.CreateJunction(str(real_fs / name), str(lfs / name))
    try:
        said = []
        count = SU.english_addons(lfs, PACK, BASIS, real_font, command, said.append)
        found = sorted(p.parent.name for p in (lfs / "addcont0").glob("*/*.cpk") if p.stem == p.parent.name)
        check(count == len(found) and count > 0, f"the real add-ons all get English archives ({count} of {len(found)})")
        recipe = json.loads((PACK / "text" / "dlc_messages.json").read_text(encoding="utf-8"))
        covered = replaced = 0
        for label in found:
            original = Cpk(lfs / "addcont0" / label / f"{label}.cpk")
            english_copy = Cpk(lfs / "lang/en/addcont0" / label / f"{label}.cpk")
            try:
                entries = {e["path"]: e for e in original.entries}
                for entry in english_copy.entries:
                    name = entry["path"]
                    if name.startswith("msg_") and name.endswith(".rmd") and name[4:-4] in recipe:
                        covered += 1
                        replaced += read_entry(english_copy, entry) != read_entry(original, entries[name])
            finally:
                original.close()
                english_copy.close()
        check(covered > 900 and replaced == covered, f"every add-on message the recipe covers is replaced ({replaced} of {covered})")
        said = []
        SU.english_addons(lfs, PACK, BASIS, real_font, command, said.append)
        check(any("already complete" in s for s in said), "Setup again with the real add-ons: already complete")
        # copies of three of them, two damaged: cut in half, and bytes that are no archive
        bad = work / "damaged"
        for label, data in zip(found, (lambda b: b, lambda b: b[:len(b) // 2], lambda b: b"\0" * 64)):
            write(bad / label / f"{label}.cpk", data((lfs / "addcont0" / label / f"{label}.cpk").read_bytes()))
        for only, folders in (("some", found[:3]), ("all", found[1:3])):
            for label in found[:3]:
                if label not in folders:
                    shutil.rmtree(bad / label)
            out = work / f"damaged-{only}"
            ran = subprocess.run([sys.executable, "-I", "-B", PACK / "text" / "build_dlc.py", lfs / "app0" / SU.BASE, lfs / "app0" / SU.PATCH,
                                  bad, out, "--font", real_font], capture_output=True, text=True)
            made = sorted(p.stem for p in out.glob("*/*.cpk"))
            if only == "some":
                check(ran.returncode == 0 and made == found[:1] and (out / "skipped.txt").read_text().split() == found[1:3]
                      and sorted(p.name for p in out.iterdir()) == sorted([found[0], "skipped.txt"]),
                      "two real add-ons damaged: the third gets its English, the two are named")
            else:
                check(ran.returncode == 1 and "no add-on could be read" in ran.stderr, "only damaged ones: the build fails and says so")
    finally:
        for name in ("app0", "addcont0"):
            os.rmdir(lfs / name)   # (the links only)
    check(listing() == before, "the real build folder is unchanged")

print(f"{'all checks passed' if not fails else f'{fails} check(s) failed'}")
sys.exit(1 if fails else 0)
