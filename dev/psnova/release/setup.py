"""Windows release installer for Phantasy Star Nova Recomp.

Support reports, in-place updates, build generations and rollback were added in setup_reports.py, setup_updates.py and
setup_generations.py, and in the parts of this file that use them.
"""

import argparse
import ctypes
from contextlib import contextmanager, nullcontext
from dataclasses import dataclass, field
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
import setup_generations as G  # noqa: E402
import setup_icon as I  # noqa: E402
import setup_languages as L  # noqa: E402
import setup_news  # noqa: E402
import setup_reports as R  # noqa: E402
import setup_sources  # noqa: E402
import setup_updates as U  # noqa: E402
from setup_sources import CONTENT, TITLE, SetupError  # noqa: E402,F401
ENGINE = ROOT / "engine"
DATA = ROOT / "NovaData"
PLAYER = DATA / "Player"
ADDONS = DATA / "Addons"   # the add-ons (DLC) setup installed: outside the builds, so a rebuild or an update keeps them
LANGUAGES = DATA / "Languages"   # the translations you added, kept the same way (setup_languages.py)
PYTHON = ENGINE / "python/python.exe"
# A step that runs by itself: -I keeps your own Python modules out, and ignores every PYTHON... variable, stage_environment's
# PYTHONUTF8 too. Without -X utf8 the step wrote its log in Windows' own encoding, and on a Russian, Greek or Thai Windows,
# whose encoding has no "×", the English text stopped there and the whole install with it.
ISOLATED = ("-I", "-X", "utf8")
LOCALIZATION = ROOT / "localization"
BRIDGE = ENGINE / "release/Play Nova.exe"
GAME_EXE = ROOT / "Phantasy Star Nova.exe"
FFMPEG = ENGINE / "release/ffmpeg.exe"
ENGINE_SOURCES = U.ENGINE_DIRS
# The English font: Noto Sans ExtraCondensed Medium, shipped in localization\fonts (SIL Open Font License, OFL.txt beside
# it). Any TrueType or OpenType font works: the builders give each font its own size (localization\text\font_fit.py).
FONT_NAME = "NotoSans-ExtraCondensedMedium.ttf"
DEFAULT_FONT = LOCALIZATION / "fonts" / FONT_NAME
WINDOWS_FONT = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts" / "segoeui.ttf"   # the setup window's "Segoe UI" choice
FALLBACK_FONT = Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts" / "segoeuib.ttf"   # the text builder's fallback (build_text.py)
SONY_FIRMWARE = "https://www.playstation.com/en-us/support/hardware/psvita/system-software/"
PUP_SHA256 = "6ef6dc8da6db026f28647713e473486d770087a605c52a8d751bfca7478386cf"
BASE = "NOVA_FileList_Vita.cpk"
MOVIE = "NOVA_FileList_Vita_movie.cpk"
PATCH = "NOVA_FileList_Vita_patch.cpk"
FIRMWARE_MODULES = (
    "os0/us/libgxm_es4.suprx.elf", "os0/us/libgpu_es4.suprx.elf",
    "vs0/sys/external/libc.suprx.elf", "vs0/sys/external/libscemp4.suprx.elf",
    "vs0/sys/external/libsceavplayer.suprx.elf",
)
BASE_FILES = {
    "eboot.bin.elf": "f4b3a669b53cf5ac8a2ecb26b3686011011129d8db7930c88a578e1463592542",
    BASE: "ad85c330c3258b0f18f57dcf77736f9fbea89c40b66dfef3fbb5c4daeff77e7a",
    MOVIE: "b006fcbf06008c1271b47b3999798e042243c6c99de570a6e069188ec971a01e",
}
PATCH_FILES = {
    "eboot.bin.elf": "abb45e179726d3021de144a900f912534fa6879061e068228cc0cd55286edcf3",
    PATCH: "ddd82122dd8cb6436566266879251b85c0b41cd758791bfd4f1e16239d9f9ba9",
}
LAYERED_FILES = {
    "sce_module/libc.suprx.elf": "b782bcdfd4ad9b019d82b88c03be0d1595b8c54ef60a799bf784c21df83abd87",
    "disc1/f00000.bin": "2279ffb66f388f46b4e611f90d31e5d7ec94dcb849a97fddf7b6ff5c9880f42f",
    "disc1/f00001.bin": "f58ef308d7e7213ab80f5ef05e325e01dd01beb4578471ac5bcb90226cfbeff0",
    "disc1/f00002.bin": "f34627d1493555cb7bf8497ab99d75b9f2e31b751f7a0cc5788cb6e2f698ebcb",
}
STAGES = ("firmware", "base", "update", "import", "analyze", "recompile", "build", "english-text", "english-movies")
NATIVE_STAGES = STAGES[:7]
# The two things a build makes from the prepared game, side by side when the PC has the memory: neither needs the other's files.
LANES = (("analyze", "recompile", "build"), ("english-text", "english-movies"))
DATA_STAGES = STAGES[:3]
UPDATE_HEADROOM = 1_500_000_000
TRANSLATED_CODE = 1_250_000_000      # room for the generated C, which a build that kept its code from an earlier one does not have
BUILD_SPACE = 14 * 1024**3
# Windows refuses a path of 260 characters or more, for the game and the compiler on every PC. The longest names below the
# release folder are an update's engine while it is unpacked (137) and the add-ons' English text (135).
LONGEST_NAME = 145
LONGEST_FOLDER = 259 - 1 - LONGEST_NAME


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


atomic_text = G.atomic_text
json_file = lambda path: G.read_json(path) or {}  # noqa: E731


def sha_text(*parts):
    return hashlib.sha256("\n".join(str(p) for p in parts).encode("utf-8")).hexdigest()


def check_paths(paths):
    missing = [str(path) for path in paths if not path.is_file() or not path.stat().st_size]
    if missing:
        raise SetupError("Missing or empty required files:\n" + "\n".join(missing))


def original_files(packages, license_given):
    """Check the extracted-folder inputs (the PKG and ZIP forms are checked by their headers and by hash after import)
    and yield (name, path) for every file in them, to fingerprint."""
    folders = [package for package in packages if package.form == "folder"]
    required = []
    for package in folders:
        folder = package.path
        archives = (BASE, MOVIE) if package.role == "base" else (PATCH,)
        required.extend(folder / name for name in (*archives, "eboot.bin"))
        pfs = folder / "sce_pfs"
        if pfs.exists():
            required.extend(pfs / name for name in ("files.db", "unicv.db", "pflist"))
        if pfs.exists() and package.role == "base" and not license_given:
            required.append(folder / "sce_sys/package/work.bin")
    if len(folders) == 2:   # (a PKG carries these files inside it: the layered hashes check them after import)
        base, update = (package.path for package in sorted(folders, key=lambda package: package.role != "base"))
        for name in LAYERED_FILES:
            name = name.removesuffix(".elf")
            if not any((folder / name).is_file() for folder in (base, update)):
                required.append(update / name)
    check_paths(required)
    for package in folders:
        license_file = package.path / "sce_sys/package/work.bin"
        encrypted = (package.path / "sce_pfs").is_dir()
        if package.role == "base" and encrypted and not license_given and license_file.stat().st_size not in (512, 1024):
            raise SetupError(f"Invalid game license size. Supply your original work.bin at {license_file}.")
    for package in folders:
        for path in sorted(package.path.rglob("*")):
            if path.is_symlink() or path.is_junction():
                raise SetupError(f"Copy the linked file or folder into your game dump first: {path}")
            if path.is_file():
                yield f"{package.role}/{path.relative_to(package.path).as_posix()}", path


def check_hashes(folder, expected, package=None):
    check_paths(folder / name for name in expected)
    for name, sha256 in expected.items():
        if digest(folder / name) != sha256:
            if package is not None and package.form != "folder":
                raise SetupError(f"The {package.role} package {package.label} produced a {name} that differs from the "
                                 "supported unmodified Japanese game. The download or copy is damaged, or the package has "
                                 "been modified. Get the original base game 1.00 and update 1.05 packages again. "
                                 "Use packages from before any fan patch.")
            raise SetupError(f"{folder / name} differs from the supported unmodified Japanese game. "
                             "Replace it with the matching file from your 1.00 base game or 1.05 update. "
                             "Use the original archives before applying a fan patch.")


@contextmanager
def setup_lock():
    import msvcrt
    DATA.mkdir(exist_ok=True)
    with (DATA / "setup.lock").open("a+b") as handle:
        handle.seek(0)
        try:
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as error:
            raise SetupError("Another setup process is using this folder. Close it before trying again.") from error
        try:
            yield
        finally:
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)


def stage_environment(library, engine=ENGINE):
    prefixes = ("RECOMP_", "ATIV_", "PYTHON", "BUILD_EXTRA_ENV", "NOVA_")
    env = {key: value for key, value in os.environ.items() if not key.upper().startswith(prefixes)}
    for key in ("ANALYZER", "FORCE", "TARGET", "JOBS", "CPU", "CC", "CXX", "EXTRA_ENV"):
        env.pop(key, None)
    env.update(ATIV_DUMP=str(library), ATIV_WIN_TOOLCHAIN=str(ENGINE / "toolchain"),
               PYTHONUTF8="1", PYTHONNOUSERSITE="1", PYTHONUNBUFFERED="1", PYTHONDONTWRITEBYTECODE="1",
               RECOMP_NO_REPATCH="1", RECOMP_NO_OVERLAY="1", TARGET="windows", RECOMP_CPU="generic")
    return env


def look_places():
    """[(folder, how many levels deep)] where the window looks for your game files by itself, before you choose any: beside the
    release folder and in Downloads."""
    downloads = Path.home() / "Downloads"
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Explorer\User Shell Folders") as key:
            downloads = Path(os.path.expandvars(winreg.QueryValueEx(key, "{374DE290-123F-4565-9164-39C4925E467B}")[0]))
    except (ImportError, OSError):
        pass
    return [(ROOT, 0), (ROOT.parent, 1), (downloads, 1)]


class Stopped(SetupError):
    """You stopped setup. What it finished is kept."""

    def __init__(self):
        super().__init__("Stopped. The finished steps are kept, and the next start goes on from there.")


STOP = threading.Event()


def stop():
    """End the running setup soon: the tool it runs now is ended, and nothing new is started. From another thread."""
    STOP.set()


def end_with_children(process):
    """End a tool this setup started, and what that tool started."""
    subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                   creationflags=subprocess.CREATE_NO_WINDOW)
    process.kill()
    process.wait()


