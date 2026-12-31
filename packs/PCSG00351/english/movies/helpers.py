"""Dividing a step's work over several processes: how many, and what each does when it starts.

movies/ has its own copy (sync_movie_fit.py): an update can ship the movies without text/ beside them."""
from concurrent.futures.process import BrokenProcessPool
import ctypes
import multiprocessing
import os
import sys
import threading

LOST = (BrokenProcessPool, MemoryError)   # a helper was ended or ran out of memory: the caller does the work alone instead


def free_gb():
    """the memory this PC has free"""
    if os.name != 'nt':
        return os.sysconf('SC_PAGE_SIZE') * os.sysconf('SC_AVPHYS_PAGES') / 2**30 if hasattr(os, 'sysconf') and 'SC_AVPHYS_PAGES' in os.sysconf_names else 4

    class Status(ctypes.Structure):
        _fields_ = [('size', ctypes.c_ulong), ('load', ctypes.c_ulong)] + [(f'n{i}', ctypes.c_ulonglong) for i in range(7)]
    status = Status(size=ctypes.sizeof(Status))
    ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status))
    return status.n1 / 2**30


def count(gb_each, threads_each=1):
    """how many processes to use: RECOMP_JOBS when it is set (Setup's share for this step), else one per threads_each
    processor threads, fewer when less memory is free (gb_each, and 1 GB for everything else), and at least one"""
    given = int(os.environ.get('RECOMP_JOBS') or 0)
    return min(given or max(1, min(int((free_gb() - 1) / gb_each), (os.cpu_count() or 1) // threads_each)), 61)   # (61: Windows' limit)


def utf8_output():
    """what this program prints goes out as UTF-8 whatever Windows' language is. Setup asks for that itself, but the one of
    0.3.8 and before lost it on the way: a Russian Windows has no "×" in its encoding, and the first label with one stopped
    the build"""
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(encoding='utf-8', errors='backslashreplace')


def start():
    """at the start of a helper: end with the process it helps (one ended from outside would leave it waiting for ever)"""
    threading.Thread(target=lambda: (multiprocessing.parent_process().join(), os._exit(1)), daemon=True).start()
