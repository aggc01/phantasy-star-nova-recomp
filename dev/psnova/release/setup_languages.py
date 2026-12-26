"""Languages the game can use: the English that Setup builds, the original Japanese, and translations you add yourself.

A translation is added from the files its makers publish, unchanged: a ZIP, a folder or a .cpk. What the game can load are
whole archives in the game's own format (CRI CPK), the ones a rePatch translation for the Vita replaces:
NOVA_FileList_Vita_patch.cpk (texts, menus, pictures), NOVA_FileList_Vita_movie.cpk (movies), and one per add-on
(<label>.cpk). Each is recognised by what is in it, not by its file name, and is taken only when it holds everything the
game's own archive holds, so one made for another version is refused before the game sees it.

They are kept in NovaData\\Languages\\<code>, outside the builds, so an update or a repair keeps them; each build gets them in
its fs\\lang\\<code>, where the game looks (runtime/core/io.c host_lang) and lists them in F10, Game, Language. The code of
another English translation starts with "en-": what it does not have (add-ons, movies) then comes from Setup's English.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import re
import shutil
import sys
import zipfile

from setup_generations import atomic_json, read_json, remove_tree, sha256_file
from setup_sources import ADDON_LABEL, DAMAGED, SetupError, human, safe_member_path

ARCHIVES = ("NOVA_FileList_Vita.cpk", "NOVA_FileList_Vita_patch.cpk", "NOVA_FileList_Vita_movie.cpk")
WHAT = {ARCHIVES[0]: "game data", ARCHIVES[1]: "texts and menus", ARCHIVES[2]: "movies"}
RECORD = "translation.json"
OWN = "en"                          # the English Setup builds
ORIGINAL = "original"               # the game's name for no translation at all (io.c)
SAME = 0.98                         # how much of the game's own archive a translated one must hold
NAME_BYTES = 60                     # what the game's menu can hold (overlay.cpp: 64 with the end mark)
FOLDER_LIMIT = 20000


@dataclass
class Part:
    """One archive of a translation: where it is now, and where the game looks for it under fs\\lang\\<code>."""
    target: str
    path: Path
    member: str = ""                # its place in the ZIP or the folder
    size: int = 0


@dataclass
class Translation:
    source: Path
    parts: list = field(default_factory=list)
    name: str = ""                  # a name to begin with, from the file's own
    english: bool = True            # a guess, from the same
    notes: list = field(default_factory=list)

    @property
    def contents(self) -> str:
        return contents([part.target for part in self.parts])


def contents(targets) -> str:
    """What a translation covers, in words."""
    words = [WHAT[name] for name in ARCHIVES if name in targets]
    addons = sum(1 for target in targets if target not in WHAT)
    words += [f"{addons} add-on{'s' if addons != 1 else ''}"] if addons else []
    return ", ".join(words[:-1]) + (" and " if words[1:] else "") + words[-1] if words else "nothing"


# ---- reading archives

def cpk_module(engine: Path):
    folder = str(Path(engine) / "pipeline" / "cri")
    if folder not in sys.path:
        sys.path.insert(0, folder)
    import cpk
    return cpk


def listing(engine: Path, path: Path) -> set:
    """The names in a CPK, in small letters. Raises SetupError when it is no whole CPK."""
    cpk = cpk_module(engine)
    try:
        archive = cpk.Cpk(str(path))
    except Exception as error:   # noqa: BLE001 -- (whatever a damaged table leads the reader into)
        raise SetupError(f"{path.name} is not a game archive that can be read ({error}).") from error
    try:
        end = max((e["offset"] + e["size"] for e in archive.entries), default=0)
        if not archive.entries or end > archive.file_size:
            raise SetupError(f"{path.name} is not complete: it ends before its own list says. Download it again.")
        return {e["path"].lower() for e in archive.entries}
    finally:
        archive.close()


def recognise(engine: Path, fs: Path, path: Path, name: str) -> str:
    """Which of the game's archives this one stands in for, by its contents: its place under fs\\lang\\<code>. Raises SetupError."""
    names = listing(engine, path)
    order = sorted(ARCHIVES, key=lambda own: own.lower() != name.lower())       # (its own name first)
    best = 0.0
    for own in order:
        original = fs / "app0" / own
        if not original.is_file():
            continue
        wanted = listing(engine, original)
        share = len(wanted & names) / len(wanted)
        if share >= SAME:
            return own
        best = max(best, share)
    label = Path(name).stem.upper()
    if ADDON_LABEL.fullmatch(label):
        original = fs / "addcont0" / label / f"{label}.cpk"
        if not original.is_file():
            raise SetupError(f"{name} is for the add-on {label}, which is not installed.")
        wanted = listing(engine, original)
        if len(wanted & names) >= SAME * len(wanted):
            return f"addcont0/{label}/{label}.cpk"
    raise SetupError(f"{name} does not fit this game: it holds " + (f"{best:.0%} of the files" if best else "none of the files")
                     + " the game's own archive has. It may be made for another version. This is version 1.05.")


