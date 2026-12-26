"""Find the Phantasy Star Nova base game, update, license and firmware in what the player pointed at.

The player can give setup a base-game PKG and an update PKG, one ZIP that holds both, or extracted folders. This
module reads each selection's own metadata, decides which package is the 1.00 base and which is the 1.05 update, and
checks the license, all before setup writes anything. It also streams ZIP members to scratch files for the importer, and
finds the game's add-ons (DLC) in and beside the same selections. GameFiles, at the end, does the finding for the setup
window: any files and folders, in any order, sorted into what setup needs.
Nothing here decrypts a game: a PKG's identity comes from its header and an unencrypted file table.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import time
import zipfile
import zlib

ENGINE = Path(__file__).resolve().parent / "engine"
sys.path.insert(0, str(ENGINE / "decrypt"))
from vitadecrypt import pkg as PKG  # noqa: E402
from vitadecrypt import rif as RIF  # noqa: E402
from vitadecrypt import sfo as SFO  # noqa: E402

TITLE = "PCSG00351"
CONTENT = "JP0177-PCSG00351_00-NOVAAPPLICATION0"
BASE_VERSION = "1.00"
UPDATE_VERSION = "1.05"
NAME = "Phantasy Star Nova"
GAME_FIELD = "Game"
UPDATE_FIELD = "Update"
LICENSE_FIELD = "Game license"
NoNpDrm_AID = 0x0123456789ABCDEF   # the account id of a license that decrypts away from a console (pipeline/licenses.py)
PKG_MAGIC = b"\x7fPKG"
ZIP_MAGICS = (b"PK\x03\x04", b"PK\x05\x06")
READ = 4 * 1024 * 1024
TABLE_LIMIT = 256 * 1024 * 1024    # a PKG's header and file table lie in its first bytes; a ZIP member is read forward this far at most


class SetupError(Exception):
    pass


@dataclass
class Package:
    """One thing setup will import: a role, and where it is."""
    role: str                       # "base" | "update"
    form: str                       # "folder" | "pkg" | "zip"
    path: Path                      # the folder, the PKG file, or the ZIP file
    member: str | None = None       # the member's name inside the ZIP
    index: int | None = None        # and its position in the ZIP's listing (a name can repeat)
    size: int = 0
    version: str = ""
    embedded_license: bool = False
    sha256: str = ""                # of the PKG's bytes, set by fingerprint()
    field: str = ""                 # the setup field it came from, for messages

    @property
    def label(self) -> str:
        return f"{self.path} ({self.member})" if self.member else str(self.path)


@dataclass
class Sources:
    base: Package
    update: Package
    license: Path | None = None
    license_sha256: str = ""
    notes: list = field(default_factory=list)


@dataclass
class Found:
    """What one selected file, ZIP member or folder turned out to be."""
    package: Package
    explicit: bool                  # selected directly (any problem stops setup) rather than found inside a ZIP
    ok: bool = False
    problem: str = ""
    rank: int = 9                   # how relevant the problem is when a role stays empty (lower is more relevant)


def human(size: int) -> str:
    return f"{size / 1024**3:.1f} GB" if size >= 1024**3 else f"{size / 1024**2:.0f} MB"


# ---- looking at a selected path

def classify(path: Path, field_name: str) -> str:
    if path.is_dir():
        return "folder"
    if not path.exists():
        raise SetupError(f"{field_name}: the file or folder was not found:\n{path}")
    try:
        with path.open("rb") as stream:
            head = stream.read(4)
    except OSError as error:
        raise SetupError(f"{field_name}: {path} cannot be read ({error}).") from error
    if head == PKG_MAGIC:
        return "pkg"
    if head in ZIP_MAGICS:
        return "zip"
    raise SetupError(f"{field_name}: {path} is not a PKG or a ZIP file. Choose the game's .pkg file, a .zip that "
                     "holds the PKG files, or an extracted game folder.")


class PrefixReader:
    """read(offset, n) over a stream that can only be read forward, for a PKG inside a ZIP: the header, file table and
    param.sfo all lie near the start, so the bytes read so far are kept and nothing is read twice."""

    def __init__(self, stream, size: int):
        self.stream, self.size, self.buffer = stream, size, bytearray()

    def __call__(self, offset: int, count: int) -> bytes:
        end = offset + count
        if offset < 0 or end > self.size:
            raise PKG.PkgError("the file ends before its own header says it does -- truncated download?")
        if end > TABLE_LIMIT:
            raise PKG.PkgError("its file table is not where a PKG's is -- not a normal PKG")
        while len(self.buffer) < end:
            chunk = self.stream.read(min(READ, end - len(self.buffer)))
            if not chunk:
                raise PKG.PkgError("the file ended while it was being read -- truncated or damaged")
            self.buffer += chunk
        return bytes(self.buffer[offset:end])


DAMAGED = (PKG.PkgError, ValueError, struct.error, IndexError, KeyError, OverflowError, EOFError, zlib.error,
           zipfile.BadZipFile)


def judge_pkg(view, package: Package, where: str) -> Found:
    """Is this PKG the supported base, the supported update, or something else? `view` is PKG.inspect_pkg's result."""
    info = view.info
    app = SFO.get_app_info(info.sfo)
    package.embedded_license = view.entry(PKG.LICENSE_NAME) is not None
    package.version = app.app_version
    found = Found(package, explicit=False)
    if info.kind in ("dlc", "theme"):
        found.problem = f"{where} is add-on content ({info.kind}), not the game or its update."
        found.rank = 4
        return found
    if (info.title_id, info.content_id, app.content_id) != (TITLE, CONTENT, CONTENT):
        found.problem = (f"{where} is not Phantasy Star Nova: it is title {info.title_id or '(missing)'}, content ID "
                         f"{info.content_id or '(missing)'}. Setup needs the Japanese {NAME} {TITLE}.")
        found.rank = 3
        return found
    if info.kind == "app" and app.category == "gd":
        package.role, wanted = "base", BASE_VERSION
    elif info.kind == "patch":
        package.role, wanted = "update", UPDATE_VERSION
    else:
        found.problem = f"{where} has the category {app.category or '(missing)'}, which is not the base game or its update."
        found.rank = 3
        return found
    if app.app_version != wanted:
        kind = "base game" if package.role == "base" else "update"
        found.problem = (f"{where} is the {kind} version {app.app_version or '(missing)'}. Setup needs the Japanese "
                         f"{NAME} {kind} version {wanted}.")
        found.rank = 1
        return found
    found.ok = True
    return found


