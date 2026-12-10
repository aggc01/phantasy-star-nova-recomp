#!/usr/bin/env python3
"""pc_overhaul.py: build and play Phantasy Star Nova with the PSNova PC Overhaul controls (keyboard and mouse, a
mouse camera, the weapon wheel, the mouse in menus, a PC HUD), as a separate client. The normal build is not changed.

    python dev/psnova/pc_overhaul.py build [--jobs N]    build build/pc-overhaul/client/game_host.exe
    python dev/psnova/pc_overhaul.py run [--import-saves] play it (its own saves and settings)

The mod is vendored in third_party/psnova-pc-overhaul (GPL-2.0, see its SOURCE.md). Its tools/build.py holds the
patch recipe: exact-text insertions into five engine files (window.c, overlay.cpp, display.c, video.c, the pack's
buttons.c) and one hook call after `TR(0x<address>u);` at 53 places in 15 generated game_part files. This script:

  * checks the game: the ELF hash and the 73 instruction sites of the mod's manifest (JP 1.05 only);
  * stages the engine from git HEAD (runtime, recompiler, third_party, packs/PCSG00351) into build/pc-overhaul/engine,
    so uncommitted work in the tree is not built in, and copies the generated code and its objects from
    dump/decrypted/PCSG00351/recomp into build/pc-overhaul/guest (only the 15 patched units are compiled again);
  * applies the mod's recipe through PORT below, which moves the anchors the newer overlay changed (gl:: widgets in
    place of Beta 4's ui::, the focus pause in apply_pause);
  * builds with the staged runtime/build.py, and makes the HUD's art file nova-hud.bin from your game's own files.

In the game the controls stay off until F10 > Controls > "Nova PC profile (preview)" is switched on
(settings nova_pc_profile, default 0). run keeps saves and settings in build/pc-overhaul/Player: your own saves in
recomp/fs/savedata0 are never written (--import-saves copies them in once).
"""
import argparse
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MOD = os.path.join(ROOT, "third_party", "psnova-pc-overhaul")
TITLE = "PCSG00351"
T = os.path.join(ROOT, "dump", "decrypted", TITLE)
GEN = os.path.join(T, "recomp")
WORK = os.path.join(ROOT, "build", "pc-overhaul")
ENGINE = os.path.join(WORK, "engine")
GUEST = os.path.join(WORK, "guest")
CLIENT = os.path.join(WORK, "client")
PLAYER = os.path.join(WORK, "Player")
PACK = os.path.join(ROOT, "packs", TITLE, "pack.toml")
STAGED = ("runtime", "recompiler", "third_party", f"packs/{TITLE}")


def say(s):
    print(s, flush=True)


def recipe():
    """the mod's build.py as a module (its patch functions; nothing of its installer runs)"""
    sys.path.insert(0, os.path.join(MOD, "tools"))
    try:
        import build as modbuild
    finally:
        sys.path.pop(0)
    return modbuild


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


# ---- the port: Beta 4 anchors and text the newer engine spells differently --------------------------------------
GL = ((b"ui::row(", b"gl::row("), (b"ui::toggle(", b"gl::toggle("), (b"ui::primary_button(", b"gl::primary_button("))
APPLY_PAUSE_B4 = b"static void apply_pause(void) { display_set_paused(g_open || g_paused); }"
PROFILE_ROW = b'"Keyboard and mouse controls for combat, palettes and the weapon wheel."'
CREDIT = b"\\nPSNova PC Overhaul by caesarnothere (GPL-2.0): github.com/caesarnothere/PSNova-PC-Overhaul"
APPLY_PAUSE = b"static void apply_pause(void) { display_set_paused(g_open || g_paused || g_focus_paused); }"


def port(path, context, replacement):
    if os.path.basename(path) == "overlay.cpp":
        for old, new in GL:   # the menu's widgets are game_look.h's gl:: since the overlay took the game's look
            context, replacement = context.replace(old, new), replacement.replace(old, new)
        # the PC profile row's description names the mod and its author on a line of its own
        replacement = replacement.replace(PROFILE_ROW, PROFILE_ROW[:-1] + CREDIT + b'"')
        if context == APPLY_PAUSE_B4:   # the window's focus pause (settings focus_pause) joined the pause clock
            context = APPLY_PAUSE
            replacement = replacement.replace(b"g_open || g_paused || g_nova_wheel_pause); }\nstatic void apply_pause",
                                              b"g_open || g_paused || g_nova_wheel_pause || g_focus_paused); }\nstatic void apply_pause")
    return context, replacement


