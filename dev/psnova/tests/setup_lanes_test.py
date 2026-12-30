"""setup_lanes_test.py <work folder>

Checks the steps Setup does side by side: the game's code in one lane, the English text and then the movies in the other
(setup.LANES). How many processes the English may use for the memory and the processor of a PC; that both lanes really run at
the same time; what the progress bar, the record of finished steps and the support report's list of stages are told; a step
that fails beside the others (done again with the PC to itself) and one that fails then too; Stop with both lanes running.

No game data: the steps' tools are stand-ins that write small files. <work folder> is emptied first. Prints PASS/FAIL per
check; exit 1 on any failure."""
import json
import shutil
import subprocess
import sys
import threading
import time
import types
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1])
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_reports as R  # noqa: E402
import setup_ui as UI  # noqa: E402

shutil.rmtree(work, ignore_errors=True)
fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


for free, threads, want, what in (
        (30, 16, {"english-text": 16, "english-movies": 4}, "32 GB, 16 threads"),
        (10, 12, {"english-text": 10, "english-movies": 3}, "16 GB with 10 free, 12 threads"),
        (6, 8, {"english-text": 4, "english-movies": 1}, "6 GB free"),
        (5, 8, {}, "5 GB free: one step after another"), (3, 4, {}, "3 GB free"), (30, 1, {}, "one thread"),
        (100, 64, {"english-text": 64, "english-movies": 16}, "64 threads")):
    got = S.english_beside_code(free, threads)
    check(got == want, f"the English beside the code, {what}: {got}")
check(1 < S.free_memory() < 4096, f"the free memory of this PC: {S.free_memory():.1f} GB")
check(UI.LANES == S.LANES and sorted(s for lane in S.LANES for s in lane) == sorted(S.STAGES[4:]), "the window knows the same lanes, and every step after the import is in one")

# ---- an update's movies: unpacked without the fonts, they draw the boot notice in the same font as an install does
english = REPO / "packs/PCSG00351/english"
alone = work / "movies component"
shutil.rmtree(alone, ignore_errors=True)
shutil.copytree(english / "movies", alone / "movies", ignore=shutil.ignore_patterns("__pycache__"))
shutil.copyfile(english / "build_movies.py", alone / "build_movies.py")
ask = "import sys; sys.path[:0] = sys.argv[1:3]; import build_movies as B; print(*(B.notice_font(f).name for f in sys.argv[3:]))"
own = work / "MyFont.ttf"
shutil.copyfile(english / "fonts/NotoSans-Medium.ttf", own)
for place, what in ((english, "an install"), (alone, "an update")):
    told = subprocess.run([sys.executable, "-B", "-c", ask, str(place), str(REPO / "pipeline/cri"), str(english / "fonts/NotoSans-ExtraCondensedMedium.ttf"), str(own)],
                          capture_output=True, text=True)
    check(told.stdout.split() == ["NotoSans-Medium.ttf", "MyFont.ttf"], f"{what}'s boot notice: its own font, or the one you choose: {told.stdout.strip() or told.stderr[-300:]}")

# ---- the processors the English may use
ask = "import ctypes as c, subprocess, sys; k = c.WinDLL('kernel32'); k.GetCurrentProcess.restype = c.c_void_p; m = c.c_size_t(); s = c.c_size_t()\n" \
      "def mask(): k.GetProcessAffinityMask(c.c_void_p(k.GetCurrentProcess()), c.byref(m), c.byref(s)); print(m.value, flush=True)\n"
child = ask + "sys.stdin.readline(); mask()"
parent = ask + f"sys.stdin.readline(); mask(); sys.stdin.readline(); mask(); subprocess.run([sys.executable, '-c', {child!r}], input='x', text=True)"
beside = S.Beside()
with subprocess.Popen([sys.executable, "-c", parent], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as tool:
    beside.add(tool)
    tool.stdin.write("x\n"), tool.stdin.flush()
    first = int(tool.stdout.readline())
    beside.all_cores()
    tool.stdin.write("x\n"), tool.stdin.flush()
    second, third = int(tool.stdout.readline()), int(tool.stdout.readline())
cores = beside.all.bit_count()
check(second == third == beside.all and (first.bit_count() == cores - 2 and first & 3 == 0 if cores >= 4 else first == beside.all),
      f"the English steps stay off one core while the analysis runs, then they and what they start use all ({first:b}, {second:b}, {third:b})")
del beside

# ---- a build with stand-ins for the tools
for name in ("DATA", "PLAYER", "ADDONS"):
    setattr(S, name, work / "NovaData" / {"DATA": "", "PLAYER": "Player", "ADDONS": "Addons"}[name])
S.ROOT, S.GAME_EXE, S.BRIDGE = work, work / "game.exe", work / "bridge.exe"
S.PLAYER.mkdir(parents=True)
S.BRIDGE.write_bytes(b"bridge")
S.BASE_FILES, S.PATCH_FILES, S.LAYERED_FILES = {}, {}, {}
S.free_bytes, S.R.release_info = lambda path: 10**12, lambda root: {"version": "test", "release": 1}
S.free_memory = lambda: 30
S.os.cpu_count = lambda: 16
S.write_provenance = S.activate_generation = lambda *_a: None
S.english_addons = S.sync_addons = S.keep_placed_addons = lambda *_a: None
S.L.sync = lambda *_a: None
rooms = []


class Room:
    """setup.Beside for stand-in tools: who was in it, and when it got all cores."""

    def __init__(self):
        self.tools, self.opened = [], []
        rooms.append(self)

    def add(self, tool):
        self.tools.append(tool.step)

    def all_cores(self):
        self.opened.append(sorted(running))


S.Beside = Room
running, seen, tools, lock = set(), [], {}, threading.Lock()      # the steps being done, every set of them there was, {step: (environment, flags)}
act = {}                                                          # {step: what else its stand-in does}


def put(path):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b'{"functions": {"module_start": 4097}}')