def damaged(package: Package, where: str, reason) -> Found:
    return Found(package, explicit=False, problem=f"{where} is damaged or incomplete ({reason}). Copy or download it again.",
                 rank=2)


def pkg_file_found(path: Path, field_name: str) -> Found:
    package = Package("", "pkg", path, size=path.stat().st_size, field=field_name)
    try:
        found = judge_pkg(PKG.inspect_pkg_file(str(path)), package, str(path))
    except OSError as error:
        raise SetupError(f"{field_name}: {path} cannot be read ({error}).") from error
    except DAMAGED as error:
        found = damaged(package, str(path), error)
    found.explicit = True
    return found


def zip_found(path: Path, field_name: str) -> list:
    try:
        archive = zipfile.ZipFile(path)
    except zipfile.BadZipFile as error:
        raise SetupError(f"{field_name}: {path} is not a readable ZIP file ({error}). Download or copy it again.") from error
    except OSError as error:
        raise SetupError(f"{field_name}: {path} cannot be read ({error}).") from error
    results = []
    with archive:
        for index, member in enumerate(archive.infolist()):
            if member.is_dir() or member.file_size < 4 or is_dump_header(member.filename):
                continue
            package = Package("", "zip", path, member.filename, index, member.file_size, field=field_name)
            where = f"{path} ({member.filename})"
            looks_like_pkg = member.filename.lower().endswith(".pkg")
            try:
                with archive.open(member) as stream:
                    if stream.read(4) != PKG_MAGIC:
                        if looks_like_pkg:
                            results.append(Found(package, False, problem=f"{where} has a .pkg name but is not a PKG file: "
                                                 "its first bytes are wrong. It is damaged, or another kind of file.", rank=2))
                        continue
                with archive.open(member) as stream:
                    view = PKG.inspect_pkg(PrefixReader(stream, member.file_size), member.file_size)
                results.append(judge_pkg(view, package, where))
            except NotImplementedError as error:   # (checked first: it is a kind of RuntimeError)
                if looks_like_pkg:
                    results.append(Found(package, False, problem=f"{where} uses a compression method setup cannot read "
                                         f"({error}). Make the ZIP again with 'Deflate' or 'Store'.", rank=0))
            except RuntimeError:   # (zipfile: a password-protected member)
                if looks_like_pkg:
                    results.append(Found(package, False, problem=f"{where} is password protected. Setup cannot open it; "
                                         "put the PKG in a ZIP without a password.", rank=0))
            except DAMAGED as error:
                results.append(damaged(package, where, error))
    return results


def is_dump_header(name: str) -> bool:
    """An extracted dump's sce_sys/package/head.bin: the first bytes of the PKG it came from, so it starts with the PKG
    magic, but it is never a whole PKG."""
    unix = "/" + name.replace("\\", "/").lower()
    return unix.endswith("/sce_sys/package/head.bin")


# ---- a ZIP of extracted folders (app\PCSG00351 and patch\PCSG00351 zipped as they are)

def zip_folder_roots(archive: zipfile.ZipFile) -> list:
    """The game folders inside a ZIP (each folder that holds sce_sys/param.sfo), as ZIP paths ending in "/", Nova's own
    (named PCSG00351) when there are any. An empty list for a ZIP of PKG files."""
    roots = []
    for name in archive.namelist():
        unix = name.replace("\\", "/")
        if ("/" + unix.lower()).endswith("/sce_sys/param.sfo"):
            root = unix[:-len("sce_sys/param.sfo")]
            if "addcont" not in root.lower().split("/"):   # add-on (DLC) folders: installed on their own (find_addons)
                roots.append(root)
    nova = [root for root in roots if root.rstrip("/").rsplit("/", 1)[-1].upper() == TITLE]
    return sorted(set(nova or roots))


def zip_holds_pkg(archive: zipfile.ZipFile) -> bool:
    """Whether a ZIP holds a PKG file (by name or by its first bytes), a dump's head.bin aside."""
    for member in archive.infolist():
        if member.is_dir() or member.file_size < 4 or is_dump_header(member.filename):
            continue
        if member.filename.lower().endswith(".pkg"):
            return True
        try:
            with archive.open(member) as stream:
                if stream.read(4) == PKG_MAGIC:
                    return True
        except (RuntimeError, NotImplementedError, *DAMAGED):
            continue
    return False


def folder_zip(path: Path) -> dict | None:
    """For a ZIP that holds extracted game folders and no PKG: {"roots", "members", "size"}, what setup unpacks to use
    it like a chosen folder. None for any other file. Raises SetupError for a ZIP that cannot be read."""
    try:
        archive = zipfile.ZipFile(path)
    except zipfile.BadZipFile as error:
        raise SetupError(f"{GAME_FIELD}: {path} is not a readable ZIP file ({error}). Download or copy it again.") from error
    except OSError as error:
        raise SetupError(f"{GAME_FIELD}: {path} cannot be read ({error}).") from error
    with archive:
        roots = zip_folder_roots(archive)
        if not roots or zip_holds_pkg(archive):
            return None
        members = [m for m in archive.infolist() if not m.is_dir()
                   and any(m.filename.replace("\\", "/").startswith(root) for root in roots)]
        return {"roots": roots, "members": [m.filename for m in members], "size": sum(m.file_size for m in members)}


def folder_zip_error(path: Path) -> SetupError:
    return SetupError(f"{path} holds extracted game folders (app\\{TITLE} and patch\\{TITLE}), not PKG files, and setup "
                      "could not unpack them. Extract the ZIP yourself, then choose the extracted folder that holds app and "
                      "patch.")


def safe_member_path(destination: Path, name: str) -> Path:
    """Where a ZIP member goes under destination. Raises SetupError for a name that would leave it (absolute, a drive,
    or ..)."""
    parts = [part for part in name.replace("\\", "/").split("/") if part not in ("", ".")]
    if not parts or name.startswith(("/", "\\")) or ":" in name or ".." in parts:
        raise SetupError(f"The ZIP has a file name setup will not unpack: {name}")
    return destination.joinpath(*parts)


