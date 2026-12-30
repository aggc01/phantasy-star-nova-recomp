"""check_labels.py <recomp dir> [base]: before a long build, every `goto L_x` in the generated C has its `L_x:` label in
the same function (the recompiler's inner-entry goto once pointed at a label its ARM decode never wrote: three parts of
Phantasy Star Nova failed to compile after 25 minutes). Prints each missing label with its function; exit 1 if any.
"""
from concurrent.futures import ProcessPoolExecutor
import glob
import os
import re
import sys

FN = re.compile(rb"^(?:static )?void (fn_[0-9a-f]+)\(Cpu \*c\) \{", re.M)
GOTO = re.compile(rb"goto (L_[0-9a-f]{8});")
LABEL = re.compile(rb"^(L_[0-9a-f]{8}):", re.M)


def check(path):
    """one line for each label missing in this file"""
    with open(path, "rb") as f:
        text = f.read()
    starts = list(FN.finditer(text))
    missing = []
    for m, end in zip(starts, [n.start() for n in starts[1:]] + [len(text)]):
        gone = set(GOTO.findall(text, m.end(), end)) - set(LABEL.findall(text, m.end(), end))
        missing += [f"{os.path.basename(path)}: {m.group(1).decode()}: goto {t.decode()} has no label" for t in sorted(gone)]
    return missing


def main():
    d, base = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else "game"
    files = sorted(glob.glob(os.path.join(glob.escape(d), base + "_part*.c")) + glob.glob(os.path.join(glob.escape(d), "mod_*.c")))
    bad = 0
    with ProcessPoolExecutor(min(os.cpu_count() or 1, 12)) as pool:
        for missing in pool.map(check, files):
            bad += len(missing)
            for line in missing:
                print(line)
    print(f"{len(files)} files checked, {bad} missing labels")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
