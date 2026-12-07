"""save_import_test.py <save_import_cli.exe> <exported save source> <current save source> <work folder>

Drives runtime/ui/save_import.c (through save_import_cli) on copies only. <exported save source> and <current save source>
are recomp save folders (savedata0 with savedataN.bin, system.bin, .slotN); neither is changed. In <work folder> (emptied
first) it lays the first one out the way the Vita tools export a decrypted save (PCSG00351/ with sce_sys/sdslot.dat and
sce_sys/param.sfo, as a folder and as ZIPs), sets up the second as the current save (RECOMP_SAVE_ROOT), and checks
imports and refusals. Prints PASS/FAIL per check; exit 1 on any failure."""
import os, shutil, struct, subprocess, sys, zipfile
from pathlib import Path

cli, exp_src, cur_src, work = map(Path, sys.argv[1:5])
fails = 0
def check(ok, what):
    global fails
    print(("PASS  " if ok else "FAIL  ") + what)
    fails += not ok

def run(cmd, path, root):
    env = dict(os.environ, RECOMP_SAVE_ROOT=str(root)); env.pop("RECOMP_FS", None)
    r = subprocess.run([str(cli), cmd, str(path)], capture_output=True, text=True, encoding="utf-8", errors="replace", env=env)
    return r.returncode, r.stdout.strip()

def sdslot(slots):   # the Vita's sce_sys/sdslot.dat: "SDSL" header, a byte per slot at 0x200 + N, slot N's param at 0x400 + N * 0x400
    b = bytearray(0x400 + 256 * 0x400)
    b[0:10] = b"SDSL\0\0\0\0\0\1"
    for n, param in slots.items():
        b[0x200 + n] = 1
        p = bytearray(param); p[0:4] = struct.pack("<I", 0)   # (the console's status field)
        b[0x400 + n * 0x400:0x400 + n * 0x400 + len(p)] = p
    return bytes(b)

def make_export(dest, src, with_sdslot=True, with_system=True, sfo_id=b"PCSG00351"):
    save = dest / "PCSG00351"; (save / "sce_sys").mkdir(parents=True)
    slots = {}
    for f in sorted(src.iterdir()):
        if f.name.startswith(".slot"):
            slots[int(f.name[5:])] = f.read_bytes()
        elif f.name == "system.bin" and not with_system: continue
        else: shutil.copyfile(f, save / f.name)
    if not with_system: slots.pop(255, None)
    if with_sdslot: (save / "sce_sys" / "sdslot.dat").write_bytes(sdslot(slots))
    (save / "sce_sys" / "param.sfo").write_bytes(b"\0PSF\1\1\0\0" + b"\0" * 32 + b"SAVEDATA_DIRECTORY\0" + sfo_id + b"\0" * 7)
    (save / "sce_sys" / "keystone").write_bytes(b"keystone" + b"\0" * 88)   # (other sce_sys files a tool copies: ignored)
    return save

def reset_current(root):
    if root.exists(): shutil.rmtree(root)
    shutil.copytree(cur_src, root / "savedata0")

def zip_dir(src_dir, zip_path, method=zipfile.ZIP_DEFLATED, arc_base=None):
    with zipfile.ZipFile(zip_path, "w", method) as z:
        for f in sorted(src_dir.rglob("*")):
            if f.is_file(): z.write(f, str(f.relative_to(arc_base or src_dir.parent)))

if work.exists(): shutil.rmtree(work)
work.mkdir(parents=True)
root = work / "player"
exp = work / "export" / "ux0_user_00_savedata"; exp.mkdir(parents=True)
save = make_export(exp, exp_src)

# 1. the folder, chosen at the save folder and at a folder above it
reset_current(root)
rc, out = run("check", save, root); check(rc == 0, f"check the save folder: {out.splitlines()[0]}")
rc, out = run("check", work / "export", root); check(rc == 0 and "PCSG00351" in out, "check a folder two levels above it")
rc, out = run("import", work / "export", root); check(rc == 0, f"import: {out}")
sd = root / "savedata0"
for f in exp_src.iterdir():
    if not f.name.startswith("."):
        check((sd / f.name).read_bytes() == f.read_bytes(), f"{f.name}: same bytes as the export")
    else:
        mine = (sd / f.name).read_bytes(); want = bytearray(f.read_bytes()); want[0:4] = b"\0\0\0\0"
        check(mine == bytes(want), f"{f.name}: the slot param from sdslot.dat")
check(not (sd / "keystone").exists() and not (sd / "sce_sys").exists(), "no system files copied into the save")
backups = sorted((root / "save_backups").iterdir()) if (root / "save_backups").exists() else []
check(len(backups) == 1 and "before Vita import" in backups[0].name, "the current save was backed up first")
if backups:
    same = all((backups[0] / f.name).read_bytes() == f.read_bytes() for f in cur_src.iterdir())
    check(same and len(list(backups[0].iterdir())) == len(list(cur_src.iterdir())), "the backup equals the save it replaced")
