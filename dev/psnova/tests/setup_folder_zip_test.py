"""setup_folder_zip_test.py <work folder>

Checks Setup on ZIPs of extracted game folders (app/PCSG00351 and patch/PCSG00351 zipped as they are), on ZIPs of PKGs
and on damaged or odd ZIPs: setup_sources (detection, unpacking, messages) and setup.prepare_install (unpacks, uses the
folder, removes the copy). No game data: the param.sfo files are built here, and head.bin is a PKG header alone, as in a
real dump. <work folder> is emptied first. Needs pycryptodome and Pillow (the release's own Python has both).
Prints PASS/FAIL per check; exit 1 on any failure."""
import argparse
import hashlib
import json
import shutil
import struct
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup_sources as S  # noqa: E402
from vitadecrypt.sfo import build_sfo  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


def refused(call, *words):
    """The SetupError text when call() raises one that contains every word, else None."""
    try:
        call()
    except S.SetupError as error:
        return str(error) if all(word in str(error) for word in words) else None
    return None


HEADER = struct.Struct(">IHHIIIIQQQ48s16s16s64s")
HEAD_BIN = HEADER.pack(0x7F504B47, 0, 1, 0xC0, 8, 0x400, 10, 1_500_000_000, 0x1000, 1, b"x", b"", b"", b"") + bytes(0x200)
EBOOT = b"SCE\0" + bytes(range(256)) * 40


DLC = "DITM000000000001"
DLC_SFO = build_sfo({"CATEGORY": "ac", "CONTENT_ID": f"JP0177-{S.TITLE}_00-{DLC}", "TITLE_ID": S.TITLE})


def sfo(category, version):
    return build_sfo({"APP_VER": version, "CATEGORY": category, "CONTENT_ID": S.CONTENT, "TITLE_ID": S.TITLE})


def dump_members(top="", with_patch=True, sep="/"):
    parts = [("app", "gd", "01.00")] + ([("patch", "gp", "01.05")] if with_patch else [])
    members = []
    for folder, category, version in parts:
        root = f"{top}{folder}/{S.TITLE}/"
        members += [(root + "sce_sys/package/head.bin", HEAD_BIN), (root + "sce_sys/param.sfo", sfo(category, version)),
                    (root + "eboot.bin", EBOOT)]
    members += [(f"{top}addcont/{S.TITLE}/{DLC}/sce_sys/param.sfo", DLC_SFO), (f"{top}addcont/{S.TITLE}/{DLC}/{DLC}.cpk", b"CPK "),
                ("readme.txt", b"hello")]
    return [(name.replace("/", sep), data) for name, data in members]


def make_zip(name, members, method=zipfile.ZIP_DEFLATED):
    path = work / name
    with zipfile.ZipFile(path, "w", method) as archive:
        for member, data in members:
            archive.writestr(member, data)
    return path


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


# 1. the reporter's layout (issue 13): app and patch at the top, DLC and a stray file beside them
z = make_zip("dump.zip", dump_members())
message = refused(lambda: S.resolve(z, None, None), "holds extracted game folders", "Extract the ZIP yourself")
check(message is not None and "head.bin" not in message and "truncated" not in message,
      "resolve() on a folder ZIP gives the folder message, not head.bin 'truncated'")
layout = S.folder_zip(z)
check(layout is not None and layout["roots"] == [f"app/{S.TITLE}/", f"patch/{S.TITLE}/"], "game roots: app and patch (the DLC is not a game root)")
check(layout is not None and not any(m.startswith(("addcont", "readme")) for m in layout["members"]),
      "only the game folders are unpacked as the game")
addons, _notes = S.find_addons(z)
check(list(addons) == [DLC] and addons[DLC].form == "zip-folder" and addons[DLC].member == f"addcont/{S.TITLE}/{DLC}/",
      "the DLC in the ZIP is found as an add-on, to install on its own")
progress = []
game = S.unpack_folder_zip(z, layout, work / "out1", progress.append)
check(game == work / "out1", "the game folder is the one that holds app and patch")
check(sha(game / "app" / S.TITLE / "eboot.bin") == hashlib.sha256(EBOOT).hexdigest(), "unpacked bytes match the ZIP's")
check(not (game / "addcont").exists() and not (game / "readme.txt").exists(), "nothing else is unpacked with the game folders")
percents = [int(p.rsplit(" ", 1)[-1].rstrip("%")) for p in progress]
check(percents == sorted(percents) and all(0 <= p <= 90 for p in percents), f"progress only rises and stays below 100 ({percents})")
sources = S.resolve(game, None, None)
check(sources.base.form == "folder" and sources.base.path == game / "app" / S.TITLE
      and sources.update.path == game / "patch" / S.TITLE, "the unpacked folder resolves to base 1.00 and update 1.05")

