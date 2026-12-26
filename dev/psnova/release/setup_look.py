"""How the Setup window looks: its colours and fonts, the picture along its top, and the few controls it is made of.

The colours are quiet greys with one soft green, light or dark as Windows is set, for a window that may stay open for half an
hour. The picture is a planet's edge at dawn with a star rising along it. While the game is built the star is the progress
bar: it stands where the build is, and the edge behind it is lit. Everything is drawn here (no picture files, nothing from
the game), at the screen's own scale.
"""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
from queue import SimpleQueue
import tkinter as tk
from tkinter import font as tkfont, ttk

import numpy as np
from PIL import Image, ImageDraw, ImageTk


class Colours:
    """The window's colours, set once at the start (`use`)."""
    DARK = {"ground": "#24272c", "panel": "#2c3036", "line": "#434951", "text": "#e4e6e8", "soft": "#bcc1c8", "faint": "#949ba4",
            "accent": "#93c0a4", "ink": "#18211c", "attention": "#d9bb80", "wrong": "#dd9a90",
            "sky": "#343a40", "planet": "#1c1f23", "dawn": "#a9c4ae", "star": "#f3e2c0"}
    LIGHT = {"ground": "#f3f4f1", "panel": "#fbfcfa", "line": "#ccd1cb", "text": "#2b3035", "soft": "#4b525a", "faint": "#69717a",
             "accent": "#366d50", "ink": "#ffffff", "attention": "#8a6116", "wrong": "#a8443a",
             "sky": "#e6eae4", "planet": "#d3dad1", "dawn": "#7fae92", "star": "#e3b45f"}

    def use(self, light):
        self.light = light
        self.__dict__.update(self.LIGHT if light else self.DARK)


C = Colours()
C.use(False)


def windows_is_light():
    """Whether Windows shows apps in light colours (Settings, Personalisation, Colours)."""
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Themes\Personalize") as key:
            return bool(winreg.QueryValueEx(key, "AppsUseLightTheme")[0])
    except (ImportError, OSError):
        return False


DISPLAY, BODY = "Noto Sans ExtraCondensed Medium", "Noto Sans Medium"   # the game's English font, and its wide sister
WINDOW = (900, 640)                 # the window's inside, on a 100% screen
FONT_FILES = ("NotoSans-ExtraCondensedMedium.ttf", "NotoSans-Medium.ttf")


def rgb(colour):
    return tuple(int(colour[i:i + 2], 16) for i in (1, 3, 5))


def mix(a, b, share):
    return "#%02x%02x%02x" % tuple(round(x + (y - x) * share) for x, y in zip(rgb(a), rgb(b)))


def sharp_on_every_screen():
    """Ask Windows for real pixels before the first window opens; without it a scaled screen shows a stretched, soft window."""
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except (AttributeError, OSError):
        pass


def wants_motion():
    """Whether Windows' "Animation effects" setting is on."""
    on = ctypes.c_int(1)
    try:
        ctypes.windll.user32.SystemParametersInfoW(0x1042, 0, ctypes.byref(on), 0)   # SPI_GETCLIENTAREAANIMATION
    except (AttributeError, OSError):
        pass
    return bool(on.value)