def outputs(step, library):
    title = library / "decrypted" / S.TITLE
    recomp = title / "recomp"
    return {"analyze": [title / "analysis/eboot.data.json"],
            "recompile": [recomp / ".recompile_inputs", recomp / "game.c", recomp / "game_part99.c", recomp / "game.img",
                          *(recomp / (Path(n).name.split(".")[0] + ".img") for n in S.FIRMWARE_MODULES)],
            "build": [recomp / n for n in ("game_host.exe", "SDL3.dll", ".built_version")],
            "english-text": [recomp / "fs/lang/en" / S.PATCH], "english-movies": [recomp / "fs/lang/en" / S.MOVIE]}.get(step, [])


class Tool:
    """subprocess.Popen as Setup uses it: a step that takes a moment, or as long as `act` says."""
    ended = []

    def __init__(self, argv, env=None, creationflags=0, **_how):
        script, rest = next((Path(str(a)).name, argv[i + 1:]) for i, a in enumerate(argv) if str(a).endswith(".py"))
        self.step = {"build_text.py": "english-text", "build_movies.py": "english-movies", "check_labels.py": "labels"}.get(script, str((rest or [""])[0]))
        self.pid, self.library, self.returncode, self.killed = 0, Path(env["ATIV_DUMP"]), None, threading.Event()
        tools[self.step] = (env, creationflags)
        with lock:
            running.add(self.step)
            seen.append(frozenset(running))
        threading.Thread(target=self.run, daemon=True).start()

    def run(self):
        code = act.get(self.step, lambda tool: time.sleep(0.05))(self) or 0
        if not code and not self.killed.is_set():
            for path in outputs(self.step, self.library):
                put(path)
        with lock:
            running.discard(self.step)
        self.returncode = 1 if self.killed.is_set() else code

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return None

    def wait(self, timeout=None):
        end = time.monotonic() + (timeout or 60)
        while self.returncode is None:
            if time.monotonic() > end:
                raise subprocess.TimeoutExpired(self.step, timeout)
            time.sleep(0.005)
        return self.returncode

    def kill(self):
        Tool.ended.append(self.step)
        self.killed.set()


S.subprocess = types.SimpleNamespace(run=lambda *_a, **_k: None, Popen=Tool, TimeoutExpired=subprocess.TimeoutExpired, STDOUT=subprocess.STDOUT, DEVNULL=subprocess.DEVNULL,
                                     CREATE_NO_WINDOW=0x100, BELOW_NORMAL_PRIORITY_CLASS=0x4000)
source = types.SimpleNamespace
sourceset = source(roots={k: REPO for k in ("engine", "text", "movies")}, release=1, hashes={k: "0" for k in S.U.KINDS})
said, told = [], []


def build(tag, memory=30):
    """One build whose files are read already. Returns (its journal's stages, the error it ended with)."""
    said.clear(), told.clear(), seen.clear(), tools.clear(), Tool.ended.clear()
    S.STOP.clear()
    S.free_memory = lambda: memory
    full = (tag * 64)[:64]
    install = S.DATA / "installs" / full[:24]
    if not (install / "progress.json").is_file():
        title = install / "library/decrypted" / S.TITLE
        for path in (title / "version", title / "recomp/fs/app0" / S.BASE, *(install / "library/firmware/3.74" / n for n in S.FIRMWARE_MODULES)):
            put(path)
        (install / "progress.json").write_text(json.dumps({"inputs": full, "stages": list(S.STAGES[:4])}))
    attempt = R.Attempt(S.DATA, "setup")
    attempt.progress = lambda *a: told.append(a)

    def report(text):
        if S.STOP.is_set():
            raise S.Stopped()
        attempt.line(text)
        said.append(text)

    problem = None
    try:
        S.run_build(S.Build("setup", sourceset, {"full": full, "native": "n", "text": tag, "movies": "m", "inputs": "i"}, Path("font"), "f", "g", "h", report, attempt))
        attempt.finish("success", 0)
    except S.SetupError as error:
        problem = error
        attempt.finish("failed", 1, str(error))
    return json.loads((install / "progress.json").read_text())["stages"], problem