check(not (sd / ".slot0").exists() or (exp_src / ".slot0").exists(), "slots the export lacks are gone")

# 1b. a folder and a ZIP whose names are not ASCII (the Windows C library would open them in the ANSI code page)
reset_current(root)
uni = work / "حفظ فيتا セーブ"; shutil.copytree(save, uni / "PCSG00351")
rc, out = run("import", uni, root); check(rc == 0, f"import from a non-ASCII folder: {out}")
zip_dir(uni / "PCSG00351", uni / "حفظ.zip")
reset_current(root)
rc, out = run("import", uni / "حفظ.zip", root); check(rc == 0, f"import a non-ASCII ZIP: {out}")

# 2. ZIPs: deflated, of the PCSG00351 folder; stored, of the files themselves
reset_current(root)
zip_dir(save, work / "deflated.zip")
rc, out = run("import", work / "deflated.zip", root); check(rc == 0, f"import a deflated ZIP: {out}")
check(all((sd / f.name).read_bytes() == f.read_bytes() for f in exp_src.iterdir() if not f.name.startswith(".")), "ZIP import: same bytes")
reset_current(root)
zip_dir(save, work / "stored.zip", zipfile.ZIP_STORED, arc_base=save)
rc, out = run("import", work / "stored.zip", root); check(rc == 0, f"import a stored ZIP of the files alone: {out}")

# 3. no sdslot.dat: plain slot params made
reset_current(root)
bare = make_export(work / "bare", exp_src, with_sdslot=False)
rc, out = run("import", bare, root); check(rc == 0, f"import without sdslot.dat: {out}")
p = (sd / ".slot1").read_bytes() if (sd / ".slot1").exists() else b""
check(len(p) == 0x34c and p[4:22] == b"PHANTASY STAR NOVA" and b"Imported from PS Vita" in p, "plain slot param written")

# 4. no system.bin: the current one and its .slot255 kept
reset_current(root)
nosys = make_export(work / "nosys", exp_src, with_system=False)
rc, out = run("import", nosys, root); check(rc == 0, f"import without system.bin: {out}")
check((sd / "system.bin").read_bytes() == (cur_src / "system.bin").read_bytes(), "the current system.bin kept")
check((sd / ".slot255").read_bytes() == (cur_src / ".slot255").read_bytes(), "the current .slot255 kept")

# 5. refusals: the current save must stay untouched
def refused(path, what, needle):
    reset_current(root)
    before = {f.name: f.read_bytes() for f in (root / "savedata0").iterdir()}
    rc, out = run("import", path, root)
    after = {f.name: f.read_bytes() for f in (root / "savedata0").iterdir()}
    check(rc != 0 and needle.lower() in out.lower() and before == after and not (root / "save_backups").exists(), f"refused {what}: {out}")

enc = make_export(work / "enc", exp_src)
data = bytearray((enc / "savedata1.bin").read_bytes())
for i in range(len(data)): data[i] = (data[i] * 167 + i * 13 + 91) & 0xff   # (stands in for the system's encryption)
(enc / "savedata1.bin").write_bytes(bytes(data))
refused(enc, "an encrypted savedata1.bin", "encrypted")
other = make_export(work / "other", exp_src, sfo_id=b"PCSE00120")
refused(other, "another game's save (param.sfo)", "PCSE00120")
newer = make_export(work / "newer", exp_src)
d = bytearray((newer / "savedata0.bin").read_bytes()); d[0:4] = struct.pack("<I", (0x090 << 20) | (len(d) + 8)); (newer / "savedata0.bin").write_bytes(bytes(d))
refused(newer, "a save from a newer game version", "newer")
two = work / "two"; make_export(two / "a", exp_src); make_export(two / "b", exp_src)
refused(two, "a folder with two saves", "more than one")
(work / "backup.psvimg").write_bytes(b"\0" * 8 + b"PSVIMG" + b"\0" * 64)
refused(work / "backup.psvimg", "a Content Manager backup", "Content Manager")
cm = work / "cm"; cm.mkdir(); (cm / "savedata.psvimg").write_bytes(bytes([0x80, 0xc9, 0xd0, 0x7c]) + bytes([0x55]) * 4096); (cm / "savedata.psvmd").write_bytes(bytes(192))
refused(cm, "a folder holding a Content Manager backup", "Content Manager")
zip_dir(cm, work / "cm.zip", arc_base=cm)
refused(work / "cm.zip", "a ZIP of a Content Manager backup", "Content Manager")
(work / "empty").mkdir()
refused(work / "empty", "a folder with no save", "No Phantasy Star Nova save")
onlysys = work / "onlysys" / "PCSG00351"; onlysys.mkdir(parents=True); shutil.copyfile(exp_src / "system.bin", onlysys / "system.bin")
refused(onlysys, "system.bin alone", "no save slot")

print(f"\n{'all passed' if not fails else str(fails) + ' failed'}")
sys.exit(1 if fails else 0)
