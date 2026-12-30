"""setup_long_path_test.py <work folder> [<PSVUPDAT.PUP> <a library with the whole firmware>]

Checks that an install fits below Windows' 260 characters in any folder Setup accepts: the firmware step unpacks only the
modules a game can load, nothing the release ships or Setup writes has a longer name than setup.LONGEST_NAME, a folder that is
too long is refused in plain words before anything is written, and the window shows the last line of a program's traceback.
With Sony's file (and a firmware folder unpacked in full before), the real step runs too and its modules are compared.
No game data otherwise. Prints PASS/FAIL per check; exit 1 on any failure."""
import os
import subprocess
import sys
from argparse import Namespace
from pathlib import Path
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(REPO / "dev/psnova/release"), str(REPO / "decrypt")]
import setup as S  # noqa: E402
import setup_ui as UI  # noqa: E402
from vitadecrypt import fat16, pup  # noqa: E402

work = Path(sys.argv[1]).resolve()
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what, flush=True)
    fails += not ok


def below(root):
    return sorted(p.relative_to(root).as_posix() for p in root.rglob("*") if p.is_file())


# ---- the firmware: only the modules' folders
image, holds = fat16._build_synthetic_image()
nested = next(name for name in holds if "/" in name)
folder = nested.rpartition("/")[0]
out = work / "firmware"
records = [pup.PupFileRecord(0x100, 0, 4, 2, "version.txt"), pup.PupFileRecord(0x200, 4, 4, 2, next(n for n in pup.PUP_TYPES.values() if n != "version.txt"))]
(work / "made.pup").parent.mkdir(parents=True, exist_ok=True)
(work / "made.pup").write_bytes(b"3.74rest")
with patch.object(pup, "parse_pup", return_value=({"count": 2}, records)), patch.object(pup, "assemble_partition_images", return_value={"os0": image, "vs0": image}):
    done = pup.install_pup(str(work / "made.pup"), str(out / "some"), only=[f"vs0/{folder}"])
    check(below(out / "some") == ["version.txt", f"vs0/{nested}"], "with a folder named, only version.txt and that folder are written")
    check((out / "some/vs0" / nested).read_bytes() == holds[nested] and done["fw_version_txt"] == "3.74", "with the right content and version")
    check(done["partitions"]["os0"]["file_count"] == 0 and done["partitions"]["vs0"]["file_count"] == 1, "and the files are counted")
    pup.install_pup(str(work / "made.pup"), str(out / "other"), only=[f"vs0/{folder}x", folder])
    check(below(out / "other") == ["version.txt"], "a folder whose name only begins like it is not taken, nor one of another partition")
    pup.install_pup(str(work / "made.pup"), str(out / "all"))
    check(len(below(out / "all")) == 2 + 2 * len(holds), "without one everything is written, as before")
sys.path.insert(0, str(REPO / "pipeline"))
import vitarecomp as V  # noqa: E402
check(all(name.startswith(tuple(f + "/" for f in V.FIRMWARE_FOLDERS)) for name in S.FIRMWARE_MODULES), "Setup's firmware modules are in the folders the step writes")

# ---- names below the release folder
files = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z"], capture_output=True, check=True).stdout.decode().split("\0")
engine = [f for f in files if f.split("/")[0] in ("decrypt", "dev", "packs", "pipeline", "recompiler", "runtime", "third_party")]
component = "NovaData/Updates/components/engine/" + 16 * "0" + ".tmp/"
library = "NovaData/installs/" + 24 * "0" + "/library/"
english = library + "decrypted/PCSG00351/recomp/fs/lang/en/"
written = [english + "addcont0/DITM000000000027/DITM000000000027.cpk.tmp", english + "movie-cpk-12345678/" + S.MOVIE, english + "text-build-12345678/" + S.PATCH,
           "NovaData/scratch-addon-text/DITM000000000027/dlc-build-12345678/DITM000000000027.cpk.tmp"]     # (with the temporary folders the English is made in)