# ---- looking at what was chosen

UNREADABLE = {".7z": "a 7z file", ".rar": "a RAR file", ".xdelta": "a difference file (xdelta)", ".vcdiff": "a difference file (vcdiff)",
              ".ppf": "a difference file (PPF)", ".vpk": "a Vita app (VPK)"}


def guess(name: str) -> tuple:
    """(a name to offer, whether it looks like English) from a file or folder name."""
    words = " ".join(re.sub(r"[_\-+]+", " ", name).split())
    english = bool(re.search(r"\b(en|eng|english|enpatch)\b|arks", words, re.I)) or not re.search(
        r"\b(ko|kor|kr|korean|focuslite|fr|french|de|german|es|spanish|pt|ptbr|portuguese|it|italian|ru|russian|zh|cn|chinese|ar|arabic|vi|th|id)\b", words, re.I)
    return cut(words), english


def cut(name: str) -> str:
    """A name on one line, no longer than the game's menu can hold."""
    name = " ".join("".join(c for c in name if c.isprintable()).replace("#", " ").split())       # ("##" hides the rest in its menu)
    while len(name.encode("utf-8")) > NAME_BYTES:
        name = name[:-1]
    return name.strip()


def look(engine: Path, fs: Path, source: Path, scratch: Path, report=lambda text: None) -> Translation:
    """What the chosen ZIP, folder or .cpk holds that the game can use. A ZIP's archives are unpacked to `scratch`, which the
    caller removes. Raises SetupError, saying what is wrong with the file."""
    source = Path(source)
    if not source.exists():
        raise SetupError(f"{source} is not there any more.")
    name, english = guess(source.name if source.is_dir() else source.stem)
    found = Translation(source, name=name, english=english)
    if source.is_dir():
        files = []
        for i, path in enumerate(source.rglob("*")):
            if i > FOLDER_LIMIT:
                raise SetupError(f"{source} holds too many files to look through. Choose the folder of the translation itself.")
            files += [path] if path.is_file() else []
        candidates = [(path.name, path, str(path.relative_to(source))) for path in files if path.suffix.lower() == ".cpk"]
        others = [path.name for path in files if path.suffix.lower() != ".cpk"]
    elif source.suffix.lower() in UNREADABLE:
        raise SetupError(f"{source.name} is {UNREADABLE[source.suffix.lower()]}. Setup reads a ZIP, a folder or a .cpk file: "
                         "extract it first (or follow the steps that came with it), then choose the folder.")
    elif zipfile.is_zipfile(source):
        candidates, others = unpack(source, scratch, report)
    else:
        candidates, others = [(source.name, source, "")], []
    if not candidates:
        odd = next((n for n in others if Path(n).suffix.lower() in UNREADABLE), None)
        raise SetupError(f"{source.name} holds no .cpk archive, which is what the game loads."
                         + (f" It holds {odd}, {UNREADABLE[Path(odd).suffix.lower()]}: extract or apply that first." if odd else ""))
    problems = []
    for file_name, path, member in candidates:
        report(f"Reading {file_name}")
        try:
            target = recognise(engine, fs, path, file_name)
        except SetupError as error:
            problems.append(str(error))
            continue
        twin = next((part for part in found.parts if part.target == target), None)
        if twin:
            raise SetupError(f"Two files in it are for the same thing ({contents([target])}): {twin.member or twin.path.name} and {member or path.name}. "
                             "Choose the .cpk file you want on its own.")
        found.parts.append(Part(target, path, member, path.stat().st_size))
    if not found.parts:
        raise SetupError(problems[0])
    found.notes = [f"Not used: {problem}" for problem in problems]
    if any(Path(n).name.lower() in ("eboot.bin", "eboot.bin.elf") for n in others):
        found.notes.append("It also changes the game's program (eboot.bin), which cannot be used on a PC. If its texts do not show as they "
                           "should, that is why.")
    return found


