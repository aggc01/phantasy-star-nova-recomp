"""setup_remember_paths_test.py <work folder>

Checks that Setup remembers the paths you chose (issue 12): setup.remember_inputs writes NovaData\\setup-inputs.json,
setup.remembered_inputs reads it back, the command line fills only options that were left out (and never a path that is
gone), the setup window keeps a missing remembered path visible with a note, and a support report holds none of the
remembered paths or file names. No game data. <work folder> is emptied first. Run it with the release's own Python
(it needs Pillow and tkinter). Prints PASS/FAIL per check; exit 1 on any failure."""
import argparse
import json
import shutil
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as SU  # noqa: E402
import setup_reports as R  # noqa: E402
import setup_ui as UI  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


root = work / "release"
root.mkdir()
SU.DATA = root / "NovaData"
inputs = SU.DATA / "setup-inputs.json"
files = work / "my files"
files.mkdir()
game, update, license_, firmware, font = (files / "nova-game-4417.zip", files / "nova-update-4417.pkg",
                                          files / "work-4417.bin", files / "PSVUPDAT-4417.PUP", files / "myfont-4417.ttf")
for path in (game, update, license_, firmware, font):
    path.write_bytes(b"x")
gamedir = files / "extracted game 4417"
gamedir.mkdir()

# 1. save
SU.remember_inputs(argparse.Namespace(game=game, update=update, license=license_, firmware=firmware, font=None))
saved = json.loads(inputs.read_text(encoding="utf-8"))
check(saved == {"game": str(game), "update": str(update), "license": str(license_), "firmware": str(firmware), "font": ""},
      "remember_inputs keeps every chosen path under NovaData (no font chosen: none remembered)")
SU.remember_inputs(argparse.Namespace(game=gamedir, update=None, license=None, firmware=firmware, font=font))
check(json.loads(inputs.read_text(encoding="utf-8"))["game"] == str(gamedir), "a chosen folder is remembered too")

# 2. load
check(SU.remembered_inputs() == {"game": str(gamedir), "firmware": str(firmware), "font": str(font)},
      "remembered_inputs gives the paths back and leaves out empty fields")
inputs.write_text("{not json", encoding="utf-8")
check(SU.remembered_inputs() == {}, "a damaged setup-inputs.json is no memory (and no crash)")
inputs.write_text(json.dumps({"game": 5, "firmware": ["x"], "font": " ", "other": "C:\\x"}), encoding="utf-8")
check(SU.remembered_inputs() == {}, "values that are not path text, and unknown keys, are ignored")
inputs.unlink()
check(SU.remembered_inputs() == {}, "no file: no memory")

# 3. command line: remembered values fill only the options left out, never a missing path
SU.remember_inputs(argparse.Namespace(game=game, update=update, license=license_, firmware=firmware, font=font))
said = []
none = argparse.Namespace(game=None, update=None, license=None, firmware=None, font=None)
filled = SU.fill_remembered(none, said.append)
check((filled.game, filled.update, filled.license, filled.firmware, filled.font) == (game, update, license_, firmware, font),
      "no options given: every remembered path is used")
check(none.game is None, "the caller's arguments are not changed")
check(len(said) == 5 and all(line.startswith("Using the ") for line in said), "each remembered path used is printed")

other_fw = files / "other.PUP"
other_fw.write_bytes(b"x")
filled = SU.fill_remembered(argparse.Namespace(game=None, update=None, license=None, firmware=other_fw, font=None), [].append)
check(filled.firmware == other_fw and filled.game == game, "a given option wins over the remembered one")

filled = SU.fill_remembered(argparse.Namespace(game=gamedir, update=None, license=None, firmware=None, font=None), [].append)
check(filled.game == gamedir and filled.update is None and filled.license is None and filled.firmware == firmware
      and filled.font == font, "another --game: its update and license are not taken from memory; firmware and font are")
filled = SU.fill_remembered(argparse.Namespace(game=Path(str(game).upper()), update=None, license=None, firmware=None, font=None),
                            [].append)
check(filled.update == update and filled.license == license_, "the same --game (any letter case): its update and license are")

update.unlink()
said = []
filled = SU.fill_remembered(none, said.append)
check(filled.update is None and filled.game == game, "a remembered path that is gone is not used")
check(any("no longer there" in line and str(update) in line for line in said), "and you are told which one and why")
update.write_bytes(b"x")

captured = {}
real_install = SU.install
SU.install = lambda args, report: captured.update(args=args)
argv = sys.argv
try:
    sys.argv = ["setup.py", "--quiet", "--firmware", str(other_fw)]
    check(SU.main() == 0 and captured["args"].firmware == other_fw and captured["args"].game == game
          and captured["args"].update == update, "setup.py --firmware X: X plus the remembered game, update, license, font")
    sys.argv = ["setup.py", "--quiet", "--ignore-remembered", "--firmware", str(other_fw)]
    captured.clear()
    SU.main()
    check(captured["args"].game is None and captured["args"].update is None, "--ignore-remembered: only what was given")
finally:
    sys.argv = argv
    SU.install = real_install

# 4. the setup window: remembered paths come back; a missing one stays visible with a note
class Backend:
    remembered_inputs = staticmethod(SU.remembered_inputs)


check(UI.remembered_paths(Backend, SU.DATA)["game"] == str(game), "the window reads the remembered paths from the backend")
check(UI.remembered_paths(object, SU.DATA)["update"] == str(update), "and from the file when the backend has no helper")
check(UI.missing_note(str(game), True) == "" and UI.missing_note("", True) == "" and UI.missing_note(str(gamedir), False) == "",
      "no note for a file or folder that is there, or an empty field")
gone = str(files / "moved-4417.pkg")
check("last setup" in UI.missing_note(gone, True), "a remembered path that is gone: a note that says it is from the last setup")
check(UI.missing_note(f'"{gone}"', False).startswith("Not found"), "a typed path that is not there: a plain note")
check("not needed" in UI.missing_note(gone, True, False) and UI.missing_note(gone, False, False).startswith("Not found: check"),
      "    with a game installed, a remembered path that is gone is not needed; a typed one still has the plain note")

# 5. support report: no remembered path or file name, and setup-inputs.json is not in it
(root / "engine" / "release").mkdir(parents=True)
attempt = R.Attempt(SU.DATA, "setup")
attempt.line(f"Using the update from your last setup: {update}")
attempt.line("opened nova-update-4417.pkg and myfont-4417.ttf")   # (bare file names, as a tool might print them)
attempt.finish("failed", 1, f"The game from your last setup is no longer there: {game}")
report = R.export_report(root)
with zipfile.ZipFile(report) as archive:
    names = archive.namelist()
    text = "\n".join(archive.read(n).decode("utf-8") for n in names)
check(not any("setup-inputs" in n for n in names), "setup-inputs.json is not a member of the report")
leaked = [p for p in (game, update, license_, firmware, font) if str(p).lower() in text.lower() or p.name.lower() in text.lower()]
check(not leaked, "no remembered path or file name in the report" + (f" (found: {[p.name for p in leaked]})" if leaked else ""))
check("my files" not in text and "<source-file>" in text, "the folder holding them is gone too; markers are in their place")

print(f"{'all checks passed' if not fails else f'{fails} check(s) failed'}")
sys.exit(1 if fails else 0)