def unpack_folder_zip(path: Path, layout: dict, destination: Path, report) -> Path:
    """Unpack a folder ZIP's game folders under destination and return the folder to use as the Game folder: the one
    that holds them all (app and patch side by side, or the single game folder). Raises SetupError."""
    destination.mkdir(parents=True, exist_ok=True)
    total, done, mark = layout["size"], 0, -1
    wanted = set(layout["members"])
    try:
        with zipfile.ZipFile(path) as archive:
            for member in archive.infolist():
                if member.filename not in wanted:
                    continue
                target = safe_member_path(destination, member.filename)
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(member) as source, target.open("wb") as output:
                    while chunk := source.read(READ):
                        output.write(chunk)
                        done += len(chunk)
                        if total and report and done * 10 // total > mark and done < total:
                            mark = done * 10 // total
                            report(f"Unpacking the game folders from the ZIP: {mark * 10}%")
    except SetupError:
        raise
    except (RuntimeError, NotImplementedError, OSError, *DAMAGED) as error:
        raise SetupError(f"{folder_zip_error(path)}\n\nCause: {error}") from error
    # (a root of "" is a ZIP made from inside the game folder: its sce_sys sits at the top)
    folders = [safe_member_path(destination, root) if root.strip("/") else destination for root in layout["roots"]]
    # app\PCSG00351 and patch\PCSG00351 meet in the folder above them: the game folder setup has always accepted
    return Path(os.path.commonpath([str(folder) for folder in folders]))


# ---- extracted folders (the layout setup has always accepted)

def folder_base(game: Path):
    candidates = (game / "app" / TITLE, game / TITLE, game)
    return next((path for path in candidates if (path / "sce_sys/param.sfo").is_file()), None)


def folder_update_paths(game: Path, base, explicit_update):
    if explicit_update:
        selected = explicit_update.resolve()
        return (selected / "patch" / TITLE, selected / TITLE, selected)
    return (game / "patch" / TITLE, base.parent.parent / "patch" / TITLE, base.parent / "patch" / TITLE)


def folder_info(path: Path):
    try:
        return SFO.get_app_info(SFO.read_sfo_file(str(path / "sce_sys/param.sfo")))
    except (ValueError, OSError, IndexError, struct.error) as error:
        raise SetupError(f"Unreadable sce_sys\\param.sfo in {path}: {error}") from error


def verify_folder(path: Path, role: str) -> Path:
    category, version, kind = ("gd", BASE_VERSION, "base game") if role == "base" else ("gp", UPDATE_VERSION, "update")
    info = folder_info(path)
    if (info.title_id, info.content_id, info.category) != (TITLE, CONTENT, category):
        raise SetupError(f"Expected the Japanese {TITLE} {kind} in {path}. Found title "
                         f"{info.title_id or '(missing)'}, content ID {info.content_id or '(missing)'}, "
                         f"category {info.category or '(missing)'}, version {info.app_version or '(missing)'}.")
    if info.app_version != version:
        raise SetupError(f"The {kind} at {path} reports {info.app_version or '(missing)'}. "
                         f"Supply the Japanese {kind} version {version} for {TITLE}.")
    return path


def select_folders(game: Path, explicit_update):
    """The base and update folders of an extracted dump, checked against their param.sfo. Raises SetupError."""
    game = game.resolve()
    base = folder_base(game)
    if base is None:
        raise SetupError(f"Could not find the Japanese {TITLE} base game. Select the folder containing "
                         f"app\\{TITLE} or select the base game folder with sce_sys\\param.sfo.\nSelected: {game}")
    update_paths = folder_update_paths(game, base, explicit_update)
    update = next((path for path in update_paths if (path / "sce_sys/param.sfo").is_file()), None)
    for path, role in ((base, "base"), (update, "update")):
        if path is None:
            expected = update_paths[0] / "sce_sys/param.sfo"
            raise SetupError(f"Missing the Japanese {TITLE} update 1.05. Choose the folder containing patch\\{TITLE}, "
                             f"or the update on its own.\nExpected metadata: {expected}")
        verify_folder(path, role)
    return base, update


def folder_found(path: Path, field_name: str, role: str) -> Found:
    """An extracted folder chosen next to a PKG or ZIP: the game folder in the Game field, or the update folder."""
    path = path.resolve()
    candidates = (path / "app" / TITLE, path / TITLE, path) if role == "base" else (path / "patch" / TITLE, path / TITLE, path)
    folder = next((p for p in candidates if (p / "sce_sys/param.sfo").is_file()), None)
    if folder is None:
        raise SetupError(f"{field_name}: no {NAME} game files (sce_sys\\param.sfo) were found in the folder {path}.")
    info = folder_info(folder)
    package = Package("", "folder", folder, field=field_name, version=info.app_version)
    found = Found(package, explicit=True)
    if (info.title_id, info.content_id) != (TITLE, CONTENT):
        found.problem = (f"{folder} is not Phantasy Star Nova: it is title {info.title_id or '(missing)'}, content ID "
                         f"{info.content_id or '(missing)'}. Setup needs the Japanese {NAME} {TITLE}.")
        found.rank = 3
        return found
    kind = {"gd": ("base", "base game", BASE_VERSION), "gp": ("update", "update", UPDATE_VERSION)}.get(info.category)
    if kind is None:
        found.problem = f"{folder} has the category {info.category or '(missing)'}, which is not the base game or its update."
        found.rank = 3
        return found
    package.role, noun, wanted = kind
    found.ok = info.app_version == wanted
    if not found.ok:
        found.problem = (f"The {noun} at {folder} reports {info.app_version or '(missing)'}. "
                         f"Supply the Japanese {noun} version {wanted} for {TITLE}.")
        found.rank = 1
    return found


# ---- choosing the base and the update

def describe(found: Found) -> str:
    return found.package.label


