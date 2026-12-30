"""setup_window_test.py <work folder> [--pictures] [--light | --dark] [--scale 1.5]

Drives the whole Setup window (setup_ui.py) with a stand-in for setup.py, the way you would: choosing files, installing, stopping,
an error, the home page, an update with its pictures, languages, a translation, the font, repairing and going back. It checks what
each page says and which call it makes. With --pictures it also saves a picture of the window alone on every page to
<work folder>\\pictures (the window opens on the desktop for that; without it, it opens outside the desktop).

No game data: the files are empty stand-ins. <work folder> is emptied first. Prints PASS/FAIL per check; exit 1 on any failure."""
import argparse
import ctypes
from pathlib import Path
import shutil
import sys
import threading
import time
import tkinter as tk
import types

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / "dev/psnova/release"))
sys.path.insert(0, str(REPO / "decrypt"))
import setup as S  # noqa: E402
import setup_languages as L  # noqa: E402
import setup_look as LOOK  # noqa: E402
import setup_news as N  # noqa: E402
import setup_ui as UI  # noqa: E402

options = argparse.ArgumentParser()
options.add_argument("work", type=Path)
options.add_argument("--pictures", action="store_true")
options.add_argument("--light", action="store_true")
options.add_argument("--dark", action="store_true")
options.add_argument("--scale", type=float)
options = options.parse_args()
work = options.work.resolve()
shutil.rmtree(work, ignore_errors=True)
(work / "pictures").mkdir(parents=True)
fails = 0
calls = []
go, end = threading.Event(), ["ok"]


def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what, flush=True)
    fails += not ok


# ---- stand-ins

shutil.copytree(REPO / "packs/PCSG00351/english/fonts", work / "localization/fonts")
notes = work / "news"
N.pack(REPO / "dev/psnova/release/news/0.3.0.json", REPO / "docs/media/0.3.0", notes)
base_status = {"enabled": True, "problem": "", "state": {"last_result": "release 7 is installed"}, "can_roll_back": False, "needs_files": True, "installed": False,
               "installed_version": "", "previous_version": "", "behind": False}
status = dict(base_status)
languages = {"use": "en", "list": [{"code": "en", "name": "English", "about": "Built by Setup from your game", "added": False},
                                   {"code": "original", "name": "Japanese", "about": "The game as it was released", "added": False}]}
memory, free = {}, [53 * 1024**3]
long_folder = [False]


class Files(UI.GameFiles):
    """The finder with stand-in files: what a name says is what the file is."""

    def add(self, paths, depth=4, seconds=30.0, careful=True):
        self.problems = []
        for path in paths:
            for file in [path] if path.is_file() else sorted(path.rglob("*")) if path.is_dir() else []:
                package = types.SimpleNamespace(path=file, form="pkg", embedded_license=False, label=file.name, role="base" if "base" in file.name else "update")
                if file.suffix == ".pkg":
                    self.founds.append(types.SimpleNamespace(package=package, explicit=True))
                elif file.suffix == ".rif":
                    self.licenses.append(types.SimpleNamespace(path=file, chosen=True))
                elif file.suffix == ".pup":
                    self.firmware = file
                elif careful:
                    self.problems.append(f"{file.name} is not one of the files setup needs.")
        return self


UI.GameFiles = Files
whole = [*S.STAGES, "finishing"]


def slow(say, step):
    say("Checking the game, update, firmware, and font...")
    for i, name in enumerate(whole[:7]):
        if name in S.LANES[0]:     # (the code, with the English text beside it)
            step([name, "english-text"], [s for s in whole[i + 1:] if s != "english-text"], None, True)
        else:
            step([name], whole[i + 1:], None, True)
        say(f"{name}: running")
    go.wait(20)
    go.clear()
    if end[0] == "error":
        raise S.SetupError("The game program could not be built (exit code 1).\n\nThe last lines of the log:\nclang: error: no space left on device")
    if S.STOP.is_set():
        raise S.Stopped()


