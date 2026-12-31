"""setup_icon_test.py <work folder> --toolchain <folder>

The game's own icon on the game program and on the launcher: made from the player's icon0.png (runtime/build.py game_icon; here a
picture of the test's own), put into a launcher compiled as a release's is (setup_icon.py), and kept or left alone by Setup's last
step. No game data. Windows only. Prints PASS/FAIL per check; exit 1 on any failure."""
import ctypes
import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
work = Path(sys.argv[1]).resolve() / "a folder with ünicode"
toolchain = Path(sys.argv[sys.argv.index("--toolchain") + 1]).resolve()
sys.path[:0] = [str(REPO / part) for part in ("dev/psnova/release", "runtime", "decrypt")]
import build  # noqa: E402
import setup as S  # noqa: E402
import setup_icon as I  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402

fails = 0


def check(name, good, detail=""):
    global fails
    fails += not good
    print(("PASS " if good else "FAIL ") + name + (f"  ({detail})" if detail and not good else ""))


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def details(path):
    """The name and the version Windows reads from a program."""
    v = ctypes.WinDLL("version"); size = v.GetFileVersionInfoSizeW(str(path), None)
    data = ctypes.create_string_buffer(max(size, 1)); v.GetFileVersionInfoW(str(path), 0, size, data)
    text = data.raw.decode("utf-16-le", "replace")
    return [part for part in text.split("\0") if part.strip()]