def assign(founds: list) -> tuple:
    roles = {"base": [], "update": []}
    for found in founds:
        if found.ok:
            roles[found.package.role].append(found)
    for role, matches in roles.items():
        if len(matches) > 1:
            names = "\n".join(f"  {describe(m)}  ({m.package.field})" for m in matches)
            what = f"the base game {BASE_VERSION}" if role == "base" else f"the update {UPDATE_VERSION}"
            raise SetupError(f"More than one package matches {what}:\n{names}\nKeep one of them: choose one {role} "
                             "package, or remove the extra file from the ZIP.")
    for found in founds:      # a file the player chose directly must be a package setup can use
        if found.explicit and not found.ok:
            raise SetupError(found.problem)
    base, update = roles["base"], roles["update"]
    if base and update:
        return base[0].package, update[0].package
    others = sorted((f for f in founds if not f.ok), key=lambda f: f.rank)
    extra = "".join(f"\n  - {f.problem}" for f in others[:4])
    if not base:
        only = (f"The update {UPDATE_VERSION} was found ({describe(update[0])}) but the base game was not. " if update else "")
        raise SetupError(f"{only}Setup needs the Japanese {NAME} base game {BASE_VERSION} ({TITLE}). Choose its PKG, or a "
                         "ZIP that contains it." + (f"\nNot usable:{extra}" if extra else ""))
    raise SetupError(f"Only the base game {BASE_VERSION} was found ({describe(base[0])}). Setup also needs the update "
                     f"{UPDATE_VERSION}: choose the update PKG too, or choose a ZIP that "
                     "contains both packages." + (f"\nNot usable:{extra}" if extra else ""))


# ---- the license

def read_license(path: Path) -> tuple:
    """(the 512-byte license, notes) from a .rif or work.bin file. Raises SetupError when it is not Nova's license."""
    if not path.is_file():
        raise SetupError(f"{LICENSE_FIELD}: the file was not found:\n{path}")
    try:
        data = path.read_bytes()
    except OSError as error:
        raise SetupError(f"{LICENSE_FIELD}: {path} cannot be read ({error}).") from error
    if len(data) not in (RIF.RIF_SIZE, 2 * RIF.RIF_SIZE):
        raise SetupError(f"{LICENSE_FIELD}: {path} is {len(data)} bytes. A game license (work.bin or .rif) is "
                         f"{RIF.RIF_SIZE} bytes; NoNpDrm's work.bin may be {2 * RIF.RIF_SIZE}.")
    try:
        info = RIF.parse_rif(data[:RIF.RIF_SIZE])
    except ValueError as error:
        raise SetupError(f"{LICENSE_FIELD}: {path} is not a game license ({error}).") from error
    if not re.fullmatch(r"[A-Z]{4}[0-9]{5}", info.title_id):
        raise SetupError(f"{LICENSE_FIELD}: {path} is not a game license: it holds no readable content ID. Choose the "
                         "work.bin or .rif that belongs to this game.")
    if info.content_id != CONTENT:
        raise SetupError(f"{LICENSE_FIELD}: {path} is the license for {info.content_id}, not for "
                         f"{NAME} ({CONTENT}). Choose the work.bin or .rif of this game.")
    notes = []
    if info.aid != NoNpDrm_AID:
        notes.append(f"Note: {path.name} is tied to a PlayStation account, not a NoNpDrm license. If setup cannot decrypt "
                     "the game with it, use the work.bin that came with your dump.")
    return data[:RIF.RIF_SIZE], notes


def check_license(license_path: Path | None, base: Package) -> tuple:
    """(the license path or None, its sha256, notes). A PKG or ZIP base needs a license of its own or one chosen."""
    if license_path is not None:
        data, notes = read_license(license_path)
        return license_path.resolve(), hashlib.sha256(data).hexdigest(), notes
    if base.form in ("pkg", "zip") and not base.embedded_license:
        raise SetupError(f"The base game package {base.label} does not contain a game license. Choose your game's "
                         "work.bin (or its .rif) too.")
    return None, "", []


def resolve(game, update, license_path) -> Sources:
    """The checked base, update and license for a selection. Raises SetupError, naming the file, for a wrong title,
    wrong version, damaged package, repeated package or missing license. Nothing is written."""
    if not game:
        raise SetupError(f"Choose the Japanese {NAME} game: its base-game PKG, or one ZIP that holds the "
                         "base game and the update.")
    game = game.resolve() if hasattr(game, "resolve") else Path(game)
    update = update.resolve() if update else None
    game_kind = classify(game, GAME_FIELD)
    update_kind = classify(update, UPDATE_FIELD) if update else None
    notes = []
    if game_kind == "folder" and update_kind in (None, "folder"):
        base_folder, update_folder = select_folders(game, update)
        base = Package("base", "folder", base_folder, version=BASE_VERSION, field=GAME_FIELD)
        patch = Package("update", "folder", update_folder, version=UPDATE_VERSION, field=UPDATE_FIELD)
    else:
        founds = []
        for path, kind, field_name, role in ((game, game_kind, GAME_FIELD, "base"), (update, update_kind, UPDATE_FIELD, "update")):
            if path is None:
                continue
            if kind == "pkg":
                founds.append(pkg_file_found(path, field_name))
            elif kind == "zip":
                members = zip_found(path, field_name)
                if not any(found.ok or found.package.member.lower().endswith(".pkg") for found in members):
                    with zipfile.ZipFile(path) as archive:
                        if zip_folder_roots(archive):
                            raise folder_zip_error(path)
                if not members:
                    raise SetupError(f"{field_name}: {path} contains no PKG files. Choose a ZIP that holds the game's "
                                     "base PKG and update PKG.")
                founds.extend(members)
            else:
                founds.append(folder_found(path, field_name, role))
        base, patch = assign(founds)
        for found in founds:
            if not found.ok and not found.explicit and found.package.form == "zip" and found.rank != 4:   # (an add-on: find_addons)
                notes.append(f"Skipped: {found.problem}")
    license_file, license_digest, license_notes = check_license(license_path, base)
    return Sources(base, patch, license_file, license_digest, notes + license_notes)


# ---- add-on content (DLC)
#
# The game opens its add-ons as addcont0:<label> (DITM..., DQST..., DBCO..., DCSS...), and the runtime finds them in
# <game fs>/addcont0/<label>. Setup looks for them in and beside what was chosen for the game and the update: a dump's
# addcont\PCSG00351 folder, loose <label> folders, the ZIP, and DLC PKG files. An add-on is kept only when its own
# param.sfo says it is an add-on (category "ac") of PCSG00351. Finding none is the normal install.

ADDON_ID = re.compile(r"[A-Z]{2}[0-9]{4}-" + TITLE + r"_[0-9]{2}-([A-Z0-9]{16})")
ADDON_LABEL = re.compile(r"[A-Z0-9]{16}")
ADDON_FOLDERS = ("", "addcont/" + TITLE, "addcont0", "addcont", TITLE)   # where, under a folder, add-on folders sit
ADDON_SCAN_LIMIT = 4000            # entries read from one folder: a big Downloads folder is skimmed, not walked
SFO_LIMIT = 1024 * 1024