class Backend(S.Backend):
    root, data, game_exe = work, work / "NovaData", work / "game.exe"
    windows_font = Path(r"C:\Windows\Fonts\segoeuib.ttf")
    remembered_inputs = staticmethod(lambda *a: dict(memory))
    free_space = staticmethod(lambda: free[0])
    folder_problem = staticmethod(lambda: S.folder_problem() if long_folder[0] else "")
    release_info = staticmethod(lambda: {"version": "0.3.0-beta", "release": 7})
    look_places = staticmethod(lambda: [(work / "downloads", 1)])
    update_status = staticmethod(lambda: dict(status))
    check_updates = staticmethod(lambda force=False: calls.append(("check", force)))
    languages = staticmethod(lambda: languages)
    installed_news = staticmethod(lambda: N.read(notes))
    update_news = staticmethod(lambda: N.from_text("0.4.0 Beta", "2027-01-20", "The item palette's right half works.\n- Sticks at 240 fps\n- A smaller download"))
    stop = staticmethod(lambda: (S.STOP.set(), go.set()))

    @staticmethod
    def install(options, say, step):
        S.STOP.clear()
        calls.append(("install", options))
        slow(say, step)
        status.update(installed=True, needs_files=False, installed_version="0.3.0-beta")

    @staticmethod
    def install_update(options, say, step):
        S.STOP.clear()
        calls.append(("update", options))
        for i, name in enumerate(("copy", "english-text", "finishing")):
            step([name], ("copy", "english-text", "finishing")[i + 1:])
        status.update(state={"last_result": "release 8 is installed"}, installed_version="0.4.0-beta", previous_version="0.3.0-beta", can_roll_back=True)

    @staticmethod
    def roll_back(say):
        calls.append(("roll back",))
        status.update(installed_version="0.3.0-beta", previous_version="0.4.0-beta")

    @staticmethod
    def export_report():
        return work / "Phantasy Star Nova support report 2026-12-26.zip"

    @staticmethod
    def look_at_translation(path, say):
        if path.suffix == ".7z":
            raise S.SetupError(f"{path.name} is a 7z file. Setup reads a ZIP, a folder or a .cpk file: extract it first, then choose the folder.")
        return L.Translation(path, [L.Part(L.ARCHIVES[1], path)], "Nova ENPatch v1.1.0", True, [])

    @staticmethod
    def forget_translation():
        calls.append(("forget",))

    @staticmethod
    def add_translation(found, name, english, say):
        calls.append(("add", name, english))
        languages["list"].insert(1, {"code": "en-arks", "name": name, "about": "Added by you: texts and menus", "added": True})
        languages["use"] = "en-arks"

    @staticmethod
    def remove_translation(code, say):
        calls.append(("remove", code))
        languages["list"] = [item for item in languages["list"] if item["code"] != code]
        languages["use"] = "en"

    @staticmethod
    def use_language(code, say):
        calls.append(("use", code))
        languages["use"] = code


# ---- looking at the window

page = None


def widgets(top=None):
    todo = [top or page.frame]
    while todo:
        widget = todo.pop()
        yield widget
        todo.extend(widget.winfo_children())


def words():
    """Everything the page says."""
    said = []
    for w in widgets():
        if isinstance(w, tk.Label):
            said.append(str(w.cget("text")))
        elif isinstance(w, LOOK.Button):
            said.append(w.text)
        elif isinstance(w, LOOK.Row):
            said += [w.name, w.about]
        elif isinstance(w, tk.Canvas):
            said += [w.itemcget(i, "text") for i in w.find_all() if w.type(i) == "text"]
        elif isinstance(w, tk.Text):
            said.append(w.get("1.0", "end"))
    return " | ".join(filter(None, said))


def press(text):
    for w in widgets():
        if (isinstance(w, LOOK.Button) and w.text == text) or (isinstance(w, LOOK.Row) and w.name == text):
            w.invoke()
            return
    check(False, f"there is no {text!r} on the page {page.page!r}: {words()[:400]}")


def enabled(text):
    return next(w.enabled for w in widgets() if isinstance(w, LOOK.Button) and w.text == text)