def unpack(source: Path, scratch: Path, report) -> tuple:
    """([(name, unpacked path, member)] for a ZIP's .cpk files, the names of its other files)."""
    candidates, others = [], []
    try:
        with zipfile.ZipFile(source) as archive:
            members = [m for m in archive.infolist() if not m.is_dir()]
            wanted = [m for m in members if m.filename.lower().endswith(".cpk")]
            others = [m.filename for m in members if m not in wanted]
            size = sum(m.file_size for m in wanted)
            scratch.mkdir(parents=True, exist_ok=True)
            free = shutil.disk_usage(scratch).free
            if size + 1024**3 > free:
                raise SetupError(f"Setup needs {human(size + 1024**3)} of free space to unpack it, and {human(free)} is free.")
            for index, member in enumerate(wanted):
                report(f"Unpacking {Path(member.filename).name} ({human(member.file_size)})")
                target = safe_member_path(scratch / str(index), Path(member.filename.replace("\\", "/")).name)
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(member) as stream, target.open("wb") as out:
                    shutil.copyfileobj(stream, out, 4 * 1024**2)
                candidates.append((target.name, target, member.filename))
    except SetupError:
        raise
    except RuntimeError as error:
        raise SetupError(f"{source.name} is protected with a password. Extract it yourself, then choose the folder.") from error
    except (NotImplementedError, OSError, *DAMAGED) as error:
        raise SetupError(f"{source.name} could not be unpacked ({error}). Download it again, or extract it yourself and choose the folder.") from error
    return candidates, others


# ---- the languages that are there

def code_for(root: Path, name: str, english: bool) -> str:
    """The folder a translation goes to: the one of the same name when it was added before, else a new one."""
    for item in added(root):
        if item["name"].lower() == name.lower() and item["english"] == english:
            return item["code"]
    slug = re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")[:22].strip("-") or "translation"
    if english:
        slug = "en-" + (slug[3:] if slug.startswith("en-") else slug)
    elif slug.split("-")[0] == OWN or slug == ORIGINAL:       # ("en-..." would be taken for English)
        slug = "x-" + slug
    code, number = slug, 1
    while (root / code).exists():
        number += 1
        code = f"{slug}-{number}"
    return code


def added(root: Path) -> list:
    """[{"code", "name", "english", "targets", "size"}] for the translations in NovaData\\Languages, by name."""
    items = []
    for folder in root.iterdir() if root.is_dir() else []:
        record = read_json(folder / RECORD) if folder.is_dir() and not folder.name.startswith(".") else None
        if isinstance(record, dict) and isinstance(record.get("files"), dict):
            items.append({"code": folder.name, "name": str(record.get("name") or folder.name), "english": bool(record.get("english")),
                          "targets": sorted(record["files"]), "size": sum(int(f.get("size", 0)) for f in record["files"].values())})
    return sorted(items, key=lambda item: item["name"].lower())


def keep(root: Path, found: Translation, name: str, english: bool, report=lambda text: None) -> str:
    """Copy a translation into NovaData\\Languages. Returns its code. The one of the same name is replaced only by a whole copy."""
    name = cut(name) or found.name or "Translation"
    if name.lower() in ("english", "japanese", "japanese (original)", "original"):
        raise SetupError(f"The game has a language called {name} already. Give the translation another name.")
    code = code_for(root, name, english)
    new = root / f".{code}.new"
    size = sum(part.size for part in found.parts)
    root.mkdir(parents=True, exist_ok=True)
    free = shutil.disk_usage(root).free
    if free < 2 * size + 512 * 1024**2:
        raise SetupError(f"Setup needs {human(2 * size + 512 * 1024**2)} of free space to add it, and {human(free)} is free.")
    remove_tree(new)
    try:
        files = {}
        for part in found.parts:
            report(f"Adding {contents([part.target])} ({human(part.size)})")
            target = new / part.target
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(part.path, target)
            files[part.target] = {"size": part.size, "sha256": sha256_file(target)}
        (new / "language.txt").write_text(name + "\n", encoding="utf-8", newline="\n")
        atomic_json(new / RECORD, {"schema": 1, "name": name, "english": english, "source": found.source.name, "files": files})
        swap(new, root / code)
    finally:
        remove_tree(new)
    return code