class Beside:
    """Room on the processor for the game's code while the English is made beside it. The tools added here, and what they start,
    take only the processor time that others leave, and until `all_cores` they stay off one core: the analysis is a single
    thread that waits for memory most of the time, and shares badly (on 8 cores it took a third longer without its own)."""

    class Limits(ctypes.Structure):       # JOBOBJECT_BASIC_LIMIT_INFORMATION
        _fields_ = [("times", ctypes.c_int64 * 2), ("flags", ctypes.c_ulong), ("working", ctypes.c_size_t * 2), ("active", ctypes.c_ulong),
                    ("affinity", ctypes.c_size_t), ("priority", ctypes.c_ulong), ("scheduling", ctypes.c_ulong)]

    def __init__(self):
        self.kernel = ctypes.WinDLL("kernel32")
        self.kernel.CreateJobObjectW.restype = self.kernel.GetCurrentProcess.restype = ctypes.c_void_p
        self.job = ctypes.c_void_p(self.kernel.CreateJobObjectW(None, None))
        mine, system = ctypes.c_size_t(), ctypes.c_size_t()
        self.kernel.GetProcessAffinityMask(ctypes.c_void_p(self.kernel.GetCurrentProcess()), ctypes.byref(mine), ctypes.byref(system))
        self.all = mine.value
        rest = self.all & (self.all - 1)          # (without the lowest processor ...
        rest &= rest - 1                          # ... and the next: the two threads of the first core)
        self.limit(rest if rest & (rest - 1) else self.all)

    def limit(self, processors):
        limits = self.Limits(flags=0x10, affinity=processors)     # JOB_OBJECT_LIMIT_AFFINITY
        self.kernel.SetInformationJobObject(self.job, 2, ctypes.byref(limits), ctypes.sizeof(limits))

    def add(self, process):
        self.kernel.AssignProcessToJobObject(self.job, ctypes.c_void_p(int(process._handle)))

    def all_cores(self):
        self.limit(self.all)

    def __del__(self):
        self.kernel.CloseHandle(self.job)


def run_logged(log, argv, env, cwd, beside=None):
    """Run one build step with its output in `log`. A failure raises SetupError with the log's last lines; `stop` ends it.
    `beside`: the Beside it runs in, when it must leave the others room."""
    with log.open("w", encoding="utf-8") as output:
        with subprocess.Popen([str(x) for x in argv], cwd=cwd, env=env, stdout=output, stderr=subprocess.STDOUT,
                              creationflags=subprocess.CREATE_NO_WINDOW | (subprocess.BELOW_NORMAL_PRIORITY_CLASS if beside else 0)) as result:
            if beside:
                beside.add(result)
            while True:
                try:
                    result.wait(0.25)
                    break
                except subprocess.TimeoutExpired:
                    if STOP.is_set():
                        end_with_children(result)
                        raise Stopped() from None
    if result.returncode:
        tail = "\n".join(log.read_text(encoding="utf-8", errors="replace").splitlines()[-16:])
        raise SetupError(f"{log.stem} failed (exit {result.returncode}).\nLog: {log}\n\n{tail}")


