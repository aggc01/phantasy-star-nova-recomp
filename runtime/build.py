#!/usr/bin/env python3
"""Build the native host for a recompiled module: build.py <recomp base (out.c from recomp.py, without .c)> <out binary>
[<module base>...]. Part files compile in parallel and are reused while newer than their source and the runtime.
The modules loaded with it (recomp.py --module): their bases as arguments, else RECOMP_MODULE_BASES (space-separated).

TARGET=windows: cross-compiled with llvm-mingw (runtime/platform/win/setup-toolchain.sh; ATIV_WIN_TOOLCHAIN, default <root>/toolchain
when there is one, else ~/toolchains/ativ-win) into <out>.exe, SDL3.dll copied beside it; objects in obj_win/ (and ImGui's in obj_win/). On
Windows itself it is the only target, built by the same toolchain's Windows-hosted llvm-mingw.

Linux with an install's toolchain (runtime/platform/linux/setup-toolchain.sh: zig cc aimed at an old glibc, SDL3, zlib, FFmpeg;
ATIV_LINUX_TOOLCHAIN, default <root>/toolchain when there is one): nothing of the machine's own but its C library -- SteamOS has
no compiler or development files; libSDL3.so.0 copied beside the binary, objects in obj_lt*/. Without one: the machine's
compiler and pkg-config's libraries, as before.

macOS with an install's toolchain (runtime/platform/macos/setup-toolchain.sh: SDL3, SPIRV-Cross, FFmpeg built for macOS 13;
ATIV_MAC_TOOLCHAIN, default <root>/toolchain when there is one): the libraries from there, Apple's clang and SDK from the Command
Line Tools, libSDL3.0.dylib copied beside the binary; objects in obj_mt*/. Without one: Homebrew's, through pkg-config, as before.

--part-inputs: builds nothing, prints one hash of what the generated code is compiled by and from besides itself.
RECOMP_MADE=<packs/<title>/made.json>: compiled parts that are the ones it lists are kept, even with no C beside them.

RECOMP_CPU=native (the default; a cross build is always generic) | generic | <a processor name>: what the code is compiled
for; objects per processor in obj_<name>/ (obj_apple-m4, obj_win_znver5). RECOMP_CFLAGS: more code generation flags.
"""
import concurrent.futures
import filecmp
import glob
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

RT = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(RT); RECOMPILER = os.path.join(ROOT, "recompiler")
SUBDIRS = ("core", "gfx", "audio", "media", "input", "net", "ui", "platform", "debug")   # the runtime's parts (docs/architecture.md)
# every part's folder on the include path, so a source names another's header plainly ("hle.h"); the repository root for
# third_party/<library>/...; the recompiler's folder for rt.h
sys.path.insert(0, os.path.join(ROOT, "pipeline"))
import made  # noqa: E402
from machine import at_once, memory_gb  # noqa: E402
INCLUDES = [f for d in SUBDIRS for f in ("-I", os.path.join(RT, d))] + ["-I", RECOMPILER, "-I", ROOT]


def part(name):   # a runtime source by its name ("kernel", "online/stun"): the file in whichever part holds it
    for d in SUBDIRS:
        f = os.path.join(RT, d, name + ".c")
        if os.path.isfile(f): return f
    raise SystemExit(f"build: no runtime source {name}.c")
ENV = os.environ
HOSTED_WINDOWS = os.name == "nt"
DARWIN = platform.system() == "Darwin"
_print_lock = threading.Lock()


def say(s):
    with _print_lock: print(s, flush=True)


def die(s):
    say(s); sys.exit(1)


def newer(a, b):   # zsh's a -nt b
    try: return os.stat(a).st_mtime_ns > os.stat(b).st_mtime_ns
    except FileNotFoundError: return os.path.exists(a)


def out_of(cmd):
    try: return subprocess.run(cmd, capture_output=True, text=True).stdout.split()
    except OSError: return []


def pkg_exists(*mods):
    try: return subprocess.run(["pkg-config", "--exists", *mods], capture_output=True).returncode == 0
    except OSError: return False


def resolved_cpu(cc, flag):
    """the processor a native flag means to this compiler (clang's -target-cpu), or "native" when it doesn't say"""
    try: err = subprocess.run([cc, flag, "-###", "-x", "c", "-c", os.devnull, "-o", os.devnull], capture_output=True, text=True).stderr
    except OSError: return "native"
    m = re.search(r'"-target-cpu" "([\w.-]+)"', err)
    return m[1] if m else "native"


def part_inputs(cc, flags, folders):
    """one hash of what the generated code's parts are compiled by and from besides their C: rt.h, the forced include,
    LibAtrac9, the compiler and its flags, with the folders' names left out. The same on every PC, unlike OBJ/.part_inputs"""
    version = subprocess.run([cc, "--version"], capture_output=True, text=True).stdout.splitlines()[:2]   # (the version and the target; then its folder)
    words = list(flags)
    for path, name in folders: words = [w.replace(path, name) for w in words]
    return made.text_digest([os.path.join(RECOMPILER, "rt.h"), os.path.join(RT, "platform", "win32_compat.h")] +
                            sorted(glob.glob(os.path.join(ROOT, "third_party", "libatrac9", "*.[ch]"))), version + [w.replace(os.sep, "/") for w in words])