# 2. the same inside a top folder, with backslash names, and with a non-ASCII name and destination
z = make_zip("nested.zip", dump_members(top="Nova Dump/"))
game = S.unpack_folder_zip(z, S.folder_zip(z), work / "out2", None)
check(S.resolve(game, None, None).update.path == game / "patch" / S.TITLE, "a top folder in the ZIP resolves")
z = make_zip("backslash.zip", dump_members(sep="\\"))
layout = S.folder_zip(z)
game = S.unpack_folder_zip(z, layout, work / "out3", None) if layout else None
check(game is not None and S.resolve(game, None, None).base.path == game / "app" / S.TITLE, "backslash member names unpack and resolve")
z = make_zip("unicode.zip", dump_members(top="ファンタシースター é/"))
game = S.unpack_folder_zip(z, S.folder_zip(z), work / "out é 4", None)
check(S.resolve(game, None, None).base.path == game / "app" / S.TITLE, "non-ASCII names and destination")

# 3. a ZIP made from inside one game folder (sce_sys at the top): the base alone, so the update is asked for
members = [(name.split(f"app/{S.TITLE}/", 1)[1], data) for name, data in dump_members(with_patch=False) if f"app/{S.TITLE}/" in name]
z = make_zip("inside.zip", members)
layout = S.folder_zip(z)
check(layout is not None and layout["roots"] == [""], "a ZIP of one folder's contents is a folder ZIP (root at the top)")
game = S.unpack_folder_zip(z, layout, work / "out5", None) if layout else None
check(game == work / "out5" and refused(lambda: S.resolve(game, None, None), "Missing the Japanese", "update 1.05") is not None,
      "it unpacks, and asks for update 1.05")
z = make_zip("baseonly.zip", dump_members(with_patch=False))
game = S.unpack_folder_zip(z, S.folder_zip(z), work / "out6", None)
check(refused(lambda: S.resolve(game, None, None), "Missing the Japanese") is not None, "app alone asks for update 1.05")

# 4. ZIPs that are not folder ZIPs keep their old handling
z = make_zip("pkgs.zip", [("base.pkg", HEAD_BIN)])
check(S.folder_zip(z) is None, "a ZIP of PKGs is not a folder ZIP")
message = refused(lambda: S.resolve(z, None, None))
check(message is not None and "holds extracted game folders" not in message and "truncated" in message,
      "a ZIP of PKGs keeps its own messages (a truncated PKG is still reported)")
z = make_zip("mixed.zip", dump_members() + [("base.pkg", HEAD_BIN)])
check(S.folder_zip(z) is None, "folders plus a PKG: the PKG path wins")
z = make_zip("dlc-only.zip", [(f"addcont/{S.TITLE}/{DLC}/sce_sys/param.sfo", DLC_SFO)])
check(S.folder_zip(z) is None and refused(lambda: S.resolve(z, None, None), "contains no PKG files") is not None,
      "DLC folders alone are not the game")
z = make_zip("lookalike.zip", [("xsce_sys/param.sfo", sfo("gd", "01.00")), ("foo_sce_sys/package/head.bin", HEAD_BIN)])
check(S.folder_zip(z) is None, "names that only end like sce_sys/param.sfo are not game folders")
check(not S.is_dump_header("foo_sce_sys/package/head.bin") and S.is_dump_header("A\\SCE_SYS\\package\\head.bin"),
      "head.bin is matched on whole folder names, any case or slash")
z = make_zip("empty.zip", [])
check(S.folder_zip(z) is None and refused(lambda: S.resolve(z, None, None), "contains no PKG files") is not None, "an empty ZIP")
z = make_zip("stored.zip", dump_members(), zipfile.ZIP_STORED)
check(S.folder_zip(z) is not None, "a stored (uncompressed) folder ZIP is found too")

