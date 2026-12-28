"""setup_report_online_test.py <work folder>

Checks the support report of a game that was played online: no internet address of yours or your friends' is in any of its files,
the same address has the same marker everywhere, the made-up addresses the copies use between themselves stay, and
game/online.txt holds the lines about playing together even when the log's excerpt leaves them out.

No game data. <work folder> is emptied first. Prints PASS/FAIL per check; exit 1 on any failure."""
import shutil
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
sys.path.insert(0, str(REPO / "dev/psnova/release"))
import setup_reports as R  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    fails += not ok
    print(("PASS " if ok else "FAIL ") + what)


def report(root):
    with zipfile.ZipFile(R.export_report(root)) as z:
        return {name: z.read(name).decode("utf-8") for name in z.namelist()}


shutil.rmtree(work, ignore_errors=True)
player = work / "NovaData" / "Player"
player.mkdir(parents=True)
FRIEND, OTHER, MINE = "93.184.216.34", "203.0.113.77", "192.168.0.100"
filler = [f"    metrics: line {i}" for i in range(400)]
(player / "session.log").write_text("\n".join([
    "    gpu: vulkan device Some Card, driver 32.0.15.6094", *filler,
    "    net: ad hoc group 'NPWR06160' joined (the overlay, a party code)",
    "    m2: discovery for AH0a8f48182f on 239.255.86.80:36580",
    f"    m2: overlay: linked to a copy at {FRIEND}:36581 (virtual 198.18.220.172, sealed)",
    f"    m2: overlay: linked to a copy at {OTHER}:50123 (virtual 198.19.4.9, sealed)",
    "    m2: discovery: peer friend.example.net: no such host",
    f"    m2: overlay: a copy went quiet (nothing from {FRIEND}:36581 for 30001 ms, 5 ms since we sent)",
    *filler, f"    net: something else at {MINE}."]) + "\n", encoding="utf-8")
(player / "session.prev.log").write_text(f"    m2: overlay: linked to a copy at {OTHER}:36581 (virtual 198.19.4.9, sealed)\n", encoding="utf-8")
files = report(work)
everything = "\n".join(files.values())
for address in (FRIEND, OTHER, MINE, "friend.example.net"):
    check(address not in everything, f"{address} is in no file of the report")
online = files.get("game/online.txt", "")
check("went quiet" in online and "went quiet" not in files["game/session.log"], "game/online.txt has the lines the excerpt leaves out")
check("line 5" not in online, "    and nothing else")
markers = [line.split(" at ")[1].split(":")[0] for line in online.splitlines() if "linked to a copy" in line]
check(len(markers) == 3 and markers[0] != markers[1] == markers[2], f"one marker for one address, in both sessions ({markers})")
check(f"nothing from {markers[0]}:36581" in online, "    and in the line that says who went quiet")
check("198.18.220.172" in online and "239.255.86.80" in online, "the made-up and the multicast addresses stay")
check("AH0a..." in online and "0a8f48182f" not in everything, "the party code's group is shortened")
check("32.0.15.6094" in everything, "a driver's version is no address")
check("game/online.txt" in files["summary.txt"], "the summary names the file")

(player / "session.log").write_text("    metrics: a game alone\n", encoding="utf-8")
(player / "session.prev.log").unlink()
check("game/online.txt" not in report(work), "a game played alone has no such file")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
