"""What a clean build of a game's code gives: packs/<title>/made.json, the SHA-256 of every file between the game's program and
the finished executable (the analysis, the memory images, the compiled parts).

A build that has an earlier one beside it (Phantasy Star Nova's Setup, when it updates) takes each of these files from there
when it is the very file a clean build would make, and skips the work that makes it: an update that changes only the runtime
then neither analyses, translates nor compiles the game again. A file that is missing or different in any byte is made as
always, so the worst case is the long build.

The list says what it is for, and is not used for anything else:
  translate   the recompiler's sources and the commands that run them, with the pack's hooks and seeds in them
  compile     rt.h, the forced include, LibAtrac9, the compiler and its flags (runtime/build.py --part-inputs)
  game        the game's program and the firmware modules
So a change to any of them turns the list off until it is written again from a clean build (`vitarecomp made <title> write`).
"""
import hashlib
import json
import os
import shutil

NAME = "made.json"
SCHEMA = 1
CHUNK = 1 << 22


def digest(path):
    """a file's SHA-256; an object file's without the time of compiling, which the compiler writes at bytes 4 to 7"""
    h = hashlib.sha256()
    with open(path, "rb") as f:
        if path.endswith(".o"):
            head = f.read(8)
            h.update(head[:4] + b"\0\0\0\0")
        while block := f.read(CHUNK): h.update(block)
    return h.hexdigest()


def same(path, expected):
    """whether `path` is there and is the listed file; one that can't be read is not"""
    try: return os.path.isfile(path) and digest(path) == expected
    except OSError: return False


def text_digest(paths, words=()):
    """one SHA-256 for some source files, by name, in either line ending, and for some words"""
    h = hashlib.sha256()
    for p in paths:
        with open(p, "rb") as f: data = f.read().replace(b"\r\n", b"\n")
        h.update(f"{os.path.basename(p)}\0{len(data)}\0".encode() + data)
    h.update("\0".join(words).encode())
    return h.hexdigest()


def load(pack):
    """a pack's list, or None when it has none this program understands"""
    try:
        with open(os.path.join(pack, NAME), encoding="utf-8") as f: made = json.load(f)
    except (OSError, ValueError): return None
    if not isinstance(made, dict) or made.get("schema") != SCHEMA: return None
    files = made.get("files")
    if not isinstance(files, dict) or not files or not isinstance(made.get("game"), dict): return None
    return made if all(is_listed_name(n) and isinstance(h, str) for n, h in files.items()) else None


def is_listed_name(name):
    """a plain path below the title's folder: the names are joined to folders files are written into"""
    parts = name.split("/")
    return parts[0] in ("analysis", "recomp") and len(parts) > 1 and all(p not in ("", ".", "..") and "\\" not in p and ":" not in p for p in parts)


def write(pack, made):
    path = os.path.join(pack, NAME)
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f: f.write(json.dumps({"schema": SCHEMA, **made}, indent=1) + "\n")
    os.replace(path + ".tmp", path)
    return path


def place(folder, name):
    return os.path.join(folder, *name.split("/"))


def take(title, files, builds):
    """copy every listed file `title` (a title's folder) lacks from the first of `builds` (other title folders) that has the
    very same one. Returns (the names now in place, how many were copied)"""
    ready, copied = set(), 0
    for name, expected in files.items():
        own = place(title, name)
        if not same(own, expected):
            source = next((f for f in (place(b, name) for b in builds) if same(f, expected)), None)
            if not source: continue
            os.makedirs(os.path.dirname(own), exist_ok=True)
            shutil.copyfile(source, own + ".tmp")
            os.replace(own + ".tmp", own)
            copied += 1
        ready.add(name)
    return ready, copied


def of_unit(files, base, image):
    """the listed files one translated program needs instead of its C: its memory image and its compiled parts"""
    unit = {}
    for name, h in files.items():
        folder, _, leaf = name.rpartition("/")
        stem, ext = os.path.splitext(leaf)
        if name == f"recomp/{image}.img" or (ext == ".o" and folder == "recomp/obj_win" and (stem == base or stem.startswith(base + "_part"))):
            unit[name] = h
    return unit if f"recomp/{image}.img" in unit and f"recomp/obj_win/{base}.o" in unit else {}