movies_done = threading.Event()
act.update({"analyze": lambda tool: 0 if movies_done.wait(20) else 9, "english-movies": lambda tool: movies_done.set()})
stages, problem = build("a")
check(problem is None and stages == list(S.STAGES), f"a build does every step and keeps them in order ({problem})")
check(frozenset(("analyze", "english-text")) in seen and frozenset(("analyze", "english-movies")) in seen, "    the analysis goes on until the movies are done: the lanes run beside each other")
check(tools["english-text"][0].get("RECOMP_JOBS") == "16" and tools["english-movies"][0].get("RECOMP_JOBS") == "4" and "RECOMP_JOBS" not in tools["build"][0],
      "    the English steps are told how many processes they may use")
check(tools["english-text"][1] == tools["english-movies"][1] == 0x4100 and tools["analyze"][1] == tools["build"][1] == 0x100, "    and take only the processor time the code's steps leave")
check(rooms[-1].tools == ["english-text", "english-movies"] and len(rooms[-1].opened) == 1 and "analyze" not in rooms[-1].opened[0], "    and one core less until the analysis is done")
both = [sorted(now) for now, *_ in told]
check(told[0][0] in (["analyze"], ["english-text"]) and ["analyze", "english-text"] in both and ["analyze", "english-movies"] in both and told[-1][0] == ["finishing"],
      "    the progress bar is told both steps")
check(all(not set(now) & set(later) for now, later, *_ in told) and all(t[3] for t in told), "    what is still to come, without them, and that they go side by side")
check(["analyze"] in [t[0] for t in told[2:]], "    and that a lane is done while the other goes on")
record = json.loads((S.DATA / R.ATTEMPT).read_text())
check(all("end" in s for s in record["stages"]) and record["stage"] == "finishing" and {s["name"] for s in record["stages"]} >= set(S.STAGES), "    the support report's list has every step with its end")
text = next(s for s in record["stages"] if s["name"] == "english-text")
check(text["start"] <= next(s for s in record["stages"] if s["name"] == "recompile")["start"], "    and the English text beside the code")
stages, problem = build("a")
check(not tools and problem is None and [t[0] for t in told] == [["finishing"]], "run again: nothing is done again")

act.clear()
stages, problem = build("b", memory=4)
check(problem is None and all(len(s) == 1 for s in seen) and "RECOMP_JOBS" not in tools["english-text"][0] and not any(t[3] for t in told),
      "too little memory: one step after another, and each decides for itself how many processes it uses")
check([t[0] for t in told] == [[s] for s in (*S.STAGES[4:], "finishing")], "    in the usual order")

tries = []
act["english-text"] = lambda tool: tries.append(sorted(running)) or (1 if len(tries) == 1 else 0)
stages, problem = build("c")
check(problem is None and stages == list(S.STAGES) and len(tries) == 2 and tries[1] == ["english-text"], f"a step that fails beside the others is done again alone ({tries})")
check(any("done again" in line for line in said) and "RECOMP_JOBS" not in tools["english-text"][0] and told[-1][3] is False, "    the log says so, and it has the PC to itself")

act["english-text"] = lambda tool: 1
stages, problem = build("d")
check(isinstance(problem, S.SetupError) and "english-text failed" in str(problem) and "build" in stages and "english-text" not in stages, "one that fails alone too is an error, and the code's steps are kept")
check(json.loads((S.DATA / R.ATTEMPT).read_text())["stage"] == "english-text", "    the support report names it")
act.clear()
stages, problem = build("d")
check(problem is None and "analyze" not in tools and "english-text" in tools, "    the next setup does only what is missing")

act["analyze"] = lambda tool: 1
stages, problem = build("e")
check("analyze failed" in str(problem) and "english-text" in stages and "english-movies" in stages and "build" not in stages, "an analysis that fails: the error is its own, and the English is kept")

wait = lambda tool: tool.killed.wait(20) and 0  # noqa: E731
act.clear()
act.update({"analyze": wait, "english-text": wait})
threading.Thread(target=lambda: ([time.sleep(0.01) for _ in iter(lambda: len(running) < 2, False)], S.stop()), daemon=True).start()
began = time.monotonic()
stages, problem = build("f")
check(isinstance(problem, S.Stopped) and sorted(Tool.ended) == ["analyze", "english-text"] and time.monotonic() - began < 5, f"Stop ends the tools of both lanes ({Tool.ended})")
act.clear()
stages, problem = build("f")
check(problem is None and stages == list(S.STAGES), "    and the next setup goes on from there")


S.check_paths = lambda paths: (_ for _ in ()).throw(ZeroDivisionError("a bug")) if any(str(p).endswith(S.PATCH) for p in paths) else None
act["analyze"] = wait
try:
    build("0")
    check(False, "an unexpected error in a lane is raised")
except ZeroDivisionError:
    check(Tool.ended == ["analyze"], "an unexpected error in a lane is raised, and ends the other lane's tool")
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
