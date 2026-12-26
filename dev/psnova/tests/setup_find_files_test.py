"""setup_find_files_test.py <work folder>

Checks setup_sources.GameFiles: the setup window hands it any files and folders, in any order, and it sorts them into the
game, the update, the license, the firmware and the add-ons. Also that what it picks is a selection setup_sources.resolve
accepts, and that a wrong file is named. No game data: the packages, param.sfo files, licenses and the "firmware" are built
here. <work folder> is emptied first. Needs pycryptodome (the release's own Python has it). Prints PASS/FAIL per check;
exit 1 on any failure."""
import hashlib
import shutil
import sys
import time
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup_sources as S  # noqa: E402
from vitadecrypt import pkg as PKG  # noqa: E402
from vitadecrypt import rif as RIF  # noqa: E402
from vitadecrypt.sfo import build_sfo  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0
KLIC = bytes(range(16))
FIRMWARE = b"SCEUF\0\0\0" + b"firmware 3.74" * 500
SHA = hashlib.sha256(FIRMWARE).hexdigest()
DLC = "DITM000000000027"


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def write(path, data=b""):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def game_sfo(category, version, title=S.TITLE):
    return build_sfo({"APP_VER": version, "CATEGORY": category, "CONTENT_ID": S.CONTENT.replace(S.TITLE, title), "TITLE_ID": title})


def package(category, version, licensed=False, title=S.TITLE):
    sfo = game_sfo(category, version, title)
    files = {"sce_sys/param.sfo": sfo, "eboot.bin": b"SCE\0" * 64}
    if licensed:
        files[PKG.LICENSE_NAME] = RIF.build_rif(S.CONTENT, KLIC)
    return PKG._build_synthetic_pkg(sfo, files, content_id=S.CONTENT.replace(S.TITLE, title))


def dlc_package():
    content = f"JP0177-{S.TITLE}_00-{DLC}"
    sfo = build_sfo({"CATEGORY": "ac", "CONTENT_ID": content, "TITLE_ID": S.TITLE})
    return PKG._build_synthetic_pkg(sfo, {"sce_sys/param.sfo": sfo, PKG.LICENSE_NAME: RIF.build_rif(content, KLIC)},
                                    content_type=PKG.CONTENT_TYPE_DLC, content_id=content)


def look(*paths, **how):
    return S.GameFiles(SHA).add(paths, **how)


def accepted(files):
    """Whether setup's own check takes the selection."""
    paths = files.paths()
    try:
        S.resolve(paths["game"], paths["update"], paths["license"])
        return True
    except S.SetupError as error:
        print("   refused:", error)
        return False


BASE, UPDATE, OWN = package("gd", "01.00"), package("gp", "01.05"), package("gd", "01.00", licensed=True)
RIF_FILE = RIF.build_rif(S.CONTENT, KLIC)

# 1. one folder with everything in it, under other names and at different depths
top = work / "one"
base = write(top / "ps vita" / "a.pkg", BASE)
update = write(top / "ps vita" / "patches" / "b.pkg", UPDATE)
write(top / "ps vita" / "dlc" / "c.pkg", dlc_package())
rif = write(top / "stuff" / "work.bin", RIF_FILE)
pup = write(top / "PSVUPDAT.PUP", FIRMWARE)
write(top / "notes.txt", b"hello")
write(top / "save.bin", b"x" * 512)                       # (the size of a license, and not one)
files = look(top)
check(files.paths() == {"game": base, "update": update, "license": rif, "firmware": pup}, f"a folder with everything: {files.paths()}")
check(files.missing == [] and files.problems == [] and files.addons == 1, f"nothing missing, one add-on ({files.missing}, {files.problems}, {files.addons})")
check(accepted(files), "setup takes the selection")
check(any(S.find_addons(p)[0] for p in files.addon_places), "the add-on's folder is passed on, though it is not beside the game")

# 2. single files, one after the other
files = S.GameFiles(SHA)
check(files.missing == ["game", "update", "firmware"], "at first: the game, the update and the firmware are missing")
files.add([base])
check(files.missing == ["update", "license", "firmware"], f"after the game: its license shows up as missing ({files.missing})")
files.add([pup, update])
check(files.missing == ["license"], "after the update and the firmware: only the license")
files.add([write(work / "two" / "readme.txt", b"not a game file")])
check(files.missing == ["license"] and files.problems == ["readme.txt is not one of the files setup needs."],
      f"a file of another kind is named, and what was found stays ({files.problems})")
files.add([rif])
check(files.missing == [] and files.problems == [] and accepted(files), "after the license: complete")

