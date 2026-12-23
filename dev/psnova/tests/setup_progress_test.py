"""setup_progress_test.py [picture.png]

Checks the Setup window's progress bar (setup_ui.py): the percent and the time left behind it with a made-up clock (a normal, a slow and a fast
PC, a step that takes far longer than usual, an update that reuses most of a build), then the window itself with a stand-in
for the build: the step and percent while it runs, full when it finishes, stopped after an error. The window opens outside
the desktop. With a picture path it opens on the desktop for a few seconds instead (Windows draws it only there), and a
picture of that window alone is saved (needs Pillow).

No game data. Prints PASS/FAIL per check; exit 1 on any failure."""
import ctypes
import sys
import tempfile
import threading
import tkinter as tk
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_ui as UI  # noqa: E402

fails = 0


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok


check(set(UI.STEPS) == {"copy", *S.STAGES, "finishing"}, "every stage of setup.py has a name and a size")


def play(steps, seconds):
    """Runs the steps against a made-up clock. Returns [(real share of the time, percent shown,
    real seconds left, seconds left shown)], one a second."""
    now = [0.0]
    bar = UI.BuildProgress(clock=lambda: now[0])
    total, seen = sum(seconds(s) for s in steps), []
    for i, name in enumerate(steps):
        bar.start(name, steps[i + 1:])
        end = now[0] + seconds(name)
        while now[0] < end:
            seen.append((100 * now[0] / total, bar.percent(), total - now[0], bar.seconds_left()))
            now[0] += 1
    return seen


whole = [*S.STAGES, "finishing"]
usual = lambda s: UI.STEPS[s][1]  # noqa: E731
for what, seconds, limit in (("the usual PC", usual, 5), ("a PC three times slower", lambda s: 3 * usual(s), 15),
                             ("a PC twice as fast", lambda s: usual(s) / 2, 15),
                             ("one step ten times slower", lambda s: usual(s) * (10 if s == "recompile" else 1), 100)):
    seen = play(whole, seconds)
    shown = [s[1] for s in seen]
    off = max(abs(s[0] - s[1]) for s in seen)
    check(shown == sorted(shown) and shown[0] < 1 and 90 < shown[-1] <= 99 and off <= limit,
          f"{what}: never goes back, ends at {shown[-1]:.0f}%, at most {off:.0f} points from the real share")
update = play(["copy", "english-text", "finishing"], usual)
check(max(abs(s[0] - s[1]) for s in update) <= 8, "an update that reuses most of a build fills the whole bar too")

# the time left: a real install (12-23, 34 minutes; the seconds of each step), then the same on slower and faster PCs
real = dict(zip(whole, (10, 12, 6, 7, 250, 391, 426, 360, 546, 25)))
for times, first, later in ((1, 0.12, 0.12), (3, 0.7, 0.15), (0.5, 1.0, 0.15)):
    seen = play(whole, lambda s: real[s] * times)
    long = [(done, abs(shown - left) / left) for done, _, left, shown in seen if left > 180 * times]
    worst, after = max(o for _, o in long), max(o for done, o in long if done > 32)
    check(worst <= first and after <= later, f"time left, {34 * times:.0f} minutes in all: at most {100 * worst:.0f}% off, "
          f"{100 * after:.0f}% after the first third")
words = UI.BuildProgress()
words.start("copy", [])
check(words.time_left().startswith("usually about "), f"before this PC's pace is known: {words.time_left()}")
words.measured = lambda: True
for seconds, text in ((20, "less than a minute left"), (61, "about 1 min left"), (570, "about 10 min left"), (1980, "about 35 min left"),
                      (3600, "about 1 h left"), (5000, "about 1 h 25 min left")):
    words.seconds_left = lambda: seconds
    check(words.time_left() == text, f"{seconds} s: {text}")

# the window
folder = Path(tempfile.mkdtemp())
go, mode, windows = threading.Event(), ["ok"], []