def fits(name):
    """Every text of the page is inside the window and none is cut or covers another one."""
    page.window.update_idletasks()
    wide, tall = page.window.winfo_width(), page.window.winfo_height()
    boxes = []
    for w in widgets():
        if isinstance(w, LOOK.Scroll) or str(w.cget("image") if isinstance(w, tk.Label) else "") or not w.winfo_ismapped() or any(isinstance(p, LOOK.Scroll) for p in parents(w)):
            continue
        if isinstance(w, (tk.Label, LOOK.Button, LOOK.Row, tk.Entry)):
            x, y = w.winfo_rootx() - page.window.winfo_rootx(), w.winfo_rooty() - page.window.winfo_rooty()
            boxes.append((x, y, x + w.winfo_width(), y + w.winfo_height(), getattr(w, "text", None) or getattr(w, "name", None) or str(w.cget("text") if isinstance(w, tk.Label) else "entry")))
    out = [b for b in boxes if b[0] < 0 or b[1] < 0 or b[2] > wide or b[3] > tall]
    over = [(a[4][:30], b[4][:30]) for i, a in enumerate(boxes) for b in boxes[i + 1:] if min(a[2], b[2]) - max(a[0], b[0]) > 2 and min(a[3], b[3]) - max(a[1], b[1]) > 2]
    check(not out and not over, f"    {name}: everything fits" + (f" OUT {out}" if out else "") + (f" OVER {over}" if over else ""))


def parents(widget):
    while widget is not page.frame and widget is not None:
        widget = widget.master
        yield widget


def picture(name):
    fits(name)
    if not options.pictures:
        return
    from PIL import Image
    w = page.window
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
    Image.frombuffer("RGB", (width, height), data, "raw", "BGRX", 0, 1).save(work / "pictures" / f"{name}.png")


def until(what, seconds=8):
    """Let the window run until `what()`."""
    stop = time.monotonic() + seconds
    while time.monotonic() < stop:
        page.window.update()
        if what():
            page.window.update()
            return True
        time.sleep(0.02)
    check(False, f"waited too long on the page {page.page!r}: {words()[:300]}")
    return False


def on(name):
    return until(lambda: page.page == name and not page.looking)


def files(folder, *names):
    for name in names:
        (work / folder).mkdir(exist_ok=True)
        (work / folder / name).write_bytes(b"x")
    return work / folder


# ---- the walk through