@dataclass
class AddOn:
    """One add-on setup can install, and where it is."""
    label: str                      # the folder name the game asks for (DITM000000000027)
    content_id: str
    form: str                       # "folder" | "pkg" | "zip-folder" | "zip-pkg"
    path: Path                      # the folder, the PKG file, or the ZIP file
    member: str = ""                # in a ZIP: the add-on's folder (ending "/") or the PKG member's name
    index: int | None = None        # a ZIP PKG member's position in the listing
    size: int = 0
    encrypted: bool = False         # still PFS-encrypted: a PKG, or a NoNpDrm folder with sce_pfs
    license: str = ""               # a license file beside it (a path, or a member of its ZIP); "" when it has its own
    licensed: bool = True           # it can be decrypted: not encrypted, a work.bin inside, or a license beside it

    @property
    def where(self) -> str:
        return f"{self.path} ({self.member})" if self.member else str(self.path)


def addon_identity(sfo, folder_name: str = "") -> tuple:
    """(label, content ID) when a param.sfo (its bytes, or parsed) is an add-on of this game; else (None, why not), the
    reason "" when it is not an add-on at all (a game folder, a theme)."""
    try:
        info = SFO.get_app_info(SFO.parse_sfo(sfo) if isinstance(sfo, (bytes, bytearray)) else sfo)
    except (ValueError, IndexError, KeyError, struct.error) as error:
        return None, f"its param.sfo cannot be read ({error})"
    if info.category != "ac":
        return None, ""
    if info.title_id != TITLE:
        return None, f"it is an add-on of {info.title_id or '(missing)'}, not of {NAME} {TITLE}"
    match = ADDON_ID.fullmatch(info.content_id or "")
    if match:
        return match.group(1), info.content_id
    if ADDON_LABEL.fullmatch(folder_name.upper()):
        return folder_name.upper(), info.content_id
    return None, f"its content ID {info.content_id or '(missing)'} names no add-on"


def license_names(label: str, content_id: str) -> list:
    return [f"{name}{suffix}" for name in (content_id, label) if name for suffix in (".rif", ".bin")]


def license_beside(places, label: str, content_id: str) -> str:
    """A license for an encrypted add-on set beside it: <content id>.rif or .bin, or <label>.rif or .bin."""
    for place in places:
        for name in license_names(label, content_id):
            if (place / name).is_file():
                return str(place / name)
    return ""


def addon_from_folder(folder: Path) -> tuple:
    """(AddOn, "") for a folder holding one of the game's add-ons, else (None, why not; "" when it is no add-on)."""
    try:
        sfo = (folder / "sce_sys/param.sfo").read_bytes()[:SFO_LIMIT]
    except OSError as error:
        return None, f"its param.sfo cannot be read ({error})"
    label, detail = addon_identity(sfo, folder.name)
    if label is None:
        return None, detail
    addon = AddOn(label, detail, "folder", folder, encrypted=(folder / "sce_pfs/files.db").is_file())
    addon.size = sum(f.stat().st_size for f in folder.rglob("*") if f.is_file())
    if addon.encrypted and not (folder / PKG.LICENSE_NAME).is_file():
        addon.license = license_beside((folder.parent, folder), label, detail)
        addon.licensed = bool(addon.license)
    return addon, ""


def addon_from_pkg(path: Path) -> tuple:
    """(AddOn, "") for a DLC PKG of this game, else (None, why not; "" when it is not an add-on PKG)."""
    try:
        view = PKG.inspect_pkg_file(str(path))
    except (OSError, *DAMAGED) as error:
        return None, f"it cannot be read as a PKG ({error})"
    if view.info.kind != "dlc":
        return None, ""
    label, detail = addon_identity(view.info.sfo)
    if label is None:
        return None, detail
    addon = AddOn(label, detail, "pkg", path, size=path.stat().st_size, encrypted=True)
    if view.entry(PKG.LICENSE_NAME) is None:
        addon.license = license_beside((path.parent,), label, detail)
        addon.licensed = bool(addon.license)
    return addon, ""


def entries_of(folder: Path) -> list:
    try:
        with os.scandir(folder) as scan:
            entries = []
            for entry in scan:
                entries.append(entry)
                if len(entries) >= ADDON_SCAN_LIMIT:
                    break
            return sorted(entries, key=lambda e: e.name)
    except OSError:
        return []


def addon_places(chosen: Path) -> list:
    """The folders whose subfolders and PKG files may be add-ons, for a chosen game or update folder or PKG: its folder
    and the two above it (a chosen app\\PCSG00351 sits two below the dump), each with its addcont\\PCSG00351, addcont0 and
    addcont folders, and a PCSG00351 folder of add-ons."""
    start = chosen if chosen.is_dir() else chosen.parent
    places = []
    for top in (start, start.parent, start.parent.parent):
        for sub in ADDON_FOLDERS:
            place = top / sub if sub else top
            if place not in places and place.is_dir():
                places.append(place)
    return places


def zip_addon_folder(archive, listing, path: Path, member) -> tuple:
    root = member.filename.replace("\\", "/")[:-len("sce_sys/param.sfo")]
    if member.file_size > SFO_LIMIT:
        return None, ""
    try:
        sfo = archive.read(member)
    except (RuntimeError, NotImplementedError, *DAMAGED) as error:
        return None, f"its param.sfo cannot be read from the ZIP ({error})"
    label, detail = addon_identity(sfo, root.rstrip("/").rsplit("/", 1)[-1])
    if label is None:
        return None, detail
    names = {m.filename.replace("\\", "/"): m for m in listing if not m.is_dir()}
    inside = [m for name, m in names.items() if name.startswith(root)]
    addon = AddOn(label, detail, "zip-folder", path, root, size=sum(m.file_size for m in inside),
                  encrypted=root + "sce_pfs/files.db" in names)
    addon.licensed = not addon.encrypted or root + PKG.LICENSE_NAME in names
    return addon, ""