def main(argv):
    only_inputs = "--part-inputs" in argv
    argv = [a for a in argv if a != "--part-inputs"]
    if len(argv) < 2: sys.stdout.write(__doc__); return 1
    BASE = os.path.abspath(argv[0]); OUT = os.path.abspath(argv[1])
    mods = argv[2:] or (ENV.get("RECOMP_MODULE_BASES") or "").split()
    WIN = HOSTED_WINDOWS or ENV.get("TARGET") == "windows"
    PROFILE, VERIFY = ENV.get("PROFILE"), ENV.get("VERIFY")
    # RECOMP_CPU: the processor the code is compiled for. native (the default when a machine builds for itself): its own,
    # every instruction it has. Each player compiles their own copy, so nothing has to run anywhere else; on x86-64 the
    # toolchain's default is otherwise the 2003 baseline (SSE2). generic: the toolchain's default, for a binary that runs on
    # other machines (a cross build always is). Floating point stays exact either way: no contraction into fused
    # multiply-adds (-ffp-contract=off) and no reassociation, so a native build draws the gate's frames byte for byte.
    # RECOMP_CFLAGS: more code generation flags (experiments: -O3, -flto=thin). Each set keeps its own objects.
    # The objects are kept per processor, by the name the compiler resolves native to (apple-m4, znver5): an install moved
    # to another machine rebuilds rather than running instructions its processor may not have.
    cross = WIN and not HOSTED_WINDOWS
    cpu = "generic" if cross else (ENV.get("RECOMP_CPU") or "native")
    machine = platform.machine().lower()
    CPUFLAGS = [] if cpu == "generic" else [("-mcpu=" if machine in ("arm64", "aarch64") else "-march=") + cpu]
    extra = (ENV.get("RECOMP_CFLAGS") or "").split()
    FLAGS = ["-O2", "-ffp-contract=off"] + CPUFLAGS + extra + ["-w"] + INCLUDES
    PLATFORM = [part("platform_posix")]
    exe = ".exe" if HOSTED_WINDOWS else ""
    CC, CXX = ENV.get("CC"), ENV.get("CXX")
    LT = None if WIN or DARWIN else (ENV.get("ATIV_LINUX_TOOLCHAIN") or next((d for d in (os.path.join(ROOT, "toolchain"),) if os.path.isfile(os.path.join(d, "bin", "cc"))), None))
    MT = (ENV.get("ATIV_MAC_TOOLCHAIN") or next((d for d in (os.path.join(ROOT, "toolchain"),) if os.path.isfile(os.path.join(d, "SDL3", "lib", "libSDL3.0.dylib"))), None)) if DARWIN and not WIN else None
    if WIN:
        # (an install's own, beside the tools -- <root>/toolchain -- else the developer's)
        WT = ENV.get("ATIV_WIN_TOOLCHAIN") or next((d for d in (os.path.join(ROOT, "toolchain"),) if os.path.isdir(d)), os.path.join(os.path.expanduser("~"), "toolchains", "ativ-win"))
        cc = os.path.join(WT, "llvm-mingw", "bin", "x86_64-w64-mingw32-clang" + exe)
        if not os.path.isfile(cc): die(f"no Windows toolchain at {WT}: run runtime/platform/win/setup-toolchain.sh")
        if VERIFY or PROFILE: die("VERIFY/PROFILE builds: macOS and Linux only")
        CC = cc; CXX = os.path.join(WT, "llvm-mingw", "bin", "x86_64-w64-mingw32-clang++" + exe)
        SDLW = os.path.join(WT, "SDL3", "x86_64-w64-mingw32")
        # win32_compat.h: the POSIX names Windows spells differently (mkdir's mode, pread, realpath); 64-bit off_t;
        # mingw-w64's localtime_r/gmtime_r
        FLAGS += ["-D_FILE_OFFSET_BITS=64", "-D_POSIX_THREAD_SAFE_FUNCTIONS", "-include", os.path.join(RT, "platform", "win32_compat.h"), "-I", os.path.join(WT, "zlib", "include")]
        PLATFORM = [part("platform_win32"), part("load_win32"), part("win32_compat")]
        OUT = OUT.removesuffix(".exe") + ".exe"
        sdl_cflags = ["-I" + os.path.join(SDLW, "include")]
        sdl_libs = [os.path.join(SDLW, "lib", "libSDL3.dll.a")]   # (the import library by path: links under -static too)
    elif LT:
        if not os.path.isfile(os.path.join(LT, "bin", "cc")): die(f"no Linux toolchain at {LT}: run runtime/platform/linux/setup-toolchain.sh")
        if VERIFY or PROFILE: die("VERIFY/PROFILE builds: the machine's own compiler (no ATIV_LINUX_TOOLCHAIN)")
        CC = CC or os.path.join(LT, "bin", "cc"); CXX = CXX or os.path.join(LT, "bin", "c++")
        FLAGS += ["-I", os.path.join(LT, "zlib", "include")]
        sdl_cflags = ["-I" + os.path.join(LT, "SDL3", "include")]
        sdl_libs = ["-L" + os.path.join(LT, "SDL3", "lib"), "-lSDL3", "-Wl,-rpath,$ORIGIN", "-Wl,--strip-debug"]   # (found beside the binary: copied there below; zig's own debug info, ~150 MB of it, left out -- the symbols crash reports name stay)
    elif MT:
        if not os.path.isfile(os.path.join(MT, "SDL3", "lib", "libSDL3.0.dylib")): die(f"no Mac toolchain at {MT}: run runtime/platform/macos/setup-toolchain.sh")
        sdl_cflags = ["-I" + os.path.join(MT, "SDL3", "include")]
        sdl_libs = ["-L" + os.path.join(MT, "SDL3", "lib"), "-lSDL3", "-Wl,-rpath,@executable_path"]   # (found beside the binary: copied there below)
    else:
        sdl_cflags = out_of(["pkg-config", "--cflags", "sdl3"]); sdl_libs = out_of(["pkg-config", "--libs", "sdl3"])
    # CC/CXX: clang where it's installed -- macOS's compiler and the Android NDK's, so every platform builds
    # the generated C the same way; on a part file it is also ~5x faster than GCC 16 at half the memory
    # (Uncharted's game_part6.c: clang 15 s / 1.1 GB, gcc 70+ s / 2.3 GB)
    CC = CC or ("clang" if shutil.which("clang") else "cc")
    CXX = CXX or ("clang++" if shutil.which("clang++") else "c++")
    tag = "" if not CPUFLAGS else "_" + (resolved_cpu(CC, CPUFLAGS[0]) if cpu == "native" else cpu)
    if extra: tag += "_" + hashlib.sha1(" ".join(extra).encode()).hexdigest()[:8]
    OBJ = os.path.join(os.path.dirname(BASE), "obj" + ("_prof" if PROFILE else "") + ("_verify" if VERIFY else "") + ("_win" if WIN else "") + ("_lt" if LT else "") + ("_mt" if MT else "") + tag)
    listing = WIN and not CPUFLAGS and not extra and not PROFILE and not VERIFY   # (the one kind of build a list of finished parts is for)
    if only_inputs:
        if listing: print(part_inputs(CC, FLAGS, ((WT, "<toolchain>"), (ROOT, "<root>"))))
        return 0 if listing else 1
    os.makedirs(OBJ, exist_ok=True)
    # PROFILE=1: compile the guest code with its per-instruction hook (the host's profiler); objects in obj_prof/
    if PROFILE: FLAGS.append("-DRECOMP_TRACE")
    # VERIFY=1: the in-place checker (runtime/debug/verify.c): guest code with its ENTER hook, linked with
    # Unicorn (the copy bundled with the Python package in .venv); objects in obj_verify/
    EXTRA = []
    if VERIFY:
        UC = ENV.get("UNICORN_DIR") or next(iter(sorted(glob.glob(os.path.join(ROOT, ".venv", "lib", "python3*", "site-packages", "unicorn")))), "")
        UCLIB = "-l:libunicorn.so.2" if os.path.isfile(os.path.join(UC, "lib", "libunicorn.so.2")) and not os.path.isfile(os.path.join(UC, "lib", "libunicorn.so")) else "-lunicorn"   # pip's Linux wheel
        FLAGS += ["-DRECOMP_VERIFY", "-I", os.path.join(UC, "include")]
        EXTRA = [part("verify"), "-L" + os.path.join(UC, "lib"), UCLIB, "-Wl,-rpath," + os.path.join(UC, "lib")]
    srcs = [BASE + ".c"] + sorted(glob.glob(glob.escape(BASE) + "_part*.c"))
    for m in mods: srcs += [m + ".c"] + sorted(glob.glob(glob.escape(m) + "_part*.c"))   # modules loaded with it (recomp.py --module)
    srcs += sorted(glob.glob(os.path.join(ROOT, "third_party", "libatrac9", "*.c")))   # LibAtrac9 (MIT): the NGS ATRAC9 player's decoder
    # JOBS: compiles at once. A part file is ~10 MB of C: Uncharted's 40 parts all at once under GCC peaked
    # at 27 GB and systemd-oomd killed the build on a 30 GB Linux machine (one that also keeps a language
    # model resident). Default: one per GB (3 GB under GCC) -- of the memory available now on Linux
    # (MemAvailable: what other residents leave), of RAM on macOS (it compresses) -- at most one per CPU.
    # (Clang takes 0.3 to 0.5 GB for a part of Phantasy Star Nova. At 2 GB each a 16 GB PC compiled five at once on 12 threads)
    jobs = int(ENV.get("JOBS") or 0)
    if not jobs:
        per = 3 if "Free Software Foundation" in " ".join(out_of([CC, "--version"])) else 1
        jobs = at_once(per)
    # The generated code's objects are reused while the object is newer than its source and its header (recomp.py rewrites
    # only what changed) and everything else they're compiled from is the same: rt.h, the forced include, LibAtrac9's
    # headers, the flags and the compiler. That much is compared by content (OBJ/.part_inputs), not by date: a release ZIP
    # unpacked over the folder dates every file anew, and "rt.h is newer" recompiled the whole game (about 15 minutes) for
    # an update that changed none of it. RECOMP_PARTS_CURRENT=1 (vitarecomp build, when the game's code was made by these
    # same recompiler sources): objects built before the stamp existed are taken as current.
    stamp_path = os.path.join(OBJ, ".part_inputs")
    h = hashlib.sha256()
    for f in [os.path.join(RECOMPILER, "rt.h")] + ([os.path.join(RT, "platform", "win32_compat.h")] if WIN else []) + sorted(glob.glob(os.path.join(ROOT, "third_party", "libatrac9", "*.h"))):
        with open(f, "rb") as fh: h.update(fh.read())
    h.update("\0".join([CC] + FLAGS + out_of([CC, "--version"])).encode())
    stamp = h.hexdigest()
    try:
        with open(stamp_path) as fh: old_stamp = fh.read().strip()
    except OSError:
        old_stamp = stamp if ENV.get("RECOMP_PARTS_CURRENT") == "1" else ""
    inputs_changed = old_stamp != stamp
    headers = {BASE: BASE + ".h"}; headers.update({m: m + ".h" for m in mods})
    # RECOMP_MADE: the parts already here that are the very ones a clean build gives, compared by content. They stay as they
    # are, whatever their dates and with or without the C they came from (an update takes them from the earlier build). The
    # other listed parts are compiled, whatever their dates.
    listed, kept, parts, TITLE = made.load(os.path.dirname(ENV["RECOMP_MADE"])) if listing and ENV.get("RECOMP_MADE") else None, set(), {}, os.path.dirname(os.path.dirname(BASE))
    if listed and listed.get("compile") == part_inputs(CC, FLAGS, ((WT, "<toolchain>"), (ROOT, "<root>"))):
        parts = {os.path.join(OBJ, os.path.basename(n)): n for n in listed["files"] if n.startswith("recomp/obj_win/")}
        kept = {o for o, n in parts.items() if made.finished(TITLE, n, listed)}
        gone = made.without_code(TITLE, [parts[o] for o in set(parts) - kept], listed)
        if gone: die(f"build: no translated code for {len(gone)} part(s) ({', '.join(sorted(gone)[:4])}): recompile first")
        if kept: say(f"  {len(kept)} of {len(parts)} parts of the game's code are finished")
    work = []
    for s in srcs:
        o = os.path.join(OBJ, os.path.splitext(os.path.basename(s))[0] + ".o")
        if o in kept: continue
        hdr = next((headers[b] for b in headers if os.path.basename(s).startswith(os.path.basename(b) + "_part") or s == b + ".c"), None)
        if o in parts or inputs_changed or not os.path.isfile(o) or newer(s, o) or (hdr and os.path.isfile(hdr) and newer(hdr, o)):
            work.append(([CC, "-c"] + FLAGS + [s, "-o", o], s, o, CC, False))
    # the in-game overlay (runtime/ui/overlay.cpp, this project's one C++ file) and Dear ImGui itself
    # (third_party/imgui/, MIT: see its own README for the pinned release): built once into their own
    # cached objects -- nothing here depends on which game is being linked -- and reused by that game's later builds
    # while newer than overlay.h or their own sources, the same "newer than" test as above.
    # In the game's own object folder (OBJ/imgui), not the install's: an install is never written (a signed Mac app
    # would no longer match its signature). Each object is written to a temporary and renamed into place (whole or not
    # at all), so two builds of one title never see a half-written .o.
    IMGUI = os.path.join(ROOT, "third_party", "imgui"); IMGUIOBJ = os.path.join(OBJ, "imgui"); os.makedirs(IMGUIOBJ, exist_ok=True)
    # Preserve supplementary Unicode characters from SDL text input.
    CXXFLAGS = ["-O2", "-std=c++17", "-DIMGUI_USE_WCHAR32", "-w", "-I", IMGUI, "-I", os.path.join(IMGUI, "backends")] + INCLUDES + sdl_cflags
    if WIN: CXXFLAGS += ["-D_FILE_OFFSET_BITS=64", "-include", os.path.join(RT, "platform", "win32_compat.h")]
    imgui_srcs = [os.path.join(IMGUI, f) for f in ("imgui.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_widgets.cpp", os.path.join("backends", "imgui_impl_sdl3.cpp"), os.path.join("backends", "imgui_impl_sdlgpu3.cpp"))] + [os.path.join(RT, "ui", "overlay.cpp")]
    # the touch card's input icons (third_party/kenney-prompts/prompts.png) as bytes overlay.cpp includes: a game's binary
    # carries them, wherever it runs from
    PROMPTS = os.path.join(ROOT, "third_party", "kenney-prompts", "prompts.png"); PROMPTS_H = os.path.join(IMGUIOBJ, "prompts_png.h")
    if not os.path.isfile(PROMPTS_H) or newer(PROMPTS, PROMPTS_H):
        data = open(PROMPTS, "rb").read()
        with open(f"{PROMPTS_H}.{os.getpid()}", "w") as f:
            f.write("static const unsigned char prompts_png[] = {\n" + ",\n".join(",".join(map(str, data[i:i + 40])) for i in range(0, len(data), 40)) + "\n};\n")
        os.replace(f"{PROMPTS_H}.{os.getpid()}", PROMPTS_H)
    # the game's own UI font for the in-game menu (RECOMP_UI_FONT, vitarecomp: the pack's UI_FONT), as bytes overlay.cpp includes;
    # none (or a missing file): an empty array, and the menu keeps the system's face. Rewritten only when it changes
    UI_FONT_H = os.path.join(IMGUIOBJ, "ui_font_ttf.h"); uf = ENV.get("RECOMP_UI_FONT") or ""
    data = open(uf, "rb").read() if uf and os.path.isfile(uf) else b""
    text = ("static const unsigned char ui_font_ttf[] = {\n" + ",\n".join(",".join(map(str, data[i:i + 40])) for i in range(0, len(data), 40)) + "\n};\n") if data else \
        "static const unsigned char ui_font_ttf[1] = {0};\n"
    text += f"static const unsigned ui_font_ttf_len = {len(data)};\n"
    if not os.path.isfile(UI_FONT_H) or open(UI_FONT_H).read() != text:
        with open(f"{UI_FONT_H}.{os.getpid()}", "w") as f: f.write(text)
        os.replace(f"{UI_FONT_H}.{os.getpid()}", UI_FONT_H)
    CXXFLAGS += ["-I", IMGUIOBJ]
    for s in imgui_srcs:
        o = os.path.join(IMGUIOBJ, os.path.splitext(os.path.basename(s))[0] + ".o")
        overlay_deps = (PROMPTS_H, UI_FONT_H, os.path.join(RT, "ui", "game_look.h"), os.path.join(RT, "ui", "ui_theme.h"), os.path.join(RT, "core", "ime.h"), os.path.join(RT, "ui", "nova_save_display.h"))
        if not os.path.isfile(o) or newer(s, o) or newer(__file__, o) or newer(os.path.join(RT, "ui", "overlay.h"), o) or (s.endswith("overlay.cpp") and any(newer(dep, o) for dep in overlay_deps)):
            work.append(([CXX, "-c"] + CXXFLAGS + [s, "-o", f"{o}.{os.getpid()}"], s, o, CXX, True))

    work.sort(key=lambda w: -os.path.getsize(w[1]))   # (the largest first, so that no long one is left alone at the end)

    def compile_one(w):
        argv, s, o, cc, tmp = w
        r = subprocess.run(argv)
        if r.returncode:
            if tmp: _rm(argv[-1])
            return s
        if tmp: os.replace(argv[-1], o)
        say(f"  {cc} {os.path.basename(s)}")
        return None
    if work: say(f"  compiling {len(work)} file(s), {jobs} at once (JOBS={ENV.get('JOBS')} set)" if ENV.get("JOBS") else
                 f"  compiling {len(work)} file(s), {jobs} at once ({memory_gb()} GB free / {per} GB each, {os.cpu_count()} CPUs; JOBS=n to change)")
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex: failed = [f for f in ex.map(compile_one, work) if f]
    if failed: die("build: " + ", ".join(os.path.basename(f) for f in failed) + " did not compile")
    if parts: made.note(TITLE, listed, {parts[o]: False for o in set(parts) - kept})   # (for the next update)
    if old_stamp != stamp or not os.path.isfile(stamp_path):   # (what the objects now in OBJ were compiled from)
        with open(stamp_path + ".tmp", "w") as fh: fh.write(stamp + "\n")
        os.replace(stamp_path + ".tmp", stamp_path)
    # spirv-cross (SPIRV-Cross's C API): only needed where SDL_GPU doesn't consume SPIR-V directly,
    # i.e. on Metal (Mac); Vulkan (Linux/Windows) takes our SPIR-V as-is, no translation at runtime.
    SPIRV_CROSS = []
    SC = os.path.join(MT, "spirv-cross") if MT else None
    if MT and os.path.isfile(os.path.join(SC, "lib", "libspirv-cross-c.a")):   # (the toolchain's static libraries, Homebrew's release)
        SPIRV_CROSS = ["-I" + os.path.join(SC, "include")] + [l for l in (os.path.join(SC, "lib", "libspirv-cross-" + n + ".a") for n in ("c", "msl", "glsl", "hlsl", "reflect", "cpp", "core", "util")) if os.path.isfile(l)] + ["-lc++"]
        FLAGS.append("-DRECOMP_SPIRV_CROSS")
        SPIRV_CROSS += [os.path.join(RT, "gfx", "mtl_archive.m"), "-framework", "Metal", "-framework", "Foundation"]
        FLAGS.append("-DRECOMP_MTL_ARCHIVE")
    elif not WIN and DARWIN and not MT and pkg_exists("spirv-cross-c"):   # (a Windows build from a Mac: Vulkan's SPIR-V, no Metal)
        # pkg-config only has a .pc for the C shim (spirv-cross-c); the backends it calls into
        # (MSL/GLSL/HLSL/reflect/core/util/cpp) are separate static libs Homebrew doesn't give a .pc
        # for, so link them explicitly, in dependency order, from the same lib dir. It's a C++ library
        # throughout, which cc won't pull libc++ in for on its own.
        scdir = out_of(["pkg-config", "--variable=libdir", "spirv-cross-c"])[0]
        SPIRV_CROSS = out_of(["pkg-config", "--cflags", "spirv-cross-c"]) + ["-L" + scdir] + ["-lspirv-cross-" + n for n in ("c", "msl", "glsl", "hlsl", "reflect", "cpp", "core", "util")] + ["-lc++"]
        FLAGS.append("-DRECOMP_SPIRV_CROSS")
        # this machine's archive of Metal's compiles (runtime/gfx/mtl_archive.m, Objective-C): shaders and pipelines the game
        # made once never compile again, whatever the OS's shader cache lets go
        SPIRV_CROSS += [os.path.join(RT, "gfx", "mtl_archive.m"), "-framework", "Metal", "-framework", "Foundation"]
        FLAGS.append("-DRECOMP_MTL_ARCHIVE")
    # overlay.cpp + Dear ImGui are C++: cc (clang) won't pull its runtime in for object files alone, the
    # same reasoning as the spirv-cross block's own comment above
    CXXLIB = ["-lc++"] if DARWIN or WIN or LT else ["-lstdc++"]   # (zig's libc++ for the install's toolchain)
    # libavcodec (FFmpeg): the H.264 decoder behind sceAvcdec* (video.c) -- linked where pkg-config finds it
    # (Homebrew's ffmpeg, a Linux distribution's libavcodec-dev); without it movies fail to start, as before
    AVCODEC = []
    if LT:   # the toolchain's static H.264-only FFmpeg, as on Windows
        if os.path.isfile(os.path.join(LT, "ffmpeg", "lib", "libavcodec.a")): AVCODEC = ["-DRECOMP_AVCODEC", "-I" + os.path.join(LT, "ffmpeg", "include"), os.path.join(LT, "ffmpeg", "lib", "libavcodec.a"), os.path.join(LT, "ffmpeg", "lib", "libavutil.a")]
    elif MT:   # the Mac toolchain's static H.264-only FFmpeg
        if os.path.isfile(os.path.join(MT, "ffmpeg", "lib", "libavcodec.a")): AVCODEC = ["-DRECOMP_AVCODEC", "-I" + os.path.join(MT, "ffmpeg", "include"), os.path.join(MT, "ffmpeg", "lib", "libavcodec.a"), os.path.join(MT, "ffmpeg", "lib", "libavutil.a")]
    elif not WIN and pkg_exists("libavcodec", "libavutil"):
        AVCODEC = ["-DRECOMP_AVCODEC"] + out_of(["pkg-config", "--cflags", "--libs", "libavcodec", "libavutil"])
    elif WIN and os.path.isfile(os.path.join(WT, "ffmpeg", "lib", "libavcodec.a")):   # Windows: the toolchain's static H.264-only FFmpeg (runtime/platform/win/setup-toolchain.sh)
        AVCODEC = ["-DRECOMP_AVCODEC", "-I" + os.path.join(WT, "ffmpeg", "include"), os.path.join(WT, "ffmpeg", "lib", "libavcodec.a"), os.path.join(WT, "ffmpeg", "lib", "libavutil.a"), "-lole32", "-luser32", "-lbcrypt"]
    # libcurl: SceHttp (http.c) -- a game's HTTPS to its own (or a community) server; without it the HTTP calls stay stubs
    CURL = ["-DRECOMP_CURL"] + out_of(["pkg-config", "--cflags", "--libs", "libcurl"]) if not WIN and not LT and not MT and pkg_exists("libcurl") else []   # (none in the Linux install's toolchain: stubs, as on Windows)
    if MT: CURL = ["-DRECOMP_CURL", "-lcurl"]   # (macOS's own libcurl, its headers in the SDK)
    LIBS = ["-lm", "-lpthread", os.path.join(LT, "zlib", "lib", "libz.a") if LT else "-lz", "-ldl"]
    if WIN: LIBS = ["-L" + os.path.join(WT, "zlib", "lib"), "-lz", "-lpthread", "-lwinmm", "-lws2_32", "-lpsapi", "-lpdh", "-ldxgi", "-static", "-Wl,--error-limit=0"]   # (ws2_32: net.c's sockets; psapi, pdh, dxgi: the F1 stats' memory and GPU load, platform_win32.c)   # Windows: libc++, libunwind and winpthreads linked in -- only SDL3.dll ships beside the .exe
    # the game's RUN_ENV as the binary's defaults (vitarecomp build exports it; runtime/core/main.c builtin_env): no quotes or backslashes in it
    ENVDEF = [f'-DRECOMP_BUILTIN_ENV="{ENV["RECOMP_RUN_ENV"]}"'] if ENV.get("RECOMP_RUN_ENV") else []
    # the window's icon (window.c): the repository's assets/brand PNG, macOS's drawn on its own inset grid
    icon = os.path.join(ROOT, "assets", "brand", "png", "icon-" + ("macos-512" if DARWIN else "256") + ".png")
    if not WIN and os.path.isfile(icon): ENVDEF.append(f'-DRECOMP_ICON="{icon}"')
    # the guest addresses the game's hooks use for this build of it (vitarecomp: the pack's GAME_ADDRS; hooks.c game_addr)
    if ENV.get("RECOMP_GAME_ADDRS"): ENVDEF.append(f'-DRECOMP_GAME_ADDRS="{ENV["RECOMP_GAME_ADDRS"]}"')
    # which version this is and when it was built, the first line of every log (main.c): vitarecomp's build_version
    ver = re.sub(r'[^0-9A-Za-z .+_:-]', '', ENV.get("RECOMP_BUILD_VERSION") or "unknown")
    ENVDEF.append(f'-DRECOMP_BUILD_VERSION="{ver}, built {time.strftime("%Y-%m-%d %H:%M")}"')
    host = [part(f) for f in (
        "main hle libc io sysmem apputil fios psarc gxp_index kernel gpu video display gesture gxm_sony usse usse_spirv gfx_soft gfx_gpu "
        "gfx_dispatch gfx_coverage gfx_capture presets guestwatch metrics settings hooks motion window save_backups save_import gpulock ngs stallprof waitstats memscan jpeg camera post uiscale "
        "ssao fsr/fsr net np http sha1 ssl_local online/m2_server online/m2_wire online/m2_rooms online/m2_proxy online/discovery online/basic_msg online/stun online/overlay online/dht online/upnp online/aes128 online/status online/crypto").split()]
    # the game's own host code (vitarecomp: every .c in packs/<title>/), in this game's build alone
    host += [f for f in (ENV.get("RECOMP_PACK_SOURCES") or "").split(os.pathsep) if f]
    objs = sorted(glob.glob(os.path.join(glob.escape(OBJ), "*.o"))) + sorted(glob.glob(os.path.join(glob.escape(IMGUIOBJ), "*.o")))
    # (Linux links libm/pthread explicitly; zlib: PSARC archives)
    link = [CC] + FLAGS + ENVDEF + ["-Wall"] + sdl_cflags + PLATFORM + host + EXTRA + objs + sdl_libs + SPIRV_CROSS + AVCODEC + CURL + CXXLIB + LIBS + ["-o", OUT]
    sys.stdout.flush()
    if HOSTED_WINDOWS:
        with tempfile.TemporaryDirectory(prefix="link-", dir=OBJ) as directory:
            def through_file(name, argv):
                """Keep the compiler wrapper's command line short and preserve Windows paths and macro quotes."""
                response = os.path.join(directory, name + ".rsp")
                with open(response, "w", encoding="utf-8", newline="\n") as f:
                    f.writelines(subprocess.list2cmdline([arg]) + "\n" for arg in argv)
                return subprocess.run([CC, "--rsp-quoting=windows", "@" + response])

            # the host's own sources, several at once rather than one after the other in the link's command (45 seconds of a
            # short update, 8 this way): each to an object of its own, which takes its place in that command. They are
            # small, so more run at once than of the generated parts. Always all of them: they are not kept
            settings = [a for a in FLAGS + ENVDEF + ["-Wall"] + sdl_cflags + AVCODEC if not a.startswith("-l") and not a.endswith(".a")]
            sources = [s for s in PLATFORM + host if s.endswith(".c")]
            made_of = {s: os.path.join(directory, f"{i:03d}.o") for i, s in enumerate(sources)}
            with concurrent.futures.ThreadPoolExecutor(max_workers=int(ENV.get("JOBS") or 0) or max(jobs, min(os.cpu_count() or 1, 2 * memory_gb()))) as ex:
                results = list(ex.map(lambda s: through_file(os.path.basename(made_of[s])[:-2], ["-c"] + settings + [s, "-o", made_of[s]]).returncode, sources))
            failed = [os.path.basename(s) for s, code in zip(sources, results) if code]
            if failed: die("build: " + ", ".join(failed) + " did not compile")
            r = through_file("host", [made_of.get(a, a) for a in link[1:]] + program_details(directory, CC, OUT, ENV.get("RECOMP_GAME_NAME") or "", ver))
    else:
        r = subprocess.run(link)
    if r.returncode: return r.returncode
    def beside(src):   # SDL copied next to the binary, replaced whole: a game still running keeps the file it loaded
        dst = os.path.join(os.path.dirname(OUT), os.path.basename(src))
        # Windows can have the installed DLL mapped while a second host is built.
        if os.path.isfile(dst) and filecmp.cmp(src, dst, shallow=False):
            return
        tmp = dst + f".new{os.getpid()}"
        shutil.copyfile(src, tmp); os.replace(tmp, dst)
    if WIN: beside(os.path.join(SDLW, "bin", "SDL3.dll"))
    if LT: beside(os.path.join(LT, "SDL3", "lib", "libSDL3.so.0"))   # (what -rpath $ORIGIN finds)
    if MT: beside(os.path.join(MT, "SDL3", "lib", "libSDL3.0.dylib"))   # (what -rpath @executable_path finds)
    say(f"built {OUT}")
    return 0