def walk():
    on("files")
    check("Choose your game files" in words() and "Get it from Sony" in words() and not enabled("Install"), "first start: the page for the game files, Install is off")
    check(calls == [("check", False)] or until(lambda: ("check", False) in calls), "updates are asked for in the background")
    picture("1 first start")
    page.dropped([files("game", "nova-base.pkg", "nova-update.pkg", "readme.txt")])
    until(lambda: page.found["game"] and not page.looking)
    check("nova-base.pkg" in words() and "This PKG needs its work.bin or .rif file" in words() and "Still needed: the license and the Vita firmware" in words() and "readme.txt is not one" in words() and not enabled("Install"),
          "a folder dropped on it: the game is found, what is missing is named")
    picture("2 license and firmware missing")
    page.add_files([files("more", "work.rif", "PSVUPDAT.pup")])
    until(lambda: not page.found["missing"] and not page.looking)
    check(enabled("Install"), "everything is there: Install is on")
    free[0] = 6 * 1024**3
    page.show_files()
    check("14 GB needed, only 6 GB free on this drive" in words(), "too little space is said before the start")
    free[0] = 53 * 1024**3
    long_folder[0], short = True, S.LONGEST_FOLDER
    S.LONGEST_FOLDER = 10
    page.show_files()
    check(not enabled("Install") and "path is too long for Windows" in words() and "open Setup there." in words(), "a folder with too long a path: it says to move it, and Install is off")
    picture("2b folder too long")
    long_folder[0], S.LONGEST_FOLDER = False, short
    page.show_files()
    check(enabled("Install"), "and on again in a short one")
    picture("3 ready to install")

    press("Install")
    until(lambda: page.job["progress"] and page.job["progress"].step == "build")
    chosen = calls[-1][1]
    check(chosen.game.name == "nova-base.pkg" and chosen.update.name == "nova-update.pkg" and chosen.license.name == "work.rif" and chosen.firmware.name == "PSVUPDAT.pup"
          and chosen.font is None, "Install hands over what was found")
    # (a build that is as far as its step says: the clock of the finished steps moves on)
    progress = page.job["progress"]
    progress.work = progress.spent = 213
    progress.began = dict.fromkeys(progress.began, progress.clock() - 60)
    until(lambda: page.shown > 15)
    check("%" in words() and "min left" in words() and "Building the game program" in words(), f"the build page: {words()[:120]}")
    page.show_work()
    picture("4 building")
    press("Show details")
    check("recompile: running" in words() and "Hide details" in words(), "Show details: the lines of the log")
    picture("5 building, details")
    press("Hide details")
    press("Stop")
    check(page.page == "tell" and "Stop for now?" in words(), "Stop asks first")
    picture("6 stop")
    press("Keep going")
    check(page.page == "work", "Keep going: back to the build")
    page.close()
    check(page.page == "closing" and page.window.winfo_exists(), "closing the window while it builds asks too")
    press("Keep going")
    press("Stop")
    press("Stop")
    on("files")
    check("Stopped." in words() and enabled("Install"), "stopped: back at the start, and it says that nothing is lost")
    picture("7 stopped")

    end[0] = "error"
    press("Install")
    until(lambda: page.job["progress"] and page.job["progress"].step == "build")
    go.set()
    on("problem")
    check("no space left on device" in words() and "Try again" in words() and "Save a support report" in words() and "Free some space" in words(), "an error: what happened, and what to do")
    picture("8 problem")
    press("Show details")
    check("recompile: running" in words(), "    with the log")
    press("Hide details")
    press("Save a support report")
    until(lambda: page.page == "tell")
    check("nothing was sent" in words(), "the support report says where it is")
    picture("9 support report")
    press("Back")

    end[0] = "ok"
    on("files")
    press("Install")
    until(lambda: page.job["progress"] and page.job["progress"].step == "build")
    go.set()
    on("home")
    check("The game is ready." in words() and "Play" in words() and "Version 0.3.0 Beta" in words(), "installed: the home page, ready to play")
    picture("10 home, ready")
    page.show_home()
    check("You have the newest version." in words(), "    and later it says the version is the newest")

    press("What's new")
    check("0.3.0 Beta" in words() and any(isinstance(w, LOOK.Scroll) for w in widgets()) and page.page == "news", "what's new, with pictures")
    picture("11 what's new")
    scroll = next(w for w in widgets() if isinstance(w, LOOK.Scroll))
    page.window.event_generate("<Next>")
    page.window.update()
    check(scroll.view.yview()[0] > 0, "    it scrolls")
    picture("12 what's new, scrolled")
    press("Back")

    press("Languages")
    picture("13 languages")
    page.read_translation(work / "nova.7z")
    on("problem")
    check("7z file" in words() and "extract it first" in words(), "a translation it cannot read: why")
    picture("14 translation problem")
    press("Back")
    on("languages")
    page.dropped([work / "Nova_ENPatch-v1.1.0.zip"])
    on("translation")
    check("It has texts and menus." in words(), "a translation dropped on the page: what it holds")
    picture("15 add a translation")
    press("It is in another language")
    press("It is in English")
    entry = next(w for w in widgets() if isinstance(w, tk.Entry))
    check(entry.get() == "Nova ENPatch v1.1.0", "    the name stays while you choose the language")
    entry.delete(0, "end")
    entry.insert(0, "Arks-Layer English")
    press("Add")
    on("languages")
    check(("add", "Arks-Layer English", True) in calls and "Added by you" in words(), "added under the name you gave it")
    picture("16 languages, one added")
    press("Japanese")
    until(lambda: page.page == "languages" and languages["use"] == "original")
    press("Remove")
    check("Remove Arks-Layer English?" in words(), "removing asks first")
    press("Remove")
    on("languages")
    check(calls[-1] == ("remove", "en-arks") and "Added by you" not in words(), "removed")
    press("Back")

    press("Text font")
    press("Segoe UI")
    check("Use it in the game" in words() and "about 5 minutes" in words(), "another font: it says how long that takes")
    picture("17 font")
    press("Cancel")
    check(page.page == "home" and page.font is None, "    Cancel keeps the font")
    press("Add-ons and game files")
    on("files")
    check(enabled("Install again") and "Not needed" not in words(), "add-ons and game files, from the home page")
    page.files = Files("")
    page.found = page.snapshot()
    page.show_files()
    check("Not needed: the installed game has it" in words() and enabled("Install again"), "    without the files, the installed game stands in")
    picture("18 game files, installed")
    press("Back")

    status["state"] = {"available": {"version": "0.4.0-beta", "release": 8, "download_bytes": 12_300_000, "rebuild": "full"}}
    status.update(can_roll_back=True, previous_version="0.2.0-beta")
    page.refresh(then=page.show_home)
    until(lambda: "0.4.0 Beta is ready" in words())
    check("12.3 MB to download, then 1 to 20 minutes to build it" in words(), "an update: its size and time")
    picture("19 home, an update")
    press("See what's new")
    on("news")
    check("Sticks at 240 fps" in words() and "Update" in words(), "    its notes before you install it")
    picture("20 update notes")
    press("Update")
    until(lambda: page.page == "home" and "up to date" in words())
    check("Version 0.4.0 Beta" in words(), "    installed")
    press("Go back to an earlier version")
    check("Go back to 0.3.0 Beta?" in words(), "going back names the version")
    picture("21 go back")
    press("Go back")
    until(lambda: page.page == "home" and ("roll back",) in calls)
    status["behind"] = True
    page.refresh(then=page.show_home)
    until(lambda: "This Setup is newer than your installed game" in words())
    picture("22 home, newer Setup")
    press("Update the game")
    until(lambda: page.job and page.job["progress"] and page.job["progress"].step == "build")
    check(calls[-1][0] == "install" and calls[-1][1].game is None, "a newer Setup over the old folder: one button, no files asked for")
    page.close()
    press("Stop and close")
    end_by, there = time.monotonic() + 5, True
    while there and time.monotonic() < end_by:
        try:
            page.window.update()
            there = page.window.winfo_exists()
        except tk.TclError:
            there = False
        time.sleep(0.02)
    check(not there and page.job is None, "Stop and close: the window closes after the work has ended")