def patch(modbuild, scratch):
    """the mod's apply_to_work_tree, on clean copies of the staged engine files and the generated units"""
    upstream = modbuild.insert

    def insert(path, context, replacement):
        upstream(path, *port(str(path), context, replacement))
    modbuild.insert = insert
    from pathlib import Path
    host, guest = Path(scratch) / "engine", Path(scratch) / "guest"
    guest.mkdir(parents=True)
    for name in modbuild.HOST_PATCH:
        (host / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(os.path.join(ENGINE, name), host / name)
    for name in modbuild.GUEST_PATCH_HEADERS:
        shutil.copyfile(os.path.join(GEN, name), guest / name)
    try:
        applied = modbuild.apply_trace(host, guest) | modbuild.apply_camera(host, guest)
        applied |= modbuild.apply_subpage(host, guest)
        applied |= modbuild.apply_world(host, guest)
        modbuild.apply_key_icons(host)
        modbuild.apply_window_shots(host)
    finally:
        modbuild.insert = upstream
    if applied != set(modbuild.GUEST_PATCH_HEADERS):
        sys.exit("the patched units differ from the recipe's list")
    if (host / "runtime/ui/overlay.cpp").read_bytes().count(CREDIT) != 1:
        sys.exit("the author's credit did not reach the PC profile row (the mod's row text changed?)")
    for name in modbuild.HOST_PATCH:
        shutil.copyfile(host / name, os.path.join(ENGINE, name))
    for name in (*modbuild.HEADERS, *modbuild.HOST_SUPPORT):
        shutil.copyfile(os.path.join(MOD, "src", TITLE, name), os.path.join(ENGINE, "runtime", "core", name))
    changed = []
    for name in modbuild.GUEST_PATCH_HEADERS:   # rewritten only when different: an unchanged unit keeps its object
        dst = os.path.join(GUEST, name)
        if not os.path.isfile(dst) or sha256(dst) != sha256(guest / name):
            shutil.copyfile(guest / name, dst)
            changed.append(name)
    return changed


# ---- build --------------------------------------------------------------------------------------------------------
def check_game(modbuild):
    from pathlib import Path
    manifest = json.load(open(modbuild.MANIFEST, encoding="utf-8"))
    version = open(os.path.join(T, "version"), encoding="utf-8").read().strip()
    if version != manifest["inputs"]["game_version"]:
        sys.exit(f"the game is {version}: the PC controls are for JP {manifest['inputs']['game_version']} only")
    if sha256(os.path.join(T, "elf", "eboot.bin.elf")) != manifest["inputs"]["elf"]:
        sys.exit("eboot.bin.elf differs from the one the PC controls were made for")
    modbuild.verify_guest_abi(Path(T))   # the 73 instruction sites the hooks sit on
    say(f"game: JP {version}, all {len(manifest['guest_sites'])} hook sites as expected")


def stage_engine():
    """the engine as committed (git HEAD), fresh each build; the host objects are compiled at link time anyway"""
    if os.path.isdir(ENGINE):
        shutil.rmtree(ENGINE)
    os.makedirs(ENGINE)
    data = subprocess.run(["git", "-C", ROOT, "archive", "--format=tar", "HEAD", *STAGED], check=True,
                          capture_output=True).stdout
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        tar.extractall(ENGINE, filter="data")
    head = subprocess.run(["git", "-C", ROOT, "rev-parse", "--short", "HEAD"], capture_output=True, text=True).stdout.strip()
    return head


def obj_dir():
    dirs = [d for d in os.listdir(GEN) if d.startswith("obj_win") and os.path.isdir(os.path.join(GEN, d))]
    if len(dirs) != 1:
        sys.exit(f"expected one obj_win* folder in {GEN} (build the game once first), found {dirs}")
    return dirs[0]


def stage_guest(modbuild, obj):
    """the generated code, its images and its objects, copied with their times (newer-than reuse in runtime/build.py);
    the patched units come from patch()"""
    os.makedirs(GUEST, exist_ok=True)
    copied = 0
    for name in sorted(os.listdir(GEN)):
        src = os.path.join(GEN, name)
        if not os.path.isfile(src) or name in modbuild.GUEST_PATCH_HEADERS:
            continue
        if not (name.endswith((".c", ".h", ".img")) or name == "entry.txt"):
            continue
        dst = os.path.join(GUEST, name)
        st = os.stat(src)
        if not os.path.isfile(dst) or os.stat(dst).st_size != st.st_size or os.stat(dst).st_mtime_ns != st.st_mtime_ns:
            shutil.copy2(src, dst)
            copied += 1
    so, do = os.path.join(GEN, obj), os.path.join(GUEST, obj)
    if not os.path.isdir(do):
        shutil.copytree(so, do, ignore=shutil.ignore_patterns(".part_inputs", "*.tmp", "link-*"))
        say(f"guest: objects copied from {obj}")
    say(f"guest: {copied} generated file(s) copied")


def pack_value(key):
    m = re.search(rf'^{key}\s*=\s*"([^"]*)"', open(PACK, encoding="utf-8").read(), re.M)
    return m.group(1) if m else ""


def cmd_build(jobs):
    if not os.path.isdir(GEN):
        sys.exit(f"no generated game in {GEN}: build Phantasy Star Nova once first")
    modbuild = recipe()
    check_game(modbuild)
    head = stage_engine()
    obj = obj_dir()
    stage_guest(modbuild, obj)
    with tempfile.TemporaryDirectory(prefix=".patch-", dir=WORK) as scratch:
        changed = patch(modbuild, scratch)
    say(f"patched: 5 engine files, {len(modbuild.GUEST_PATCH_HEADERS)} game units ({len(changed)} changed since the last build)")

    pack = os.path.join(ENGINE, "packs", TITLE)
    srcs = sorted(os.path.join(pack, f) for f in os.listdir(pack) if f.endswith(".c"))
    srcs += sorted(os.path.join(MOD, "src", TITLE, f) for f in os.listdir(os.path.join(MOD, "src", TITLE)) if f.endswith(".c"))
    env = {k: v for k, v in os.environ.items() if not k.startswith("RECOMP_") and k not in ("PROFILE", "VERIFY", "CC", "CXX")}
    env.update(TARGET="windows", JOBS=str(jobs), ATIV_WIN_TOOLCHAIN=os.path.join(ROOT, "toolchain"),
               RECOMP_RUN_ENV=pack_value("RUN_ENV"), RECOMP_PACK_SOURCES=os.pathsep.join(srcs),
               RECOMP_UI_FONT=os.path.join(pack, pack_value("UI_FONT")) if pack_value("UI_FONT") else "",
               RECOMP_BUILD_VERSION=f"{head} + PC Overhaul 94e0fa5",
               # the copied objects were compiled from byte-identical rt.h and headers, only at another path
               RECOMP_PARTS_CURRENT="1")
    mods = pack_value("MODULES").split()
    os.makedirs(CLIENT, exist_ok=True)
    argv = [sys.executable, os.path.join(ENGINE, "runtime", "build.py"), os.path.join(GUEST, "game"),
            os.path.join(CLIENT, "game_host")] + [os.path.join(GUEST, "mod_" + m) for m in mods]
    r = subprocess.run(argv, env=env)
    if r.returncode:
        sys.exit(f"build failed ({r.returncode})")

    from pathlib import Path
    tools = Path(pack) / "english" / "text"
    atlas = Path(CLIENT) / "nova-hud.bin"
    if not atlas.is_file():
        modbuild.build_atlas(atlas, tools, Path(GEN) / "fs" / "app0")
        say(f"HUD art: {atlas} ({atlas.stat().st_size} bytes, from your game's files)")
    say(f"built {os.path.join(CLIENT, 'game_host.exe')}")


# ---- run ----------------------------------------------------------------------------------------------------------
def cmd_run(import_saves):
    exe = os.path.join(CLIENT, "game_host.exe")
    if not os.path.isfile(exe):
        sys.exit("not built yet: pc_overhaul.py build")
    os.makedirs(PLAYER, exist_ok=True)
    saves, own = os.path.join(PLAYER, "savedata0"), os.path.join(GEN, "fs", "savedata0")
    if import_saves and not os.path.exists(saves) and os.path.isdir(own):
        shutil.copytree(own, saves)   # a copy: the two keep separate progress
        say(f"saves copied from {own}")
    settings = os.path.join(PLAYER, "settings.ini")
    if not os.path.isfile(settings):
        # once: your settings as the normal game sees them -- the shared file (graphics, input, the first-run cards
        # already seen), then the game's own (language) over it. RECOMP_SETTINGS replaces both, so they are merged here.
        # The PC profile stays off (nova_pc_profile is in neither).
        merged = {}
        for src in (os.path.join(os.environ.get("APPDATA", ""), "ProjectNativ", "Nativ", "settings.ini"),
                    os.path.join(GEN, "settings.ini")):
            if os.path.isfile(src):
                for line in open(src, encoding="utf-8", errors="replace"):
                    key, eq, _ = line.partition("=")
                    if eq and key.strip():
                        merged[key.strip()] = line.rstrip("\r\n")
        with open(settings, "w", encoding="utf-8", newline="\n") as f:
            f.writelines(v + "\n" for v in merged.values())
    mods = pack_value("MODULES").split()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "NOVA_PC_"))}
    for word in pack_value("RUN_ENV").split():
        k, _, v = word.partition("=")
        env[k] = v
    env.update(RECOMP_TITLE=TITLE, RECOMP_GAME_NAME="Phantasy Star Nova PC",
               RECOMP_MODULE_BASES=" ".join(os.path.join(GEN, "mod_" + m) for m in mods),
               RECOMP_MODULES=",".join(os.path.join(GEN, m + ".img") for m in mods),
               RECOMP_FS=os.path.join(GEN, "fs"), RECOMP_SAVE_ROOT=PLAYER, RECOMP_SETTINGS=settings)
    entry = "%x" % (json.load(open(os.path.join(T, "analysis", "eboot.data.json")))["functions"]["module_start"] & ~1)
    argv = [exe, os.path.join(GEN, "game.img"), entry, "100000000000"]
    with open(os.path.join(PLAYER, "session.log"), "wb") as log:
        return subprocess.call(argv, env=env, cwd=PLAYER, stdout=log, stderr=subprocess.STDOUT)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("--jobs", type=int, default=4)
    r = sub.add_parser("run")
    r.add_argument("--import-saves", action="store_true")
    a = p.parse_args()
    if a.cmd == "build":
        cmd_build(a.jobs)
    else:
        sys.exit(cmd_run(a.import_saves))


if __name__ == "__main__":
    main()
