"""The game's own icon on the launcher (Phantasy Star Nova.exe). The download has the project's icon in it, since the game's picture
may not come with it; the build makes the game's from your copy (icon.ico beside the game program, runtime/build.py), and this puts
it into the launcher, as Windows' own resource calls do it. Nothing depends on it: when it can't be done, the launcher stays as it came."""
import ctypes
from pathlib import Path
import struct

RT_ICON, RT_GROUP_ICON = 3, 14
AS_DATA = 0x2 | 0x20    # LOAD_LIBRARY_AS_DATAFILE, LOAD_LIBRARY_AS_IMAGE_RESOURCE


def read_ico(data: bytes) -> list[tuple[bytes, bytes]]:
    """The pictures of an .ico: the twelve bytes that describe each, and its data."""
    reserved, kind, count = struct.unpack_from("<HHH", data)
    if reserved or kind != 1 or not 0 < count <= 32:
        raise ValueError("not an icon file")
    pictures = []
    for index in range(count):
        size, offset = struct.unpack_from("<II", data, 6 + 16 * index + 8)
        if not size or offset + size > len(data):
            raise ValueError("a picture of the icon is cut off")
        pictures.append((data[6 + 16 * index:6 + 16 * index + 12], data[offset:offset + size]))
    return pictures


def _kernel():
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    p, u, w = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint16
    k.LoadLibraryExW.argtypes, k.LoadLibraryExW.restype = [ctypes.c_wchar_p, p, u], p
    k.FreeLibrary.argtypes = [p]
    k.BeginUpdateResourceW.argtypes, k.BeginUpdateResourceW.restype = [ctypes.c_wchar_p, ctypes.c_int], p
    k.UpdateResourceW.argtypes = [p, p, p, w, p, u]
    k.EndUpdateResourceW.argtypes = [p, ctypes.c_int]
    k.names = ctypes.WINFUNCTYPE(ctypes.c_int, p, p, p, p)
    k.languages = ctypes.WINFUNCTYPE(ctypes.c_int, p, p, p, w, p)
    k.EnumResourceNamesW.argtypes = [p, p, k.names, p]
    k.EnumResourceLanguagesW.argtypes = [p, p, p, k.languages, p]
    return k


def _icons_in(k, program: Path) -> list[tuple[int, int, int]]:
    """The icon resources a program has: (type, number, language)."""
    found, module = [], k.LoadLibraryExW(str(program), None, AS_DATA)
    if not module:
        raise OSError(f"{program.name} is not a program Windows can read")
    try:
        for kind in (RT_ICON, RT_GROUP_ICON):
            names = []
            k.EnumResourceNamesW(module, kind, k.names(lambda _m, _t, name, _p: names.append(name) or 1), None)
            for name in (n for n in names if n and n < 0x10000):
                k.EnumResourceLanguagesW(module, kind, name, k.languages(
                    lambda _m, _t, _n, language, _p, name=name, kind=kind: found.append((kind, name, language)) or 1), None)
    finally:
        k.FreeLibrary(module)
    return found


def put_icon(program: Path, ico: Path) -> bool:
    """Give a program (a file nobody runs) this icon in place of its own. False, and the file may be half done, when it can't be."""
    try:
        pictures, k = read_ico(Path(ico).read_bytes()), _kernel()
        old = _icons_in(k, program)
        update = k.BeginUpdateResourceW(str(program), 0)
        if not update:
            return False
        group = struct.pack("<HHH", 0, 1, len(pictures)) + b"".join(head + struct.pack("<H", n) for n, (head, _) in enumerate(pictures, 1))
        new = [(RT_ICON, n, 0x409, data) for n, (_, data) in enumerate(pictures, 1)] + [(RT_GROUP_ICON, 1, 0x409, group)]
        done = all([k.UpdateResourceW(update, kind, name, language, None, 0) for kind, name, language in old]
                   + [k.UpdateResourceW(update, kind, name, language, data, len(data)) for kind, name, language, data in new])
        return bool(k.EndUpdateResourceW(update, 0 if done else 1)) and done
    except (AttributeError, OSError, ValueError, struct.error):   # (AttributeError: not Windows)
        return False


def show_new_icon(program: Path) -> None:
    """Tell the Explorer the program changed, so an open folder shows the new icon at once."""
    try:
        ctypes.windll.shell32.SHChangeNotify(0x2000, 0x5, ctypes.c_wchar_p(str(program)), None)   # SHCNE_UPDATEITEM, SHCNF_PATHW
    except (AttributeError, OSError):
        pass
