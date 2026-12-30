"""machine.py: how much this computer can do at once, for the steps that divide their work (runtime/build.py's compiles,
recompiler/recomp.py's helpers)."""
import ctypes
import os
import subprocess
import sys


def memory_gb():
    """the memory a step may take: what other residents leave on Linux (MemAvailable), RAM on macOS (it compresses), the
    available physical memory on Windows"""
    if sys.platform == "darwin":
        return int(subprocess.run(["sysctl", "-n", "hw.memsize"], capture_output=True, text=True).stdout) >> 30
    if os.name == "nt":
        class MS(ctypes.Structure):
            _fields_ = [("len", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [(n, ctypes.c_ulonglong) for n in ("tot", "avail", "ptot", "pavail", "vtot", "vavail", "xavail")]
        m = MS(); m.len = ctypes.sizeof(MS); ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m))
        return m.avail >> 30
    for l in open("/proc/meminfo"):
        if l.startswith("MemAvailable"): return int(l.split()[1]) >> 20
    return 2


def at_once(gb_each, kept=0):
    """how many pieces of work that take gb_each at once: one per processor thread, fewer when less memory is free (kept: GB
    that something else in the same step takes), and always one"""
    return max(1, min(int((memory_gb() - kept) / gb_each), os.cpu_count() or 1))