def zip_addon_pkg(archive, listing, path: Path, index: int, member) -> tuple:
    try:
        with archive.open(member) as stream:
            if stream.read(4) != PKG_MAGIC:
                return None, ""
        with archive.open(member) as stream:
            view = PKG.inspect_pkg(PrefixReader(stream, member.file_size), member.file_size)
    except (RuntimeError, NotImplementedError, *DAMAGED):
        return None, ""          # (a damaged game PKG is the game check's to name)
    if view.info.kind != "dlc":
        return None, ""
    label, detail = addon_identity(view.info.sfo)
    if label is None:
        return None, detail
    addon = AddOn(label, detail, "zip-pkg", path, member.filename, index, member.file_size, encrypted=True)
    if view.entry(PKG.LICENSE_NAME) is None:
        wanted = license_names(label, detail)
        addon.license = next((m.filename for m in listing if not m.is_dir()
                              and m.filename.replace("\\", "/").rsplit("/", 1)[-1] in wanted), "")
        addon.licensed = bool(addon.license)
    return addon, ""


def addons_in_zip(path: Path) -> tuple:
    """([AddOn], notes) for a ZIP: extracted add-on folders (a folder with sce_sys/param.sfo of category "ac") and DLC PKG
    members."""
    found, notes = [], []
    try:
        archive = zipfile.ZipFile(path)
    except (zipfile.BadZipFile, OSError):
        return found, notes          # (the game check names the problem)
    with archive:
        listing = archive.infolist()
        for index, member in enumerate(listing):
            unix = member.filename.replace("\\", "/")
            if member.is_dir() or member.file_size < 4:
                continue
            if ("/" + unix.lower()).endswith("/sce_sys/param.sfo"):
                addon, why = zip_addon_folder(archive, listing, path, member)
            elif not is_dump_header(unix):
                addon, why = zip_addon_pkg(archive, listing, path, index, member)
            else:
                continue
            if addon:
                found.append(addon)
            elif why:
                notes.append(f"Skipped add-on {path} ({member.filename}): {why}.")
    return found, notes


def find_addons(*chosen) -> tuple:
    """({label: AddOn}, notes): the game's add-ons in or beside the chosen game and update (folders, PKG files or ZIPs).
    The first copy of a label wins. Never raises: an add-on with a problem becomes a note."""
    found, notes, looked = {}, [], set()

    def keep(addon):
        if not addon.licensed:
            notes.append(f"Skipped add-on {addon.label} ({addon.where}): it is encrypted and no license was found for it. "
                         f"Put its work.bin in its sce_sys\\package folder, or {addon.content_id}.rif beside it.")
        else:
            found.setdefault(addon.label, addon)

    for path in chosen:
        if not path:
            continue
        try:
            path = Path(path).resolve()
        except OSError:
            path = Path(path)
        if not path.exists():
            continue
        if path.is_file() and classify_quiet(path) == "zip":
            addons, zip_notes = addons_in_zip(path)
            notes.extend(zip_notes)
            for addon in addons:
                keep(addon)
            continue
        for place in addon_places(path):
            if place in looked:
                continue
            looked.add(place)
            for entry in entries_of(place):
                item = Path(entry.path)
                try:
                    if entry.is_dir(follow_symlinks=False) and (item / "sce_sys/param.sfo").is_file():
                        addon, why = addon_from_folder(item)
                    elif entry.is_file() and entry.name.lower().endswith(".pkg"):
                        addon, why = addon_from_pkg(item)
                    else:
                        continue
                except OSError as error:
                    addon, why = None, f"it cannot be read ({error})"
                if addon:
                    keep(addon)
                elif why:
                    notes.append(f"Skipped add-on {item}: {why}.")
    return found, notes


def classify_quiet(path: Path) -> str:
    try:
        return classify(path, "")
    except SetupError:
        return ""


def stage_addon(addon: AddOn, scratch: Path) -> tuple:
    """(a folder or PKG file holding the add-on, its license file or None), unpacking a ZIP's add-on to `scratch` first.
    Raises SetupError."""
    if addon.form in ("folder", "pkg"):
        return addon.path, Path(addon.license) if addon.license else None
    scratch.mkdir(parents=True, exist_ok=True)
    try:
        with zipfile.ZipFile(addon.path) as archive:
            if addon.form == "zip-pkg":
                target = scratch / "addon.pkg"
                with archive.open(archive.infolist()[addon.index]) as source, target.open("wb") as output:
                    shutil.copyfileobj(source, output, READ)
                if not addon.license:
                    return target, None
                license_file = scratch / "addon.rif"
                license_file.write_bytes(archive.read(addon.license))
                return target, license_file
            target = scratch / "folder"
            for member in archive.infolist():
                name = member.filename.replace("\\", "/")
                if member.is_dir() or not name.startswith(addon.member):
                    continue
                out = safe_member_path(target, name[len(addon.member):])
                out.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(member) as source, out.open("wb") as output:
                    shutil.copyfileobj(source, output, READ)
            return target, None
    except SetupError:
        raise
    except (RuntimeError, NotImplementedError, OSError, *DAMAGED) as error:
        raise SetupError(f"it could not be unpacked from the ZIP ({error})") from error


# ---- reading and unpacking the packages

def copy_hash(source, destination, total: int, report, label: str) -> str:
    """Read `source` to the end, hashing it and (when `destination` is given) writing it, and report 25% steps."""
    digest, done, mark = hashlib.sha256(), 0, 0
    while True:
        chunk = source.read(READ)
        if not chunk:
            break
        digest.update(chunk)
        if destination is not None:
            destination.write(chunk)
        done += len(chunk)
        if total and report and done * 4 // total > mark and done < total:
            mark = done * 4 // total
            report(f"{label}: {mark * 25}%")
    return digest.hexdigest()


def open_member(archive: zipfile.ZipFile, package: Package):
    return archive.open(archive.infolist()[package.index])


def damaged_zip(package: Package, error) -> SetupError:
    return SetupError(f"{package.label} could not be read from the ZIP ({error}). The ZIP is damaged or incomplete: copy or "
                      "download it again.")


def fingerprint(package: Package, report) -> str:
    """The SHA-256 of a PKG's bytes (a ZIP member's, after unzipping), which names the build. Raises SetupError when the
    ZIP's own checksum shows the member is damaged."""
    label = f"Reading {package.member or package.path.name} ({human(package.size)})"
    report(label)
    try:
        if package.form == "zip":
            with zipfile.ZipFile(package.path) as archive, open_member(archive, package) as stream:
                package.sha256 = copy_hash(stream, None, package.size, report, label)
        else:
            with package.path.open("rb") as stream:
                package.sha256 = copy_hash(stream, None, package.size, report, label)
    except (zipfile.BadZipFile, zlib.error, EOFError, RuntimeError, NotImplementedError) as error:
        raise damaged_zip(package, error) from error
    return package.sha256


