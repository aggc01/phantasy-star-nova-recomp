"""The Setup window: installing the game, updating it, its patch notes and its languages.

One window with one page at a time, and one thing to do next on each: the page for the game files, the build with its progress,
the home page of an installed game, and what opens from there. How it looks is in setup_look.py; what it does is in setup.py,
which it reaches only through the backend it is given. Everything slow runs on another thread; `poll` brings its news back.
"""

from argparse import Namespace
import json
import os
from pathlib import Path
from queue import Empty, Queue
import subprocess
import threading
import time
import tkinter as tk
from tkinter import filedialog, messagebox
import traceback
import webbrowser

import setup_look as look_at
from setup_look import C, Button, Row, Scroll
from setup_sources import GameFiles

ISSUES = "https://github.com/aggc01/phantasy-star-nova-recomp/issues"
ARKS_LAYER = "https://arks-layer.com/nova.php"
MARGIN, WIDE = 44, look_at.WINDOW[0] - 2 * 44
REBUILD_TIME = {"none": "", "full": "1 to 20 minutes", "english-text": "a few minutes", "english-movies": "about 5 minutes",
                "english-text+english-movies": "about 5 minutes"}

# The steps of a build: what the window calls them, and about how many seconds each takes with the PC to itself (measured on
# 8 cores; a whole install 9 minutes). BuildProgress corrects them for the PC it runs on.
STEPS = {
    "copy": ("Copying what is ready", 130), "firmware": ("Reading the Vita firmware", 4),
    "base": ("Reading the game", 20), "update": ("Reading the update", 2), "import": ("Putting them together", 2),
    "analyze": ("Reading the game's code", 80), "recompile": ("Translating the code for your PC", 45),
    "build": ("Building the game program", 150), "english-text": ("Making the English text", 59),
    "english-movies": ("Making the English movie subtitles", 170), "finishing": ("Finishing", 20),
}
LANES = (("analyze", "recompile", "build"), ("english-text", "english-movies"))   # (setup.py's: side by side when the PC has the memory)
BESIDE = {"analyze": 118, "recompile": 67, "build": 193, "english-movies": 357}   # the same with both going on (an install of 8 minutes)
# What the list on the build page shows.
PHASES = (("Read your files", ("copy", "firmware", "base", "update", "import")), ("Read the game's code", ("analyze",)),
          ("Translate the code for your PC", ("recompile",)), ("Build the game program", ("build",)),
          ("English text", ("english-text",)), ("English movie subtitles", ("english-movies",)), ("Finish", ("finishing",)))


class BuildProgress:
    """How far a build is and how long it still takes, as estimates. The tools a step runs do not say how far they are, so a step counts for the time it
    usually takes: finished steps in full, the running one by its elapsed time, slowing down near its end and never
    reaching it early. The pace so far corrects for a faster or slower PC. The percent never goes back; the time left may
    grow when a PC turns out slower."""

    TRUST = 200    # the usual pace counts as this many seconds already seen, so the first short steps (reading and writing
                   # files) do not decide it alone; it fades out as longer steps finish. In a short build, a tenth of its time

    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.step, self.later = None, []                    # the (first) running step, the ones still to come
        self.began = {}                                     # {running step: when it began}
        self.together = False                               # whether the code's steps and the English ones run side by side
        self.work = self.spent = 0.0                        # usual and real seconds of the finished steps
        self.shown = 0.0
        self.planned = []                                   # every step it has had or will have
        self.seconds = {}                                   # the usual seconds of the steps this build is quicker with (setup.shorter_steps)

    def usual(self, step):
        both = self.together and all(any(s in self.planned for s in lane) for lane in LANES)
        return self.seconds.get(step, BESIDE.get(step, STEPS[step][1]) if both else STEPS[step][1])

    def start(self, steps, later, seconds=None, together=False):
        """What is being done now (one step, or one of the code and one of the English) and what is still to come."""
        self.seconds, self.together = seconds or self.seconds, together
        now = self.clock()
        for step in [s for s in self.began if s not in steps]:
            self.work += self.usual(step)
            self.spent += now - self.began.pop(step)
        for step in steps:
            self.began.setdefault(step, now)
        self.step, self.later = min(steps, key=list(STEPS).index), list(later)
        self.planned += [s for s in (*steps, *later) if s not in self.planned]
        self.trust = min(self.TRUST, self.length({s: self.usual(s) for s in self.planned}) / 10)

    def length(self, seconds):
        """How long the steps of {step: seconds} take: one after another, but the two lanes side by side as long as the longer one."""
        if not self.together:
            return sum(seconds.values())
        lanes = [sum(seconds.get(s, 0) for s in lane) for lane in LANES]
        return sum(seconds.values()) - sum(lanes) + max(lanes)

    def pace(self):
        """How much longer than usual this PC takes (2.0: twice as long). A step running over its time counts at once."""
        trust = max(self.trust - 0.7 * self.work, 1)
        now = self.clock()
        running = [(self.spent + now - began + trust) / (self.work + self.usual(step) + trust) for step, began in self.began.items()]
        return min(max((self.spent + trust) / (self.work + trust), 0.25, *running), 10.0)

    def measured(self):
        """Whether the pace says something about this PC yet: a long step has finished, or runs over its usual time."""
        return self.work >= self.trust or self.pace() > 1.1

    def part(self, step):
        """How much of a running step is done, 0 to 1."""
        part = (self.clock() - self.began[step]) / (self.usual(step) * self.pace())
        return part if part <= 0.8 else 1 - 0.2 / (1 + 5 * (part - 0.8))   # (the same speed at 0.8, then ever slower)

    def left(self):
        """The usual seconds of what is still to be done."""
        return self.length({**{s: self.usual(s) for s in self.later}, **{s: self.usual(s) * (1 - self.part(s)) for s in self.began}})

    def percent(self):
        if not self.step:
            return 0.0
        total = self.length({s: self.usual(s) for s in self.planned})
        self.shown = max(self.shown, min(100 * (1 - self.left() / total), 99.0))
        return self.shown

    def seconds_left(self):
        return self.pace() * self.left()

    def time_left(self):
        """In words, and no finer than the estimate is: to 5 minutes, to 1 minute under ten. "Usually" until this PC's own
        pace is known."""
        minutes = self.seconds_left() / 60
        about = "about" if self.measured() else "usually about"
        if minutes < 1:
            return "less than a minute left"
        minutes = max(round(minutes), 1) if minutes < 10 else 5 * round(minutes / 5)
        hours, rest = divmod(minutes, 60)
        words = f"{hours} h {rest} min" if hours and rest else f"{hours} h" if hours else f"{minutes} min"
        return f"{about} {words} left"

    def phases(self):
        """[(name, "done", "now" or "todo")] for the parts this build has, as the window lists them."""
        return [(name, "now" if any(s in self.began for s in steps) else "todo" if any(s in self.later for s in steps) else "done")
                for name, steps in PHASES if any(s in self.planned for s in steps)]