# 3. a ZIP with both packages, alone and beside the same packages as files
both = work / "three" / "nova.zip"
both.parent.mkdir()
with zipfile.ZipFile(both, "w") as archive:
    archive.writestr("x/game.pkg", OWN)
    archive.writestr("x/update.pkg", UPDATE)
files = look(both, pup)
check(files.paths() == {"game": both, "update": None, "license": None, "firmware": pup} and accepted(files), "a ZIP with both packages is used alone")
files.add([base])
check(files.paths()["game"] == both and files.missing == [] and accepted(files),
      "the game alone chosen after it: the ZIP stays, as it is the only complete pair (setup would find two games otherwise)")
files.add([update, rif])
check(files.paths() == {"game": base, "update": update, "license": rif, "firmware": pup} and accepted(files), "with its own update it is complete")
files.add([both])
check(files.paths()["game"] == both and files.paths()["update"] is None and accepted(files), "the ZIP chosen again wins")
only = work / "three" / "game only.zip"
with zipfile.ZipFile(only, "w") as archive:
    archive.writestr("game.pkg", OWN)
files = look(only, update)
check((files.paths()["game"], files.paths()["update"]) == (only, update) and accepted(files), "a ZIP with the game alone, and the update as a file")

# 4. extracted folders, plain and still encrypted; and zipped as they are
dump = work / "four" / "dump"
write(dump / "app" / S.TITLE / "sce_sys/param.sfo", game_sfo("gd", "01.00"))
write(dump / "patch" / S.TITLE / "sce_sys/param.sfo", game_sfo("gp", "01.05"))
write(dump / "addcont" / S.TITLE / DLC / "sce_sys/param.sfo", build_sfo({"CATEGORY": "ac", "CONTENT_ID": f"JP0177-{S.TITLE}_00-{DLC}", "TITLE_ID": S.TITLE}))
files = look(dump.parent)
check(files.paths()["game"] == dump / "app" / S.TITLE and files.paths()["update"] == dump / "patch" / S.TITLE and accepted(files), "a dump's folders")
check(files.missing == ["firmware"] and files.addons == 1, f"decrypted folders need no license; the add-on is found ({files.missing}, {files.addons})")
write(dump / "app" / S.TITLE / "sce_pfs/files.db", b"x")
check("license" in look(dump).missing, "a folder that is still encrypted needs one")
write(dump / "app" / S.TITLE / PKG.LICENSE_NAME, RIF_FILE)
check("license" not in look(dump).missing, "unless its work.bin is inside")
zipped = work / "four" / "dump.zip"
with zipfile.ZipFile(zipped, "w") as archive:
    for path in dump.rglob("*"):
        if path.is_file():
            archive.write(path, path.relative_to(dump).as_posix())
files = look(zipped)
check(files.paths()["game"] == zipped and files.paths()["update"] is None and files.missing == ["firmware"] and files.addons == 1,
      f"the same dump as a ZIP ({files.paths()}, {files.missing}, {files.addons})")

# 5. wrong files are named
old = write(work / "five" / "old.pkg", package("gp", "01.02"))
files = look(old)
check(len(files.problems) == 1 and "version 01.02" in files.problems[0].replace("version 1.02", "version 01.02"), f"another update version ({files.problems})")
other = write(work / "five" / "other.pkg", package("gd", "01.00", title="PCSB00013"))
check("not Phantasy Star Nova" in look(other).problems[0], "another game")
torn = write(work / "five" / "torn.pkg", BASE[:300])
check("damaged or incomplete" in look(torn).problems[0], "half a download")
check("not version 3.74" in look(write(work / "five" / "x.PUP", FIRMWARE + b"!")).problems[0], "another firmware")
check("not a game license" in look(write(work / "five" / "wrong.rif", b"\1" * 512)).problems[0], "a file that is no license")
files = look(work / "five")
check(files.founds == [] and any("1.02" in p for p in files.problems) and not any("Star Nova: it is title" in p for p in files.problems),
      f"in a folder, only what explains a missing part is said ({files.problems})")
files = look(base, work / "five", update)
check(not any("1.02" in p for p in files.problems), "and nothing about parts that were found")
check("not there any more" in look(work / "nowhere").problems[0], "a path that is gone")

# 6. a quick look in folders nobody pointed at
files = S.GameFiles(SHA).add([work / "five", top / "ps vita", work / "nowhere"], depth=0, careful=False)
check(files.problems == [] and files.base and files.update is None, "a quick look says nothing about odd files, and stays on the surface")
big = work / "six"
for i in range(30):
    write(big / f"f{i}" / f"{i}.txt")
began = time.monotonic()
files = look(big, seconds=0)
check(files.stopped_early and time.monotonic() - began < 2, "a look ends at its time limit and says so")

print("\nsetup_find_files_test:", "all passed" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