def stage_member(package: Package, destination: Path, report) -> Path:
    """Stream a ZIP member to `destination` (a fixed file name in setup's scratch folder) and check it is the bytes that
    were fingerprinted. Returns `destination`."""
    destination.parent.mkdir(parents=True, exist_ok=True)
    free = shutil.disk_usage(destination.parent).free
    if free < package.size + 1024**3:
        raise SetupError(f"Setup needs {human(package.size + 1024**3)} of free space on the release drive to unpack "
                         f"{package.member} from the ZIP, and {human(free)} is available. Free up space and run setup again.")
    partial = destination.with_name(destination.name + ".part")
    label = f"Unpacking {package.member} ({human(package.size)})"
    report(label)
    try:
        with zipfile.ZipFile(package.path) as archive, open_member(archive, package) as stream, partial.open("wb") as output:
            digest = copy_hash(stream, output, package.size, report, label)
    except (zipfile.BadZipFile, zlib.error, EOFError, RuntimeError, NotImplementedError) as error:
        partial.unlink(missing_ok=True)
        raise damaged_zip(package, error) from error
    if digest != package.sha256:
        partial.unlink(missing_ok=True)
        raise SetupError(f"{package.label} changed while setup was running. Run setup again.")
    partial.replace(destination)
    return destination


# ---- finding the files in whatever the player points at

PUP_MAGIC = b"SCEUF"
SKIP_FOLDERS = {"windows", "program files", "program files (x86)", "programdata", "appdata", "novadata", "node_modules",
                "system volume information", "$recycle.bin"}


@dataclass
class License:
    path: Path
    chosen: bool                    # this very file was pointed at (not met in a folder)


def file_kind(path: Path) -> str:
    """"pkg", "zip", "license", "firmware" or "", from a file's first bytes and size."""
    try:
        size = path.stat().st_size
        with path.open("rb") as stream:
            head = stream.read(8)
    except OSError:
        return ""
    if head[:4] == PKG_MAGIC:
        return "pkg"
    if head[:4] in ZIP_MAGICS:
        return "zip"
    if head[:5] == PUP_MAGIC:
        return "firmware"
    return "license" if size in (RIF.RIF_SIZE, 2 * RIF.RIF_SIZE) else ""


def zip_may_hold_game(path: Path) -> bool:
    """Whether a ZIP met in a folder is worth reading: its listing names a PKG or the game's folder."""
    try:
        with zipfile.ZipFile(path) as archive:
            return any(name.lower().endswith(".pkg") or TITLE.lower() in name.lower() for name in archive.namelist())
    except (*DAMAGED, OSError):
        return False


def folder_zip_founds(path: Path) -> list:
    """The game and the update in a ZIP of extracted folders, as Found with the form "folder-zip"."""
    founds = []
    layout = folder_zip(path)
    if not layout:
        return founds
    with zipfile.ZipFile(path) as archive:
        names = {name.replace("\\", "/"): name for name in archive.namelist()}
        for root in layout["roots"]:
            member = next((name for unix, name in names.items() if unix.lower() == (root + "sce_sys/param.sfo").lower()), None)
            package = Package("", "folder-zip", path, root, field=GAME_FIELD)
            try:
                info = SFO.get_app_info(SFO.parse_sfo(archive.read(member)))
            except (RuntimeError, NotImplementedError, *DAMAGED) as error:
                founds.append(damaged(package, f"{path} ({root})", error))
                continue
            package.version = info.app_version
            found = Found(package, explicit=False)
            package.role = {"gd": "base", "gp": "update"}.get(info.category, "")
            wanted = {"base": BASE_VERSION, "update": UPDATE_VERSION}.get(package.role)
            if (info.title_id, info.content_id) != (TITLE, CONTENT) or not wanted:
                found.problem, found.rank = f"{path} ({root}) is not {NAME}.", 3
            elif info.app_version != wanted:
                found.problem = (f"{path} holds the {'game' if package.role == 'base' else 'update'} in version "
                                 f"{info.app_version or '(missing)'}. Setup needs version {wanted}.")
                found.rank = 1
            else:
                found.ok = True
            founds.append(found)
    return founds