def free_memory():
    """The memory this PC has free, in GB."""
    class Status(ctypes.Structure):
        _fields_ = [("size", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [(f"n{i}", ctypes.c_ulonglong) for i in range(7)]
    status = Status(size=ctypes.sizeof(Status))
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    return status.n1 / 2**30


def english_beside_code(free, threads):
    """{English step: how many processes it may use} when the English can be made while the game's code is, in what the code
    leaves: 2 GB is what the analysis takes, a gigabyte is left for everything else. The text takes 0.7 GB a process, the
    movies 2.2 GB a movie and about four processor threads. {} when too little memory is free: then one step after another."""
    room = free - 3
    if room < 2.2 or threads < 2:
        return {}
    return {"english-text": min(int(room / 0.7), threads), "english-movies": min(int(room / 2.2), max(threads // 4, 1))}


def free_bytes(path):
    """Free bytes on the drive. Only a test configuration (update.json with "qa": true) can override the measurement."""
    override = os.environ.get("NOVA_QA_FREE_BYTES")
    if override and U.load_config(ROOT).qa:
        return int(override)
    return shutil.disk_usage(path).free


def folder_problem():
    """Why nothing can be installed in this release folder, or "": its path is too long. A folder with an installed game is
    never refused: that game's files have the same names."""
    length = len(str(ROOT).encode("utf-16-le", "surrogatepass")) // 2     # (as Windows counts)
    if length <= LONGEST_FOLDER or G.read_generation(DATA / "current.txt"):
        return ""
    return (f"This folder's path is too long for Windows: {length} characters, and Setup needs {LONGEST_FOLDER} or fewer. Move the "
            "whole folder to a shorter place, such as C:\\Games\\Phantasy Star Nova, and open Setup there.")


INPUT_KEYS = ("game", "update", "license", "firmware", "font")
# (the update and the license belong to the game they were chosen with; the firmware and the font stand alone)
GAME_INPUTS = ("game", "update", "license")


def remember_inputs(args):
    """Keep what you selected in NovaData\\setup-inputs.json when a setup starts, so the setup window (and a later setup
    from the command line) offers it again: after a stop, a failure or for a new release. Only a font you chose is
    remembered: the font bundled in the release is found again by its own path. A support report never reads this file."""
    chosen = {key: str(getattr(args, key).resolve()) if getattr(args, key, None) else "" for key in INPUT_KEYS}
    DATA.mkdir(exist_ok=True)
    atomic_text(DATA / "setup-inputs.json", json.dumps(chosen, indent=2) + "\n")


def remembered_inputs(data=None):
    """{key: path text} from the last setup that started; keys with no path are left out. A damaged file is no memory."""
    record = json_file((data or DATA) / "setup-inputs.json")
    if not isinstance(record, dict):
        return {}
    return {key: record[key].strip() for key in INPUT_KEYS if isinstance(record.get(key), str) and record[key].strip()}


def fill_remembered(args, say, data=None):
    """Command line: use a remembered path only for an option that was not given, and only when it still exists. The
    update and the license are taken only along with their own game (no --game, or the same --game). Returns args with
    the filled paths (the caller's object is not changed)."""
    memory = remembered_inputs(data)
    filled = dict(vars(args))
    given_game = getattr(args, "game", None)
    same_game = given_game is None or (memory.get("game") and resolved_text(given_game).lower() == memory["game"].lower())
    for key in INPUT_KEYS:
        if getattr(args, key, None) or key not in memory or (key in GAME_INPUTS and not same_game):
            continue
        path = Path(memory[key])
        if path.exists():
            filled[key] = path
            say(f"Using the {key} from your last setup: {path}")
        else:
            say(f"The {key} from your last setup is no longer there, so it is not used: {path}")
    return argparse.Namespace(**filled)


def library_outputs(library):
    """The files that make a generation run, by group, relative to its library folder. A later build reuses a group only when
    every file in it still has the SHA-256 recorded when it was built."""
    title = library / "decrypted" / TITLE
    recomp = title / "recomp"
    rel = lambda path: path.relative_to(library).as_posix()  # noqa: E731
    images = [recomp / "game.img"] + [recomp / (Path(name).name.split(".")[0] + ".img") for name in FIRMWARE_MODULES]
    return {
        "firmware": [rel(library / "firmware/3.74" / name) for name in FIRMWARE_MODULES],
        "native": [rel(title / "version"), rel(title / "analysis/eboot.data.json"), *map(rel, images),
                   rel(recomp / ".recompile_inputs"), rel(recomp / "game_host.exe"), rel(recomp / "SDL3.dll"),
                   rel(recomp / ".built_version")],
        "text": [rel(recomp / "fs/lang/en" / PATCH)],
        "movies": [rel(recomp / "fs/lang/en" / MOVIE)],
    }


def cri_hash(engine_root):
    """The CPK reader and writer the movie builder imports from the engine's pipeline/cri folder: part of what makes the movie archive."""
    cri = Path(engine_root) / "pipeline" / "cri"
    return U.tree_sha256({p.name: p for p in sorted(cri.glob("*.py"))}) if cri.is_dir() else ""


def make_ids(sourceset, font_sha, fallback_sha, inputs_sha):
    """The fingerprints of the three things a build is made of, and the generation id they make together. Each id includes the
    inputs (the player's packages, folders and license) so a different input is a different build, as before."""
    version = (ENGINE / "version.txt").read_bytes().decode("utf-8", "replace")
    ffmpeg_sha = digest(FFMPEG)
    ids = {"inputs": inputs_sha,
           "native": sha_text("native-v1", version, PUP_SHA256, sourceset.hashes["engine"], inputs_sha),
           "text": sha_text("text-v1", inputs_sha, sourceset.hashes["text"], font_sha, fallback_sha),
           "movies": sha_text("movies-v2", inputs_sha, sourceset.hashes["movies"], font_sha, ffmpeg_sha, cri_hash(sourceset.roots["engine"]))}
    ids["full"] = sha_text("generation-v2", ids["native"], ids["text"], ids["movies"])
    return ids, ffmpeg_sha


@dataclass
class Build:
    mode: str                          # "setup" (Build and install) or "update" (a signed update from the feed)
    sourceset: object
    ids: dict
    font: Path
    font_sha: str
    fallback_sha: str
    ffmpeg_sha: str
    report: object
    attempt: object
    sources: object = None             # setup_sources.Sources; None when the game comes from the installed build
    firmware: Path = None
    donor: str = None                  # a build whose files this one may reuse, if they verify
    holds_game_lock: bool = False
    seeded: dict = field(default_factory=dict)
    version: str = ""                  # the name of the release an update brings

    @property
    def generation(self):
        return self.ids["full"][:24]


# ---- reuse of an earlier build

def verified_donor(candidates, ids, mode, report):
    """The first earlier build whose recorded files still verify and whose fingerprints match. Returns (id, what it can supply)
    or (None, None). Anything that does not verify (no record, a changed file) just means this build is made the long way.
    A build of the same game files with another engine does too, for its decrypted game and firmware; what else can be kept
    of it is found file by file while the game's code is made (earlier_builds)."""
    for name in candidates:
        record = G.read_provenance(DATA, name)
        if not record:
            continue
        reuse = {"native": record["ids"].get("native") == ids["native"], "text": record["ids"].get("text") == ids["text"],
                 "movies": record["ids"].get("movies") == ids["movies"]}
        if not reuse["native"] and record["ids"].get("inputs") != ids["inputs"]:
            continue
        library = DATA / "installs" / name / "library"
        outputs = record["outputs"]
        problems = G.verify_outputs(library, outputs.get("firmware", {}))
        if reuse["native"]:
            problems += G.verify_outputs(library, outputs.get("native", {}))
        title = library / "decrypted" / TITLE
        try:
            check_hashes(title / "app0", BASE_FILES)
            check_hashes(title / "patch0", PATCH_FILES)
            if reuse["native"]:
                check_hashes(title / "recomp/fs/app0", LAYERED_FILES)
            for file, expected in LAYERED_FILES.items():     # (the import puts these together from the update and the game)
                check_hashes(title / ("patch0" if (title / "patch0" / file).is_file() else "app0"), {file: expected})
        except SetupError as error:
            problems.append(str(error).splitlines()[0])
        for group in ("text", "movies"):
            reuse[group] = reuse[group] and not G.verify_outputs(library, outputs.get(group, {}))
        if problems:
            report(f"Build {name[:8]} cannot be reused ({problems[0]})" + ("; making this build the long way." if mode == "setup" else "."))
            continue
        return name, reuse
    return None, None


def skip_for_seed(level, reuse):
    """Which files of the earlier build's library are NOT copied into a new one. level "data" copies only the prepared game
    (firmware, the decrypted base and update) and the English archives that can be kept; level "native" copies what runs, and
    the finished parts of the game's code, so that the next update finds them in the newest build too."""
    title = "decrypted/PCSG00351/"
    lang = title + "recomp/fs/lang/en/"
    data_prefixes = ("firmware/", "licenses/", title + "app0/", title + "patch0/")

    def skip(relative):
        if level == "data":
            if relative.endswith("/"):
                return not any(p.startswith(relative) or relative.startswith(p)
                               for p in (*data_prefixes, title + "license.rif", lang))
            if relative.startswith(lang):
                name = relative[len(lang):]
                return not (name == "language.txt" or (reuse["text"] and (name == PATCH or name.startswith("addcont0/")))   # (english_addons looks whether the add-ons' fits)
                            or (name == MOVIE and reuse["movies"]))
            return not (relative.startswith(data_prefixes) or relative == title + "license.rif")
        recomp = title + "recomp/"
        if not relative.startswith(recomp):
            return False
        sub = relative[len(recomp):]
        if sub.startswith("obj_win/"):
            return sub != "obj_win/" and not (sub.count("/") == 1 and sub.endswith((".o", "/compiled.json")))   # (pipeline/made.py's note on them)
        if sub.startswith(("obj/", "captures/", "nvidia-cache/", "shader_cache/")):
            return True
        if "/" not in sub.rstrip("/") and sub.endswith((".c", ".h", ".o", ".a", ".log")):
            return True
        if sub == f"fs/lang/en/{PATCH}":
            return not reuse["text"]
        if sub == f"fs/lang/en/{MOVIE}":
            return not reuse["movies"]
        return False
    return skip


def seeded_stages(b):
    """The stages a build copied from an earlier one does not do again."""
    reuse = b.seeded["reuse"]
    return [*(NATIVE_STAGES if reuse["native"] else DATA_STAGES),
            *(stage for group, stage in (("text", "english-text"), ("movies", "english-movies")) if reuse[group])]


def seed_generation(b, library, install, report):
    level = "native" if b.seeded["reuse"]["native"] else "data"
    source = DATA / "installs" / b.donor / "library"
    need = G.tree_bytes(source)
    if free_bytes(DATA) < need + (UPDATE_HEADROOM // 2 if level == "native" else TRANSLATED_CODE):
        raise SetupError(f"Not enough free space to prepare the new build: it needs about {need / 1e9:.1f} GB and "
                         f"{free_bytes(DATA) / 1e9:.1f} GB is free. The installed game is untouched. Free up space and try again.")
    report(f"Copying the prepared game from build {b.donor[:8]} ({need / 1e9:.1f} GB) instead of rebuilding it")
    started = time.time()
    G.copy_tree_independent(source, library, skip=skip_for_seed(level, b.seeded["reuse"]))
    stages = seeded_stages(b)
    report(f"Copied in {time.time() - started:.0f} s; reusing {', '.join(stages)}")
    atomic_text(install / "progress.json", json.dumps({"inputs": b.ids["full"], "stages": stages, "seeded": {
        "from": b.donor, "level": level, "reuse": b.seeded["reuse"]}}, indent=2) + "\n")


def earlier_builds(b):
    """The title folders of the other builds here, the one this build is copied from first. The pipeline takes the finished
    files of the game's code from them that are the very ones the new engine would make (pipeline/made.py), and makes the rest."""
    names = dict.fromkeys(name for name in (b.donor, *G.generations(DATA)) if name and name != b.generation)
    return [DATA / "installs" / name / "library/decrypted" / TITLE for name in names]


# About how many seconds the steps on the game's code take when an earlier build has all of it: files to look through, and the
# program's own sources to build. A whole build's are the window's own (setup_ui.STEPS).
KEPT_SECONDS = {"analyze": 2, "recompile": 2, "build": 15}
PARTS_SECONDS = 160           # what compiling every part of the game's code adds to "build"
ONE_PART_SECONDS = 40         # and one alone (most take 15, the slowest 50)


def shorter_steps(b, command, logs):
    """{step: seconds} for the progress bar: the steps on the game's code that this build is quicker with than a whole one,
    because an earlier build has their files. {} when that cannot be told."""
    builds = earlier_builds(b)
    if not builds:
        return {}
    try:
        command("made", [PYTHON, "-s", "-B", b.sourceset.roots["engine"] / "pipeline/vitarecomp.py", "made", TITLE, "look"],
                extra_env={"ATIV_DUMP": str(builds[0].parents[1])})
        found = json.loads((logs / "made.log").read_text(encoding="utf-8").splitlines()[-1])
        seconds = {} if found["analyze"] else {"analyze": KEPT_SECONDS["analyze"]}
        if not found["translate"]:
            seconds["recompile"] = KEPT_SECONDS["recompile"]
        parts = round(PARTS_SECONDS * found["compile"] / found["parts"])
        seconds["build"] = KEPT_SECONDS["build"] + (max(parts, ONE_PART_SECONDS) if found["compile"] else 0)
        return seconds
    except Stopped:
        raise
    except (SetupError, OSError, ValueError, LookupError, TypeError, ZeroDivisionError):   # (an engine without the list, or a build it cannot read)
        return {}


# The stages whose results are made from a stage's own, so a damaged file is made again together with what came from it.
REMADE_AFTER = {
    "firmware": ("analyze", "recompile", "build"), "base": ("import", "analyze", "recompile", "build"),
    "update": ("import", "analyze", "recompile", "build"), "import": ("analyze", "recompile", "build"),
    "analyze": ("recompile", "build"), "recompile": ("build",), "build": (), "english-text": (), "english-movies": (),
}


def damaged_files(library, outputs):
    """{stage: [files]} for the files of a finished build that are gone or no longer what they were when it was built
    (`outputs`: its provenance's hashes; the game's own archives have known ones)."""
    title = library / "decrypted" / TITLE
    layered = title / "recomp/fs/app0"
    damaged = {}

    def look(stage, path, expected):
        if not path.is_file() or digest(path) != expected:
            damaged.setdefault(stage, []).append(path)

    def native_stage(path):
        if path.name == "version":
            return "import"
        if path.name == "eboot.data.json":
            return "analyze"
        return "recompile" if path.suffix == ".img" or path.name == ".recompile_inputs" else "build"

    for group, stage in (("firmware", "firmware"), ("native", None), ("text", "english-text"), ("movies", "english-movies")):
        for name, expected in outputs.get(group, {}).items():
            path = library / name
            look(stage or native_stage(path), path, expected)
    for stage, folder, files in (("base", title / "app0", BASE_FILES), ("update", title / "patch0", PATCH_FILES)):
        for name, expected in files.items():
            look(stage, folder / name, expected)
            copy = layered / name   # (the archives the game reads: links to these, so usually nothing more to hash)
            if name.endswith(".cpk") and not (copy.is_file() and (folder / name).is_file() and os.path.samefile(copy, folder / name)):
                look("import", copy, expected)
    for name, expected in LAYERED_FILES.items():
        look("import", layered / name, expected)
    return damaged


def reopen_damaged_stages(b, library, completed, report):
    """Setup run again over a finished build: every file is checked against the hash taken when it was built, and the stages
    that made a damaged one are done again. Before, a stage counted as complete while its files merely existed, so running
    Setup again never repaired anything. Returns the damaged files, taken away by the caller once `completed` is saved."""
    record = G.read_provenance(DATA, b.generation)
    if not record or not completed:
        return []
    report("Checking the files of the finished build")
    damaged = damaged_files(library, record["outputs"])
    if not damaged:
        return []
    for stage in [s for s in STAGES if s in damaged]:
        if stage in ("firmware", "base", "update") and (b.firmware is None if stage == "firmware" else b.sources is None):
            raise SetupError(NEEDS_SOURCES.format(name=stage))
        report("Damaged, to be made again: " + ", ".join(path.name for path in damaged[stage]))
        for name in (stage, *REMADE_AFTER[stage]):
            if name in completed:
                completed.remove(name)
    return [path for paths in damaged.values() for path in paths]


GAME_FILES = "your game files (the game, the update, its license and the Vita firmware)"
NEEDS_SOURCES = "The {name} files are needed again to make this build. Choose " + GAME_FILES + " in Setup again. The installed game is untouched."


def side_by_side(works):
    """Run the works at the same time and wait for all of them. Returns the SetupErrors of those that failed; the others go on.
    Any other error (Stopped too) ends them all and is raised."""
    problems, ends = [], []

    def run(work):
        try:
            work()
        except Stopped as error:
            ends.append(error)
        except SetupError as error:
            problems.append(error)
        except BaseException as error:  # noqa: BLE001
            ends.append(error)
            STOP.set()

    threads = [threading.Thread(target=run, args=(work,), daemon=True) for work in works]
    for thread in threads:
        thread.start()
    try:
        for thread in threads:
            while thread.is_alive():
                thread.join(0.25)
    except BaseException:       # (Ctrl+C: the tools end too)
        STOP.set()
        for thread in threads:
            thread.join()
        raise
    if ends:
        raise next((error for error in ends if not isinstance(error, Stopped)), ends[0])
    return problems


# A new player's settings. No render_scale or sharpen: the game picks a graphics preset for this PC at its first start
# (runtime/gfx/presets.h). Full screen as a borderless window, and A (or Cross) confirms, as in any PC game. Whoever has a
# settings.ini keeps what is in it, and the game's own defaults (a window, B or Circle confirms) stand where it says nothing.
FIRST_SETTINGS = """# Phantasy Star Nova Recomp
input_mode = auto
frame_rate = 60
fullscreen = 1
window_mode = 1
confirm_button = cross
"""


def write_first_settings(path):
    try:
        with path.open("x", encoding="utf-8", newline="\n") as file:
            file.write(FIRST_SETTINGS)
    except FileExistsError:
        pass


def run_build(b):
    """The stages that turn the player's game into a generation (or reuse an earlier one's), then the activation. Returns the
    generation id."""
    report, attempt = b.report, b.attempt
    generation = b.generation
    install = DATA / "installs" / generation
    library = install / "library"
    title = library / "decrypted" / TITLE
    recomp = title / "recomp"
    logs = install / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    os.environ["NOVA_SETUP_LOGS"] = str(logs)
    attempt.set(generation=generation, target_release=b.sourceset.release)
    engine_root = b.sourceset.roots["engine"]
    env = {**stage_environment(library, engine_root), "RECOMP_EARLIER_BUILDS": "|".join(map(str, earlier_builds(b)))}

    def command(name, argv, cwd=None, extra_env=None, beside=None):
        run_logged(logs / f"{name}.log", argv, {**env, **(extra_env or {})}, cwd or engine_root, beside)

    pipeline_script = engine_root / "pipeline/vitarecomp.py"

    def pipeline(name, *argv):
        command(name, [PYTHON, "-s", "-B", pipeline_script, *argv])

    state = install / "progress.json"
    journal = json_file(state)
    if journal and journal.get("inputs") != b.ids["full"]:
        raise SetupError(f"The install record is inconsistent. Use a fresh release folder.\n{install}")
    tell = getattr(attempt, "progress", None) or (lambda steps, later, seconds, together: None)
    seconds = shorter_steps(b, command, logs) if "build" not in (journal or {}).get("stages", []) else {}
    shares = english_beside_code(free_memory(), os.cpu_count() or 1)    # (empty: one step after another)
    doing, keep = [], threading.RLock()                                 # the stages being done now; held while the journal changes

    def progress(steps, done):
        """Tell the progress bar the steps being done and the ones that neither they nor `done` hold."""
        tell(list(steps), [s for s in STAGES if s not in done and s not in steps] + ["finishing"], seconds, bool(shares))

    if not journal and b.donor:
        progress(["copy"], seeded_stages(b))
        G.remove_tree(library)
        seed_generation(b, library, install, report)
        journal = json_file(state)
    completed = journal.setdefault("stages", [])
    journal["inputs"] = b.ids["full"]
    damaged = reopen_damaged_stages(b, library, completed, report)
    # a build that kept an earlier one's code has only its compiled parts: when its program must be built again, that step looks first whether they are whole
    code = recomp / "game_part99.c"
    program = [recomp / "game_host.exe", recomp / "SDL3.dll", recomp / ".built_version"]
    if "recompile" in completed and not code.is_file() and not ("build" in completed and all(p.is_file() and p.stat().st_size for p in program)):
        completed.remove("recompile")
    if damaged:
        atomic_text(state, json.dumps(journal, indent=2) + "\n")
        try:
            for path in damaged:
                path.unlink(missing_ok=True)
        except PermissionError as error:
            raise SetupError(f"{path.name} is damaged but in use. Close {GAME_EXE.name} and run Setup again.") from error

    def stage(name, label, work, outputs):
        with keep:
            attempt.stage(name, tuple(doing))
            if name in completed and all(path.is_file() and path.stat().st_size for path in outputs):
                report(f"{label} - already complete")
                return
            report(label)
            if name in completed:
                completed[:] = [s for s in completed if s != name and s not in REMADE_AFTER[name]]
                atomic_text(state, json.dumps(journal, indent=2) + "\n")
            doing.append(name)
            progress(doing, completed)
        try:
            work()
            check_paths(outputs)
            with keep:
                completed.append(name)
                completed.sort(key=STAGES.index)   # (a repair does a stage in the middle again)
                atomic_text(state, json.dumps(journal, indent=2) + "\n")
                attempt.ended(name)
        finally:
            with keep:
                doing.remove(name)
                if doing:          # (the other lane's goes on: this one leaves the bar and the list now)
                    progress(doing, completed)

    if "firmware" not in completed and free_bytes(ROOT) < BUILD_SPACE:
        raise SetupError("Setup needs 14 GB of available space on the release drive to build the game.")
    fw = library / "firmware/3.74"

    def firmware():
        if b.firmware is None:
            raise SetupError(NEEDS_SOURCES.format(name="firmware"))
        pipeline("firmware", "firmware", b.firmware)

    stage("firmware", "Preparing Vita firmware modules", firmware,
          [fw / name for name in FIRMWARE_MODULES])

    scratch = DATA / "scratch"   # unpacked ZIP members live here, on the release drive, only while one import runs
    sources = b.sources

    def clear_import_scratch(announce=False):
        """Remove what an interrupted or finished import leaves behind: an unpacked ZIP member, and the half-written
        decrypt folders (.add*) that a stopped `vitarecomp add` never cleans up."""
        leftovers = [scratch] if scratch.exists() else []
        decrypted = library / "decrypted"
        leftovers.extend(decrypted.glob(".add*") if decrypted.is_dir() else [])
        if leftovers and announce:
            report("Removing what an interrupted import left behind")
        for path in leftovers:
            if path.is_dir() and not path.is_symlink():
                G.remove_tree(path)
            else:
                path.unlink(missing_ok=True)

    def install_input(name, package, destination, expected):
        if package is None:
            raise SetupError(NEEDS_SOURCES.format(name=name))
        clear_import_scratch(announce=True)
        license_args = ["--license", sources.license] if sources.license else []
        try:
            source = package.path
            if package.form == "zip":
                source = setup_sources.stage_member(package, scratch / "imports" / f"{name}.pkg", report)
            try:
                pipeline(name, "add", source, "--no-build", *license_args)
            except SetupError as error:
                if package.form == "folder":
                    raise
                lines = (logs / f"{name}.log").read_text(encoding="utf-8", errors="replace").splitlines()
                cause = next((line for line in reversed(lines) if line.strip()), "")
                hint = ("Setup ran out of memory. Close other programs and run it again." if cause.startswith("MemoryError") else
                        "The game license did not decrypt this package: it belongs to another copy of the game, or the "
                        "package is damaged." if "klicensee" in cause else
                        "The package may be damaged, or the game license may not match it.")
                raise SetupError(f"Importing the {name} package {package.label} failed.\n{hint}\n\nCause: {cause}\n\n"
                                 f"{error}") from error
            check_hashes(destination, expected, package)
        finally:
            clear_import_scratch()

    stage("base", "Importing and checking the base game",
          lambda: install_input("base", sources.base if sources else None, title / "app0", BASE_FILES),
          [title / "app0" / name for name in BASE_FILES])
    stage("update", "Importing and checking update 1.05",
          lambda: install_input("update", sources.update if sources else None, title / "patch0", PATCH_FILES),
          [title / "patch0" / name for name in PATCH_FILES])

    def import_game():
        pipeline("import", "import", TITLE)
        check_hashes(recomp / "fs/app0", LAYERED_FILES)

    stage("import", "Preparing the patched game", import_game,
          [title / "version", recomp / "fs/app0" / BASE] + [recomp / "fs/app0" / name for name in LAYERED_FILES])

    def analyze():
        pipeline("analyze", "analyze", TITLE)
        for line in (logs / "analyze.log").read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith(("Finished files", "The list of finished files")):
                report(line)

    def recompile():
        pipeline("recompile", "recompile", TITLE)
        command("labels", [PYTHON, *ISOLATED, "-B", engine_root / "dev/psnova/check_labels.py", recomp, "game"])
        for name in ("game", "game_part99"):       # (kept from an earlier build: then the compiled part is here, not its code)
            check_paths([recomp / f"{name}.c" if (recomp / f"{name}.c").is_file() else recomp / f"obj_win/{name}.o"])

    image_files = [recomp / "game.img"] + [recomp / (Path(name).name.split(".")[0] + ".img") for name in FIRMWARE_MODULES]
    game_data = recomp / "fs/app0"
    english = recomp / "fs/lang/en"
    english.mkdir(parents=True, exist_ok=True)
    text_root, movies_root = b.sourceset.roots["text"], b.sourceset.roots["movies"]

    def english_step(name, argv, extra_env=None):
        share = {"RECOMP_JOBS": str(shares[name])} if name in shares else {}
        command(name, argv, cwd=ENGINE, extra_env={**share, **(extra_env or {})}, beside=beside if shares else None)

    def english_text():
        english_step("english-text", [PYTHON, *ISOLATED, "-B", "-u", text_root / "build_text.py", game_data / BASE, game_data / PATCH,
                                      english / PATCH, "--font", b.font])

    def english_movies():
        english_step("english-movies", [PYTHON, "-s", "-B", "-u", movies_root / "build_movies.py", game_data / MOVIE, english / MOVIE,
                                        "--font", b.font, "--ffmpeg", FFMPEG, "--work", install / "movie-work"],
                     {"PYTHONPATH": str(engine_root / "pipeline" / "cri")})

    made = {
        "analyze": ("Analyzing the game and firmware modules", analyze, [title / "analysis/eboot.data.json"]),
        "recompile": ("Recompiling Vita code and checking generated labels", recompile, image_files + [recomp / ".recompile_inputs"]),
        "build": ("Building the Windows game executable", lambda: pipeline("build", "build", TITLE), program),
        "english-text": ("Building English menus and dialogue", english_text, [english / PATCH]),
        "english-movies": ("Building the English movie subtitles", english_movies, [english / MOVIE]),
    }
    beside = Beside() if shares else None

    def run_lane(lane):
        for name in lane:
            try:
                stage(name, *made[name])
            finally:
                if beside and name == "analyze":
                    beside.all_cores()

    lane_work = [lambda lane=lane: run_lane(lane) for lane in LANES]
    if shares:
        problems = side_by_side(lane_work)
        for problem in problems:   # (only when it fails with the PC to itself too is it one for you to solve)
            report(f"A step did not work beside the others and is done again: {str(problem).splitlines()[0]}")
        lane_work = lane_work if problems else []
        if problems:
            shares.clear()
    for work in lane_work:
        work()
    shutil.rmtree(install / "movie-work", ignore_errors=True)   # scratch frames from the subtitle build
    attempt.stage("finishing")
    tell(["finishing"], [], seconds, bool(shares))
    report("Installing the English language and game launcher")
    atomic_text(english / "language.txt", "English\n")
    atomic_text(english.parent / "default.txt", "en\n")
    data = json.loads((title / "analysis/eboot.data.json").read_text(encoding="utf-8"))
    atomic_text(recomp / "entry.txt", f"{data['functions']['module_start'] & ~1:x}\n")
    try:
        sync_addons(recomp / "fs", report)
        keep_placed_addons(recomp / "fs", generation, report)
    except OSError as error:   # (add-ons are optional: the build itself is complete)
        report(f"The add-ons could not be copied into the new build ({error}). Run Setup again to add them.")
    english_addons(recomp / "fs", text_root, (b.ids["inputs"], b.sourceset.hashes["text"], b.font_sha, b.fallback_sha),
                   b.font, command, report)
    try:
        L.sync(LANGUAGES, recomp / "fs", report)
        active = G.read_generation(DATA / "current.txt")
        if active and active != generation:
            L.keep_placed(G.recomp_dir(DATA, active) / "fs", recomp / "fs", report)
    except OSError as error:
        report(f"The translations you added could not be put into the new build ({error}). Run Setup again to add them.")
    (PLAYER / "savedata0").mkdir(parents=True, exist_ok=True)
    (PLAYER / "captures").mkdir(exist_ok=True)
    write_first_settings(PLAYER / "settings.ini")
    write_provenance(b, library)
    activate_generation(b, generation, report)
    return generation


def version_name(release):
    """What a release number is called: the release folder's own version, or the one a build made from an update was given."""
    own = R.release_info(ROOT)
    if release == own["release"] or not release:
        return own["version"]
    for name in G.generations(DATA):
        record = G.read_provenance(DATA, name)
        if record and record.get("release") == release and record.get("version"):
            return record["version"]
    return own["version"]


def write_provenance(b, library):
    groups = library_outputs(library)
    record = {"schema": G.PROVENANCE_SCHEMA, "generation": b.generation, "release": b.sourceset.release,
              "version": b.version or version_name(b.sourceset.release), "built": R.now_iso(), "ids": b.ids,
              "sources": {kind: {"content": b.sourceset.hashes[kind], "origin": b.sourceset.origins[kind],
                                 "release": b.sourceset.releases[kind]} for kind in U.KINDS},
              "fonts": {"font": b.font_sha, "fallback": b.fallback_sha}, "tools": {"ffmpeg": b.ffmpeg_sha},
              "outputs": {group: G.hash_outputs(library, names) for group, names in groups.items()},
              "library_bytes": G.tree_bytes(library)}
    atomic_text(library.parent / G.PROVENANCE, json.dumps(record, indent=2, sort_keys=True) + "\n")


def activate_generation(b, generation, report):
    """Replace GAME_EXE if needed, then make the generation the one the game launches. Needs the game closed: the new build is
    complete either way, and a later run only repeats this step."""
    STOP.clear()      # (too late to stop: from here on it is only switched on)
    tmp = GAME_EXE.with_suffix(".exe.tmp")
    shutil.copyfile(BRIDGE, tmp)
    if not I.put_icon(tmp, G.recomp_dir(DATA, generation) / "icon.ico"):   # (the game's own icon, from your copy of it)
        shutil.copyfile(BRIDGE, tmp)
    try:
        if not GAME_EXE.is_file() or digest(GAME_EXE) != digest(tmp):
            tmp.replace(GAME_EXE)
            I.show_new_icon(GAME_EXE)
    except PermissionError as error:
        raise SetupError(f"Close {GAME_EXE.name} and run setup again to finish the update.") from error
    finally:
        tmp.unlink(missing_ok=True)
    try:
        with (nullcontext() if b.holds_game_lock else G.game_lock(PLAYER)):
            old = G.activate(DATA, generation, report)
    except G.GameRunning as error:
        raise SetupError(f"The new build is ready, but {error} Run setup again to switch to it.") from error
    except RuntimeError as error:
        raise SetupError(str(error)) from error
    U.accept_release(DATA, b.sourceset.release)
    keep = set()
    for name in filter(None, (G.read_generation(DATA / "current.txt"), G.read_generation(DATA / "previous.txt"))):
        record = G.read_provenance(DATA, name)
        for kind, item in ((record or {}).get("sources") or {}).items():
            if str(item.get("origin", "")).startswith("update:"):
                keep.add((kind, str(item["content"])[:16]))
    U.collect_components(DATA, keep)
    report(f"Setup complete. Start {GAME_EXE.name} from the release folder.")
    return old


# ---- add-ons (DLC)

def install_addons(chosen, report, attempt):
    """Install the game's add-ons found in and beside the chosen game and update (setup_sources.find_addons) into
    NovaData\\Addons\\<label>, decrypted. Returns how many were installed. Add-ons are optional: one that fails is skipped
    with a note, and an add-on installed before is replaced only by a good new copy."""
    addons, notes = setup_sources.find_addons(*chosen)
    for note in notes:
        report(note)
    if not addons:
        return 0
    attempt.private(*[a.path.name for a in addons.values()], *[a.member for a in addons.values()],
                    paths=[str(a.path) for a in addons.values()])
    total = sum(addon.size for addon in addons.values())
    if free_bytes(DATA) < 2 * total + 512 * 1024**2:
        report(f"Skipped the {len(addons)} add-ons found: they need about {setup_sources.human(2 * total)} of free space "
               "on the release drive. Free some space and run Setup again to install them.")
        return 0
    from vitadecrypt import game as decrypt_game   # (on the path setup_sources set up)
    report(f"Installing {len(addons)} add-on{'s' if len(addons) != 1 else ''} ({setup_sources.human(total)})")
    scratch = DATA / "scratch-addons"
    ADDONS.mkdir(parents=True, exist_ok=True)
    installed = 0
    for label, addon in sorted(addons.items()):
        try:
            if scratch.exists():
                G.remove_tree(scratch)
            source, license_file = setup_sources.stage_addon(addon, scratch / "in")
            out = scratch / "out"
            if source.is_dir() and not addon.encrypted:
                shutil.copytree(source, out)     # (a copy: never a link into your own files)
            else:
                decrypt_game.convert_game(str(source), str(out), license_path=str(license_file) if license_file else None)
                (out / "game.json").unlink(missing_ok=True)
            G.remove_tree(out / "sce_sys" / "package")      # (its license and package header: the game reads neither)
            sfo = out / "sce_sys" / "param.sfo"
            found, _detail = setup_sources.addon_identity(sfo.read_bytes() if sfo.is_file() else b"", label)
            if found != label:
                raise SetupError("its decrypted files are not the add-on its package said it is")
            place_folder(out, ADDONS / label)
            installed += 1
        except Exception as error:   # noqa: BLE001 -- an add-on never stops setup
            report(f"Skipped add-on {label} ({addon.where}): {error}")
        finally:
            if scratch.exists():
                try:
                    G.remove_tree(scratch)
                except OSError:
                    pass
    report(f"Add-ons installed: {installed} of {len(addons)}")
    return installed


def place_folder(new, target):
    """Put the folder `new` at `target`, replacing what is there only once `new` is in place beside it."""
    old = target.with_name(f".{target.name}.old")
    if old.exists():
        G.remove_tree(old)
    if target.exists():
        target.replace(old)
    new.replace(target)
    if old.exists():
        G.remove_tree(old)


def same_tree(a, b):
    """Whether folder b holds the same files as a, by relative name, size and modification time."""
    def listing(root):
        return {p.relative_to(root).as_posix(): (p.stat().st_size, p.stat().st_mtime_ns)
                for p in root.rglob("*") if p.is_file()}
    return b.is_dir() and listing(a) == listing(b)


def sync_addons(fs, report):
    """Give a build every add-on in NovaData\\Addons, at <its fs>\\addcont0\\<label>, where the game looks for them.
    Add-ons already in the build stay, also ones copied there by hand. Returns how many the build gets from Addons."""
    labels = sorted(p for p in ADDONS.iterdir() if p.is_dir() and not p.name.startswith(".")) if ADDONS.is_dir() else []
    destination = fs / "addcont0"
    for folder in labels:
        target = destination / folder.name
        if same_tree(folder, target):
            continue
        new = destination / f".{folder.name}.new"
        if new.exists():
            G.remove_tree(new)
        G.copy_tree_independent(folder, new)
        place_folder(new, target)
    if labels:
        report(f"Add-ons in the game: {len(labels)}")
    return len(labels)


ADDON_TEXT_MARK = ".setup-addons.json"   # in <fs>\lang\en\addcont0: what its archives were built from, and their sizes


def digest_or_none(path):
    """An add-on's digest, or "unreadable": one such file doesn't stop the others, and it counts as changed once it reads."""
    try:
        return digest(path)
    except OSError:
        return "unreadable"


def report_skipped(skipped, report):
    if skipped:
        report("No English text could be made for these add-ons, so they stay in Japanese: " + ", ".join(skipped) + ". Their "
               "files may be damaged: get them again, then run Setup again.")


def english_addons(fs, text_root, basis, font, command, report):
    """English text for the add-ons in <fs>\\addcont0: an English copy of each add-on's archive in <fs>\\lang\\en\\addcont0,
    which the game reads in place of the add-on's own when it plays in English (runtime/core/io.c host_path_lang). The
    add-ons stay as they are: F10's Original still plays them in Japanese. `basis` is the rest of what the English is
    made from (the game's own inputs, the English text recipes, the font and its fallback): while it and the add-ons stay
    the same, nothing is built again. Runs wherever sync_addons does, so add-ons added later get their English too. Never
    stops setup: when the build fails, the English built before stays and the rest plays in Japanese. Returns how many
    add-ons have English text."""
    addons = fs / "addcont0"
    archives = sorted(p for p in addons.glob("*/*.cpk") if p.stem == p.parent.name and not p.stem.startswith(".")) \
        if addons.is_dir() else []   # (<label>\<label>.cpk, as build_dlc.py reads them; not sync_addons' .<label>.new)
    if not archives:
        return 0
    target = fs / "lang" / "en" / "addcont0"
    new = DATA / "scratch-addon-text"   # (built aside, so an add-on that is gone leaves no English copy behind; up here because build_dlc.py's own names are long)
    try:
        key = sha_text("addons-v1", *basis, *(f"{p.parent.name} {digest_or_none(p)}" for p in archives))
        mark = json_file(target / ADDON_TEXT_MARK)
        sizes = mark.get("size") or {}
        if mark.get("key") == key and all((target / name).is_file() and (target / name).stat().st_size == size
                                          for name, size in sizes.items()):
            report(f"English text for the add-ons - already complete ({len(sizes)} add-ons)")
            report_skipped(mark.get("skipped"), report)
            return len(sizes)
        script = Path(text_root) / "text" / "build_dlc.py"   # (in the text component: a text update brings it along)
        check_paths([script, font])
        report(f"Building English text for the add-ons ({len(archives)})")
        if new.exists():
            G.remove_tree(new)
        command("english-addons", [PYTHON, *ISOLATED, "-B", "-u", script, fs / "app0" / BASE, fs / "app0" / PATCH, addons, new,
                                   "--font", font])
        new.mkdir(parents=True, exist_ok=True)
        sizes = {p.relative_to(new).as_posix(): p.stat().st_size for p in sorted(new.glob("*/*.cpk"))}
        listed = new / "skipped.txt"   # (build_dlc.py: the damaged add-ons it left out)
        skipped = listed.read_text(encoding="utf-8").split() if listed.is_file() else []
        listed.unlink(missing_ok=True)
        atomic_text(new / ADDON_TEXT_MARK, json.dumps({"key": key, "size": sizes, "skipped": skipped}, indent=1) + "\n")
        place_folder(new, target)
    except (SetupError, OSError) as error:
        report(f"The English text for the add-ons could not be built, so they show in Japanese. Run Setup again to retry.\n"
               f"{error}")
        shutil.rmtree(new, ignore_errors=True)
        return 0
    report(f"Add-ons with English text: {len(sizes)} of {len(archives)}")
    report_skipped(skipped, report)
    return len(sizes)


def keep_placed_addons(fs, generation, report):
    """Add-ons copied by hand into the build the game plays now (not through Setup, so not in NovaData\\Addons) go on into a
    new build. What the new build already has stays."""
    current = G.read_generation(DATA / "current.txt")
    if not current or current == generation:
        return 0
    placed = DATA / "installs" / current / "library/decrypted" / TITLE / "recomp/fs/addcont0"
    kept = 0
    for folder in sorted(placed.iterdir()) if placed.is_dir() else []:
        target = fs / "addcont0" / folder.name
        if folder.name.startswith(".") or not folder.is_dir() or target.exists():
            continue
        new = target.with_name(f".{folder.name}.new")
        if new.exists():
            G.remove_tree(new)
        G.copy_tree_independent(folder, new)
        place_folder(new, target)
        kept += 1
    if kept:
        report(f"Add-ons kept from the build before: {kept}")
    return kept


# ---- normal setup: the player's own inputs

def active_context():
    """(the active build's id, its provenance or None, the sources it was made from)."""
    current = G.read_generation(DATA / "current.txt")
    record = G.read_provenance(DATA, current) if current else None
    return current, record, U.sources_from_provenance(ROOT, DATA, record)


def check_font(font):
    if not font.is_file():
        raise SetupError(f"The English text font was not found:\n{font}\n\nChoose another TrueType or OpenType font in "
                         f"Setup, or go back to the font that comes with the release ({FONT_NAME}).\n"
                         "The installed game is untouched.")
    from PIL import ImageFont
    try:
        family, style = ImageFont.truetype(str(font), 18).getname()
    except OSError as error:
        raise SetupError(f"The selected font cannot be opened: {font}") from error
    return family, style


def resolved_text(path) -> str:
    try:
        return str(Path(path).resolve())
    except OSError:
        return str(path)


def files_not_there(args):
    """The names of the files a build from the originals reads that are not there: the game or the firmware not chosen, or a
    path from the last setup whose file is gone. Empty when you chose another game, update or license than the last setup's
    (or typed a wrong firmware path): then you mean that file, and setup says what is wrong with it."""
    memory = remembered_inputs()

    def remembered(key, path):
        return key in memory and resolved_text(path).lower() == resolved_text(memory[key]).lower()

    gone = []
    for key in GAME_INPUTS:
        path = getattr(args, key, None)
        if path is None:        # (the command line leaves out a remembered path that is gone)
            missing = key == "game" or (key in memory and not Path(memory[key]).exists())
        elif not remembered(key, path):
            return []
        else:
            missing = not path.exists()
        gone += [key] if missing else []
    firmware = getattr(args, "firmware", None)
    if firmware is None or (not firmware.exists() and (gone or remembered("firmware", firmware))):
        gone.append("firmware")
    return gone


def prepare_from_installed(args, gone, report, attempt):
    """Build from the installed game when the files it was made from are not there any more: a new release over the old folder,
    a new font, new add-on text. The decrypted game and the firmware modules are copied from the installed build once their
    hashes verify, and the inputs keep the fingerprint in its record, so the result is the build the original files give.
    Returns the generation id, or None when there is no installed build to take them from."""
    current, record, sourceset = active_context()
    if not current:
        return None
    names = {"game": "the game", "update": "the update", "license": "the license", "firmware": "the firmware"}
    missing = ", ".join(names[key] for key in gone)
    if not record:
        raise SetupError(f"Setup needs your game files for this (not there: {missing}). The installed build was made before build "
                         f"records were kept, so it cannot be used instead. Choose {GAME_FILES}. The installed game still works.")
    font = args.font.resolve() if args.font else DEFAULT_FONT
    check_font(font)
    check_paths([PYTHON, ENGINE / "pipeline/vitarecomp.py", ENGINE / "version.txt", FALLBACK_FONT, BRIDGE, FFMPEG,
                 LOCALIZATION / "build_text.py", LOCALIZATION / "build_movies.py"])
    memory = remembered_inputs()    # (the paths stay remembered: the drive they are on may only be unplugged)
    remember_inputs(argparse.Namespace(**{key: getattr(args, key, None) or (Path(memory[key]) if key in memory and key != "font" else None)
                                          for key in INPUT_KEYS}))
    remove_unpacked_game(report)
    report(f"Not there: {missing}. Setup does not need them: it takes the game and the firmware from the installed build {current[:8]}.")
    if getattr(args, "addons_from", None):      # (add-ons you chose without the game)
        attempt.stage("installing add-ons")
        install_addons(args.addons_from, report, attempt)
    font_sha, fallback_sha = digest(font), digest(FALLBACK_FONT)
    ids, ffmpeg_sha = make_ids(sourceset, font_sha, fallback_sha, record["ids"]["inputs"])
    generation = ids["full"][:24]
    started = DATA / "installs" / generation / "progress.json"
    if generation != current and started.is_file() and not set(DATA_STAGES) <= set(json_file(started).get("stages", [])):
        started.unlink()            # (a setup with the files stopped before it had read them all: begin again from the installed build)
    donor, reuse = (None, None)
    if not started.is_file():
        attempt.stage("checking the installed build")
        report("Checking the installed build's files")
        candidates = [current, *(g for g in G.generations(DATA) if g not in (current, generation))]
        # (a build whose program is the one wanted comes first: only its English is made again)
        candidates.sort(key=lambda g: ((G.read_provenance(DATA, g) or {}).get("ids") or {}).get("native") != ids["native"])
        donor, reuse = verified_donor(candidates, ids, "installed", report)
        if not donor:
            raise SetupError(f"Setup needs your game files for this (not there: {missing}). Files of the installed build are missing "
                             f"or have changed, so it cannot be used instead. Choose {GAME_FILES}.")
    return run_build(Build("setup", sourceset, ids, font, font_sha, fallback_sha, ffmpeg_sha, report, attempt, donor=donor,
                           seeded={"reuse": reuse} if donor else {}))


def remove_unpacked_game(report):
    """The folder a ZIP of extracted folders is unpacked to, for one setup run; what an earlier run left there is removed."""
    unzipped = DATA / "unzipped-game"
    if unzipped.exists():
        report("Removing game folders an earlier setup unpacked from a ZIP")
        try:
            G.remove_tree(unzipped)
        except OSError as error:
            raise SetupError(f"Setup could not remove {unzipped}, left by an earlier setup: {error}. Close any window or "
                             "program using that folder, or delete it yourself, and run Setup again.") from error
    return unzipped


def prepare_install(args, report, attempt):
    if problem := folder_problem():
        raise SetupError(problem)
    gone = files_not_there(args)
    if gone and (generation := prepare_from_installed(args, gone, report, attempt)):
        return generation
    if not args.game:
        raise SetupError("Choose the Japanese Phantasy Star Nova game: its base-game PKG, or one ZIP that holds the "
                         "base game and the update.")
    remember_inputs(args)
    unzipped = remove_unpacked_game(report)
    try:
        return prepare_from_folders_or_packages(args, report, attempt, unzipped)
    finally:
        # A file that cannot be deleted now (antivirus, the indexer, an open Explorer window) must not hide the
        # build's own error, nor turn a finished build into a failure: the next run removes the rest.
        if unzipped.exists():
            try:
                G.remove_tree(unzipped)
            except OSError as error:
                report(f"Could not remove {unzipped}: {error}. Setup removes it next time, or you can delete it yourself.")


def unpack_game_zip(args, report, attempt, unzipped):
    """A ZIP that holds extracted folders (app\\PCSG00351 and patch\\PCSG00351) rather than PKG files is unpacked to
    NovaData and then used like a chosen folder. Returns args unchanged for any other selection."""
    game = args.game.resolve()
    if game.is_dir() or not game.is_file() or setup_sources.classify(game, setup_sources.GAME_FIELD) != "zip":
        return args
    layout = setup_sources.folder_zip(game)
    if layout is None:
        return args
    attempt.private(game.name, paths=[str(game), str(unzipped)])
    # (room for the unpacked copy and a margin; the build's own 14 GB check comes later, with the copy in place)
    need = layout["size"] + 1024**3
    if free_bytes(ROOT) < need:
        raise SetupError(f"{game} holds extracted game folders, not PKG files. Setup unpacks them before it builds, and "
                         f"needs {setup_sources.human(need)} of available space on the release drive for that. Free some "
                         "space, or extract the ZIP yourself and choose the extracted folder that holds app and patch.")
    report(f"The ZIP holds extracted game folders, not PKG files: unpacking them ({setup_sources.human(layout['size'])})")
    folder = setup_sources.unpack_folder_zip(game, layout, unzipped, report)
    return argparse.Namespace(**{**vars(args), "game": folder})


def prepare_from_folders_or_packages(args, report, attempt, unzipped):
    chosen = (args.game, args.update, *(getattr(args, "addons_from", None) or ()))   # (where add-ons are looked for: the ZIP itself, not its unpacked game folders)
    args = unpack_game_zip(args, report, attempt, unzipped)
    sources = setup_sources.resolve(args.game, args.update, getattr(args, "license", None))
    attempt.private(*[p.path.name for p in (sources.base, sources.update)], *[p.member for p in (sources.base, sources.update)],
                    paths=[str(p.path) for p in (sources.base, sources.update)])
    for note in sources.notes:
        report(note)
    for package in (sources.base, sources.update):
        report(f"{package.role.capitalize()}: {package.label} ({'ZIP member' if package.form == 'zip' else package.form}, "
               f"version {package.version})")
    if not args.firmware:
        raise SetupError("Select Sony's Vita system software 3.74 file (PSVUPDAT.PUP).")
    firmware = args.firmware.resolve()
    font = args.font.resolve() if args.font else DEFAULT_FONT
    if not font.is_file():
        which = f"The selected font file was not found:\n{font}" if args.font else (
            f"The English font that comes with the release is missing:\n{font}")
        raise SetupError(f"{which}\n\nChoose another TrueType or OpenType font (Segoe UI from Windows works), "
                         "or extract the release again to restore the bundled font.")
    required = [PYTHON, ENGINE / "pipeline/vitarecomp.py", ENGINE / "version.txt", firmware, font, FALLBACK_FONT]
    required.extend((BRIDGE, FFMPEG, LOCALIZATION / "build_text.py", LOCALIZATION / "build_movies.py"))
    check_paths(required)
    report("Checking the game, update, firmware, and font...")
    if digest(firmware) != PUP_SHA256:
        raise SetupError(f"{firmware} is not the supported Sony Vita 3.74 update file. Download PSVUPDAT.PUP from Sony.\n"
                         + SONY_FIRMWARE)
    family, style = check_font(font)
    font_sha = digest(font)
    report(f"English font: {family} {style} ({font.name})")

    attempt.stage("installing add-ons")
    install_addons(chosen, report, attempt)

    attempt.stage("fingerprinting the inputs")
    inputs = hashlib.sha256()
    packages = (sources.base, sources.update)
    for name, path in original_files(packages, sources.license is not None):
        inputs.update(f"{name}\0{digest(path)}\n".encode())
    for package in packages:   # a PKG, or a PKG inside a ZIP: the hash of the package's own bytes
        if package.form != "folder":
            inputs.update(f"{package.role}-package\0{setup_sources.fingerprint(package, report)}\n".encode())
    if sources.license_sha256:
        inputs.update(f"license\0{sources.license_sha256}\n".encode())
    # (a newer full release folder beats a staged update; otherwise the active build's own sources are used again)
    _current, _record, sourceset = active_context()
    ids, ffmpeg_sha = make_ids(sourceset, font_sha, digest(FALLBACK_FONT), inputs.hexdigest())
    current = G.read_generation(DATA / "current.txt")
    candidates = ([current] if current else []) + [g for g in G.generations(DATA) if g != current]
    donor, reuse = (None, None)
    if not (DATA / "installs" / ids["full"][:24] / "progress.json").is_file():
        donor, reuse = verified_donor([g for g in candidates if g != ids["full"][:24]], ids, "setup", report)
    build = Build("setup", sourceset, ids, font, font_sha, digest(FALLBACK_FONT), ffmpeg_sha, report, attempt, sources=sources,
                  firmware=firmware, donor=donor, seeded={"reuse": reuse} if donor else {})
    return run_build(build)


def install(args, report, progress=None):
    with setup_lock():
        selected = [getattr(args, key) for key in ("game", "update", "license", "firmware", "font") if getattr(args, key, None)]
        selected += getattr(args, "addons_from", None) or []
        attempt = R.Attempt(DATA, "setup", private_names=[p.name for p in selected], private_paths=[*map(str, selected), *map(resolved_text, selected)])
        attempt.progress = progress

        def say(message):
            if STOP.is_set():
                raise Stopped()
            attempt.line(message)
            report(message)

        STOP.clear()

        try:
            prepare_install(args, say, attempt)
        except BaseException as error:
            attempt.finish("failed", 1, str(error) or type(error).__name__)
            raise
        attempt.finish("success", 0)


# ---- updates

def update_status():
    """What Setup shows about updates and builds, without any network use."""
    config = U.load_config(ROOT)
    current, record, sourceset = active_context()
    state = U.read_state(DATA)
    previous = G.read_generation(DATA / "previous.txt")
    before = G.read_provenance(DATA, previous) if previous else None
    made_from = {kind: item.get("content") for kind, item in ((record or {}).get("sources") or {}).items()}
    return {"enabled": config.enabled, "problem": config.problem, "state": state, "current": current, "previous": previous,
            "can_roll_back": bool(previous and previous != current and previous in G.generations(DATA)),
            "release": sourceset.release, "highest": U.highest_release(ROOT, DATA), "has_record": bool(record),
            "needs_files": not record,       # (with a record, Build and install can take the game from the installed build)
            "game_running": G.game_is_running(PLAYER) if PLAYER.exists() else False,
            "installed": bool(current and G.launchable(DATA, current)[0] and GAME_EXE.is_file()),
            "installed_version": (record or {}).get("version") or "", "previous_version": (before or {}).get("version") or "",
            # the release folder holds newer files than the installed game was made from (a new ZIP over the old folder)
            "behind": bool(record) and made_from != dict(sourceset.hashes)}


def check_updates(force=False):
    _current, _record, sourceset = active_context()
    return U.check_for_updates(ROOT, dict(sourceset.hashes), force=force)


def read_pending(config):
    pending = DATA / "Updates" / "pending"
    try:
        manifest_bytes = (pending / "manifest.json").read_bytes()
        signature = bytes.fromhex((pending / "manifest.sig").read_text(encoding="ascii").strip())
        return U.verify_manifest(manifest_bytes, signature, config)
    except (OSError, ValueError, U.UpdateError):
        return None


def installed_news():
    """The patch notes that came with this release, or None."""
    return setup_news.read(ENGINE / "release" / "news")


def update_news():
    """The patch notes of the update the last check found: with pictures when its signed manifest names them, else its plain
    text. None when there is no update. Downloads the pictures the first time."""
    config = U.load_config(ROOT)
    manifest = read_pending(config) if config.enabled else None
    if not manifest or manifest["release"] <= U.highest_release(ROOT, DATA):
        return None
    try:
        folder = U.fetch_news(DATA, config, manifest)
        news = setup_news.read(folder) if folder else None
    except U.UpdateError:
        news = None
    notes = manifest["notes"]
    return news or setup_news.from_text(manifest["version"], manifest["published"], "\n".join(notes) if isinstance(notes, list) else notes)


def update_space(plan, record, generation):
    """How many bytes an update still needs free: its download, a build as large as the installed one, and some room. What it
    made before it was stopped in the middle is there already: run_build goes on with it."""
    begun = DATA / "installs" / generation
    there = G.tree_bytes(begun / "library") if (begun / "progress.json").is_file() else 0
    return plan["download_bytes"] + max(record.get("library_bytes", 7_000_000_000) - there, 0) + UPDATE_HEADROOM


def prepare_update(args, report, attempt):
    config = U.load_config(ROOT)
    if not config.enabled:
        raise SetupError(f"Updates are not available: {config.problem}.")
    current, record, active = active_context()
    if not current or not G.launchable(DATA, current)[0]:
        raise SetupError("There is no installed game to update. Install it first.")
    attempt.stage("checking the update")
    manifest = read_pending(config)
    try:
        if manifest is None:
            _bytes, _sig, manifest = U.fetch_manifest(config)
    except U.UpdateError as error:
        raise SetupError(str(error)) from error
    highest = U.highest_release(ROOT, DATA)
    if manifest["release"] <= highest:
        raise SetupError(f"There is no newer update: this install already has release {highest} (the feed offers {manifest['release']}).")
    if manifest["min_updater"] > U.UPDATER_VERSION:
        raise SetupError("This update needs a newer Setup than this release has. Download the new release.")
    plan = U.plan_update(manifest, dict(active.hashes))
    attempt.set(target_release=manifest["release"])
    report(f"Update to {manifest['version']} (release {manifest['release']}): {plan['rebuild']} rebuild, "
           f"{plan['download_bytes'] / 1e6:.1f} MB to download")
    if not plan["components"]:
        U.accept_release(DATA, manifest["release"])
        report("This release has the same files as the installed build, so nothing was rebuilt.")
        return None
    if not record:
        raise SetupError("The installed build was made before build records were kept, so an update cannot reuse it. Install once "
                         f"more with {GAME_FILES}; after that, updates are quick. The installed game still works.")
    # what the new build would be made of, known from the signed manifest before anything is downloaded
    provisional = U.SourceSet(roots=dict(active.roots), hashes={**active.hashes, **{k: manifest["components"][k]["content_sha256"] for k in plan["components"]}})
    font = (args.font.resolve() if getattr(args, "font", None) else None) or Path(
        json_file(DATA / "setup-inputs.json").get("font") or DEFAULT_FONT)
    font_sha = digest(font) if font.is_file() else record["fonts"]["font"]
    fallback_sha = digest(FALLBACK_FONT) if FALLBACK_FONT.is_file() else record["fonts"]["fallback"]
    wanted, _ffmpeg = make_ids(provisional, font_sha, fallback_sha, record["ids"]["inputs"])
    if wanted["text"] != record["ids"]["text"] or wanted["movies"] != record["ids"]["movies"]:
        check_font(font)               # names the font to choose again; the installed game is untouched
        check_paths([FALLBACK_FONT, FFMPEG])
    need = update_space(plan, record, wanted["full"][:24])
    if free_bytes(DATA) < need:
        raise SetupError(f"Not enough free space for this update: it needs about {need / 1e9:.1f} GB on the release drive and "
                         f"{free_bytes(DATA) / 1e9:.1f} GB is free. Nothing was downloaded and the installed game is untouched.")

    try:
        lock = G.game_lock(PLAYER)
        lock.__enter__()
    except G.GameRunning as error:
        raise SetupError(str(error)) from error
    try:
        staged = {}
        for kind in plan["components"]:
            item = manifest["components"][kind]
            attempt.stage(f"downloading {kind}")
            payload = DATA / "Updates" / "downloads" / str(manifest["release"]) / item["payload"]
            folder = U.component_dir(DATA, kind, item["content_sha256"])
            meta = G.read_json(folder / "component.json") or {}
            if meta.get("content_sha256") != item["content_sha256"] or not folder.is_dir():
                try:
                    if not payload.is_file() or payload.stat().st_size != item["size"]:
                        report(f"Downloading the {kind} update ({item['size'] / 1e6:.1f} MB)")
                        U.http_download(config.feed_url + config.channel + "/payloads/" + item["payload"], payload, item["size"],
                                        item["sha256"])
                    U.verify_payload(payload, item["size"], item["sha256"])
                    report(f"Checked the {kind} update against the signed manifest; unpacking it")
                    U.extract_component(payload, kind, folder, item["content_sha256"], manifest["release"], ENGINE,
                                        manifest["version"])
                except U.UpdateError as error:
                    payload.unlink(missing_ok=True)
                    raise SetupError(str(error)) from error
            staged[kind] = (folder, item["content_sha256"])
        sourceset = U.overlay_sources(active, staged, manifest["release"])
        ids, ffmpeg_sha = make_ids(sourceset, font_sha, fallback_sha, record["ids"]["inputs"])
        generation = ids["full"][:24]
        attempt.stage("preparing the new build")
        donor, reuse = (None, None)
        if not (DATA / "installs" / generation / "progress.json").is_file():
            donor, reuse = verified_donor([current], ids, "update", report)
            if not donor:
                raise SetupError("The installed build could not be reused: its files no longer verify. Install again with "
                                 f"{GAME_FILES} to rebuild it. The installed game is untouched.")
        build = Build("update", sourceset, ids, font, font_sha, fallback_sha, ffmpeg_sha, report, attempt, donor=donor,
                      seeded={"reuse": reuse} if donor else {}, holds_game_lock=True, version=manifest["version"])
        return run_build(build)
    finally:
        lock.__exit__(None, None, None)


def install_update(args, report, progress=None):
    with setup_lock():
        attempt = R.Attempt(DATA, "update")
        attempt.progress = progress

        def say(message):
            if STOP.is_set():
                raise Stopped()
            attempt.line(message)
            report(message)

        STOP.clear()

        try:
            prepare_update(args, say, attempt)
        except BaseException as error:
            attempt.finish("failed", 1, str(error) or type(error).__name__)
            raise
        attempt.finish("success", 0)


def roll_back(report):
    with setup_lock():
        attempt = R.Attempt(DATA, "rollback")
        try:
            attempt.stage("rolling back")
            say = lambda m: (attempt.line(m), report(m))  # noqa: E731
            with G.game_lock(PLAYER):
                now, _was = G.roll_back(DATA, say)
                try:
                    sync_addons(G.recomp_dir(DATA, now) / "fs", say)
                except OSError as error:
                    report(f"The add-ons could not be copied into the earlier build ({error}). Run Setup again to add them.")
                english_addons_after_rollback(now, say)
                try:
                    L.sync(LANGUAGES, G.recomp_dir(DATA, now) / "fs", say)
                except OSError as error:
                    report(f"The translations you added could not be put into the earlier build ({error}). Run Setup again to add them.")
            attempt.set(generation=now)
        except G.GameRunning as error:
            attempt.finish("failed", 1, str(error))
            raise SetupError(str(error)) from error
        except RuntimeError as error:
            attempt.finish("failed", 1, str(error))
            raise SetupError(str(error)) from error
        except BaseException as error:
            attempt.finish("failed", 1, str(error) or type(error).__name__)
            raise
        attempt.finish("success", 0)


def english_addons_after_rollback(generation, report):
    """english_addons for the build a rollback made active, from what that build was made of (its provenance), with the
    font the last setup used (as an update does)."""
    record = G.read_provenance(DATA, generation)
    if not record:
        return 0
    sourceset = U.sources_from_provenance(ROOT, DATA, record)
    font = Path(json_file(DATA / "setup-inputs.json").get("font") or DEFAULT_FONT)
    install = DATA / "installs" / generation
    (install / "logs").mkdir(parents=True, exist_ok=True)
    env = stage_environment(install / "library", sourceset.roots["engine"])
    try:
        basis = (record["ids"]["inputs"], sourceset.hashes["text"], digest(font), digest(FALLBACK_FONT))
    except (KeyError, OSError) as error:
        report(f"The English text for the add-ons could not be built ({error}). Run Setup again to build it.")
        return 0
    return english_addons(G.recomp_dir(DATA, generation) / "fs", sourceset.roots["text"], basis, font,
                          lambda name, argv: run_logged(install / "logs" / f"{name}.log", argv, env, ENGINE), report)


# ---- languages: the translations you add (setup_languages.py), and the one the game uses

LANGUAGE_SCRATCH = DATA / "scratch-language"


def languages():
    """{"use": the code the game uses at its next start, "list": [{"code", "name", "about", "added"}]}. The list is what F10, Game,
    Language offers: Setup's English, the translations that were added, and the original."""
    about = {"code": L.OWN, "name": "English", "about": "Built by Setup from your game", "added": False}
    items = [about]
    for item in L.added(LANGUAGES):
        items.append({"code": item["code"], "name": item["name"], "added": True, "about": f"Added by you: {L.contents(item['targets'])}"})
    items.append({"code": L.ORIGINAL, "name": "Japanese", "about": "The game as it was released", "added": False})
    code = L.in_use(PLAYER / "settings.ini")
    return {"use": code if any(item["code"] == code for item in items) else L.ORIGINAL, "list": items}


def installed_fs():
    """The active build's game files; a translation is checked against them and added to them."""
    current = G.read_generation(DATA / "current.txt")
    if not current or not G.launchable(DATA, current)[0]:
        raise SetupError("Install the game first: a translation is checked against the game's own files.")
    return G.recomp_dir(DATA, current) / "fs"


@contextmanager
def language_change():
    """Setup alone, with the game closed: its files and its settings are about to change."""
    with setup_lock():
        try:
            with G.game_lock(PLAYER):
                yield
        except G.GameRunning as error:
            raise SetupError(str(error)) from error


def forget_translation():
    """Remove what look_at_translation unpacked."""
    if LANGUAGE_SCRATCH.exists():
        G.remove_tree(LANGUAGE_SCRATCH)


def look_at_translation(path, report):
    """What a chosen ZIP, folder or .cpk holds (setup_languages.Translation). A ZIP stays unpacked until add_translation or
    forget_translation."""
    fs = installed_fs()
    forget_translation()
    try:
        return L.look(ENGINE, fs, Path(path), LANGUAGE_SCRATCH, report)
    except BaseException:
        forget_translation()
        raise


def add_translation(found, name, english, report):
    """Keep a translation that look_at_translation found, put it into the installed game and make it the game's language. Returns
    its code."""
    try:
        with language_change():
            fs = installed_fs()
            code = L.keep(LANGUAGES, found, name, english, report)
            L.sync(LANGUAGES, fs)
            L.use(PLAYER / "settings.ini", code)
            report("Added. The game uses it from its next start.")
            return code
    finally:
        forget_translation()


def remove_translation(code, report):
    """Take a translation out again. When the game used it, it goes back to Setup's English."""
    if not any(item["code"] == code for item in L.added(LANGUAGES)):
        raise SetupError("That translation is not there any more.")
    with language_change():
        used = L.in_use(PLAYER / "settings.ini") == code
        G.remove_tree(LANGUAGES / code)
        for generation in G.generations(DATA):
            if (G.recomp_dir(DATA, generation) / "fs/lang").is_dir():
                L.sync(LANGUAGES, G.recomp_dir(DATA, generation) / "fs")
        if used:
            L.use(PLAYER / "settings.ini", L.OWN)
        report("Removed.")


def use_language(code, report):
    """Make a language the one the game starts in."""
    if not any(item["code"] == code for item in languages()["list"]):
        raise SetupError("That language is not there any more.")
    with language_change():
        L.use(PLAYER / "settings.ini", code)
        report("The game uses it from its next start.")


def export_report():
    return R.export_report(ROOT)


class Backend:
    """What the setup window calls."""
    root, data, game_exe = ROOT, DATA, GAME_EXE
    sony_firmware, default_font, windows_font = SONY_FIRMWARE, DEFAULT_FONT, WINDOWS_FONT
    setup_error, stopped = SetupError, Stopped
    install = staticmethod(install)
    install_update = staticmethod(install_update)
    roll_back = staticmethod(roll_back)
    check_updates = staticmethod(check_updates)
    update_status = staticmethod(update_status)
    export_report = staticmethod(export_report)
    remembered_inputs = staticmethod(remembered_inputs)
    firmware_sha256 = PUP_SHA256
    space_needed = BUILD_SPACE
    free_space = staticmethod(lambda: free_bytes(ROOT))
    folder_problem = staticmethod(folder_problem)
    release_info = staticmethod(lambda: R.release_info(ROOT))
    check_font = staticmethod(check_font)
    installed_news = staticmethod(installed_news)
    update_news = staticmethod(update_news)
    languages = staticmethod(languages)
    look_at_translation = staticmethod(look_at_translation)
    add_translation = staticmethod(add_translation)
    forget_translation = staticmethod(forget_translation)
    remove_translation = staticmethod(remove_translation)
    use_language = staticmethod(use_language)
    look_places = staticmethod(look_places)
    stop = staticmethod(stop)


def main():
    parser = argparse.ArgumentParser(description="Phantasy Star Nova Recomp setup")
    parser.add_argument("--game", type=Path, help="the base-game PKG, a ZIP that holds the base game and the update, "
                        "or an extracted game folder")
    parser.add_argument("--update", type=Path, help="the update PKG, or an extracted update folder. Not needed when --game "
                        "is a ZIP with both packages or a folder that has patch\\PCSG00351")
    parser.add_argument("--license", type=Path, help="the game's work.bin or .rif, when the PKG has no license inside it")
    parser.add_argument("--firmware", type=Path, help="Sony's Vita system software 3.74 file (PSVUPDAT.PUP)")
    parser.add_argument("--font", type=Path, help="the English font, TrueType or OpenType (default: the Noto Sans "
                        "ExtraCondensed Medium in localization\\fonts)")
    parser.add_argument("--ignore-remembered", action="store_true", help="use only the paths given here, not the ones "
                        "remembered from the last setup (by default a remembered path fills an option you leave out)")
    parser.add_argument("--export-report", action="store_true", help="write a support report ZIP under NovaData\\Reports")
    parser.add_argument("--check-updates", action="store_true", help="ask the update feed (at most once a day unless --force)")
    parser.add_argument("--force", action="store_true", help="with --check-updates: ask now")
    parser.add_argument("--install-update", action="store_true", help="install the update --check-updates found")
    parser.add_argument("--rollback", action="store_true", help="go back to the earlier build")
    parser.add_argument("--add-translation", type=Path, metavar="FILE", help="add a translation made by others to the installed "
                        "game: its ZIP, its folder or a .cpk")
    parser.add_argument("--translation-name", help="with --add-translation: its name in the game's menu")
    parser.add_argument("--not-english", action="store_true", help="with --add-translation: it is not in English")
    parser.add_argument("--remove-translation", metavar="CODE", help="take a translation out again")
    parser.add_argument("--language", metavar="CODE", help="the language the game starts in: en, original, or a translation's code")
    parser.add_argument("--languages", action="store_true", help="list the languages and their codes")
    parser.add_argument("--update-status", action="store_true", help="print the update and build status")
    parser.add_argument("--quiet", action="store_true", help="print nothing (for the launcher's background check)")
    args = parser.parse_args()
    if len(sys.argv) == 1:
        from setup_ui import show
        show(Backend)
        return 0
    if sys.stdout is None:    # started without a console (the game launcher's "Create a support report" button)
        sys.stdout = sys.stderr = open(os.devnull, "w")
        if args.export_report:
            from setup_ui import report_dialog
            try:
                report_dialog(export_report())
            except (OSError, RuntimeError) as error:
                report_dialog(None, str(error))
            return 0
    say = (lambda message: None) if args.quiet else (lambda message: print(message, flush=True))
    try:
        if args.export_report:
            say(f"Support report written: {export_report()}")
            say("It holds no saves, game files, licenses or file paths. Share it yourself if you want help.")
        elif args.check_updates:
            state = check_updates(force=args.force)
            plan = state.get("available")
            say(f"Updates: {state.get('last_result', 'unknown')}" + (f" - {state['last_error']}" if state.get("last_error") else ""))
            if plan:
                say(f"  {plan['version']} (release {plan['release']}), {plan['download_bytes'] / 1e6:.1f} MB, rebuild: {plan['rebuild']}")
        elif args.update_status:
            say(json.dumps(update_status(), indent=2, default=str))
        elif args.add_translation:
            found = look_at_translation(args.add_translation, say)
            for note in found.notes:
                say(note)
            say(f"It has {found.contents}.")
            say("Code: " + add_translation(found, args.translation_name or found.name, not args.not_english, say))
        elif args.remove_translation:
            remove_translation(args.remove_translation, say)
        elif args.language:
            use_language(args.language, say)
        elif args.languages:
            now = languages()
            for item in now["list"]:
                say(f"{'*' if item['code'] == now['use'] else ' '} {item['code']:<28} {item['name']}  ({item['about']})")
        elif args.install_update:
            install_update(args, say)
        elif args.rollback:
            roll_back(say)
        else:
            install(args if args.ignore_remembered else fill_remembered(args, say), say)
    except (SetupError, OSError, RuntimeError) as error:
        print(f"Setup could not finish.\n{error}", file=sys.stderr)
        if not args.export_report:
            print("\nTo create a support report you can share, run: Setup Phantasy Star Nova.exe --export-report", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