def game_icon(out):
    """The game's own icon as a Windows one, icon.ico beside the program (Setup gives it to the launcher too): from the player's
    copy of the game (sce_sys/icon0.png, 128 across), so no game picture comes with the project. None without it."""
    ico = os.path.join(os.path.dirname(out), "icon.ico")
    try:
        from PIL import Image
        with Image.open(os.path.join(os.path.dirname(os.path.dirname(out)), "app0", "sce_sys", "icon0.png")) as im: im = im.convert("RGBA")
        sizes = [im.resize((n, n), Image.LANCZOS) if im.size != (n, n) else im for n in (256, 128, 96, 64, 48, 40, 32, 24, 20, 16)]
        sizes[0].save(ico + ".tmp", format="ICO", sizes=[s.size for s in sizes], append_images=sizes[1:])
        os.replace(ico + ".tmp", ico)
        return ico
    except (ImportError, OSError, ValueError) as error:
        say(f"the program gets the project's icon, not the game's: {error}")
        for left in (ico + ".tmp", ico): _rm(left)
        return None


def program_details(directory, cc, out, name, version):
    """The program's icon (the game's own, else the project's), name and version, as Windows shows them (the taskbar, the Task
    Manager, a file's Details): a resource made with the toolchain's own tool, in the link's folder with plain names in it,
    whatever the paths around it hold. The game does not need it: without one, or without the tool or a picture, the build goes on."""
    tool = os.path.join(os.path.dirname(cc), "x86_64-w64-mingw32-windres.exe")
    file, picture = os.path.basename(out), game_icon(out) or os.path.join(ROOT, "assets", "brand", "nova.ico")
    if not (os.path.isfile(tool) and os.path.isfile(picture)): return []
    name, version = (re.sub(r'[^0-9A-Za-z .+_:-]', '', s) for s in (name, version)); name = name or "Phantasy Star Nova Recomp"
    numbers = re.match(r"(\d+)\.(\d+)\.(\d+)", version); four = ",".join(numbers.groups() if numbers else ("0", "0", "0")) + ",0"
    try:
        shutil.copyfile(picture, os.path.join(directory, "icon.ico"))
        with open(os.path.join(directory, "details.rc"), "w", encoding="ascii", newline="\n") as f:
            f.write(f'''1 ICON "icon.ico"
1 VERSIONINFO
FILEVERSION {four}
PRODUCTVERSION {four}
FILEOS 0x40004
FILETYPE 0x1
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "FileDescription", "{name}"
      VALUE "ProductName", "Phantasy Star Nova Recomp"
      VALUE "ProductVersion", "{version}"
      VALUE "OriginalFilename", "{file}"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
''')
        done = subprocess.run([tool, "--no-preprocess", "-O", "coff", "-i", "details.rc", "-o", "details.o"], cwd=directory, capture_output=True, text=True, errors="replace")
        if done.returncode == 0 and os.path.isfile(os.path.join(directory, "details.o")): return [os.path.join(directory, "details.o")]
        say("the program goes without an icon: " + (done.stderr or done.stdout).strip()[:300])
    except (OSError, UnicodeError) as error: say(f"the program goes without an icon: {error}")
    return []


def _rm(p):
    try: os.remove(p)
    except OSError: pass


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