def start(window):
    global page
    page = window
    window.window.geometry("+40+20" if options.pictures else "+-6000+100")
    try:
        walk()
    except Exception:   # noqa: BLE001
        import traceback
        traceback.print_exc()
        check(False, "the walk ended early")
        try:
            page.window.destroy()
        except tk.TclError:
            pass


# Stop with real programs: a tool, and one that the tool started
pids = work / "pids.txt"
tool = f"import os,subprocess,sys,time; c=subprocess.Popen([sys.executable,'-c','import time; time.sleep(60)']); open(r'{pids}','w').write(f'{{os.getpid()}} {{c.pid}}'); time.sleep(60)"


def alive(pid):
    handle = ctypes.windll.kernel32.OpenProcess(0x1000, False, pid)
    code = ctypes.c_ulong()
    known = handle and ctypes.windll.kernel32.GetExitCodeProcess(ctypes.c_void_p(handle), ctypes.byref(code))
    ctypes.windll.kernel32.CloseHandle(ctypes.c_void_p(handle))
    return bool(known) and code.value == 259


def stop_when_started():
    while not (pids.is_file() and len(pids.read_text().split()) == 2):
        time.sleep(0.05)
    running.extend(int(pid) for pid in pids.read_text().split())
    check(all(map(alive, running)), "a tool and its own tool are running")
    S.stop()


running = []
S.STOP.clear()
threading.Thread(target=stop_when_started, daemon=True).start()
try:
    S.run_logged(work / "tool.log", [sys.executable, "-c", tool], None, work)
    check(False, "Stop ends a running tool")
except S.Stopped:
    time.sleep(0.3)
    check(not any(map(alive, running)), "Stop ends both")
S.STOP.clear()

if options.light or options.dark:
    LOOK.windows_is_light = lambda: options.light
if options.scale:
    fpixels = tk.Tk.winfo_fpixels
    tk.Tk.winfo_fpixels = lambda self, n: 96 * options.scale
UI.show(Backend, ready=start)
print("ALL PASS" if not fails else f"{fails} FAILED")
sys.exit(fails != 0)
