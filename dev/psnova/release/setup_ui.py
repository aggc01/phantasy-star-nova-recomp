"""Player-facing Windows setup window.

Support reports, the update panel and Roll back were added alongside the original controls: Export support report and Check for
updates sit beside the setup buttons, a failed setup offers the export, and the Updates panel shows what a newer release changes
before anything is downloaded or installed.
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
from tkinter import filedialog, messagebox, ttk
import traceback
import webbrowser

REBUILD_TEXT = {
    "none": "no rebuild",
    "full": "a full rebuild of the game (about 30 minutes)",
    "english-text": "a rebuild of the English text only (a few minutes)",
    "english-movies": "a rebuild of the English movie subtitles only (about ten minutes)",
    "english-text+english-movies": "a rebuild of the English text and movie subtitles (about fifteen minutes)",
}

# The steps of a build: what the window calls them, and about how many seconds each took in two measured
# installs of 31 and 34 minutes. BuildProgress corrects them for the PC it runs on.
STEPS = {
    "copy": ("Copying the prepared game", 130), "firmware": ("Preparing the Vita firmware", 10),
    "base": ("Importing the base game", 20), "update": ("Importing the update", 6), "import": ("Preparing the patched game", 6),
    "analyze": ("Analyzing the game", 245), "recompile": ("Recompiling the game code", 390),
    "build": ("Building the game program", 385), "english-text": ("Building the English text", 340),
    "english-movies": ("Building the English movie subtitles", 530), "finishing": ("Finishing", 25),
}


class BuildProgress:
    """How far a build is and how long it still takes, as estimates. The tools a step runs do not say how far they are, so a step counts for the time it
    usually takes: finished steps in full, the running one by its elapsed time, slowing down near its end and never
    reaching it early. The pace so far corrects for a faster or slower PC. The percent never goes back; the time left may
    grow when a PC turns out slower."""

    TRUST = 200    # the usual pace counts as this many seconds already seen, so the first short steps (reading and writing
                   # files) do not decide it alone; it fades out as longer steps finish

    def __init__(self, clock=time.monotonic):
        self.clock = clock
        self.step, self.later, self.done = None, [], 0      # the running step, the ones after it, how many are finished
        self.work = self.spent = self.started = 0.0         # usual and real seconds of the finished steps
        self.shown = 0.0

    def start(self, step, later):
        now = self.clock()
        if self.step:
            self.work += STEPS[self.step][1]
            self.spent += now - self.started
            self.done += 1
        self.step, self.later, self.started = step, list(later), now

    def pace(self):
        """How much longer than usual this PC takes (2.0: twice as long). A step running over its time counts at once."""
        elapsed, usual = self.clock() - self.started, STEPS[self.step][1]
        trust = max(self.TRUST - 0.7 * self.work, 1)
        finished = (self.spent + trust) / (self.work + trust)
        return min(max(finished, (self.spent + elapsed + trust) / (self.work + usual + trust), 0.25), 10.0)

    def measured(self):
        """Whether the pace says something about this PC yet: a long step has finished, or runs over its usual time."""
        return self.work >= self.TRUST or self.pace() > 1.1

    def part(self):
        """How much of the running step is done, 0 to 1."""
        part = (self.clock() - self.started) / (STEPS[self.step][1] * self.pace())
        return part if part <= 0.8 else 1 - 0.2 / (1 + 5 * (part - 0.8))   # (the same speed at 0.8, then ever slower)

    def percent(self):
        if not self.step:
            return 0.0
        usual = STEPS[self.step][1]
        total = self.work + usual + sum(STEPS[s][1] for s in self.later)
        self.shown = max(self.shown, min(100 * (self.work + usual * self.part()) / total, 99.0))
        return self.shown

    def seconds_left(self):
        return self.pace() * (STEPS[self.step][1] * (1 - self.part()) + sum(STEPS[s][1] for s in self.later))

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

    def text(self, stopped=False):
        text = f"Step {self.done + 1} of {self.done + 1 + len(self.later)}: {STEPS[self.step][0]} - {int(self.percent())}%"
        return f"Stopped. {text}" if stopped else f"{text}, {self.time_left()}"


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
    """Whether Build and install needs the game files, or can take the game from the installed build."""
    try:
        return backend.update_status().get("needs_files", True)
    except Exception:   # (a damaged state file must not stop the window)
        return True


def missing_note(text, remembered, needed=True):
    """The note under a path field whose file or folder is not there, or "" when it is (or the field is empty). Not `needed`:
    the installed game can stand in for the files of the last setup."""
    text = text.strip().strip('"')
    if not text:
        return ""
    try:
        if Path(text).exists():
            return ""
    except OSError:
        pass
    if remembered and not needed:
        return "Not found, and not needed: Setup can use the installed game instead."
    if remembered:
        return "Not found: this path is from your last setup. Browse to the file again, or clear the field."
    return "Not found: check the path or use Browse."


def update_summary(status):
    """(headline, details) for the Updates panel from setup.update_status()."""
    state = status["state"]
    if not status["enabled"]:
        return "Update checks are off in this release.", ""
    plan = state.get("available")
    if plan:
        what = REBUILD_TEXT.get(plan["rebuild"], plan["rebuild"])
        head = (f"Update available: {plan['version']} (release {plan['release']}). Download {megabytes(plan['download_bytes'])}, "
                f"needs {what}.")
        return head, plan.get("notes", "")
    if state.get("last_error"):
        return state["last_error"], ""
    if state.get("last_result"):
        return f"You have the newest release ({status['highest']}). Last check: {state['last_result']}.", ""
    return "Updates have not been checked yet.", ""


def show(backend):
    root, data, game_exe = backend.root, backend.data, backend.game_exe
    window = tk.Tk()
    window.title("Phantasy Star Nova Recomp Setup")
    window.minsize(700, 700)
    panel = ttk.Frame(window, padding=18)
    panel.grid(sticky="nsew")
    window.columnconfigure(0, weight=1)
    window.rowconfigure(0, weight=1)
    panel.columnconfigure(1, weight=1)
    panel.rowconfigure(9, weight=1)

    ttk.Label(panel, text="Phantasy Star Nova Recomp", font=("Segoe UI", 17, "bold")).grid(
        row=0, columnspan=3, sticky="w")
    ttk.Label(panel, justify="left", text="Japanese PS Vita game (PCSG00351), base 1.00 and update 1.05. Choose the "
              "base-game PKG and the update PKG,\nor one ZIP that contains both. English installs automatically.").grid(
        row=1, columnspan=3, sticky="w", pady=(4, 14))

    previous = remembered_paths(backend, data)
    needs_files = files_needed(backend)
    fields = {}
    controls = []

    def path_row(row, key, label, filetypes=None, folder=False):
        # A path from your last setup is filled in again. If it is no longer there it stays visible with a note, so a
        # moved or deleted file is never dropped or used without you seeing it.
        value = tk.StringVar(value=previous.get(key, ""))
        fields[key] = value
        ttk.Label(panel, text=label).grid(row=row, column=0, sticky="nw", pady=4, padx=(0, 12))
        cell = ttk.Frame(panel)
        cell.grid(row=row, column=1, sticky="ew", pady=4)
        cell.columnconfigure(0, weight=1)
        entry = ttk.Entry(cell, textvariable=value)
        entry.grid(row=0, column=0, sticky="ew")
        warning = tk.Label(cell, fg="#b00020", anchor="w", justify="left", font=("Segoe UI", 9))

        def show_warning(*_):
            remembered = value.get().strip() == previous.get(key, "")
            needed = needs_files or key == "font"     # (the installed game does not hold the font)
            text = missing_note(value.get(), remembered, needed)
            if text:
                warning.configure(text=text, fg="#b00020" if needed or not remembered else "#555555")
                warning.grid(row=1, column=0, sticky="w")
            else:
                warning.grid_remove()

        value.trace_add("write", show_warning)
        show_warning()

        def browse():
            if filetypes:
                choice = filedialog.askopenfilename(parent=window, title=label, filetypes=filetypes)
            else:
                choice = filedialog.askdirectory(parent=window, title=label, mustexist=True)
            if choice:
                value.set(choice)

        def browse_folder():
            choice = filedialog.askdirectory(parent=window, title=f"{label}: the extracted folder", mustexist=True)
            if choice:
                value.set(choice)

        # (a row with file types picks files; `folder` adds a second button for an extracted game folder)
        side = ttk.Frame(panel)
        side.grid(row=row, column=2, padx=(8, 0), sticky="n", pady=4)
        button = ttk.Button(side, text="Browse…", command=browse)
        button.pack(side="left")
        controls.extend((entry, button))
        if folder:
            folder_button = ttk.Button(side, text="Folder…", command=browse_folder)
            folder_button.pack(side="left", padx=(4, 0))
            controls.append(folder_button)

    path_row(2, "game", "Game PKG or ZIP", [("Game package or ZIP", "*.pkg *.zip"), ("All files", "*.*")], folder=True)
    path_row(3, "update", "Update PKG (optional)", [("Update package", "*.pkg"), ("All files", "*.*")])
    path_row(4, "license", "Game license (if required)", [("Game license", "*.rif work.bin"), ("All files", "*.*")])
    path_row(5, "firmware", "Vita firmware 3.74", [("Vita update", "*.pup"), ("All files", "*.*")])
    # empty: the release's own font (backend.default_font: Noto Sans ExtraCondensed Medium); any .ttf or .otf works
    path_row(6, "font", "English font (optional)", [("Fonts", "*.ttf *.otf"), ("All files", "*.*")])

    buttons = ttk.Frame(panel)
    buttons.grid(row=7, columnspan=3, sticky="ew", pady=(10, 6))
    ttk.Button(buttons, text="Get firmware from Sony", command=lambda: webbrowser.open(backend.sony_firmware)).pack(side="left")
    if Path(backend.windows_font).is_file():
        ttk.Button(buttons, text="Use Segoe UI", command=lambda: fields["font"].set(str(backend.windows_font))).pack(
            side="left", padx=(8, 0))
    ttk.Button(buttons, text="Open setup logs", command=lambda: os.startfile(os.environ.get("NOVA_SETUP_LOGS", str(root)))).pack(
        side="left", padx=8)
    export_button = ttk.Button(buttons, text="Export support report")
    export_button.pack(side="left")

    updates = ttk.LabelFrame(panel, text="Updates", padding=8)
    updates.grid(row=8, columnspan=3, sticky="ew", pady=(4, 8))
    updates.columnconfigure(0, weight=1)
    headline = tk.StringVar(value="Checking for updates…")
    # (two lines are always reserved, so the buttons below do not move when a long message wraps)
    tk.Label(updates, textvariable=headline, wraplength=640, justify="left", anchor="nw", height=2).grid(row=0, column=0, columnspan=4, sticky="w")
    notes = tk.Text(updates, height=3, width=70, wrap="word", state="disabled", font=("Segoe UI", 9))
    notes.grid(row=1, column=0, columnspan=4, sticky="ew", pady=(4, 6))
    check_button = ttk.Button(updates, text="Check for updates")
    check_button.grid(row=2, column=1, padx=(0, 6))
    install_button = ttk.Button(updates, text="Install update", state="disabled")
    install_button.grid(row=2, column=2, padx=(0, 6))
    rollback_button = ttk.Button(updates, text="Roll back", state="disabled")
    rollback_button.grid(row=2, column=3)

    activity = ttk.Frame(panel)
    activity.grid(row=9, columnspan=3, sticky="nsew")
    activity.columnconfigure(0, weight=1)
    activity.rowconfigure(0, weight=1)
    log = tk.Text(activity, height=9, width=72, wrap="word", state="disabled", font=("Segoe UI", 10))
    log.grid(row=0, column=0, sticky="nsew")
    scroll = ttk.Scrollbar(activity, command=log.yview)
    scroll.grid(row=0, column=1, sticky="ns")
    log.configure(yscrollcommand=scroll.set)

    status = ttk.Frame(panel)
    status.grid(row=10, columnspan=3, sticky="ew", pady=(12, 0))
    bar = ttk.Frame(status)
    bar.pack(side="left", fill="x", expand=True)
    step_text = tk.StringVar()
    ttk.Label(bar, textvariable=step_text).pack(anchor="w")
    progress = ttk.Progressbar(bar, mode="indeterminate", maximum=100)
    progress.pack(fill="x")
    tracker = None                 # a BuildProgress, once a build has said which steps it has

    def start_game():
        try:
            subprocess.Popen([str(game_exe)], cwd=root, creationflags=subprocess.CREATE_BREAKAWAY_FROM_JOB)
        except OSError as error:
            messagebox.showerror("Could not start the game", str(error), parent=window)

    play = ttk.Button(status, text="Play", command=start_game)
    play.pack(side="right", padx=(8, 0))

    def append(text):
        log.configure(state="normal")
        log.insert("end", text + "\n")
        log.see("end")
        log.configure(state="disabled")

    messages = Queue()
    worker = None
    failure = False
    busy_controls = [*controls, export_button, check_button, install_button, rollback_button]

    def set_notes(text):
        notes.configure(state="normal")
        notes.delete("1.0", "end")
        notes.insert("1.0", text)
        notes.configure(state="disabled")

    def refresh_updates():
        """Show the stored update state (no network). Buttons follow what is possible right now."""
        try:
            info = backend.update_status()
        except Exception as error:   # (a damaged state file must not stop the window)
            headline.set(f"Update state could not be read: {error}")
            return
        text, detail = update_summary(info)
        headline.set(text)
        set_notes(detail)
        idle = worker is None
        check_button.configure(state="normal" if idle and info["enabled"] else "disabled")
        install_button.configure(state="normal" if idle and info["enabled"] and info["state"].get("available") else "disabled")
        rollback_button.configure(state="normal" if idle and info["can_roll_back"] else "disabled")

    def run(label, function, then=None, check=False):
        """Run `function` on a worker thread with the controls locked. Errors go to the log and offer the support report."""
        nonlocal worker
        if worker is not None:
            return
        os.environ.pop("NOVA_SETUP_LOGS", None)
        for control in (*busy_controls, build, play):
            control.configure(state="disabled")
        progress.configure(mode="indeterminate")   # (until the first step: checking the files has no known length)
        progress.start(20)
        step_text.set(label)
        append(label)

        def work():
            try:
                messages.put(("result", function()))
            except (backend.setup_error, OSError, RuntimeError) as error:
                messages.put(("error", str(error)))
            except Exception:
                messages.put(("error", traceback.format_exc()))
            finally:
                messages.put(("finished", then))

        worker = threading.Thread(target=work, daemon=True)
        worker.start()

    def paths():
        return {key: Path(value.get().strip().strip('"')) if value.get().strip() else None for key, value in fields.items()}

    def say(text):
        messages.put(("status", text))

    def step(name, later):
        messages.put(("step", (name, later)))

    def begin():
        options = Namespace(**paths())
        run("Starting setup…", lambda: backend.install(options, say, step))

    def install_update():
        options = Namespace(font=paths()["font"])
        run("Installing the update…", lambda: backend.install_update(options, say, step))

    def roll_back():
        if messagebox.askyesno("Roll back", "Go back to the earlier build of the game? Your saves and settings are not changed.",
                               parent=window):
            run("Rolling back…", lambda: backend.roll_back(say))

    def check_now():
        run("Checking for updates…", lambda: backend.check_updates(force=True))

    def export_report():
        try:
            path = backend.export_report()
        except (OSError, RuntimeError) as error:
            messagebox.showerror("Support report", f"The report could not be created.\n\n{error}", parent=window)
            return
        append(f"Support report saved: {path}")
        messagebox.showinfo("Support report saved", f"Your support report was saved here:\n\n{path}\n\nIt holds no saves, game "
                            "files, licenses or file paths. Nothing was sent: share the file yourself if you want help.", parent=window)

    build = ttk.Button(status, text="Build and install", command=begin)
    build.pack(side="right", padx=(12, 0))
    export_button.configure(command=export_report)
    check_button.configure(command=check_now)
    install_button.configure(command=install_update)
    rollback_button.configure(command=roll_back)
    if not game_exe.is_file():
        play.configure(state="disabled")
    append("Select your game package (or ZIP) and firmware, then choose Build and install." if needs_files else
           "The game is installed. Build and install brings it up to this release; if your game files or the firmware are no "
           "longer there, Setup uses the installed game instead.")

    def failed(text):
        append("Setup could not finish.\n" + text)
        summary = "\n".join(text.strip().splitlines()[:4])[:600]
        if messagebox.askyesno("Setup could not finish", f"{summary}\n\nCreate a support report you can share? It holds no saves, "
                               "game files, licenses or file paths.", parent=window):
            export_report()

    def poll():
        nonlocal worker, tracker, failure
        try:
            while True:
                kind, message = messages.get_nowait()
                if kind == "finished":
                    progress.stop()
                    # full after a finished build; after an error the bar and its text stay where the build stopped
                    if not failure:
                        progress.configure(mode="determinate", value=100 if tracker else 0)
                        step_text.set("Finished" if tracker else "")
                    elif tracker:
                        step_text.set(tracker.text(stopped=True))
                    else:
                        progress.configure(mode="determinate", value=0)
                        step_text.set("")
                    tracker = None
                    failure = False
                    worker = None
                    for control in (*controls, export_button, build):
                        control.configure(state="normal")
                    if game_exe.is_file():
                        play.configure(state="normal")
                    refresh_updates()
                elif kind == "refresh":
                    refresh_updates()
                elif kind == "step":
                    if tracker is None:
                        tracker = BuildProgress()
                        progress.stop()
                        progress.configure(mode="determinate", value=0)
                    tracker.start(*message)
                elif kind == "error":
                    failure = True
                    failed(message)
                elif kind == "result":
                    if isinstance(message, dict) and "last_result" in message:
                        append("Updates: " + message["last_result"] + (f" - {message['last_error']}" if message.get("last_error") else ""))
                else:
                    append(message)
        except Empty:
            pass
        if tracker:
            progress.configure(value=tracker.percent())
            step_text.set(tracker.text())
        window.after(100, poll)

    def close():
        if worker is None or messagebox.askyesno("Stop setup?", "Completed stages are saved. Stop the current stage?", parent=window):
            window.destroy()

    def background_check():
        """Once a day at most (the check itself is throttled): never blocks the window and never raises."""
        def work():
            try:
                backend.check_updates(force=False)
            except Exception:
                pass
            messages.put(("refresh", None))
        threading.Thread(target=work, daemon=True).start()

    window.protocol("WM_DELETE_WINDOW", close)
    window.after(100, poll)
    refresh_updates()
    background_check()
    window.mainloop()