class Backend(S.Backend):
    root, data, game_exe = folder, folder / "NovaData", folder / "game.exe"
    remembered_inputs = staticmethod(lambda *a: {})
    check_updates = staticmethod(lambda force=False: None)
    update_status = staticmethod(lambda: {"enabled": False, "state": {"last_result": "", "available": None}, "can_roll_back": False,
                                          "highest": 6, "problem": "test"})

    @staticmethod
    def install(options, say, progress):
        say("Checking the game, update, firmware, and font...")
        for i, name in enumerate(whole[:7]):
            progress(name, whole[i + 1:])
            say(UI.STEPS[name][0])
        go.wait(20)
        go.clear()
        if mode[0] == "error":
            raise S.SetupError("made-up error")


class Window(tk.Tk):
    def __init__(self):
        super().__init__()
        windows.append(self)
        self.geometry("+60+20" if len(sys.argv) > 1 else "+-4000+100")
        self.after(300, script)


def find(kind, text=None):
    todo, found = [windows[0]], []
    while todo:
        w = todo.pop()
        todo.extend(w.winfo_children())
        if w.winfo_class() == kind and (text is None or text in str(w.cget("text"))):
            found.append(w)
    return found


def picture(path):
    from PIL import Image
    w = windows[0]
    w.update()
    user, gdi = ctypes.windll.user32, ctypes.windll.gdi32
    for f in (user.GetWindowDC, gdi.CreateCompatibleDC, gdi.CreateCompatibleBitmap, gdi.SelectObject):
        f.restype = ctypes.c_void_p
    hwnd = ctypes.c_void_p(int(w.wm_frame(), 16))   # (the whole window with its frame)
    rect = (ctypes.c_long * 4)()
    user.GetWindowRect(hwnd, rect)
    width, height = rect[2] - rect[0], rect[3] - rect[1]
    dc = ctypes.c_void_p(user.GetWindowDC(hwnd))
    mem = ctypes.c_void_p(gdi.CreateCompatibleDC(dc))
    bmp = ctypes.c_void_p(gdi.CreateCompatibleBitmap(dc, width, height))
    gdi.SelectObject(mem, bmp)
    user.PrintWindow(hwnd, mem, 2)
    head = (ctypes.c_uint32 * 10)(40, width, -height & 0xFFFFFFFF, 1 | 32 << 16)
    data = ctypes.create_string_buffer(width * height * 4)
    gdi.GetDIBits(mem, bmp, 0, height, data, head, 0)
    Image.frombuffer("RGB", (width, height), data, "raw", "BGRX", 0, 1).save(path)


def script():
    w = windows[0]
    bar = find("TProgressbar")[0]
    label = lambda: [str(x.cget("text")) for x in bar.master.winfo_children() if x.winfo_class() == "TLabel"][0]  # noqa: E731
    build = find("TButton", "Build and install")[0]
    build.invoke()

    def running():
        check(label().startswith("Step 7 of 10: Building the game program - ") and label().endswith(" min left") and str(bar.cget("mode")) == "determinate"
              and float(bar.cget("value")) >= 0, f"the window shows the step: {label()!r}")
        if len(sys.argv) > 1:
            picture(sys.argv[1])
        go.set()
        w.after(600, finished)

    def finished():
        check(label() == "Finished" and float(bar.cget("value")) == 100, "a finished build fills the bar")
        mode[0] = "error"
        build.invoke()
        w.after(600, lambda: (go.set(), w.after(600, stopped)))

    def stopped():
        check(label().startswith("Stopped. Step 7 of 10") and "left" not in label() and float(bar.cget("value")) < 100, f"after an error it says where: {label()!r}")
        mode[0] = "ok"
        build.invoke()
        w.after(600, lambda: (check(label().startswith("Step 7 of 10"), "and the next try starts over"), go.set(), w.after(400, w.destroy)))

    w.after(600, running)


UI.tk.Tk = Window
UI.messagebox.askyesno = lambda *a, **k: False
UI.show(Backend)
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
