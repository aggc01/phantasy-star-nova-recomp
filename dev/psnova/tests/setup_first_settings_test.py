"""setup_first_settings_test.py <work folder>

Checks the settings Setup gives a new player (full screen, A or Cross confirms) and that nobody else's are touched: a file
that is there stays as it is, to the byte. No game data. Prints PASS/FAIL per check; exit 1 on any failure."""
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path[:0] = [str(REPO / "dev/psnova/release"), str(REPO / "decrypt")]
import setup as S  # noqa: E402
import setup_reports as R  # noqa: E402

work = Path(sys.argv[1]).resolve()
work.mkdir(parents=True, exist_ok=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what, flush=True)
    fails += not ok


new = work / "new.ini"
new.unlink(missing_ok=True)
S.write_first_settings(new)
raw = new.read_bytes()
values = dict(line.split(" = ") for line in raw.decode().splitlines() if not line.startswith("#"))
check(values == {"input_mode": "auto", "frame_rate": "60", "fullscreen": "1", "window_mode": "1", "confirm_button": "cross"}, "a new player starts in borderless full screen, and the lower button confirms")
check(b"\r" not in raw and raw.endswith(b"\n"), "written with the game's own line ends")
check(set(values) <= set(R.SETTINGS_ALLOWLIST), "a support report shows every one of them")

old = work / "old.ini"
for text in (b"# Phantasy Star Nova Recomp\ninput_mode = auto\nframe_rate = 60\nfullscreen = 0\n", b"confirm_button = circle\r\n", b""):
    old.write_bytes(text)
    S.write_first_settings(old)
    check(old.read_bytes() == text, f"a file that is there stays as it is ({len(text)} bytes)")

print(f"{fails} failed" if fails else "all passed")
sys.exit(1 if fails else 0)