class Look:
    """The window's scale, fonts and drawn pictures."""

    def __init__(self, window, fonts_folder):
        self.window = window
        # the screen's scale, but never a window larger than the screen (a small laptop at 150%)
        self.scale = max(min(window.winfo_fpixels("1i") / 96, (window.winfo_screenheight() - 90) / WINDOW[1],
                             (window.winfo_screenwidth() - 20) / WINDOW[0]), 0.75)
        for name in FONT_FILES:                     # (for this program only: nothing is installed in Windows)
            path = Path(fonts_folder) / name
            try:
                if path.is_file():
                    ctypes.windll.gdi32.AddFontResourceExW(str(path), 0x10, None)
            except (AttributeError, OSError):
                pass
        known = set(tkfont.families(window))
        self.display = DISPLAY if DISPLAY in known else BODY if BODY in known else "Segoe UI"
        self.body = BODY if BODY in known else "Segoe UI"
        self.pictures = {}
        window.configure(bg=C.ground)
        style = ttk.Style(window)
        style.theme_use("clam")
        style.layout("Nova.Vertical.TScrollbar", [("Vertical.Scrollbar.trough", {"sticky": "ns", "children": [
            ("Vertical.Scrollbar.thumb", {"expand": "1", "sticky": "nswe"})]})])
        style.configure("Nova.Vertical.TScrollbar", troughcolor=C.ground, background=C.line, bordercolor=C.ground, lightcolor=C.line,
                        darkcolor=C.line, width=self(10), gripcount=0, relief="flat")
        style.map("Nova.Vertical.TScrollbar", background=[("active", C.accent), ("disabled", C.ground)],
                  lightcolor=[("active", C.accent), ("disabled", C.ground)], darkcolor=[("active", C.accent), ("disabled", C.ground)])

    def __call__(self, size):
        """`size`, given for a 100% screen, on this one."""
        return round(size * self.scale)

    def font(self, size, display=False):
        return (self.display if display else self.body, -self(size))

    def width(self, text, font):
        return tkfont.Font(self.window, font=font).measure(text)

    def picture(self, key, draw):
        """A drawn picture, made once. Kept here, because Tk forgets a picture nobody holds."""
        if key not in self.pictures:
            self.pictures[key] = ImageTk.PhotoImage(draw(), master=self.window)
        return self.pictures[key]

    def panel(self, width, height, fill=None, rim=None, back=None, round_by=8, line=1):
        """A box with soft corners. Sizes in real pixels, `round_by` and `line` for a 100% screen."""
        fill, rim, back = fill or C.panel, rim or C.line, back or C.ground

        def draw():
            big = 4
            image = Image.new("RGB", (width * big, height * big), back)
            ImageDraw.Draw(image).rounded_rectangle([0, 0, width * big - 1, height * big - 1], self(round_by) * big, fill=fill,
                                                    outline=rim if line else None, width=max(self(line), 1) * big if line else 0)
            return image.resize((width, height), Image.LANCZOS)
        return self.picture(("panel", width, height, fill, rim, back, round_by, line), draw)

    def icon(self, name, colour, back=None, size=22, turn=0):
        """done, todo, now, warn, on, off, left, right, play."""
        back = back or C.ground

        def draw():
            big = 6
            s = self(size) * big
            image = Image.new("RGB", (s, s), back)
            pen = ImageDraw.Draw(image)
            at = lambda *points: [(x * s, y * s) for x, y in points]  # noqa: E731
            line = round(s * 0.10)
            if name in ("done", "warn"):
                pen.ellipse([s * .04, s * .04, s * .96, s * .96], fill=colour)
            if name == "done":
                pen.line(at((.29, .52), (.44, .67), (.72, .35)), fill=back, width=line, joint="curve")
            elif name == "warn":
                pen.line(at((.5, .25), (.5, .56)), fill=back, width=line)
                pen.ellipse([s * .44, s * .66, s * .56, s * .78], fill=back)
            elif name == "todo":
                pen.ellipse([s * .08, s * .08, s * .92, s * .92], outline=colour, width=round(s * .07))
            elif name in ("on", "off"):
                pen.ellipse([s * .08, s * .08, s * .92, s * .92], outline=colour, width=round(s * .08))
                if name == "on":
                    pen.ellipse([s * .29, s * .29, s * .71, s * .71], fill=colour)
            elif name == "now":
                pen.ellipse([s * .08, s * .08, s * .92, s * .92], outline=mix(back, colour, .28), width=round(s * .10))
                pen.arc([s * .08, s * .08, s * .92, s * .92], turn - 90, turn + 10, fill=colour, width=round(s * .10))
            elif name == "play":
                pen.polygon(at((.24, .12), (.88, .5), (.24, .88)), fill=colour)
            elif name in ("left", "right"):
                points = ((.62, .2), (.34, .5), (.62, .8)) if name == "left" else ((.38, .2), (.66, .5), (.38, .8))
                pen.line(at(*points), fill=colour, width=line, joint="curve")
            return image.resize((self(size), self(size)), Image.LANCZOS)
        return self.picture(("icon", name, colour, back, size, turn), draw)

    def shorten(self, text, font, width, middle=False):
        """`text` on one line of at most `width` real pixels, with "…" for what does not fit (at the end, or in the middle for a
        path)."""
        measure = tkfont.Font(self.window, font=font).measure
        if measure(text) <= width:
            return text
        low, high = 0, len(text)
        while low < high:
            keep = (low + high + 1) // 2
            short = text[:keep // 3] + "…" + text[len(text) - (keep - keep // 3):] if middle else text[:keep] + "…"
            low, high = (keep, high) if measure(short) <= width else (low, keep - 1)
        return text[:low // 3] + "…" + text[len(text) - (low - low // 3):] if middle else text[:low].rstrip() + "…"

    def photo(self, path, width, tallest):
        """A picture file, `width` real pixels wide; one that would be taller than `tallest` is drawn smaller. None when it cannot
        be read."""
        key = ("photo", str(path), width, tallest)
        if key not in self.pictures:
            try:
                with Image.open(path) as file:
                    image = file.convert("RGB")
            except (OSError, ValueError, Image.DecompressionBombError):
                return None
            share = min(width / image.width, tallest / image.height)
            image = image.resize((max(round(image.width * share), 1), max(round(image.height * share), 1)), Image.LANCZOS)
            self.pictures[key] = ImageTk.PhotoImage(image, master=self.window)
        return self.pictures[key]


class Horizon:
    """The picture along the top: a planet's edge and the star that rises along it. `render(share, glow)` is the picture with
    the star `share` of the way (0 to 1); `glow` dims it (0 to 1), and `star` colours it."""

    def __init__(self, width, height, scale):
        self.width, self.height, self.scale = width, height, scale
        y, x = np.mgrid[0:height, 0:width].astype(np.float32)
        ground, sky, planet = (np.array(rgb(c), np.float32) for c in (C.ground, C.sky, C.planet))
        image = ground + (sky - ground) * (np.clip(y / height, 0, 1)[..., None] ** 1.5)
        if not C.light:             # (few and faint: they are company, not decoration)
            random = np.random.default_rng(1105)
            for _ in range(round(width * height / (4200 * scale * scale))):
                sx, sy, light = int(random.integers(width)), int(random.integers(height)), float(random.random()) ** 3
                image[sy, sx] += (np.array(rgb(C.text), np.float32) - image[sy, sx]) * (0.10 + 0.45 * light)
        # the planet: a circle far wider than the window; its edge runs across the picture, highest right of the middle
        self.radius = width * 1.42
        self.centre = (width * 0.60, height * 0.74 + self.radius)
        depth = np.hypot(x - self.centre[0], y - self.centre[1]) - self.radius       # (above the edge: positive)
        inside = np.clip(0.5 - depth, 0, 1)[..., None]
        self.base = image * (1 - inside) + planet * inside
        self.x, self.y = x, y
        self.line = np.exp(-(depth / (1.0 * scale)) ** 2)                            # the edge itself
        self.air = np.where(depth > 0, np.exp(-depth / (17 * scale)), np.exp(depth / (5 * scale)))   # and the air on it

    def edge(self, share):
        """Where the star stands."""
        x = self.width * (0.035 + 0.93 * min(max(share, 0), 1))
        return x, self.centre[1] - np.sqrt(max(self.radius ** 2 - (x - self.centre[0]) ** 2, 0))

    def render(self, share, glow=1.0, star=None):
        sx, sy = self.edge(share)
        dawn, star = (np.array(rgb(c), np.float32) for c in (C.dawn, star or C.star))
        behind = np.clip((sx - self.x) / (30 * self.scale), -1, 1) * 0.5 + 0.5       # lit up to the star, plain ahead of it
        near = np.exp(-np.abs(self.x - sx) / (130 * self.scale))[..., None]
        light = dawn + (star - dawn) * near * 0.8
        away = np.hypot(self.x - sx, self.y - sy) / self.scale
        image = self.base
        for strength in (self.air * (0.06 + glow * 0.30 * behind) + self.air * near[..., 0] * glow * 0.16,
                         self.line * (0.16 + glow * 0.74 * behind), np.exp(-away / 26) * 0.34 * glow):
            image = image + (light - image) * np.clip(strength, 0, 1)[..., None]
        core = np.clip((5.6 - away) * self.scale + 0.5, 0, 1) * (0.25 + 0.75 * glow)     # a plain, soft disc
        image = image + (star - image) * core[..., None]
        return Image.fromarray(np.clip(image, 0, 255).astype(np.uint8))


class Button(tk.Canvas):
    """A button that says what it does. kind: "main" (the one thing to do), "side" (a choice beside it) or "quiet" (text only).
    Works with the mouse and the keyboard (Tab, then Enter or Space)."""

    def __init__(self, master, look, text, command, kind="side", width=None, height=40, size=15, back=None, icon=None, align="center"):
        back = back or C.ground
        self.look, self.text, self.command, self.kind, self.back = look, text, command, kind, back
        self.size, self.icon, self.align = size, icon, align
        self.enabled, self.over, self.down = True, False, False
        room = look.width(text, look.font(size)) + (look(size + 10) if icon else 0)
        self.wide = look(width) if width else room + look(8 if kind == "quiet" else 44)
        self.tall = look(height)
        super().__init__(master, width=self.wide, height=self.tall, bg=back, highlightthickness=0, bd=0, takefocus=1)
        for event, change in (("<Enter>", {"over": True}), ("<Leave>", {"over": False, "down": False}), ("<ButtonPress-1>", {"down": True})):
            self.bind(event, lambda _e, change=change: self.show(**change))
        self.bind("<ButtonRelease-1>", self.released)
        for key in ("<Return>", "<space>", "<KP_Enter>"):
            self.bind(key, lambda _e: self.invoke())
        for event in ("<FocusIn>", "<FocusOut>"):
            self.bind(event, lambda _e: self.show())
        self.show()

    def released(self, event):
        pressed = self.down and 0 <= event.x < self.wide and 0 <= event.y < self.tall
        self.show(down=False)
        if pressed:
            self.invoke()

    def invoke(self):
        if self.enabled and self.command:
            self.command()

    def set(self, text=None, enabled=None, kind=None):
        if text is not None:
            self.text = text
        if kind is not None:
            self.kind = kind
        if enabled is not None:
            self.enabled = enabled
        self.show()

    def show(self, **change):
        for name, value in change.items():
            setattr(self, name, value)
        if not self.winfo_exists():
            return
        over, down = self.over and self.enabled, self.down and self.enabled
        focus = self.enabled and ringed(self) and not self.over
        self.configure(cursor="hand2" if self.enabled else "", takefocus=1 if self.enabled else 0)
        if self.kind == "main":
            fill = mix(C.accent, C.text, .30 if down else .16 if over else 0) if self.enabled else mix(self.back, C.accent, .16)
            ink, rim = (C.ink, fill) if self.enabled else (mix(self.back, C.text, .52), mix(self.back, C.accent, .16))
        elif self.kind == "side":
            fill = mix(self.back, C.accent, .24 if down else .13) if over else mix(self.back, C.text, .035)
            ink, rim = (C.text, C.accent if over else mix(C.line, C.text, .12)) if self.enabled else (mix(self.back, C.text, .42), C.line)
        else:
            fill, rim = self.back, None
            ink = (C.accent if over or focus else C.soft) if self.enabled else mix(self.back, C.text, .42)
        self.delete("all")
        if self.kind != "quiet":
            picture = self.look.panel(self.wide, self.tall, fill, C.text if focus else rim, self.back, round_by=7, line=2 if focus else 1)
            self.create_image(0, 0, image=picture, anchor="nw")
        font = self.look.font(self.size)
        room = self.look.width(self.text, font)
        gap = self.look(self.size + 10) if self.icon else 0
        left = (self.wide - room - gap) // 2 if self.align == "center" else self.look(2)
        if self.icon:
            self.create_image(left, self.tall // 2, image=self.look.icon(self.icon, ink, fill, self.size + 1), anchor="w")
        self.create_text(left + gap, self.tall // 2, text=self.text, font=font, fill=ink, anchor="w")
        if self.kind == "quiet" and (over or focus):
            base = self.tall // 2 + self.look(self.size * .72)
            self.create_line(left + gap, base, left + gap + room, base, fill=ink, width=max(self.look(1), 1))


class Row(tk.Canvas):
    """A name with a line about it, to pick (`on` True or False: a ring) or to open (`on` None: an arrow). Works with the mouse and
    the keyboard."""

    def __init__(self, master, look, name, about, command, width, on=None, enabled=True, back=None, tall=None):
        self.look, self.name, self.about, self.command, self.on, self.enabled, self.over = look, name, about, command, on, enabled, False
        self.back = back or C.ground
        self.wide, self.tall = look(width), look(tall or (56 if about else 38))
        super().__init__(master, width=self.wide, height=self.tall, bg=self.back, highlightthickness=0, bd=0, takefocus=1 if enabled else 0,
                         cursor="hand2" if enabled else "")
        self.bind("<Enter>", lambda _e: self.show(over=True))
        self.bind("<Leave>", lambda _e: self.show(over=False))
        self.bind("<ButtonRelease-1>", lambda e: self.invoke() if 0 <= e.x < self.wide and 0 <= e.y < self.tall else None)
        for key in ("<Return>", "<space>", "<KP_Enter>"):
            self.bind(key, lambda _e: self.invoke())
        for event in ("<FocusIn>", "<FocusOut>"):
            self.bind(event, lambda _e: self.show())
        self.show()

    def invoke(self):
        if self.enabled and self.command:
            self.command()

    def show(self, **change):
        for name, value in change.items():
            setattr(self, name, value)
        if not self.winfo_exists():
            return
        look, over = self.look, self.over and self.enabled
        focus = self.enabled and ringed(self) and not over
        fill = mix(self.back, C.accent, .13) if self.on else mix(self.back, C.accent, .13) if over else self.back
        rim = C.text if focus else mix(self.back, C.accent, .45) if self.on else fill
        name = C.text if self.enabled else mix(self.back, C.text, .48)
        about = C.soft if self.enabled else mix(self.back, C.text, .48)
        self.delete("all")
        self.create_image(0, 0, image=look.panel(self.wide, self.tall, fill, rim, self.back, round_by=7, line=1), anchor="nw")
        middle, left = self.tall // 2, look(14) if self.on is None else look(48)
        if self.on is None:
            if self.enabled:
                self.create_image(self.wide - look(12), middle, image=look.icon("right", C.accent if over else C.faint, fill, 16), anchor="e")
        else:
            self.create_image(look(14), middle, image=look.icon("on" if self.on else "off", C.accent if self.on else C.faint, fill, 20), anchor="w")
        room = self.wide - left - look(38)
        self.create_text(left, middle - (look(11) if self.about else 0), text=look.shorten(self.name, look.font(15), room), font=look.font(15), fill=name, anchor="w")
        if self.about:
            self.create_text(left, middle + look(11), text=look.shorten(self.about, look.font(13), room), font=look.font(13), fill=about, anchor="w")


class Scroll(tk.Frame):
    """An area that scrolls when its contents are taller: put them in `inside`, then call `ready`."""

    def __init__(self, master, look, width, height):
        super().__init__(master, bg=C.ground, width=look(width), height=look(height))
        self.pack_propagate(False)
        self.view = tk.Canvas(self, bg=C.ground, highlightthickness=0, bd=0, takefocus=0, yscrollincrement=look(20))
        self.bar = ttk.Scrollbar(self, command=self.view.yview, style="Nova.Vertical.TScrollbar")
        self.view.configure(yscrollcommand=self.bar.set)
        self.view.pack(side="left", fill="both", expand=True)
        self.inside = tk.Frame(self.view, bg=C.ground)
        self.view.create_window(0, 0, window=self.inside, anchor="nw")
        self.tall = look(height)

    def ready(self):
        self.update_idletasks()
        inside = self.inside.winfo_reqheight()
        self.view.configure(scrollregion=(0, 0, self.inside.winfo_reqwidth(), max(inside, self.tall)))
        if inside > self.tall:
            self.bar.pack(side="right", fill="y")
            window = self.winfo_toplevel()
            keys = {"<MouseWheel>": lambda e: self.move(-e.delta / 40), "<Next>": lambda _e: self.move(18), "<Prior>": lambda _e: self.move(-18),
                    "<Down>": lambda _e: self.move(3), "<Up>": lambda _e: self.move(-3)}
            for key, action in keys.items():        # (the whole window scrolls it, wherever the mouse is; until the page goes)
                window.bind(key, action)
            self.bind("<Destroy>", lambda e: [window.unbind(key) for key in keys] if e.widget is self else None)

    def move(self, lines):
        self.view.yview_scroll(round(lines), "units")


KEYBOARD = [False]                  # whether you move with the keyboard now: only then is the focused control ringed


def keyboard_ring(window):
    """Show where the keyboard is once Tab or an arrow is used, and stop when the mouse is."""
    def use(on):
        if KEYBOARD[0] != on:
            KEYBOARD[0] = on
            widget = focus_of(window)
            if isinstance(widget, (Button, Row)):
                widget.show()
    window.bind_all("<KeyPress>", lambda e: use(True) if e.keysym in ("Tab", "ISO_Left_Tab", "Up", "Down", "Left", "Right") else None, add="+")
    window.bind_all("<ButtonPress>", lambda _e: use(False), add="+")


def ringed(widget):
    return KEYBOARD[0] and focus_of(widget) is widget


def focus_of(widget):
    try:
        return widget.focus_get()
    except KeyError:                # (the focus is in a file window of Windows' own)
        return None


def title_bar(window):
    """Windows draws the title bar: ask for the window's colour (Windows 11), or at least light or dark (Windows 10)."""
    try:
        window.update_idletasks()
        frame = ctypes.c_void_p(int(window.wm_frame(), 16))
        colour = rgb(C.ground)
        for name, value in ((20, 0 if C.light else 1), (35, colour[0] | colour[1] << 8 | colour[2] << 16)):   # DWMWA_USE_IMMERSIVE_DARK_MODE, DWMWA_CAPTION_COLOR
            ctypes.windll.dwmapi.DwmSetWindowAttribute(frame, name, ctypes.byref(ctypes.c_int(value)), 4)
    except (AttributeError, OSError, ValueError):
        pass


def window_icon(window):
    """The star over the edge, small."""
    images = []
    for size in (16, 32, 48, 256):
        big = 4 if size < 256 else 1
        horizon = Horizon(size * big, size * big, size * big / 60)
        images.append(ImageTk.PhotoImage(horizon.render(0.62).resize((size, size), Image.LANCZOS), master=window))
    window.iconphoto(True, *reversed(images))
    window.setup_icons = images


def accept_drops(window, dropped):
    """Files and folders dropped on the window: dropped([Path]). Returns whether Windows takes part."""
    try:
        user, shell, common = ctypes.WinDLL("user32"), ctypes.WinDLL("shell32"), ctypes.WinDLL("comctl32")
        word = ctypes.c_size_t
        handler_type = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, ctypes.c_void_p, ctypes.c_uint, word, word, word, word)
        common.SetWindowSubclass.argtypes = [ctypes.c_void_p, handler_type, word, word]
        common.DefSubclassProc.argtypes = [ctypes.c_void_p, ctypes.c_uint, word, word]
        common.DefSubclassProc.restype = ctypes.c_ssize_t
        shell.DragAcceptFiles.argtypes = [ctypes.c_void_p, ctypes.c_int]
        shell.DragQueryFileW.argtypes = [word, ctypes.c_uint, ctypes.c_wchar_p, ctypes.c_uint]
        shell.DragFinish.argtypes = [word]
        waiting = SimpleQueue()

        def handle(hwnd, message, wparam, lparam, _id, _data):
            if message != 0x0233:       # WM_DROPFILES
                return common.DefSubclassProc(hwnd, message, wparam, lparam)
            paths = []
            for i in range(shell.DragQueryFileW(wparam, 0xFFFFFFFF, None, 0)):
                size = shell.DragQueryFileW(wparam, i, None, 0) + 1
                text = ctypes.create_unicode_buffer(size)
                shell.DragQueryFileW(wparam, i, text, size)
                paths.append(Path(text.value))
            shell.DragFinish(wparam)
            waiting.put(paths)          # (Tk is not called from inside Windows' own call)
            return 0

        window.update_idletasks()
        frame = int(window.wm_frame(), 16)
        window.drop_handler = handler_type(handle)
        if not common.SetWindowSubclass(frame, window.drop_handler, 1, 0):
            return False
        shell.DragAcceptFiles(frame, 1)
        for message in (0x0233, 0x0049):        # (also when Setup was started as administrator)
            user.ChangeWindowMessageFilterEx(ctypes.c_void_p(frame), message, 1, None)

        def look():
            while not waiting.empty():
                dropped(waiting.get())
            window.after(150, look)

        look()
        return True
    except (AttributeError, OSError, ValueError):
        return False


def fonts_folder(root):
    return Path(root) / "localization" / "fonts"


def open_folder(path):
    os.startfile(str(path))