# 5. damaged ZIPs
good = (work / "dump.zip").read_bytes()
(work / "cut.zip").write_bytes(good[: len(good) // 2])
check(refused(lambda: S.folder_zip(work / "cut.zip"), "not a readable ZIP") is not None, "a cut-off ZIP: 'not a readable ZIP'")
z = make_zip("crc.zip", dump_members(), zipfile.ZIP_STORED)
data = bytearray(z.read_bytes())
at = data.find(EBOOT[4:64])
data[at + 10] ^= 0xFF
z.write_bytes(bytes(data))
layout = S.folder_zip(z)
check(layout is not None and refused(lambda: S.unpack_folder_zip(z, layout, work / "out7", None),
                                     "could not unpack them", "Cause:") is not None, "a damaged member: the folder message with its cause")
z = make_zip("slip.zip", dump_members() + [(f"app/{S.TITLE}/../../../evil.txt", b"x")])
check(refused(lambda: S.unpack_folder_zip(z, S.folder_zip(z), work / "out8", None), "will not unpack") is not None
      and not (work / "evil.txt").exists() and not (work.parent / "evil.txt").exists(), "a name with .. is refused, nothing written outside")

# 6. setup.prepare_install: unpacks, hands the folder on, remembers the ZIP, removes the copy (also on failure and leftovers)
import setup as SU  # noqa: E402

SU.DATA = work / "NovaData"
(SU.DATA / "unzipped-game" / "leftover").mkdir(parents=True)


class Attempt:
    def __init__(self):
        self.private_names = []

    def private(self, *names, paths=()):
        self.private_names += [str(n) for n in (*names, *paths) if n]

    def stage(self, *_):
        pass


seen = {}
real_resolve = SU.setup_sources.resolve


def spy(game, update, license_path):
    seen.update(game=Path(game), unpacked=(Path(game) / "app" / S.TITLE / "eboot.bin").is_file(),
                leftover=(SU.DATA / "unzipped-game" / "leftover").exists())
    return real_resolve(game, update, license_path)


SU.setup_sources.resolve = spy
said, attempt = [], Attempt()
args = argparse.Namespace(game=work / "dump.zip", update=None, license=None, firmware=None, font=None)
message = refused(lambda: SU.prepare_install(args, said.append, attempt), "PSVUPDAT.PUP")
check(message is not None, "prepare_install goes past the game check (stops only at the missing firmware)")
check(seen.get("game") == SU.DATA / "unzipped-game" and seen.get("unpacked") and seen.get("leftover") is False,
      "resolve() got the unpacked folder; an earlier leftover was removed first")
check(json.loads((SU.DATA / "setup-inputs.json").read_text())["game"] == str((work / "dump.zip").resolve()),
      "the ZIP itself is what setup remembers")
check(not (SU.DATA / "unzipped-game").exists(), "the unpacked copy is removed when setup stops")
check("dump.zip" in attempt.private_names and str(SU.DATA / "unzipped-game") in attempt.private_names,
      "the ZIP's name and the unpacked folder are marked private for reports")
check(any("Base:" in line and "(folder, version 1.00)" in line for line in said), "the log names the base as a folder 1.00")
check(args.game == work / "dump.zip", "the caller's arguments are not changed")

seen.clear()
args = argparse.Namespace(game=work / "pkgs.zip", update=None, license=None, firmware=None, font=None)
check(refused(lambda: SU.prepare_install(args, said.append, Attempt()), "truncated") is not None
      and seen.get("game") == work / "pkgs.zip", "a ZIP of PKGs goes to resolve() as it is")
seen.clear()
args = argparse.Namespace(game=work / "out1", update=None, license=None, firmware=None, font=None)
check(refused(lambda: SU.prepare_install(args, said.append, Attempt()), "PSVUPDAT.PUP") is not None
      and seen.get("game") == work / "out1", "a chosen folder goes to resolve() as it is")

# A copy that cannot be deleted (antivirus, an open Explorer window) must not hide the build's error or fail a good build
real_remove = SU.G.remove_tree


def stuck(path):
    raise PermissionError(13, "in use", str(path))


def after_unpack(remove):
    """prepare_install with remove_tree working for the leftover check and `remove` for the cleanup at the end."""
    def run(*a):
        SU.G.remove_tree = remove
        return real_run(*a)
    return run


real_run = SU.prepare_from_folders_or_packages
said = []
SU.prepare_from_folders_or_packages = after_unpack(stuck)
args = argparse.Namespace(game=work / "dump.zip", update=None, license=None, firmware=None, font=None)
check(refused(lambda: SU.prepare_install(args, said.append, Attempt()), "PSVUPDAT.PUP") is not None
      and any("Could not remove" in line for line in said), "a stuck copy: the build's own error still shows, and a note")
SU.G.remove_tree = real_remove
real_remove(SU.DATA / "unzipped-game")

said = []
SU.prepare_from_folders_or_packages = lambda *a: (SU.DATA / "unzipped-game").mkdir(parents=True) or setattr(SU.G, "remove_tree", stuck) or "built"
try:
    result = SU.prepare_install(args, said.append, Attempt())
except Exception as error:  # noqa: BLE001
    result = repr(error)
check(result == "built" and any("Could not remove" in line for line in said), "a stuck copy after a good build: still a success")
SU.prepare_from_folders_or_packages = real_run

check(refused(lambda: SU.prepare_install(args, said.append, Attempt()), "could not remove", "run Setup again") is not None,
      "a stuck leftover from an earlier run: a clear message before anything is built")
SU.G.remove_tree = real_remove
real_remove(SU.DATA / "unzipped-game")

SU.free_bytes = lambda path: 10 * 1024**2
args = argparse.Namespace(game=work / "dump.zip", update=None, license=None, firmware=None, font=None)
check(refused(lambda: SU.prepare_install(args, said.append, Attempt()), "available space", "extract the ZIP yourself") is not None
      and not (SU.DATA / "unzipped-game").exists(), "too little space: refused before unpacking, nothing left behind")

print(f"{'all checks passed' if not fails else f'{fails} check(s) failed'}")
sys.exit(1 if fails else 0)
