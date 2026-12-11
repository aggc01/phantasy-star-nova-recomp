"""setup_addons_test.py <work folder> [<a folder of real add-on folders>]

Checks that Setup finds and installs the game's add-ons (DLC): from a dumped folder (addcont/PCSG00351/<label> and loose
<label> folders), from a ZIP (add-on folders and DLC PKG members) and from DLC PKG files, decrypted or still encrypted
(a work.bin inside, or <content id>.rif beside it). Only add-ons whose param.sfo says PCSG00351 and category "ac" are
taken. Then setup.install_addons puts them in NovaData/Addons, and setup.sync_addons copies them into a build's
fs/addcont0 without removing anything, also when Setup runs again with no add-ons chosen.

No game data: the param.sfo files, CPK stand-ins, PFS images and PKGs are built here. The optional second argument is a
folder of real decrypted add-on folders (<label>/<label>.cpk + sce_sys/param.sfo); it is only read. <work folder> is
emptied first. Needs pycryptodome (the release's own Python has it). Prints PASS/FAIL per check; exit 1 on any failure."""
import argparse
import shutil
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
real = Path(sys.argv[2]) if len(sys.argv) > 2 else None
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup_sources as S  # noqa: E402
from vitadecrypt import pfs as PFS  # noqa: E402
from vitadecrypt import pkg as PKG  # noqa: E402
from vitadecrypt import rif as RIF  # noqa: E402
from vitadecrypt.game import _pfs_encrypt_member, _pfs_verify_only_member  # noqa: E402
from vitadecrypt.sfo import build_sfo  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0
KLIC = bytes.fromhex("0f1e2d3c4b5a69788796a5b4c3d2e1f0")


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def cid(label, title=S.TITLE):
    return f"JP0177-{title}_00-{label}"


def addon_sfo(label, title=S.TITLE, category="ac"):
    return build_sfo({"CATEGORY": category, "CONTENT_ID": cid(label, title), "TITLE_ID": title, "TITLE": "test add-on"})


def cpk(label):
    return b"CPK " + label.encode() * 300


def game_sfo(category, version):
    return build_sfo({"APP_VER": version, "CATEGORY": category, "CONTENT_ID": S.CONTENT, "TITLE_ID": S.TITLE})


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def plain_addon(folder, label, title=S.TITLE, category="ac"):
    write(folder / "sce_sys/param.sfo", addon_sfo(label, title, category))
    write(folder / f"{label}.cpk", cpk(label))
    return folder


def encrypted_parts(label):
    """The files of a still-encrypted add-on: its PFS image (files.db, unicv.db), param.sfo and the encrypted CPK."""
    sfo, data = addon_sfo(label), cpk(label)
    data_sigs, box = _pfs_encrypt_member(data, KLIC)
    files_db = PFS._build_files_db(KLIC, 0x1000, version=4, image_spec=1, entries=[
        (0, "sce_sys", 1, PFS.FT_SYS_DIR, 0),
        (1, "param.sfo", 2, PFS.FT_UNENC_SYS_RO, len(sfo)),
        (0, f"{label}.cpk", 3, PFS.FT_NORMAL_FILE, len(data)),
    ])
    unicv_db = PFS._build_unicv_db([
        {"num_sectors": len(PFS._chunks(sfo, PFS.FILE_SECTOR_SIZE)), "version": 1, "dbseed": None,
         "make_sigs": _pfs_verify_only_member(sfo, KLIC)},
        {"num_sectors": len(PFS._chunks(data, PFS.FILE_SECTOR_SIZE)), "version": 1, "dbseed": None, "make_sigs": data_sigs},
    ])
    return {"sce_pfs/files.db": files_db, "sce_pfs/unicv.db": unicv_db, "sce_sys/param.sfo": sfo, f"{label}.cpk": box["bytes"]}


def license_of(label):
    return RIF.build_rif(cid(label), KLIC)


def nonpdrm_addon(folder, label, with_license=True):
    for name, data in encrypted_parts(label).items():
        write(folder / name, data)
    if with_license:
        write(folder / PKG.LICENSE_NAME, license_of(label))
    return folder


def dlc_pkg(label, embedded_license=False, title=S.TITLE):
    files = encrypted_parts(label) if title == S.TITLE else {"sce_sys/param.sfo": addon_sfo(label, title)}
    if embedded_license:
        files[PKG.LICENSE_NAME] = license_of(label)
    sfo = addon_sfo(label, title)
    return PKG._build_synthetic_pkg(sfo, files, content_type=PKG.CONTENT_TYPE_DLC, content_id=cid(label, title))


