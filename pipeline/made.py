"""What a clean build of a game's code gives: packs/<title>/made.json, the SHA-256 of every file between the game's program and
the finished executable (the analysis, the memory images, the compiled parts).

A build that has an earlier one beside it (Phantasy Star Nova's Setup, when it updates) takes each of these files from there
when it is the very file a clean build would make, and skips the work that makes it: an update that changes only the runtime
then neither analyses, translates nor compiles the game again. A file that is missing or different in any byte is made as
always, so the worst case is the long build.

The compiler does not always give the same file for the same C. So the list also has the SHA-256 of the translated C
("code"): a part that is not the listed file is compiled from the earlier build's C when that is the listed one, without
translating the game, and the build notes it (compiled.json) for the next update.

The list says what it is for, and is not used for anything else:
  translate   the recompiler's sources and the commands that run them, with the pack's hooks and seeds in them
  compile     rt.h, the forced include, LibAtrac9, the compiler and its flags (runtime/build.py --part-inputs)
  game        the game's program and the firmware modules
So a change to any of them turns the list off until it is written again from a clean build (`vitarecomp made <title> write`).
"""
import hashlib
import json
import os
import re
import shutil

NAME = "made.json"
RECORD = "recomp/obj_win/compiled.json"      # (a build's own note, see compiled)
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
    code = made.get("code")
    if not isinstance(files, dict) or not files or not isinstance(code, dict) or not isinstance(made.get("game"), dict) or not isinstance(made.get("compile"), str): return None
    return made if all(is_listed_name(n) and isinstance(h, str) for n, h in [*files.items(), *code.items()]) else None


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


def code_name(name):
    """the C file a compiled part comes from: recomp/obj_win/x.o -> recomp/x.c"""
    return "recomp/" + name.rpartition("/")[2][:-2] + ".c"


def header_name(name):
    """the header that C file includes: its program's (x, x_part7 -> recomp/x.h)"""
    return "recomp/" + re.sub(r"_part\d+$", "", name.rpartition("/")[2][:-2]) + ".h"


def compiled(title, made):
    """{a part: its SHA-256} for the parts `title` has that were compiled from the listed C by the listed compiler and still
    are another file than the listed one. The compiler does not always write the same code for a C file (game_part98 of
    Phantasy Star Nova up to 0.3.8: eight compiles, six files), so a build notes those it made (note), and they count as finished"""
    try:
        with open(place(title, RECORD), encoding="utf-8") as f: record = json.load(f)
    except (OSError, ValueError): return {}
    if not isinstance(record, dict) or record.get("compile") != made["compile"] or not isinstance(record.get("parts"), dict): return {}
    return {n: p["object"] for n, p in record["parts"].items() if n in made["files"] and isinstance(p, dict) and isinstance(p.get("object"), str)
            and p.get("code") == made["code"].get(code_name(n), "none")}


def note(title, made, names):
    """write down which of these parts of `title` are not the listed file though they come from the listed C.
    {a part: True when that is known (copied from a build that noted it), False to look at the C beside it}"""
    parts = compiled(title, made)
    for n, known in names.items():
        parts.pop(n, None)
        found = digest(place(title, n))
        if found != made["files"][n] and (known or has_code(title, n, made)): parts[n] = found
    path = place(title, RECORD)
    if not parts and not os.path.isfile(path): return
    with open(path + ".tmp", "w", encoding="utf-8", newline="\n") as f:
        f.write(json.dumps({"compile": made["compile"], "parts": {n: {"code": made["code"][code_name(n)], "object": parts[n]} for n in sorted(parts)}}, indent=1) + "\n")
    os.replace(path + ".tmp", path)


def finished(title, name, made):
    """whether `title` has this file as a clean build gives it: the listed one, or one it noted itself"""
    path = place(title, name)
    try: found = digest(path) if os.path.isfile(path) else None
    except OSError: found = None
    return found is not None and (found == made["files"][name] or found == compiled(title, made).get(name))


def has_code(title, name, made):
    """whether `title` has the very C a part is compiled from"""
    return all(same(place(title, n), made["code"].get(n)) for n in (code_name(name), header_name(name)))


def copy(source, target):
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copyfile(source, target + ".tmp")
    os.replace(target + ".tmp", target)


def take(title, made, builds):
    """copy every listed file `title` (a title's folder) lacks from the first of `builds` (other title folders) that has it
    finished. A part none of them has: its C, when one has that, so that only this part must be compiled. Returns (the names
    now in place, how many were copied, the names whose C is in place instead)"""
    ready, copied, to_compile = set(), 0, set()
    for name in made["files"]:
        if finished(title, name, made): ready.add(name); continue
        own, source = place(title, name), next((b for b in builds if finished(b, name, made)), None)
        if source:
            copy(place(source, name), own)
            if name.endswith(".o"): note(title, made, {name: True})
            copied += 1
            ready.add(name)
        elif name.endswith(".o"):
            if os.path.isfile(own): os.remove(own)
            if not has_code(title, name, made):
                source = next((b for b in builds if has_code(b, name, made)), None)
                if not source: continue
                for n in (code_name(name), header_name(name)): copy(place(source, n), place(title, n))
            to_compile.add(name)
    return ready, copied, to_compile


def of_unit(files, base, image):
    """the listed files one translated program needs instead of its C: its memory image and its compiled parts"""
    unit = []
    for name in files:
        folder, _, leaf = name.rpartition("/")
        stem, ext = os.path.splitext(leaf)
        if name == f"recomp/{image}.img" or (ext == ".o" and folder == "recomp/obj_win" and (stem == base or stem.startswith(base + "_part"))):
            unit.append(name)
    return unit if f"recomp/{image}.img" in unit and f"recomp/obj_win/{base}.o" in unit else []


def without_code(title, names, made):
    """those of these parts that are not finished and have no C beside them to compile them from"""
    def written(name):
        try:
            with open(place(title, code_name(name)), "rb") as f: return not f.read(6) == b"#error"   # (NO_CODE of vitarecomp.py)
        except OSError: return False
    return [n for n in names if n.endswith(".o") and not written(n) and not finished(title, n, made)]
