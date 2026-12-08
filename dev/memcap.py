#!/usr/bin/env python3
"""Run a command under a memory cap (Windows): the command and every process it starts share one Job Object with a
job-wide committed-memory limit, so a job that grows too far fails on its own (MemoryError, or the job is ended)
instead of exhausting the PC. PSO2 6.31's analysis once took python.exe past 62 GB on a 48 GB machine and crashed it
twice (2026-12-08).

    python dev/memcap.py <GB> -- <command> [args...]

Exit status: the command's. Standard library only (ctypes).
"""
import ctypes
import subprocess
import sys
from ctypes import wintypes

JobObjectExtendedLimitInformation = 9
JOB_OBJECT_LIMIT_JOB_MEMORY = 0x200
JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE = 0x2000


class BASIC(ctypes.Structure):
    _fields_ = [("PerProcessUserTimeLimit", ctypes.c_int64), ("PerJobUserTimeLimit", ctypes.c_int64),
                ("LimitFlags", wintypes.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", wintypes.DWORD),
                ("Affinity", ctypes.c_size_t), ("PriorityClass", wintypes.DWORD), ("SchedulingClass", wintypes.DWORD)]


class IO(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint64) for n in ("ReadOps", "WriteOps", "OtherOps", "ReadBytes", "WriteBytes", "OtherBytes")]


class EXTENDED(ctypes.Structure):
    _fields_ = [("Basic", BASIC), ("Io", IO), ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]


def main():
    if len(sys.argv) < 4 or sys.argv[2] != "--":
        sys.exit(__doc__)
    limit = int(float(sys.argv[1]) * (1 << 30))
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateJobObjectW.restype = wintypes.HANDLE
    k32.OpenProcess.restype = wintypes.HANDLE
    job = k32.CreateJobObjectW(None, None)
    if not job:
        sys.exit(f"memcap: CreateJobObject failed ({ctypes.get_last_error()})")
    info = EXTENDED()
    info.Basic.LimitFlags = JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    info.JobMemoryLimit = limit
    if not k32.SetInformationJobObject(wintypes.HANDLE(job), JobObjectExtendedLimitInformation, ctypes.byref(info), ctypes.sizeof(info)):
        sys.exit(f"memcap: SetInformationJobObject failed ({ctypes.get_last_error()})")
    p = subprocess.Popen(sys.argv[3:])
    h = k32.OpenProcess(0x1F0FFF, False, p.pid)   # PROCESS_ALL_ACCESS
    if not h or not k32.AssignProcessToJobObject(wintypes.HANDLE(job), wintypes.HANDLE(h)):
        p.kill()
        sys.exit(f"memcap: AssignProcessToJobObject failed ({ctypes.get_last_error()})")
    rc = p.wait()
    peak = EXTENDED()
    k32.QueryInformationJobObject(wintypes.HANDLE(job), JobObjectExtendedLimitInformation, ctypes.byref(peak), ctypes.sizeof(peak), None)
    print(f"memcap: peak job memory {peak.PeakJobMemoryUsed / (1 << 30):.1f} GB of {limit / (1 << 30):.0f} GB", file=sys.stderr)
    sys.exit(rc)


if __name__ == "__main__":
    main()