def dump(top):
    for folder, category, version in (("app", "gd", "01.00"), ("patch", "gp", "01.05")):
        write(top / folder / S.TITLE / "sce_sys/param.sfo", game_sfo(category, version))
    return top


def labels(found):
    return sorted(found)


# 1. a dumped folder: addcont/PCSG00351/<label>, a loose <label> folder beside the game folder, and ones to skip
game = dump(work / "c1" / "dump")
plain_addon(game / "addcont" / S.TITLE / "DITM000000000027", "DITM000000000027")
nonpdrm_addon(game / "addcont" / S.TITLE / "DQST000000000001", "DQST000000000001")
nonpdrm_addon(game / "addcont" / S.TITLE / "DQST000000000002", "DQST000000000002", with_license=False)
write(game / "addcont" / S.TITLE / f"{cid('DQST000000000002')}.rif", license_of("DQST000000000002"))
nonpdrm_addon(game / "addcont" / S.TITLE / "DQST000000000003", "DQST000000000003", with_license=False)   # no license
plain_addon(work / "c1" / "DCSS000000000001", "DCSS000000000001")             # loose, next to the game folder
plain_addon(game / "addcont" / "PCSB00013" / "GOLF000000000001", "GOLF000000000001", title="PCSB00013")
plain_addon(game / "DBCO000000000009", "DBCO000000000009", title="PCSB00013")   # another game's add-on, loose
plain_addon(game / "THEME00000000001", "THEME00000000001", category="gdc")     # not an add-on at all
write(game / "PSNova DLC", b"")                                               # an empty stray file
found, notes = S.find_addons(game, None)
check(labels(found) == ["DCSS000000000001", "DITM000000000027", "DQST000000000001", "DQST000000000002"],
      f"the folder's add-ons are found, loose ones too ({labels(found)})")
check(found["DITM000000000027"].form == "folder" and not found["DITM000000000027"].encrypted, "a decrypted add-on folder")
check(found["DQST000000000001"].encrypted and found["DQST000000000001"].licensed, "an encrypted one with its work.bin")
check(found["DQST000000000002"].license.endswith(f"{cid('DQST000000000002')}.rif"), "an encrypted one with a .rif beside it")
check(any("DQST000000000003" in n and "no license" in n for n in notes), "an encrypted one with no license is skipped, with a note")
check(any("DBCO000000000009" in n and "PCSB00013" in n for n in notes) and "DBCO000000000009" not in found,
      "another game's add-on is skipped, with a note")
check("GOLF000000000001" not in found and "THEME00000000001" not in found, "other add-on folders and non-add-ons are left out")
found_deep, _ = S.find_addons(game / "app" / S.TITLE, game / "patch" / S.TITLE)
check(labels(found_deep) == ["DITM000000000027", "DQST000000000001", "DQST000000000002"],
      "choosing app\\PCSG00351 itself finds the dump's addcont folder")
check(S.find_addons(dump(work / "c0" / "bare" / "game"), None) == ({}, []), "no add-ons: nothing found, nothing said")

# 2. a ZIP: extracted add-on folders, and DLC PKG members with a license inside or beside
z = work / "c2" / "dump.zip"
z.parent.mkdir()
with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as archive:
    for folder, category, version in (("app", "gd", "01.00"), ("patch", "gp", "01.05")):
        archive.writestr(f"{folder}/{S.TITLE}/sce_sys/param.sfo", game_sfo(category, version))
    archive.writestr(f"addcont/{S.TITLE}/DITM000000000041/sce_sys/param.sfo", addon_sfo("DITM000000000041"))
    archive.writestr(f"addcont/{S.TITLE}/DITM000000000041/DITM000000000041.cpk", cpk("DITM000000000041"))
    for name, data in encrypted_parts("DITM000000000042").items():
        archive.writestr(f"addcont/{S.TITLE}/DITM000000000042/{name}", data)
    archive.writestr(f"addcont/{S.TITLE}/DITM000000000042/{PKG.LICENSE_NAME}", license_of("DITM000000000042"))
    archive.writestr("DLC/DQST000000000005.pkg", dlc_pkg("DQST000000000005", embedded_license=True))
    archive.writestr("DLC/DQST000000000006.pkg", dlc_pkg("DQST000000000006"))
    archive.writestr(f"DLC/{cid('DQST000000000006')}.rif", license_of("DQST000000000006"))
    archive.writestr("DLC/DQST000000000007.pkg", dlc_pkg("DQST000000000007"))     # no license anywhere
    archive.writestr("DLC/other.pkg", dlc_pkg("GOLF000000000002", title="PCSB00013"))
