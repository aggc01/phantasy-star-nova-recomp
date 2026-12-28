"""overlay_mesh_test.py <work folder> [--old <folder of an earlier release's runtime>]

Three and four copies of the online overlay on this computer, without a game (overlay_mesh_copy.c): a game needs every two of its
players linked, so a copy tells the copies linked to it about each other, and passes packets on between two that can't reach
each other (issue 36). Nothing leaves this computer: the copies know loopback ports only. --old also tries the copies
of an earlier release beside this one's. <work folder> is emptied first. Prints PASS/FAIL per check; exit 1 on any failure."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve()
old = Path(sys.argv[sys.argv.index("--old") + 1]).resolve() if "--old" in sys.argv else None
CC = REPO / "toolchain/llvm-mingw/bin/x86_64-w64-mingw32-clang.exe"
PORT = 47310
fails = 0


def check(ok, what):
    global fails
    fails += not ok
    print(("PASS " if ok else "FAIL ") + what, flush=True)


def build(runtime, out):
    online = runtime / "net/online"
    subprocess.run([str(CC), "-O2", "-w", f"-I{runtime / 'core'}", f"-I{runtime / 'net'}", f"-I{online}", f"-I{runtime.parent}",
                    str(Path(__file__).with_name("overlay_mesh_copy.c")), str(online / "overlay.c"), str(online / "crypto.c"),
                    "-o", str(out), "-lws2_32", "-lbcrypt", "-lpthread", "-static"], check=True)


def play(name, copies, seconds=14):
    """copies: {letter: (program, letters it knows, letters it can't hear, seconds, env)}; {letter: {letter: (packets, linked)}}"""
    ports = {letter: PORT + i for i, letter in enumerate(copies)}
    running = {}
    for letter, (program, knows, deaf, stop, env) in copies.items():
        home = work / name / letter
        home.mkdir(parents=True)
        e = dict(os.environ, RECOMP_ONLINE_NO_PORTS=",".join(str(ports[d]) for d in deaf), **env)
        log = open(home / "log.txt", "w+")
        running[letter] = (subprocess.Popen([str(program), str(ports[letter]), str(home), str(stop or seconds)] + [str(ports[k]) for k in knows],
                                            env=e, stdout=log, stderr=log), log)
    text = {}
    for letter, (p, log) in running.items():
        p.wait()
        log.seek(0)
        text[letter] = log.read()
        log.close()
    names = {re.search(r"^me (\S+)", t, re.M).group(1): letter for letter, t in text.items()}
    got = {letter: {names[a]: (int(n), state == "linked", int(size)) for a, n, size, state in re.findall(r"^got (\S+) (\d+) (\d+) (\w+)", t, re.M)}
           for letter, t in text.items()}
    print(f"   {name}: " + "; ".join(f"{k} got " + ", ".join(f"{n} from {o}" for o, (n, _, _) in sorted(v.items())) for k, v in got.items()))
    return got, text


def both(got, a, b, least):
    return all(got[x].get(y, (0, False, 0))[0] >= least and got[x][y][1] and got[x][y][2] == 1024 for x, y in ((a, b), (b, a)))


shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
new = work / "copy.exe"
build(REPO / "runtime", new)

got, text = play("told", {"A": (new, "", "", 0, {}), "B": (new, "A", "", 0, {}), "C": (new, "A", "", 0, {})})
check(both(got, "A", "B", 80) and both(got, "A", "C", 80), "the host is linked with both guests")
check(both(got, "B", "C", 80), "two guests that know only the host are linked with each other")
check("through" not in text["B"] + text["C"], "    straight, as they can reach each other")

apart = {"A": (new, "", "", 0, {}), "B": (new, "A", "C", 0, {}), "C": (new, "A", "B", 0, {})}
got, text = play("apart", apart)
check(both(got, "B", "C", 60), "two guests that can't reach each other are linked through the host")
check("through the one at" in text["B"] and "through the one at" in text["C"], "    and the log says so")
check(both(got, "A", "B", 80) and both(got, "A", "C", 80), "    the host's own links are straight")

got, text = play("nobody between", {**apart, "A": (new, "", "", 0, {"RECOMP_ONLINE_NO_MIDDLE": "1"})})
check("C" not in got["B"] and "B" not in got["C"], "without it the two never hear of each other (as in 0.3.7)")

got, text = play("one leaves", {"A": (new, "", "", 9, {}), "B": (new, "AD", "C", 0, {}), "C": (new, "AD", "B", 0, {}), "D": (new, "A", "", 0, {})}, 30)
check(both(got, "B", "C", 200), "when the one between leaves, another one takes over")

if old:
    before = work / "old.exe"
    build(old, before)
    got, text = play("old guests", {"A": (new, "", "", 0, {}), "B": (before, "A", "", 0, {}), "C": (before, "A", "", 0, {})})
    check(both(got, "B", "C", 60), "guests of the earlier release are linked by a host of this one")
    got, text = play("old host", {"A": (before, "", "", 0, {}), "B": (new, "A", "", 0, {}), "C": (new, "A", "", 0, {})})
    check(both(got, "A", "B", 80) and both(got, "A", "C", 80), "guests of this release play with a host of the earlier one")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