class GameFiles:
    """What setup needs, found in the files and folders the player points at: in any order, over several goes, with any names.
    `add` looks through them; the properties say what there is now. What is pointed at later wins over what was found before.
    `missing` names what is still needed, `problems` says what is wrong with a file that was pointed at."""

    def __init__(self, firmware_sha256: str):
        self.firmware_sha256 = firmware_sha256
        self.founds = []            # usable Found objects, the newest go first
        self.licenses = []          # License, the same way
        self.firmware = None
        self.addon_places = []      # folders and ZIPs that hold add-ons
        self.addons = 0
        self.problems = []
        self.stopped_early = False  # the last look ended at its time limit

    # -- looking

    def add(self, paths, depth: int = 4, seconds: float = 30.0, careful: bool = True) -> "GameFiles":
        """Look through files and folders (folders `depth` levels deep, for at most `seconds`). Not `careful`: a quick look in
        a folder nobody pointed at, which reports no problems."""
        self.end = time.monotonic() + seconds
        self.stopped_early = False
        self.problems = []
        self.go = {"founds": [], "licenses": [], "firmware": None, "poor": []}
        for path in paths:
            path = Path(path)
            try:
                path = path.resolve()
                if path.is_dir():
                    self.look_in(path, depth)
                elif path.is_file():
                    self.look_at(path, file_kind(path), chosen=careful)
                elif careful:
                    self.problems.append(f"{path} is not there any more.")
            except OSError as error:
                if careful:
                    self.problems.append(f"{path} cannot be read ({error.strerror or error}).")
        go = self.go
        self.founds = go["founds"] + [f for f in self.founds if all(f.package.label != g.package.label for g in go["founds"])]
        self.licenses = go["licenses"] + [n for n in self.licenses if all(n.path != g.path for g in go["licenses"])]
        self.firmware = go["firmware"] or self.firmware
        if not careful:
            self.problems = []
        else:
            roles = {found.package.role for found in self.founds}
            for found in sorted(go["poor"], key=lambda f: f.rank):    # (one met in a folder matters only while its part is missing)
                if found.explicit or (found.rank <= 2 and (found.package.role or "base") not in roles):
                    if found.problem not in self.problems:
                        self.problems.append(found.problem)
        self.addons = len(find_addons(*self.addon_sources())[0])
        return self

    def look_in(self, top: Path, depth: int) -> None:
        folders = [(top, depth)]
        while folders:
            folder, left = folders.pop(0)       # (nearest first: a copy deeper down does not win)
            if time.monotonic() > self.end:
                self.stopped_early = True
                return
            if (folder / "sce_sys/param.sfo").is_file():
                self.game_folder(folder)
                continue
            for entry in entries_of(folder):
                name = entry.name.lower()
                try:
                    if entry.is_dir(follow_symlinks=False):
                        if left and name not in SKIP_FOLDERS and not name.startswith((".", "$")) and not entry.is_junction():
                            folders.append((Path(entry.path), left - 1))
                        continue
                    size = entry.stat().st_size
                except OSError:
                    continue
                item = Path(entry.path)
                if name.endswith(".pkg") or (name.endswith(".zip") and zip_may_hold_game(item)):
                    self.look_at(item, file_kind(item), chosen=False)
                elif name.endswith((".rif", ".bin")) and size in (RIF.RIF_SIZE, 2 * RIF.RIF_SIZE):
                    self.look_at(item, "license", chosen=False)
                elif name.endswith(".pup"):
                    self.look_at(item, file_kind(item), chosen=False)

    def game_folder(self, folder: Path) -> None:
        try:
            info = folder_info(folder)
        except SetupError:
            return
        if info.category == "ac":
            if info.title_id == TITLE and folder.parent not in self.addon_places:
                self.addon_places.append(folder.parent)
            return
        try:
            found = folder_found(folder, GAME_FIELD, "base" if info.category == "gd" else "update")
        except SetupError:
            return
        found.explicit = False
        self.go["founds" if found.ok else "poor"].append(found)

    def look_at(self, path: Path, kind: str, chosen: bool) -> None:
        if kind == "pkg":
            try:
                found = pkg_file_found(path, GAME_FIELD)
            except SetupError as error:
                self.say(chosen, str(error))
                return
            found.explicit = chosen
            if found.rank == 4:                 # (an add-on)
                if path.parent not in self.addon_places:
                    self.addon_places.append(path.parent)
                return
            self.go["founds" if found.ok else "poor"].append(found)
        elif kind == "zip":
            try:
                founds = folder_zip_founds(path) or zip_found(path, GAME_FIELD)
            except SetupError as error:
                self.say(chosen, str(error))
                return
            extra = [f for f in founds if f.rank == 4]
            founds = [f for f in founds if f.rank != 4]
            if (extra or not founds) and addons_in_zip(path)[0]:
                self.addon_places.append(path)
            elif not founds:
                self.say(chosen, f"{path.name} holds nothing setup can use: no PKG files and no game folders.")
            for found in founds:
                found.explicit = chosen and not found.ok
                self.go["founds" if found.ok else "poor"].append(found)
        elif kind == "license":
            try:
                read_license(path)
                self.go["licenses"].append(License(path, chosen))
            except SetupError as error:
                self.say(chosen, str(error))
        elif kind == "firmware":
            digest = hashlib.sha256()
            try:
                with path.open("rb") as stream:
                    while chunk := stream.read(READ):
                        digest.update(chunk)
            except OSError as error:
                self.say(chosen, f"{path} cannot be read ({error.strerror or error}).")
                return
            if digest.hexdigest() == self.firmware_sha256:
                self.go["firmware"] = self.go["firmware"] or path
            else:
                self.say(True, f"{path.name} is a Vita firmware file, but not version 3.74, or its download is not complete.")
        else:
            self.say(chosen, f"{path.name} is not one of the files setup needs.")

    def say(self, chosen: bool, text: str) -> None:
        if chosen and text not in self.problems:
            self.problems.append(text)

    # -- what there is

    def pick(self) -> tuple:
        """(the base Found, the update Found) to build from, either None. A file that holds both is used alone, and a pair never
        repeats a part, which setup would refuse."""
        holds = {}                              # path -> the roles in it
        for found in self.founds:
            holds.setdefault(found.package.path, set()).add(found.package.role)
        bases = [f for f in self.founds if f.package.role == "base"]
        updates = [f for f in self.founds if f.package.role == "update"]
        for base in bases:
            inside = "update" in holds[base.package.path]
            for update in updates:
                if (update.package.path == base.package.path) if inside else (holds[update.package.path] == {"update"}):
                    return base, update
        return (bases[0], None) if bases else (None, updates[0] if updates else None)

    @property
    def base(self):
        return self.pick()[0]

    @property
    def update(self):
        return self.pick()[1]

    @property
    def has_own_license(self) -> bool:
        """Whether the game that was found can be read without a license file beside it."""
        base = self.base
        if base is None:
            return False
        package = base.package
        if package.form == "folder":
            return not (package.path / "sce_pfs/files.db").is_file() or (package.path / PKG.LICENSE_NAME).is_file()
        return package.form == "folder-zip" or package.embedded_license

    @property
    def license(self):
        """The license file to use, or None: one that was pointed at, or one that was met and is needed."""
        return next((n.path for n in self.licenses if n.chosen or (self.base and not self.has_own_license)), None)

    @property
    def missing(self) -> list:
        """What is still needed, of "game", "update", "license" and "firmware"."""
        base, update = self.pick()
        return [name for name, there in (("game", base), ("update", update), ("license", not base or self.has_own_license or self.license),
                                         ("firmware", self.firmware)) if not there]

    def paths(self) -> dict:
        """The selection in setup's own terms: {"game", "update", "license", "firmware"}, each a path or None."""
        base, update = self.pick()
        game, patch = base and base.package.path, update and update.package.path
        return {"game": game, "update": None if patch == game else patch, "license": self.license, "firmware": self.firmware}

    def addon_sources(self) -> list:
        """Where setup looks for add-ons besides the game and the update themselves."""
        return [p for p in (*(found.package.path for found in self.pick() if found), *self.addon_places) if p]
