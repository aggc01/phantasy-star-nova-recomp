"""f1_panel_test.py <work folder> [--toolchain <folder>]

The F1 panel's numbers without a game (f1_panel_test.c): the frame rate, the 1% low over ten seconds, a pause that is no frame's
time, and nothing measured while the panel is off or shows only the frame rate; then the PC's load, as this PC gives it, with a
pretend AMD driver, and with no driver library at all. <work folder> gets the programs. Windows only. Prints PASS/FAIL per
check; exit 1 on any failure."""
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve()
work.mkdir(parents=True, exist_ok=True)
TOOLCHAIN = Path(sys.argv[sys.argv.index("--toolchain") + 1]) if "--toolchain" in sys.argv else Path(os.environ.get("ATIV_WIN_TOOLCHAIN") or REPO / "toolchain")
CC = TOOLCHAIN / "llvm-mingw/bin/x86_64-w64-mingw32-clang.exe"
RT = REPO / "runtime"
fails = 0


def check(ok, what):
    global fails
    fails += not ok
    print(("PASS " if ok else "FAIL ") + what, flush=True)


def build(name, *flags):
    out = work / f"{name}.exe"
    subprocess.run([str(CC), "-O1", "-w", "-D_FILE_OFFSET_BITS=64", "-D_POSIX_THREAD_SAFE_FUNCTIONS", "-include", str(RT / "platform/win32_compat.h"),
                    f"-I{RT / 'core'}", f"-I{RT / 'platform'}", *flags, str(Path(__file__).with_suffix(".c")), "-o", str(out),
                    "-lpdh", "-ldxgi", "-lpthread", "-static"], check=True)
    return out


def run(*argv, **env):
    e = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_")}
    return subprocess.run([str(a) for a in argv], env=dict(e, **env), capture_output=True, text=True, timeout=60)


frames, load = build("frames", "-DFRAMES"), build("load")

out = run(frames).stdout
at = {m[1]: dict(level=int(m[2]), fps=float(m[3]), ms=float(m[4]), low=float(m[5]), gpu=float(m[6]), pc=int(m[7]))
      for m in re.finditer(r"^(\S+) level (\d) fps ([\d.-]+) ms ([\d.-]+) low ([\d.-]+) gpu ([\d.-]+) pc (\d)", out, re.M)}
near = lambda a, b, by: abs(a - b) <= by
check("off level 0" in out and "off sampler 0 watching -1 reads 0" in out, "off: no numbers, no reading of the PC, no GPU timing")
check(at["first"]["level"] == 1 and re.search(r"^first sampler 0 watching (0|-1)$", out, re.M) is not None, "F1 once: the frame rate only, still nothing read or timed")
check(at["steady60"]["level"] == 2 and "full sampler 1 watching 1 read 1" in out and at["steady60"]["pc"], "F1 twice: the PC is read and the GPU timed")
check(near(at["steady60"]["fps"], 60, .1) and near(at["steady60"]["low"], 60, .6) and near(at["steady60"]["ms"], 16.7, .1), "a steady 60 is 60 fps, 16.7 ms, 1% low 60")
check(near(at["steady60"]["gpu"], 2.2, .05) and near(at["rate240"]["gpu"], 1, .05), "the GPU's time per frame")
check(near(at["stutter2%"]["low"], 30, .5) and at["stutter2%"]["fps"] > 57, "two slow frames in a hundred: the average hides them, the 1% low is 30")
check(near(at["steady-again"]["low"], 60, .6), "ten smooth seconds later the 1% low is 60 again")
check(near(at["one-load"]["low"], 60, .6), "one long load doesn't pull the 1% low down")
check(near(at["paused30s"]["fps"], 60, .1) and near(at["after-pause"]["fps"], 60, .1), "a pause of 30 s is in no number")
check("graph after the pause: worst 16.7 ms" in out, "nor in the graph")
check(near(at["thirty"]["fps"], 30, .1) and near(at["thirty"]["low"], 30, .2), "a steady 30")
check(near(at["rate240"]["fps"], 239.8, .5) and at["rate240"]["low"] <= at["rate240"]["fps"] and near(at["rate240"]["low"], 239.8, 6), "a steady 240")
check(at["hung"]["fps"] == 0, "a game that stopped shows 0")
check("off-again level 0" in out and "off-again sampler 0 watching 0 level 0" in out, "F1 a third time: off, and the reading ends")
if fails:
    print(out)

text = run(frames, RECOMP_OSD="3").stdout
check("off-again sampler" in text, "started at the text level, F1 leaves it")


def last(mode, gpu, **env):
    r = run(load, mode, gpu, **env)
    lines = re.findall(r"^cpu ([\d.-]+) ram ([\d.-]+)/([\d.-]+) gpu ([\d.-]+) temp ([\d.-]+) power ([\d.-]+) vram ([\d.-]+)/([\d.-]+)", r.stdout, re.M)
    v = dict(zip(("cpu", "ram", "ram_total", "gpu", "temp", "power", "vram", "vram_total"), map(float, lines[-1])))
    v.update(first_cpu=float(lines[0][0]), said=r.stderr.strip(), time=re.search(r"read: .*", r.stdout)[0], threads=re.search(r"threads .*", r.stdout)[0], out=r.stdout)
    return v


name = subprocess.run(["powershell", "-NoProfile", "-Command", "(Get-CimInstance Win32_VideoController | Sort-Object AdapterRAM -Descending | Select-Object -First 1).Name"],
                      capture_output=True, text=True).stdout.strip()
v = last("real", name)
print(f"  this PC, {name}: {v['said']}\n  {v['out'].splitlines()[-3]}\n  {v['time']}; {v['threads']}")
check(0 <= v["cpu"] <= 100 and v["first_cpu"] >= 0 and 0 < v["ram"] < v["ram_total"], "this PC: processor and memory")
check(0 <= v["gpu"] <= 100 and 0 < v["vram"] <= v["vram_total"], "this PC: GPU load and video memory")
check(int(v["threads"].split()[1]) >= 1, "this program's threads")
check("no GPU yet: gpu -1" in v["out"], "before the GPU is known its numbers wait")
w = last("real", name, RECOMP_GPU_SENSORS="0")
print(f"  without a driver library: {w['out'].splitlines()[-3]}\n  {w['time']}")
check("no driver library" in w["said"] and w["temp"] == w["power"] == -1, "no driver library: no temperature, no power")
check(0 <= w["gpu"] <= 100 and 0 < w["vram"] <= w["vram_total"], "no driver library: Windows' counters give the load and the memory")
if v["temp"] >= 0:
    check(abs(v["vram"] - w["vram"]) < 1500, f"both ways agree about the memory in use ({v['vram']:.0f} and {w['vram']:.0f} MB)")
a = last("amd", "AMD Radeon RX 7800 XT")
check((a["gpu"], a["temp"], a["power"]) == (63, 58, 180) and "AMD's driver" in a["said"], "a pretend Radeon: the adapter that answers, its load, edge temperature and power")
a = last("amd-board", "AMD Radeon RX 7800 XT (RADV)")
check(a["power"] == 214, "a pretend Radeon that reports the whole card's power")
a = last("old-amd", "AMD Radeon RX 580")
check(a["temp"] == a["power"] == -1 and a["gpu"] >= 0, "a Radeon without the log: Windows' counters only")
if v["temp"] >= 0:
    a = last("nvidia-other", "Intel(R) Arc(TM) A770 Graphics")
    check(a["temp"] == a["power"] == -1, "a game drawn on another GPU doesn't show the NVIDIA one's temperature")
print(f"{fails} failed" if fails else "all passed")
sys.exit(1 if fails else 0)