def swap(new: Path, target: Path) -> None:
    """Put the folder `new` at `target`; what was there goes only once that is done."""
    old = target.with_name(f".{target.name}.old")
    remove_tree(old)
    if target.exists():
        target.replace(old)
    new.replace(target)
    remove_tree(old)


def same_files(a: Path, b: Path) -> bool:
    def files(root):
        return {p.relative_to(root).as_posix(): (p.stat().st_size, p.stat().st_mtime_ns) for p in root.rglob("*") if p.is_file()}
    return b.is_dir() and files(a) == files(b)


def sync(root: Path, fs: Path, report=lambda text: None) -> int:
    """Give a build the translations in NovaData\\Languages, and take out those that are not there any more. Setup's English and
    folders put there by hand (no translation.json) are left alone. The files are linked where the drive can do that, so a
    translation takes its space once. Returns how many the build has."""
    wanted = {item["code"]: root / item["code"] for item in added(root)}
    lang = fs / "lang"
    for folder in list(lang.iterdir()) if lang.is_dir() else []:
        if folder.is_dir() and folder.name not in wanted and (folder / RECORD).is_file():
            remove_tree(folder)
    for code, folder in wanted.items():
        if same_files(folder, lang / code):
            continue
        new = lang / f".{code}.new"
        remove_tree(new)
        for path in folder.rglob("*"):
            if path.is_file():
                target = new / path.relative_to(folder)
                target.parent.mkdir(parents=True, exist_ok=True)
                try:
                    os.link(path, target)
                except OSError:
                    shutil.copy2(path, target)
        swap(new, lang / code)
    if wanted:
        report(f"Translations in the game: {len(wanted)}")
    return len(wanted)


def keep_placed(before: Path, fs: Path, report=lambda text: None) -> int:
    """Language folders put by hand into the build the game plays now go on into a new build. What that has already stays."""
    kept = 0
    for folder in sorted((before / "lang").iterdir()) if (before / "lang").is_dir() else []:
        target = fs / "lang" / folder.name
        if not folder.is_dir() or folder.name.startswith(".") or folder.name == OWN or target.exists() or (folder / RECORD).is_file():
            continue
        new = target.with_name(f".{folder.name}.new")
        remove_tree(new)
        shutil.copytree(folder, new)
        swap(new, target)
        kept += 1
    if kept:
        report(f"Languages kept from the build before: {kept}")
    return kept


# ---- the one in use: the "language" line in the game's settings.ini

def in_use(settings: Path) -> str:
    """The code the game uses at its next start: what its settings say, else Setup's English."""
    try:
        text = settings.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return OWN
    value = OWN
    for raw in text.splitlines():
        key, equals, rest = raw.partition("=")
        if equals and key.strip() == "language" and not raw.lstrip().startswith(("#", ";")):
            value = rest.strip() or ORIGINAL
    return value


def use(settings: Path, code: str) -> None:
    """Write the language into the game's settings; every other line stays as it is. The game must be closed."""
    raw = settings.read_bytes() if settings.is_file() else b""
    end = b"\r\n" if b"\r\n" in raw else b"\n"
    lines, written = [], False
    for one in raw.splitlines():
        if one.partition(b"=")[0].strip() == b"language" and b"=" in one:
            if written:
                continue
            one, written = b"language = " + code.encode("ascii"), True
        lines.append(one)
    if not written:
        lines.append(b"language = " + code.encode("ascii"))
    new = settings.with_name(settings.name + ".new")
    new.write_bytes(end.join(lines) + end)
    new.replace(settings)