def shown(path, size):
    """The colour in the middle of the icon Windows itself takes from the program at a size; None without an icon."""
    user, gdi = ctypes.WinDLL("user32"), ctypes.WinDLL("gdi32"); vp = ctypes.c_void_p
    icon = vp(); number = ctypes.c_uint()
    user.PrivateExtractIconsW.argtypes = [ctypes.c_wchar_p, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.POINTER(vp), ctypes.POINTER(ctypes.c_uint), ctypes.c_uint, ctypes.c_uint]
    if user.PrivateExtractIconsW(str(path), 0, size, size, ctypes.byref(icon), ctypes.byref(number), 1, 0) != 1 or not icon.value:
        return None
    for f, args, res in ((user.GetDC, [vp], vp), (gdi.CreateCompatibleDC, [vp], vp), (gdi.CreateCompatibleBitmap, [vp, ctypes.c_int, ctypes.c_int], vp),
                         (gdi.SelectObject, [vp, vp], vp), (gdi.GetPixel, [vp, ctypes.c_int, ctypes.c_int], ctypes.c_uint32), (user.DestroyIcon, [vp], ctypes.c_int),
                         (user.DrawIconEx, [vp, ctypes.c_int, ctypes.c_int, vp, ctypes.c_int, ctypes.c_int, ctypes.c_uint, vp, ctypes.c_uint], ctypes.c_int)):
        f.argtypes, f.restype = args, res
    screen = user.GetDC(None); dc = gdi.CreateCompatibleDC(screen); gdi.SelectObject(dc, gdi.CreateCompatibleBitmap(screen, size, size))
    user.DrawIconEx(dc, 0, 0, icon, size, size, 0, None, 3); c = gdi.GetPixel(dc, size // 2, size // 2); user.DestroyIcon(icon)
    return c & 255, c >> 8 & 255, c >> 16 & 255


def near(colour, wanted):
    return colour is not None and all(abs(a - b) < 24 for a, b in zip(colour, wanted))


shutil.rmtree(work, ignore_errors=True)
title, engine = work / "library/PCSG00000", work / "engine"
(title / "app0/sce_sys").mkdir(parents=True); (title / "recomp").mkdir()
game = title / "recomp/game_host.exe"
picture = Image.new("RGB", (128, 128), (20, 60, 220)); ImageDraw.Draw(picture).rectangle((40, 40, 88, 88), fill=(230, 30, 40))
picture.quantize(16).save(title / "app0/sce_sys/icon0.png")   # (a palette picture, as the games' are)
RED = (230, 30, 40)

ico = build.game_icon(str(game))
check("the build makes icon.ico beside the program", ico and Path(ico) == title / "recomp/icon.ico" and Path(ico).is_file())
sizes = sorted(Image.open(ico).info["sizes"])
check("it has every size Windows asks for, 16 to 256", sizes == [(n, n) for n in (16, 20, 24, 32, 40, 48, 64, 96, 128, 256)], sizes)
check("no unfinished file is left", not list((title / "recomp").glob("*.tmp")))

# a launcher, compiled as TOOLCHAIN.md says, and one with no resources at all (0.3.8's)
shutil.copytree(REPO / "dev/psnova/release/engine/release", engine / "release"); (engine / "assets/brand").mkdir(parents=True)
shutil.copyfile(REPO / "assets/brand/nova.ico", engine / "assets/brand/nova.ico"); tools = toolchain / "llvm-mingw/bin"
shutil.copyfile(engine / "assets/brand/nova.ico", engine / "release/nova.ico")
rc = (engine / "release/play_nova.rc").read_text(encoding="utf-8").replace("../assets/brand/nova.ico", "nova.ico")
(engine / "release/play.rc").write_text(rc, encoding="utf-8", newline="\n")
subprocess.run([str(tools / "x86_64-w64-mingw32-windres.exe"), "play.rc", "-O", "coff", "-o", "play.o"], cwd=engine / "release", check=True)
for name, extra in (("Play Nova.exe", ["play.o"]), ("bare.exe", [])):
    subprocess.run([str(tools / "x86_64-w64-mingw32-clang.exe"), "-O2", "-mwindows", "-municode", "-static", "play_nova.c", *extra, "-o", name],
                   cwd=engine / "release", check=True)
bridge = engine / "release/Play Nova.exe"
check("the launcher comes with the project's icon", shown(bridge, 48) is not None and not near(shown(bridge, 48), RED))

one, two, bare = work / "one.exe", work / "two.exe", work / "bare.exe"
shutil.copyfile(bridge, one); shutil.copyfile(bridge, two); shutil.copyfile(engine / "release/bare.exe", bare)
check("the game's icon goes in", I.put_icon(one, Path(ico)))
check("Windows shows it, at every size", all(near(shown(one, n), RED) for n in (16, 32, 48, 128, 256)), [shown(one, n) for n in (16, 32, 48, 128, 256)])
found = I._icons_in(I._kernel(), one)
check("only the new icon is in it", sorted(found) == sorted([(3, n, 0x409) for n in range(1, 11)] + [(14, 1, 0x409)]), found)
check("its name in Windows stays", details(one) == details(bridge) and any("Phantasy Star Nova" in part for part in details(one)))
check("the same icon gives the same file", I.put_icon(two, Path(ico)) and digest(one) == digest(two))
check("a second time over changes nothing", I.put_icon(two, Path(ico)) and near(shown(two, 32), RED) and len(I._icons_in(I._kernel(), two)) == 11)
check("a launcher with no icon gets one", I.put_icon(bare, Path(ico)) and near(shown(bare, 32), RED))
plain = work / "plain.exe"; plain.write_bytes(b"not a program")
check("what is no program is refused", not I.put_icon(plain, Path(ico)))
cut = work / "cut.ico"; cut.write_bytes(Path(ico).read_bytes()[:900])
check("a broken icon is refused", not I.put_icon(two, cut) and not I.put_icon(two, work / "none.ico"))

# Setup's last step
S.ROOT, S.ENGINE, S.DATA, S.PLAYER = work, engine, work / "NovaData", work / "NovaData/Player"
S.BRIDGE, S.GAME_EXE = bridge, work / "Phantasy Star Nova.exe"
S.G.activate = lambda *a: None; S.G.game_lock = lambda *a: S.nullcontext(); S.U.accept_release = S.U.collect_components = lambda *a: None
S.G.recomp_dir = lambda data, generation: title / "recomp"; S.G.read_generation = lambda *a: None; S.G.read_provenance = lambda *a: None


class B:
    holds_game_lock = True

    class sourceset:
        release = 1


S.activate_generation(B, "g", lambda text: None)
check("Setup puts it on Phantasy Star Nova.exe", near(shown(S.GAME_EXE, 48), RED) and digest(S.GAME_EXE) == digest(one))
stamp = S.GAME_EXE.stat().st_mtime_ns
S.activate_generation(B, "g", lambda text: None)
check("a later run leaves the launcher alone", S.GAME_EXE.stat().st_mtime_ns == stamp)
(title / "app0/sce_sys/icon0.png").write_bytes(b"broken"); build.say = lambda text: None
check("a game without a readable icon: the project's, and the old one is gone", build.game_icon(str(game)) is None and not Path(ico).exists())
S.activate_generation(B, "g", lambda text: None)
check("the launcher then has the project's too", digest(S.GAME_EXE) == digest(bridge))
check("no unfinished launcher is left", not list(work.glob("*.tmp")))
print("\nsetup_icon_test:", "all passed" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