def megabytes(count):
    return f"{count / 1e6:.1f} MB" if count < 1e9 else f"{count / 1e9:.2f} GB"


def report_dialog(path, error=None):
    """The message box the game launcher's 'Create a support report' button ends in (no console, no setup window)."""
    window = tk.Tk()
    window.withdraw()
    if path:
        messagebox.showinfo("Support report saved", f"Your support report was saved here:\n\n{path}\n\nIt holds no saves, game files, "
                            "licenses or file paths. Nothing was sent: share the file yourself if you want help.", parent=window)
    else:
        messagebox.showerror("Support report", f"The report could not be created.\n\n{error}", parent=window)
    window.destroy()


def remembered_paths(backend, data):
    """{field: path} remembered from the last setup that started (NovaData\\setup-inputs.json)."""
    try:
        return backend.remembered_inputs()
    except AttributeError:   # (a backend without the helper: read the file directly)
        try:
            record = json.loads((Path(data) / "setup-inputs.json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {}
        return {k: v.strip() for k, v in record.items() if isinstance(v, str) and v.strip()} if isinstance(record, dict) else {}


def files_needed(backend):
    """Whether an install needs the game files, or can take the game from the installed build."""
    try:
        return backend.update_status().get("needs_files", True)
    except Exception:   # (a damaged state file must not stop the window)
        return True


def gone_note(memory):
    """A line about files of the last setup that are not where they were, or ""."""
    names = {"game": "the game", "update": "the update", "license": "the license", "firmware": "the firmware"}

    def there(path):
        try:
            return Path(path).exists()
        except OSError:
            return False

    gone = [name for key, name in names.items() if memory.get(key) and not there(memory[key])]
    if not gone:
        return ""
    words = gone[0] if len(gone) == 1 else ", ".join(gone[:-1]) + " and " + gone[-1]
    return f"From your last setup, {words} {'is' if len(gone) == 1 else 'are'} not in the same place any more."


def advice(text, building):
    """What to do about an error, as steps."""
    low, steps = text.lower(), []
    if building:
        if "space" in low or "winerror 112" in low:
            steps.append("Free some space on the drive this folder is on. An install needs 14 GB.")
        if any(sign in low for sign in ("denied", "winerror 5]", "winerror 32]", "being used", "quarantine", "virus")):
            steps.append("Open Windows Security, or your antivirus, and allow this folder. Some of them stop programs that were just built.")
        if "memory" in low:
            steps.append("Close other programs, so that more memory is free.")
    steps.append("Press Try again. It goes on from the last finished step." if building else "Press Try again when that is done.")
    steps.append("If it happens again, save a support report and attach it to a new issue on GitHub.")
    return steps


def reason(text):
    """The lines of an error that the window shows. Of a program's traceback that is the last line, which says what went wrong."""
    lines = text.strip().splitlines() or ["No reason was given."]
    trace = next((i for i, line in enumerate(lines) if line.startswith(("Traceback (", '  File "'))), None)
    if trace is not None:
        lines = lines[:trace] + lines[-1:]
    return "\n".join(lines[:7])[:760]


def version_words(version):
    """0.3.0-beta: 0.3.0 Beta."""
    number, dash, rest = str(version).partition("-")
    return f"{number} {rest.replace('-', ' ').title()}".strip() if dash else number


def update_card(status):
    """What the home page says about updates: (kind, title, text). kind: "update" (one is there), "behind" (this Setup is newer
    than the installed game), "newest", "off" or "problem"."""
    if status.get("behind"):
        return "behind", "This Setup is newer than your installed game", "Bring the game up to date. Your saves and settings stay as they are."
    if not status["enabled"]:
        return "off", "", "Update checks are off in this release."
    state = status["state"]
    plan = state.get("available")
    if plan:
        size, rebuild = megabytes(plan["download_bytes"]), REBUILD_TIME.get(plan["rebuild"], "")
        return "update", f"{version_words(plan['version'])} is ready", (f"{size} to download" + (f", then {rebuild} to build it" if rebuild else "")
                                                                       + ".")
    if state.get("last_error"):
        return "problem", "", state["last_error"]
    return ("newest", "", "You have the newest version.") if state.get("last_result") else ("newest", "", "Updates have not been checked yet.")


class Window:
    """The window. `page` is the name of the page it shows."""

    def __init__(self, backend, window):
        self.backend, self.window = backend, window
        C.use(look_at.windows_is_light())
        self.look = look_at.Look(window, look_at.fonts_folder(backend.root))
        self.motion = look_at.wants_motion()
        self.messages = Queue()
        self.page, self.frame, self.horizons = "", None, {}
        self.status, self.notice = None, ""
        self.job = None                         # the running work: see `work`
        self.memory = remembered_paths(backend, backend.data)
        font = self.memory.get("font")
        self.font = Path(font) if font and Path(font).is_file() else None
        self.files = GameFiles(backend.firmware_sha256)
        self.found = self.snapshot()
        self.looks, self.looking, self.looked = [], False, False        # lists of paths to look through; one thread does it
        self.closing = False
        window.title("Phantasy Star Nova Setup")
        window.geometry(f"{self.look(look_at.WINDOW[0])}x{self.look(look_at.WINDOW[1])}")
        window.resizable(False, False)
        look_at.window_icon(window)
        look_at.title_bar(window)
        look_at.keyboard_ring(window)
        look_at.accept_drops(window, self.dropped)
        window.protocol("WM_DELETE_WINDOW", self.close)
        window.bind("<Escape>", lambda _e: self.escape())
        self.show_waiting()
        window.after(100, self.poll)
        self.refresh(then=self.first_page, check=True)

    # ---- pieces every page is made of

    def begin_page(self, name, top=0, share=0.0, glow=0.6, star=None, back=None, title=""):
        """An empty page. `top`: the height of the picture along it, else a plain line with a way back and a title."""
        if self.frame:
            self.frame.destroy()
        self.page, self.back = name, back
        self.frame = tk.Frame(self.window, bg=C.ground)
        self.frame.place(x=0, y=0, relwidth=1, relheight=1)
        look = self.look
        if top:
            self.top = tk.Canvas(self.frame, width=look(look_at.WINDOW[0]), height=look(top), bg=C.ground, highlightthickness=0, bd=0)
            self.top.place(x=0, y=0)
            self.sky = self.horizon(top).render(share, glow, star)
            self.sky = look_at.ImageTk.PhotoImage(self.sky, master=self.window)
            self.top.create_image(0, 0, image=self.sky, anchor="nw")
            self.y = top
        else:
            if back:
                self.put(Button(self.frame, look, "Back", back, kind="quiet", icon="left", align="left", height=32), MARGIN - 6, 20)
            self.text(title, MARGIN, 56, 28, display=True)
            self.y = 106

    def horizon(self, height):
        if height not in self.horizons:
            self.horizons[height] = look_at.Horizon(self.look(look_at.WINDOW[0]), self.look(height), self.look.scale)
        return self.horizons[height]

    def put(self, widget, x, y, anchor="nw", parent=None):
        widget.place(x=self.look(x), y=self.look(y), anchor=anchor)
        return widget

    def text(self, text, x, y, size=15, colour=None, display=False, wrap=None, parent=None, anchor="nw"):
        parent = parent or self.frame
        label = tk.Label(parent, text=text, font=self.look.font(size, display), fg=colour or C.text, bg=parent["bg"], bd=0, padx=0, pady=0,
                         justify="left", anchor="w", wraplength=self.look(wrap) if wrap else 0)
        return self.put(label, x, y, anchor)

    def box(self, y, height, rim=None):
        """A panel across the page."""
        look = self.look
        box = tk.Canvas(self.frame, width=look(WIDE), height=look(height), bg=C.panel, highlightthickness=0, bd=0)
        box.create_image(0, 0, image=look.panel(look(WIDE), look(height), C.panel, rim or C.line, C.ground), anchor="nw")
        return self.put(box, MARGIN, y)

    def words(self, x, y, text, size, colour=None, display=False):
        """Text on the picture."""
        return self.top.create_text(self.look(x), self.look(y), text=text, font=self.look.font(size, display), fill=colour or C.text, anchor="nw")

    def bottom(self, *buttons, quiet=()):
        """The bar along the bottom. `buttons`: (text, command, kind), from the right; `quiet`: (text, command), from the left. Returns
        them by their text."""
        look, wide = self.look, look_at.WINDOW[0]
        bar = tk.Frame(self.frame, bg=C.panel, width=look(wide), height=look(72))
        bar.place(x=0, rely=1.0, anchor="sw")
        tk.Frame(bar, bg=C.line, width=look(wide), height=1).place(x=0, y=0)
        made, x = {}, wide - MARGIN
        for text, command, kind in buttons:
            made[text] = self.put(Button(bar, look, text, command, kind=kind, back=C.panel, height=42), x, 15, "ne")
            x -= made[text].wide / look.scale + 12
        x = MARGIN - 4
        for text, command in quiet:
            made[text] = self.put(Button(bar, look, text, command, kind="quiet", back=C.panel, size=14), x, 16)
            x += made[text].wide / look.scale + 18
        self.bar = bar
        return made

    def escape(self):
        if self.back:
            self.back()

    def focus(self, widget):
        """The keyboard starts at the one thing to do (the ring shows only once a key was pressed)."""
        widget.focus_set()

    # ---- waiting, questions, messages

    def show_waiting(self):
        self.begin_page("waiting", top=212, share=0.5, glow=0.35)
        self.words(MARGIN, 44, "Phantasy Star Nova", 40, display=True)
        self.text("Looking at what is installed…", MARGIN, 236, 16, C.soft)

    def tell(self, title, text, *buttons, back=None):
        """A page that says one thing. `buttons` as in `bottom`."""
        self.begin_page("tell", title=title, back=back)
        self.text(text, MARGIN, self.y + 4, 16, C.soft, wrap=640)
        made = self.bottom(*buttons)
        if buttons:
            self.focus(made[buttons[0][0]])

    # ---- work on another thread

    def refresh(self, then=None, check=False):
        """Read what is installed again (no network), then `then()`. `check`: also ask for updates, once a day at most."""
        def look():
            try:
                status = self.backend.update_status()
            except Exception as error:   # noqa: BLE001 -- (a damaged state file must not stop the window)
                status = {"enabled": False, "state": {}, "can_roll_back": False, "installed": self.backend.game_exe.is_file(), "needs_files": True,
                          "behind": False, "installed_version": "", "previous_version": "", "unreadable": str(error)}
            self.messages.put(("status", (status, then)))
            if check:
                try:
                    self.backend.check_updates(force=False)
                    self.messages.put(("status", (self.backend.update_status(), None)))
                except Exception:   # noqa: BLE001
                    pass
        threading.Thread(target=look, daemon=True).start()

    def work(self, title, function, then, again=None, building=False, back=None):
        """Run `function(say, step)` on a worker thread behind the build page (`building`) or a page that waits. `then(result)` comes
        after it; an error opens the page for problems, where `again` is Try again and `back` the way out."""
        if self.job:
            return
        self.job = {"title": title, "then": then, "again": again, "building": building, "back": back or self.first_page, "log": [], "progress": None,
                    "stopping": False, "details": False}
        messages = self.messages

        def run():
            try:
                messages.put(("done", function(lambda text: messages.put(("say", str(text))), lambda *step: messages.put(("step", step)))))
            except self.backend.stopped:
                messages.put(("stopped", None))
            except (self.backend.setup_error, OSError, RuntimeError) as error:
                messages.put(("failed", str(error)))
            except Exception:   # noqa: BLE001
                messages.put(("failed", traceback.format_exc()))
        self.show_work()
        threading.Thread(target=run, daemon=True).start()

    def poll(self):
        try:
            while True:
                kind, value = self.messages.get_nowait()
                if kind == "status":
                    self.status, then = value
                    if then:
                        then()
                    elif self.page == "home":
                        self.show_home()
                elif kind == "found":
                    self.looking, self.looked = False, True
                    self.found = value
                    self.look_through()
                    if self.page == "files":
                        self.show_files()
                elif kind == "news":
                    if self.page == "waiting-news":
                        self.show_news(value, update=True)
                elif kind == "say":
                    self.job["log"].append(value)
                    self.said()
                elif kind == "step":
                    if self.job["progress"] is None:
                        self.job["progress"] = BuildProgress()
                    self.job["progress"].start(*value)
                    if self.page == "work":
                        self.show_work()
                else:
                    self.ended(kind, value)
        except Empty:
            pass
        if self.closing and not self.job:
            self.window.destroy()
            return
        if self.page == "work":
            self.move()
        self.window.after(100, self.poll)

    def ended(self, kind, value):
        job, self.job = self.job, None
        if self.closing:            # (`poll` closes the window now that nothing runs any more)
            return
        if kind == "done":
            job["then"](value)
        elif kind == "stopped":
            self.notice = "Stopped. What was finished is kept: the next start goes on from there."
            self.refresh(then=job["back"])
        else:
            self.refresh()
            self.show_problem(job, value)

    def stop(self):
        self.job["stopping"] = True
        self.backend.stop()
        self.show_work()

    def close(self):
        if not self.job:
            self.window.destroy()
            return
        if self.page == "closing":
            return

        def leave():
            self.closing = True
            self.stop()
        self.tell("Stop and close Setup?", "What is finished so far is kept. Start Setup again to go on from there.",
                  ("Stop and close", leave, "main"), ("Keep going", self.show_work, "side"))
        self.page = "closing"

    # ---- the build page (also the page of shorter work)

    def show_work(self):
        job, look = self.job, self.look
        if not job:
            return
        progress = job["progress"]
        self.begin_page("work", top=228, share=(progress.percent() / 100) if progress else 0.0, glow=1.0)
        self.shown = progress.percent() if progress else 0.0
        self.big = self.words(MARGIN, 30, "", 76 if progress else 36, display=True)
        self.left = self.words(MARGIN + 2, 122 if progress else 80, "", 17, C.soft)
        self.icons, self.turn, self.log = [], 0, None
        if job["building"] or progress:
            made = self.bottom(("Stopping…" if job["stopping"] else "Stop", self.ask_stop, "side"),
                               quiet=((("Hide details" if job["details"] else "Show details"), self.details),))
            made["Stopping…" if job["stopping"] else "Stop"].set(enabled=not job["stopping"])
        if job["details"]:
            self.show_log(job["log"], self.y + 16, look_at.WINDOW[1] - 72 - 16)
        elif progress:
            self.text(STEPS[progress.step][0], MARGIN, self.y + 12, 24, display=True)
            phases = progress.phases()
            tall = 32
            box = self.box(self.y + 50, len(phases) * tall + 6)
            for i, (name, state) in enumerate(phases):
                y, back = 3 + i * tall, C.panel
                if state == "now":
                    back = look_at.mix(C.panel, C.accent, .14)
                    self.put(tk.Frame(box, bg=back, width=look(WIDE) - 2, height=look(tall)), 0, y).place(x=1)
                icon = tk.Label(box, bg=back, bd=0, image=look.icon(state, C.accent if state != "todo" else C.faint, back, 18))
                self.put(icon, 18, y + tall / 2, "w")
                label = self.text(name, 50, y + tall / 2, 15, {"done": C.soft, "now": C.text, "todo": C.faint}[state], parent=box, anchor="w")
                label.configure(bg=back)
                if state == "now":
                    self.icons.append(icon)
                    self.icon_back = back
            self.text("You can keep using your PC. If you stop or close Setup, the next start goes on from the last finished step.", MARGIN,
                      self.y + 50 + len(phases) * tall + 20, 14, C.soft)
        else:
            self.latest = self.text(job["log"][-1] if job["log"] else "", MARGIN, self.y + 18, 15, C.soft, wrap=WIDE)
        self.move()

    def move(self):
        """What changes while the work goes on: the star, the percent, the time left."""
        job = self.job
        progress = job["progress"] if job else None
        if job and not progress:
            self.top.itemconfigure(self.big, text="Stopping…" if job["stopping"] else job["title"])
        elif job:
            percent = progress.percent()
            self.top.itemconfigure(self.big, text=f"{int(percent)}%")
            left = "Stopping…" if job["stopping"] else progress.time_left()
            self.top.itemconfigure(self.left, text=left[0].upper() + left[1:])
            if abs(percent - self.shown) >= 0.12:
                self.shown = percent
                self.sky.paste(self.horizon(228).render(percent / 100, 1.0))
        if self.motion and self.icons:
            self.turn = (self.turn + 24) % 360
            for icon in self.icons:
                icon.configure(image=self.look.icon("now", C.accent, self.icon_back, 18, self.turn))

    def said(self):
        if self.page != "work":
            return
        if self.log:
            self.log.configure(state="normal")
            self.log.insert("end", self.job["log"][-1] + "\n")
            self.log.see("end")
            self.log.configure(state="disabled")
        elif not self.job["progress"]:
            self.latest.configure(text=self.job["log"][-1])

    def details(self):
        self.job["details"] = not self.job["details"]
        self.show_work()

    def show_log(self, lines, top, bottom, parent=None):
        area = tk.Frame(self.frame, bg=C.panel, highlightthickness=1, highlightbackground=C.line)
        self.put(area, MARGIN, top)
        area.configure(width=self.look(WIDE), height=self.look(bottom - top))
        area.pack_propagate(False)
        self.log = tk.Text(area, wrap="word", bg=C.panel, fg=C.soft, bd=0, relief="flat", highlightthickness=0, font=self.look.font(13), padx=self.look(12),
                           pady=self.look(10), selectbackground=C.accent, selectforeground=C.ink, cursor="arrow")
        bar = look_at.ttk.Scrollbar(area, command=self.log.yview, style="Nova.Vertical.TScrollbar")
        self.log.configure(yscrollcommand=bar.set)
        bar.pack(side="right", fill="y")
        self.log.pack(side="left", fill="both", expand=True)
        self.log.insert("end", "\n".join(lines) + ("\n" if lines else ""))
        self.log.see("end")
        self.log.configure(state="disabled")

    def ask_stop(self):
        def leave():
            if self.job:
                self.stop()
        self.tell("Stop for now?", "What is finished so far is kept. The next start goes on from there.",
                  ("Stop", leave, "main"), ("Keep going", self.show_work, "side"), back=self.show_work)

    # ---- when something went wrong

    def show_problem(self, job, text, details=False):
        progress = job["progress"]
        share = progress.shown / 100 if progress else 0.5
        self.begin_page("problem", top=150, share=share, glow=0.25, star=C.wrong, back=job["back"])
        self.words(MARGIN, 34, "Setup could not finish" if job["building"] else "That did not work", 36, display=True)
        if progress:
            self.words(MARGIN + 2, 84, f"It stopped at {int(progress.shown)}%: {STEPS[progress.step][0].lower()}.", 15, C.soft)
        if details:
            self.show_log([*job["log"], "", *text.strip().splitlines()], self.y + 16, look_at.WINDOW[1] - 72 - 16)
        else:
            box = self.text(reason(text), MARGIN, self.y + 18, 16, wrap=WIDE - 40)
            self.window.update_idletasks()
            y = self.y + 18 + box.winfo_reqheight() / self.look.scale + 20
            steps = advice(text, job["building"]) if job["building"] or job["again"] else []
            if steps:
                self.text("What to do", MARGIN, y, 20, display=True)
                y += 34
            for i, step in enumerate(steps):
                self.text(f"{i + 1}.", MARGIN, y, 15, C.accent)
                label = self.text(step, MARGIN + 24, y, 15, C.soft, wrap=WIDE - 60)
                self.window.update_idletasks()
                y += label.winfo_reqheight() / self.look.scale + 8
            if (self.status or {}).get("installed"):
                self.text("Your saves are not touched, and the installed game still works.", MARGIN, y + 8, 15, C.soft)
        buttons = [("Try again", job["again"], "main")] if job["again"] else []
        made = self.bottom(*buttons, ("Save a support report", self.report, "side"), ("Back", job["back"], "side"),
                           quiet=(("Hide details" if details else "Show details", lambda: self.show_problem(job, text, not details)),
                                  ("Ask on GitHub", lambda: webbrowser.open(ISSUES))))
        self.focus(next(iter(made.values())))

    def report(self):
        back = self.first_page

        def saved(path):
            self.tell("Support report saved", f"{path}\n\nIt holds no saves, game files, licenses or file paths, and nothing was sent. Attach the "
                      "file to your issue on GitHub if you want help.", ("Show the file", lambda: self.show_file(path), "main"),
                      ("Back", back, "side"), back=back)
        self.work("Saving a support report", lambda say, step: self.backend.export_report(), saved, back=back)

    def show_file(self, path):
        subprocess.Popen(f'explorer /select,"{path}"')

    # ---- the page for the game files

    def first_page(self):
        if (self.status or {}).get("installed"):
            self.show_home()
        else:
            self.show_files()

    def snapshot(self):
        """What the finder has now, in the window's own terms (the finder belongs to its thread)."""
        files = self.files
        base, update = files.pick()
        return {"game": base and base.package.path, "update": update and update.package.path, "license": files.license,
                "own_license": files.has_own_license, "firmware": files.firmware, "addons": files.addons, "missing": files.missing,
                "problems": list(files.problems), "paths": files.paths(), "addon_places": list(files.addon_places), "early": files.stopped_early}

    def look_through(self, places=None, careful=True):
        """Look for game files in `places` ([(path, depth)]), one look after the other, off the window's thread."""
        if places:
            self.looks.append((places, careful))
        if self.looking or not self.looks:
            return
        self.looking = True
        places, careful = self.looks.pop(0)

        def look():
            for depth in sorted({depth for _path, depth in places}):
                try:
                    self.files.add([path for path, d in places if d == depth], depth=depth, seconds=30.0 if careful else 5.0, careful=careful)
                except Exception:   # noqa: BLE001 -- (a strange file must not end the look for good)
                    self.files.problems = ["Some files could not be read."] if careful else []
            self.messages.put(("found", self.snapshot()))
        threading.Thread(target=look, daemon=True).start()

    def show_files(self):
        """Choose the game files. Also opened from the home page, where the installed game stands in for files that are not there."""
        installed = (self.status or {}).get("installed", False)
        stands_in = installed and not (self.status or {}).get("needs_files", True)
        if not self.looked and not self.looking:
            known = [(Path(self.memory[key]), 0) for key in ("game", "update", "license", "firmware") if self.memory.get(key)]
            self.look_through([place for place in known if place[0].exists()] + ([] if installed else list(self.backend.look_places())), careful=False)
            if not self.looks and not self.looking:
                self.looked = True
        found, look = self.found, self.look
        ready = not found["missing"]
        if installed:
            self.begin_page("files", title="Add-ons and game files", back=self.show_home)
            y = self.y
            intro = ("Choose add-ons to put into the game, or your game files to install it again." if stands_in else
                     "The installed game was made by an early version of Setup, so installing again needs your game files.")
        else:
            self.begin_page("files", top=132, share=0.12, glow=0.6)
            self.words(MARGIN, 26, "Phantasy Star Nova", 38, display=True)
            self.words(MARGIN + 2, 76, f"Version {version_words(self.backend.release_info()['version'])} for Windows", 15, C.soft)
            self.text("Choose your game files", MARGIN, self.y + 10, 24, display=True)
            y = self.y + 47
            intro = "You need your own copy of the Japanese PS Vita game. Point Setup at the folder, and it finds what it needs."
        self.text(intro, MARGIN, y, 15, C.soft, wrap=WIDE)
        y += 33
        choose = self.put(Button(self.frame, look, "Choose a folder…", self.choose_folder, kind="side" if ready or found["addons"] and installed else "main"), MARGIN, y)
        files = self.put(Button(self.frame, look, "Choose files…", self.choose_files), MARGIN + choose.wide / look.scale + 12, y)
        note, colour = "or drop them anywhere on this window", C.faint
        if self.looking:
            note, colour = "Looking through your files…" if self.found["game"] or installed else "Looking beside Setup and in Downloads…", C.soft
        self.text(note, MARGIN + (choose.wide + files.wide) / look.scale + 30, y + 20, 14, colour, anchor="w")
        y += 54
        box = self.box(y, 5 * 39 + 2)

        def detail(key):
            path = found[key] if key != "addons" else None
            if key == "addons":
                return (f"{found['addons']} found" if found["addons"] else "None found. You can add them later"), "done" if found["addons"] else "todo"
            if path:
                return str(path), "done"
            if key == "license" and found["game"] and found["own_license"]:
                return "Not needed: your game files have it inside", "done"
            if stands_in:
                return "Not needed: the installed game has it", "todo"
            return {"game": "A PKG file, a ZIP, or a folder copied from a Vita", "update": "A PKG file, or in the same ZIP or folder as the game",
                    "license": "This PKG needs its work.bin or .rif file" if found["game"] else "A work.bin or .rif file. Not every copy needs one",
                    "firmware": "PSVUPDAT.PUP, free from Sony"}[key], "warn" if found["game"] or found["firmware"] else "todo"

        for i, (key, name) in enumerate((("game", "Game, version 1.00"), ("update", "Update 1.05"), ("license", "Game license"),
                                         ("firmware", "PS Vita firmware 3.74"), ("addons", "Add-ons (optional)"))):
            text, state = detail(key)
            top = 1 + i * 39
            middle = top + 19.5
            if i:
                self.put(tk.Frame(box, bg=C.line, width=look(WIDE) - 2 * look(18), height=1), 18, top)
            colour = {"done": C.accent, "warn": C.attention, "todo": C.faint}[state]
            self.put(tk.Label(box, bg=C.panel, bd=0, image=look.icon(state, colour, C.panel, 20)), 18, middle, "w")
            self.text(name, 52, middle, 15, anchor="w", parent=box)
            room = WIDE - 260 - 18
            if key == "firmware" and not found["firmware"] and not stands_in:
                get = self.put(Button(box, look, "Get it from Sony", lambda: webbrowser.open(self.backend.sony_firmware), kind="quiet", size=14, height=32,
                                      back=C.panel), WIDE - 14, middle, "e")
                room -= get.wide / look.scale + 12
            self.text(look.shorten(text, look.font(14), look(room), middle=bool(key != "addons" and found[key])), 260, middle, 14,
                      C.soft if state == "done" else C.attention if state == "warn" else C.faint, anchor="w", parent=box)
        y += 5 * 39 + 12
        notes = [self.notice] if self.notice else []
        self.notice = ""
        notes += found["problems"][:2]
        too_long = self.backend.folder_problem()
        if too_long:
            notes = [too_long]
        if not notes and self.looked and not installed and found["missing"]:
            notes = [gone_note(self.memory)]
        if notes and notes[0]:
            self.text(look.shorten("  ".join(notes), look.font(14), 2 * look(WIDE) - look(80)), MARGIN, y, 14, C.attention, wrap=WIDE)

        label = "Install again" if installed else "Install"
        chosen = ready or found["addons"] or not installed         # (one main button: the next thing to do)
        made = self.bottom((label, self.install_files, "main" if chosen else "side"), quiet=() if installed else (("Text font", self.show_font),))
        enough = self.backend.free_space() >= self.backend.space_needed
        made[label].set(enabled=(ready or stands_in) and not self.looking and not too_long)
        free = f"{self.backend.free_space() / 1024**3:.0f} GB free"
        need = f"{self.backend.space_needed / 1024**3:.0f} GB needed"
        line = f"{need}, {free}" if enough else f"{need}, only {free} on this drive"
        if stands_in and not ready:         # (most of it is taken from the installed game: less is needed)
            line, enough = f"{free} on this drive", True
        x = MARGIN if installed else MARGIN + made["Text font"].wide / look.scale + 14
        self.text(line, x, 36, 14, C.soft if enough else C.attention, parent=self.bar, anchor="w")
        if found["missing"] and not stands_in and not self.looking and (found["game"] or found["firmware"]):
            names = {"game": "the game", "update": "the update 1.05", "license": "the license", "firmware": "the Vita firmware"}
            still = [names[key] for key in found["missing"]]
            self.text("Still needed: " + (", ".join(still[:-1]) + " and " if still[1:] else "") + still[-1], look_at.WINDOW[0] - MARGIN - made[label].wide / look.scale - 16,
                      36, 14, C.attention, parent=self.bar, anchor="e")
        self.focus(made[label] if made[label].enabled else choose)

    def choose_folder(self):
        start = {"initialdir": str(Path.home() / "Downloads")} if not self.found["game"] else {}
        choice = filedialog.askdirectory(parent=self.window, title="The folder with your game files", mustexist=True, **start)
        if choice:
            self.add_files([Path(choice)])

    def choose_files(self):
        choice = filedialog.askopenfilenames(parent=self.window, title="Your game files",
                                             filetypes=[("Game files", "*.pkg *.zip *.pup *.rif *.bin"), ("All files", "*.*")])
        if choice:
            self.add_files([Path(path) for path in choice])

    def add_files(self, paths):
        self.look_through([(path, 4) for path in paths])
        self.show_files()

    def dropped(self, paths):
        if self.job or not self.status or not paths:
            return
        if self.page == "languages" or (self.page == "home" and all(path.suffix.lower() == ".cpk" for path in paths)):
            self.read_translation(paths[0])
        elif self.page in ("files", "home"):
            self.add_files(paths)

    def install_files(self):
        found = self.found
        chosen = found["paths"] if not found["missing"] else dict.fromkeys(("game", "update", "license", "firmware"))
        self.install(Namespace(**chosen, font=self.font, addons_from=found["addon_places"]), self.show_files)

    def install(self, options, back=None):
        def installed(_result):
            self.memory = remembered_paths(self.backend, self.backend.data)
            self.notice = "The game is ready."
            self.refresh(then=self.first_page)
        self.work("Checking your files", lambda say, step: self.backend.install(options, say, step), installed,
                  again=lambda: self.install(options, back), building=True, back=back or self.first_page)

    # ---- the font of the English text

    def show_font(self, problem=""):
        installed = (self.status or {}).get("installed", False)
        back = self.show_home if installed else self.show_files
        self.begin_page("font", title="Text font", back=back)
        self.text("The font of the English text in the game.", MARGIN, self.y, 15, C.soft)
        y, windows = self.y + 38, Path(self.backend.windows_font)
        choices = [("Noto Sans", "Comes with Setup, made to fit the game's menus", None)]
        if windows.is_file():
            choices.append(("Segoe UI", "From Windows", windows))
        if self.font and self.font != windows:
            choices.append((self.font.stem, str(self.font), self.font))

        def pick(font):
            self.font = font
            self.show_font()
        for name, about, font in choices:
            self.put(Row(self.frame, self.look, name, about, lambda font=font: pick(font), WIDE, on=self.font == font), MARGIN, y)
            y += 62
        self.put(Button(self.frame, self.look, "Choose a font file…", self.choose_font), MARGIN, y + 10)
        if problem:
            self.text(problem, MARGIN, y + 66, 14, C.wrong, wrap=WIDE)
        remembered = Path(self.memory["font"]) if self.memory.get("font") else None
        if installed and self.font != remembered:
            made = self.bottom(("Use it in the game", lambda: self.repair(), "main"), ("Cancel", self.keep_font, "side"))
            self.text("Makes the English text and subtitles again: about 5 minutes.", MARGIN, 36, 14, C.soft, parent=self.bar, anchor="w")
            self.focus(made["Use it in the game"])

    def keep_font(self):
        self.font = Path(self.memory["font"]) if self.memory.get("font") else None
        self.show_home()

    def choose_font(self):
        choice = filedialog.askopenfilename(parent=self.window, title="A font for the English text", filetypes=[("Fonts", "*.ttf *.otf"), ("All files", "*.*")])
        if not choice:
            return
        try:
            self.backend.check_font(Path(choice))
        except self.backend.setup_error:
            self.show_font("That file is not a font Setup can use. Choose a .ttf or .otf file.")
            return
        self.font = Path(choice)
        self.show_font()

    # ---- the home page

    def show_home(self):
        status, look = self.status, self.look
        self.begin_page("home", top=206, share=0.60, glow=1.0)
        self.words(MARGIN, 40, "Phantasy Star Nova", 42, display=True)
        version = version_words(status.get("installed_version") or self.backend.release_info()["version"])
        self.words(MARGIN + 2, 96, f"Version {version}", 16, C.soft)
        y = self.y + 16
        play = self.put(Button(self.frame, look, "Play", self.play, kind="main", icon="play", width=188, height=54, size=20), MARGIN, y)
        kind, title, text = update_card(status)
        card = kind in ("update", "behind")
        line, self.notice = self.notice or ("" if card else text), ""
        if line:
            self.text(look.shorten(line, look.font(15), look(WIDE - 400)), MARGIN + 212, y + 27, 15, C.soft if kind != "problem" else C.attention, anchor="w")
        if status["enabled"] and not card:
            self.put(Button(self.frame, look, "Check for updates", self.check, kind="quiet", size=14), MARGIN + WIDE, y + 27, "e")
        y += 70
        if card:
            box = self.box(y, 76, look_at.mix(C.panel, C.accent, .55))
            self.text(title, 18, 14, 18, display=True, parent=box)
            act = Button(box, look, "Update" if kind == "update" else "Update the game", self.update if kind == "update" else self.repair, back=C.panel)
            self.put(act, WIDE - 18, 37, "e")
            x = WIDE - 18 - act.wide / look.scale - 14
            news = Button(box, look, "See what's new", self.update_news if kind == "update" else self.installed_news, kind="quiet", back=C.panel, size=14)
            self.put(news, x, 37, "e")
            room = x - news.wide / look.scale - 36
            self.text(look.shorten(text, look.font(14), look(room)), 18, 42, 14, C.soft, parent=box)
            y += 88
        try:
            languages = self.backend.languages()
            language = next((item["name"] for item in languages["list"] if item["code"] == languages["use"]), "")
        except Exception:   # noqa: BLE001
            language = ""
        earlier = version_words(status["previous_version"]) if status.get("previous_version") else "the build before"
        rows = [("What's new", "Pictures and fixes in this version", self.installed_news, True),
                ("Languages", f"In use: {language}" if language else "English, Japanese, or a translation you add", self.show_languages, True),
                ("Add-ons and game files", "Put add-ons into the game, or install it again", self.show_files, True),
                ("Text font", self.font.stem if self.font else "Noto Sans", self.show_font, True),
                ("Repair the game", "Checks every file and makes the damaged ones again", self.ask_repair, True),
                ("Go back to an earlier version", f"{earlier[0].upper() + earlier[1:]} is kept on this PC" if status["can_roll_back"] else "None is kept on this PC",
                 self.ask_roll_back, bool(status["can_roll_back"])),
                ("Support report", "A file to share when something does not work", self.report, True),
                ("Game folder", "Saves, screenshots and logs are in NovaData", lambda: look_at.open_folder(self.backend.root), True)]
        y += 0 if card else 14
        for i, (name, about, command, enabled) in enumerate(rows):
            column, row = divmod(i, 4)
            self.put(Row(self.frame, look, name, about, command, 398, enabled=enabled, tall=54), MARGIN - 14 + column * 428, y + row * (56 if card else 64))
        self.focus(play)

    def play(self):
        try:
            subprocess.Popen([str(self.backend.game_exe)], cwd=self.backend.root, creationflags=subprocess.CREATE_BREAKAWAY_FROM_JOB)
        except OSError as error:
            self.tell("The game did not start", str(error), ("Back", self.show_home, "side"), back=self.show_home)
            return
        self.notice = "The game is starting."
        self.show_home()

    def check(self):
        def checked(_result):
            self.refresh(then=self.show_home)
        self.work("Checking for updates", lambda say, step: self.backend.check_updates(force=True), checked, again=self.check, back=self.show_home)

    def update(self):
        def updated(_result):
            self.notice = "The game is up to date."
            self.refresh(then=self.show_home)
        self.work("Getting the update", lambda say, step: self.backend.install_update(Namespace(font=self.font), say, step), updated,
                  again=self.update, building=True, back=self.show_home)

    def repair(self):
        """Install again from the files of the last setup, or from the installed game when they are gone."""
        paths = {key: Path(self.memory[key]) if self.memory.get(key) else None for key in ("game", "update", "license", "firmware")}
        if self.status.get("needs_files") and not (paths["game"] and paths["game"].exists()):
            self.show_files()
            return
        self.install(Namespace(**paths, font=self.font, addons_from=[]), self.show_home)

    def ask_repair(self):
        self.tell("Repair the game?", "Setup checks the installed game and makes only what is damaged again. Checking takes a few minutes; making a part "
                  "again can take up to 20 minutes.\n\nYour saves and settings are not touched.",
                  ("Repair", self.repair, "main"), ("Cancel", self.show_home, "side"), back=self.show_home)

    def ask_roll_back(self):
        def go():
            def gone_back(_result):
                self.notice = "The earlier version is back."
                self.refresh(then=self.show_home)
            self.work("Going back", lambda say, step: self.backend.roll_back(say), gone_back, again=go, back=self.show_home)
        name = version_words(self.status["previous_version"]) if self.status.get("previous_version") else "the earlier version"
        self.tell(f"Go back to {name}?", "Setup kept it on this PC, so this takes a moment. The version you have now is kept too: you can come back to it "
                  "the same way.\n\nYour saves and settings are not touched.", ("Go back", go, "main"), ("Cancel", self.show_home, "side"), back=self.show_home)

    # ---- what's new

    def installed_news(self):
        self.show_news(self.backend.installed_news())

    def update_news(self):
        self.begin_page("waiting-news", title="What's new", back=self.show_home)
        self.text("Getting the patch notes…", MARGIN, self.y, 15, C.soft)

        def get():
            try:
                news = self.backend.update_news()
            except Exception:   # noqa: BLE001
                news = None
            self.messages.put(("news", news))
        threading.Thread(target=get, daemon=True).start()

    def show_news(self, news, update=False):
        look = self.look
        self.begin_page("news", title=f"What's new in {news.version}" if news else "What's new", back=self.show_home)
        if update:
            self.bottom(("Update", self.update, "main"))
        if not news:
            self.text("There are no notes for this version.", MARGIN, self.y, 15, C.soft)
            return
        area = Scroll(self.frame, look, look_at.WINDOW[0] - MARGIN, look_at.WINDOW[1] - self.y - (72 if update else 0))
        self.put(area, MARGIN, self.y)
        inside, gap = area.inside, look(30)
        for item in news.items:
            picture = look.photo(item.picture, look(WIDE), look(390)) if item.picture else None
            if item.title != "What's new":      # (an update without pictures: its text under the page's own title)
                tk.Label(inside, text=item.title, font=look.font(22, True), fg=C.text, bg=C.ground, justify="left", wraplength=look(WIDE), bd=0, padx=0).pack(anchor="w")
            if item.text:
                tk.Label(inside, text=item.text, font=look.font(15), fg=C.soft, bg=C.ground, justify="left", wraplength=look(700), bd=0, padx=0).pack(anchor="w", pady=(look(4), 0))
            if picture:
                tk.Label(inside, image=picture, bg=C.ground, bd=0).pack(anchor="w", pady=(look(12), 0))
            tk.Frame(inside, bg=C.ground, height=gap).pack()
        if news.fixes:
            tk.Label(inside, text="Fixed", font=look.font(22, True), fg=C.text, bg=C.ground, bd=0, padx=0).pack(anchor="w", pady=(0, look(4)))
            for fix in news.fixes:
                line = tk.Frame(inside, bg=C.ground)
                line.pack(anchor="w", pady=look(5))
                tk.Label(line, image=look.icon("done", C.accent, size=16), bg=C.ground, bd=0).pack(side="left", anchor="n", pady=(look(3), 0))
                tk.Label(line, text=fix, font=look.font(15), fg=C.soft, bg=C.ground, justify="left", wraplength=look(700), bd=0, padx=0).pack(side="left", padx=(look(12), 0))
        tk.Frame(inside, bg=C.ground, height=gap).pack()
        area.ready()

    # ---- languages

    def show_languages(self):
        look = self.look
        self.begin_page("languages", title="Languages", back=self.show_home)
        self.text("The language the game starts in. In the game you change it in F10, Game, Language.", MARGIN, self.y, 15, C.soft)
        now = self.backend.languages()
        area = Scroll(self.frame, look, look_at.WINDOW[0] - MARGIN, 300)
        self.put(area, MARGIN, self.y + 34)
        for item in now["list"]:
            line = tk.Frame(area.inside, bg=C.ground)
            line.pack(anchor="w", pady=(0, look(6)))
            added = item["added"]
            Row(line, look, item["name"], item["about"], lambda code=item["code"]: self.use_language(code), WIDE - (110 if added else 0),
                on=item["code"] == now["use"]).pack(side="left")
            if added:
                Button(line, look, "Remove", lambda item=item: self.ask_remove(item), kind="quiet", size=14, width=96).pack(side="left", padx=(look(14), 0))
        area.ready()
        y = self.y + 350
        self.text("Add a translation you downloaded", MARGIN, y, 20, display=True)
        self.text("For example the Arks-Layer English patch: its ZIP, folder or .cpk file, as its makers packed it.",
                  MARGIN, y + 30, 14, C.soft, wrap=WIDE)
        file = self.put(Button(self.frame, look, "Choose a file…", self.choose_translation), MARGIN, y + 64)
        folder = self.put(Button(self.frame, look, "Choose a folder…", lambda: self.choose_translation(folder=True)), MARGIN + file.wide / look.scale + 12, y + 64)
        self.put(Button(self.frame, look, "Open the Arks-Layer page", lambda: webbrowser.open(ARKS_LAYER), kind="quiet", size=14),
                 MARGIN + (file.wide + folder.wide) / look.scale + 34, y + 64)

    def use_language(self, code):
        if code == self.backend.languages()["use"]:
            return
        self.work("Changing the language", lambda say, step: self.backend.use_language(code, say), lambda _r: self.show_languages(),
                  again=lambda: self.use_language(code), back=self.show_languages)

    def ask_remove(self, item):
        def go():
            self.work("Removing it", lambda say, step: self.backend.remove_translation(item["code"], say), lambda _r: self.show_languages(), again=go,
                      back=self.show_languages)
        self.tell(f"Remove {item['name']}?", "It is taken out of the game. The file you downloaded is not touched, so you can add it again.",
                  ("Remove", go, "main"), ("Cancel", self.show_languages, "side"), back=self.show_languages)

    def choose_translation(self, folder=False):
        if folder:
            choice = filedialog.askdirectory(parent=self.window, title="The folder of the translation", mustexist=True)
        else:
            choice = filedialog.askopenfilename(parent=self.window, title="The translation you downloaded",
                                                filetypes=[("Translations", "*.zip *.cpk"), ("All files", "*.*")])
        if choice:
            self.read_translation(Path(choice))

    def read_translation(self, path):
        self.work("Reading the translation", lambda say, step: self.backend.look_at_translation(path, say), self.show_translation,
                  again=lambda: self.read_translation(path), back=self.show_languages)

    def forget_translation(self):
        self.work("Cancelling", lambda say, step: self.backend.forget_translation(), lambda _r: self.show_languages(), back=self.show_languages)

    def show_translation(self, found, name=None, english=None):
        """Name what was found and add it."""
        look = self.look
        english = found.english if english is None else english
        self.begin_page("translation", title="Add this translation?", back=self.forget_translation)
        self.text(f"It has {found.contents}.", MARGIN, self.y, 15, C.soft)
        y = self.y + 40
        self.text("Name in the game's menu", MARGIN, y, 15)
        field = tk.Label(self.frame, bg=C.ground, bd=0, image=look.panel(look(440), look(42), C.panel, C.accent, C.ground))
        self.put(field, MARGIN, y + 26)
        entry = tk.Entry(self.frame, font=look.font(16), bg=C.panel, fg=C.text, insertbackground=C.text, relief="flat", bd=0, highlightthickness=0,
                         selectbackground=C.accent, selectforeground=C.ink)
        entry.insert(0, found.name if name is None else name)
        entry.place(x=look(MARGIN) + look(12), y=look(y + 26) + look(4), width=look(440) - look(24), height=look(34))
        entry.bind("<Return>", lambda _e: add())
        y += 88
        for text, about, value in (("It is in English", "What it does not translate comes from Setup's English", True),
                                   ("It is in another language", "What it does not translate stays Japanese", False)):
            self.put(Row(self.frame, look, text, about, lambda value=value: self.show_translation(found, entry.get(), value), WIDE, on=english == value), MARGIN, y)
            y += 62
        if found.notes:
            self.text("\n".join(found.notes[:3]), MARGIN, y + 10, 14, C.attention, wrap=WIDE)

        def add():
            chosen = entry.get()
            self.work("Adding the translation", lambda say, step: self.backend.add_translation(found, chosen, english, say), lambda _r: self.show_languages(),
                      again=lambda: self.read_translation(found.source), back=self.show_languages)
        self.bottom(("Add", add, "main"), ("Cancel", self.forget_translation, "side"))
        entry.focus_set()


def show(backend, ready=None):
    """Open the window until it is closed. `ready(window)` is for tests."""
    look_at.sharp_on_every_screen()
    window = tk.Tk()
    page = Window(backend, window)
    if ready:
        window.after(0, lambda: ready(page))
    window.mainloop()