found, notes = S.find_addons(z, None)
check(labels(found) == ["DITM000000000041", "DITM000000000042", "DQST000000000005", "DQST000000000006"],
      f"the ZIP's add-on folders and DLC PKGs are found ({labels(found)})")
check(found["DITM000000000041"].form == "zip-folder" and found["DQST000000000006"].form == "zip-pkg"
      and found["DQST000000000006"].license.endswith(".rif"), "their forms, and the .rif beside a PKG in the ZIP")
check(any("DQST000000000007" in n for n in notes) and any("PCSB00013" in n for n in notes),
      "the PKG with no license and the other game's PKG are skipped, with notes")
check(S.folder_zip(z) is None, "(this ZIP holds PKGs too, so it is read as a ZIP of packages)")

# 3. DLC PKG files next to the game's PKG
pkgs = work / "c3" / "a" / "b" / "pkgs"   # (the two folders above it are searched too)
write(pkgs / "game.pkg", b"\x7fPKG" + bytes(100))             # the chosen game PKG (not read here)
write(pkgs / "DITM000000000043.pkg", dlc_pkg("DITM000000000043"))
write(pkgs / f"{cid('DITM000000000043')}.rif", license_of("DITM000000000043"))
write(pkgs / "addons" / "x.pkg", dlc_pkg("DITM000000000044", embedded_license=True))    # (a subfolder is not searched)
write(pkgs / "addcont" / "DITM000000000045.pkg", dlc_pkg("DITM000000000045", embedded_license=True))
found, notes = S.find_addons(pkgs / "game.pkg", None)
check(labels(found) == ["DITM000000000043", "DITM000000000045"] and found["DITM000000000043"].form == "pkg",
      f"DLC PKGs beside the game PKG and in its addcont folder ({labels(found)})")

# 4. setup.install_addons and setup.sync_addons
import setup as SU  # noqa: E402

SU.DATA = work / "NovaData"
SU.ADDONS = SU.DATA / "Addons"
SU.DATA.mkdir()


class Attempt:
    def __init__(self):
        self.private_names = []

    def private(self, *names, paths=()):
        self.private_names += [str(n) for n in (*names, *paths) if n]

    def stage(self, *_):
        pass

    def line(self, *_):
        pass


said, attempt = [], Attempt()
count = SU.install_addons((game, None), said.append, attempt)
installed = sorted(p.name for p in SU.ADDONS.iterdir())
check(count == 4 and installed == ["DCSS000000000001", "DITM000000000027", "DQST000000000001", "DQST000000000002"],
      f"the folder's four add-ons are installed ({installed})")
check(all((SU.ADDONS / n / f"{n}.cpk").read_bytes() == cpk(n) for n in installed), "decrypted: every CPK holds the plain bytes")
check(not any((SU.ADDONS / n / "sce_pfs").exists() or (SU.ADDONS / n / "sce_sys/package").exists()
              or (SU.ADDONS / n / "game.json").exists() for n in installed), "no PFS image, license or game.json is kept")
check(any("Add-ons installed: 4 of 4" in line for line in said), "the log says how many were installed")
check(str(game / "addcont" / S.TITLE / "DITM000000000027") in attempt.private_names, "add-on paths are private in reports")
check((game / "addcont" / S.TITLE / "DITM000000000027" / "DITM000000000027.cpk").read_bytes() == cpk("DITM000000000027")
      and (game / "addcont" / S.TITLE / "DQST000000000001" / "sce_pfs/files.db").is_file(), "your own copies are unchanged")
said = []
check(SU.install_addons((z, None), said.append, Attempt()) == 4, "the ZIP's four add-ons are installed (folders and PKGs)")
check(all((SU.ADDONS / n / f"{n}.cpk").read_bytes() == cpk(n)
          for n in ("DITM000000000041", "DITM000000000042", "DQST000000000005", "DQST000000000006")), "with the plain bytes")
check(SU.install_addons((pkgs / "game.pkg", None), said.append, Attempt()) == 2
      and (SU.ADDONS / "DITM000000000043" / "DITM000000000043.cpk").read_bytes() == cpk("DITM000000000043"),
      "DLC PKG files are decrypted with the .rif beside them")