longest = max([component + f for f in engine] + written + [library + "firmware/.new.1234567/" + f for f in S.FIRMWARE_MODULES], key=len)
check(len(engine) > 300 and len(longest) <= S.LONGEST_NAME, f"the longest name below the release folder fits: {len(longest)} of {S.LONGEST_NAME} characters ({longest.rpartition('/')[2]})")
downloads = "C:\\Users\\" + 20 * "x" + "\\Downloads\\Phantasy-Star-Nova-Recomp-0.3.8-beta-windows\\Phantasy Star Nova Recomp"
check(len(downloads) <= S.LONGEST_FOLDER, f"Windows' Extract All in Downloads is accepted for the longest user name ({len(downloads)} of {S.LONGEST_FOLDER})")

# ---- a folder that is too long
base = work / "folder"
at_limit = base / ("x" * (S.LONGEST_FOLDER - len(str(base)) - 1))
too_long = Path(str(at_limit) + "x")


def use(root):
    S.ROOT, S.DATA = root, root / "NovaData"


use(at_limit)
check(len(str(at_limit)) == S.LONGEST_FOLDER and S.folder_problem() == "", "a folder of the longest accepted length has no problem")
use(too_long)
said = S.folder_problem()
check(f"{S.LONGEST_FOLDER + 1} characters" in said and "Move the whole folder to a shorter place, such as C:\\Games\\Phantasy Star Nova, and open Setup there." in said,
      "one character more: it says what is wrong and what to do")
too_long.mkdir(parents=True)
try:
    S.prepare_install(Namespace(game=work / "base.pkg", update=None, license=None, firmware=work / "made.pup", font=None), print, None)
    stopped = ""
except S.SetupError as error:
    stopped = str(error)
check(stopped == said and not S.DATA.exists(), "an install stops there with the same words and writes nothing")
S.DATA.mkdir()
(S.DATA / "current.txt").write_text(24 * "a" + "\n")
check(S.folder_problem() == "", "a folder with an installed game is not refused")
use(Path("C:\\" + (S.LONGEST_FOLDER // 2) * "\U0001f3ae"))
check(S.folder_problem() != "", "characters outside the basic plane count twice, as Windows counts them")

# ---- what the window says about a failed program
trace = "Traceback (most recent call last):\n" + "".join(f'  File "C:\\engine\\part{i}.py", line {i}, in run\n    go()\n' for i in range(5)) + "FileNotFoundError: [Errno 2] No such file or directory: 'C:\\a.png'"
head = "firmware failed (exit 1).\nLog: C:\\logs\\firmware.log\n\n"
check(UI.reason(head + trace) == head + trace.splitlines()[-1], "of a traceback in a log only the last line is shown, with what failed and the log's name")
check(UI.reason(head + "\n".join(trace.splitlines()[3:])) == head + trace.splitlines()[-1], "also when the traceback's beginning is cut off")
check(UI.reason(trace) == trace.splitlines()[-1], "and when the error is a traceback alone")
plain = "The game program could not be built (exit code 1).\n\nThe last lines of the log:\nclang: error: no space left on device"
check(UI.reason(plain) == plain and UI.reason(" \n") == "No reason was given.", "other errors stay as they are")

# ---- the real step
if len(sys.argv) > 2:
    use(base / ("y" * len(at_limit.name)))
    real = S.ROOT / "NovaData/installs" / (24 * "b") / "library"
    real.mkdir(parents=True)
    ran = subprocess.run([sys.executable, str(REPO / "pipeline/vitarecomp.py"), "firmware", sys.argv[2]], env={**os.environ, "ATIV_DUMP": str(real)}, capture_output=True, text=True, encoding="utf-8", errors="replace")
    names = [p for p in real.rglob("*") if p.is_file()]
    print("     ", ran.stdout.strip().splitlines()[-1:], len(names), "files,", round(sum(p.stat().st_size for p in names) / 1e6, 1), "MB")
    check(ran.returncode == 0 and all((real / "firmware/3.74" / name).is_file() for name in S.FIRMWARE_MODULES), "Sony's file: every module Setup needs is there")
    check(max(len(str(p)) for p in names) <= 259 - len(".new.1234567") and all(p.name == "version.txt" or p.parent.name in ("us", "external") for p in names), "nothing else is, and no path is too long")
    if len(sys.argv) > 3:
        whole = Path(sys.argv[3]) / "firmware/3.74"
        check(len(names) > 50 and all(p.read_bytes() == (whole / p.relative_to(real / "firmware/3.74")).read_bytes() for p in names), "and every one is the same file as in the whole firmware")

print("ALL PASS" if not fails else f"{fails} FAILED")
raise SystemExit(bool(fails))