check(not (SU.DATA / "scratch-addons").exists(), "nothing is left in the scratch folder")

# A broken add-on is skipped and an earlier good copy of it stays
broken = work / "c4" / "broken"
nonpdrm_addon(broken / "addcont" / S.TITLE / "DITM000000000027", "DITM000000000027")
(broken / "addcont" / S.TITLE / "DITM000000000027" / "sce_pfs/unicv.db").write_bytes(b"damaged")
said = []
check(SU.install_addons((broken, None), said.append, Attempt()) == 0 and any("Skipped add-on DITM000000000027" in s for s in said)
      and (SU.ADDONS / "DITM000000000027" / "DITM000000000027.cpk").read_bytes() == cpk("DITM000000000027"),
      "a damaged add-on is skipped and the installed copy stays")

fs = work / "build1" / "fs"
write(fs / "addcont0" / "DQST000000000099" / "hand.cpk", b"copied by hand")
said = []
check(SU.sync_addons(fs, said.append) == 10 and sorted(p.name for p in (fs / "addcont0").iterdir()) ==
      sorted(installed + ["DITM000000000041", "DITM000000000042", "DQST000000000005", "DQST000000000006",
                          "DITM000000000043", "DITM000000000045", "DQST000000000099"]),
      "a build gets every installed add-on in fs/addcont0, and one copied there by hand stays")
check(any("Add-ons in the game: 10" in line for line in said), "the log says how many add-ons the build has")
check(SU.install_addons((dump(work / "c5" / "plain"), None), said.append, Attempt()) == 0 and len(list(SU.ADDONS.iterdir())) == 10,
      "Setup again with no add-ons chosen: the installed add-ons stay")
fs2 = work / "build2" / "fs"
check(SU.sync_addons(fs2, said.append) == 10 and (fs2 / "addcont0" / "DQST000000000005" / "DQST000000000005.cpk").is_file(),
      "a new build (a rebuild or an update) gets them too")
before = (fs / "addcont0" / "DITM000000000027" / "DITM000000000027.cpk").stat().st_mtime_ns
SU.sync_addons(fs, said.append)
check((fs / "addcont0" / "DITM000000000027" / "DITM000000000027.cpk").stat().st_mtime_ns == before,
      "an add-on already in the build is not copied again")
check(not any(p.name.startswith(".") for p in (fs / "addcont0").iterdir()) and not any(p.name.startswith(".") for p in SU.ADDONS.iterdir()),
      "no half-copied folders are left")
empty = work / "NovaData-empty"
SU.ADDONS = empty / "Addons"
check(SU.sync_addons(work / "build3" / "fs", said.append) == 0 and not (work / "build3").exists(),
      "no add-ons installed: the build is left as it is")

# 5. prepare_install looks for add-ons in the ZIP you chose, not only in its unpacked game folders
SU.ADDONS = SU.DATA / "Addons"
seen = []
real_install = SU.install_addons
SU.install_addons = lambda chosen, report, attempt: seen.append(chosen) or 0
args = argparse.Namespace(game=work / "c0" / "bare" / "game", update=None, license=None, firmware=work / "none.PUP", font=None)
try:
    SU.prepare_install(args, lambda m: None, Attempt())
except Exception:  # noqa: BLE001 -- it stops at the missing firmware file; only the call is checked
    pass
SU.install_addons = real_install
check(not seen, "add-ons are installed only after the game, firmware and font checks pass")

# 6. the real add-ons, when a folder of them is given (read only)
if real:
    before = {p: p.stat().st_mtime_ns for p in real.rglob("*")}
    found, notes = S.find_addons(real, None)
    check(len(found) == len([p for p in real.iterdir() if p.is_dir()]) and not notes,
          f"the real add-on folders are all found ({len(found)})")
    SU.DATA, SU.ADDONS = work / "NovaData-real", work / "NovaData-real" / "Addons"
    SU.DATA.mkdir()
    check(SU.install_addons((real, None), lambda m: None, Attempt()) == len(found),
          "and installed")
    check(all((SU.ADDONS / n / f"{n}.cpk").read_bytes()[:4] == b"CPK " for n in found), "each as a plain CPK")
    check({p: p.stat().st_mtime_ns for p in real.rglob("*")} == before, "the real folder is unchanged")

print(f"{'all checks passed' if not fails else f'{fails} check(s) failed'}")
sys.exit(1 if fails else 0)
