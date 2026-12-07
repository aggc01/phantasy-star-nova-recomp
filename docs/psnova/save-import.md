# Importing a PS Vita save (2026-12-07)

If you played Phantasy Star Nova on a real Vita, you can bring that save over instead of starting again. This page
covers what the recomp's save looks like, what the Vita tools give you, why the two are the same bytes, and how the
import works.

## How to use it

1. **On the Vita** (it needs the usual homebrew setup), export the save **decrypted**. Any of these works:
   - **VitaShell**: go to `ux0:user/00/savedata/`, select the `PCSG00351` folder, press Triangle, choose **Open decrypted**,
     then copy the files inside to the PC (USB or FTP). Copying the `PCSG00351` folder *without* Open decrypted gives the
     encrypted files, which can't be used.
   - **Vita Save Manager** (savemgr, or Vita Save Manager++ with decrypted backups): back up the save, then copy that
     backup's folder to the PC.
   - **Apollo Save Tool**: export the save decrypted (as files or as a ZIP), then copy it to the PC.
2. **In the game**, press F10, open **Saves**, and under **Import a PS Vita save** choose the folder (**Choose folder...**)
   or the ZIP (**Choose ZIP...**). You can also paste the path. You may choose the save folder itself or a folder above it
   (up to four levels), as long as only one save is inside.
3. The page checks the export at once and lists the slots it found. Click **Import** and confirm.
4. **Quit the game and start it again**, then load the save with **Continue**. The game keeps its system data in memory,
   so if you keep playing without a restart it can write its old options over the imported ones.

Your current save is backed up first, as `<date> before Vita import` in the backup list on the same page. Restore it
there if you want to go back.

## Where the recomp keeps the save

The game sees one save folder, `savedata0:`. The runtime maps it to `<save root>/savedata0/`
(`runtime/core/player_paths.h`, `runtime/core/io.c`):

| Install | Save folder | Backups (F10 → Saves) |
| --- | --- | --- |
| Source install | `dump/decrypted/PCSG00351/recomp/fs/savedata0/` (`RECOMP_FS`) | `dump/decrypted/PCSG00351/recomp/save_backups/` |
| Windows release | `NovaData\Player\savedata0\` (the launcher sets `RECOMP_SAVE_ROOT=.` with `NovaData\Player` as the working folder) | `NovaData\Player\save_backups\` |

What is in it:

| File | Size (1.05) | What it is |
| --- | --- | --- |
| `savedata0.bin`, `savedata1.bin`, `savedata2.bin` | 569,108 bytes each | the three save slots, written whole by `sceAppUtilSaveDataDataSave` |
| `system.bin` | 384 bytes | the system data (options), slot 255 ("SYSTEM DATA") |
| `.slot0` .. `.slot2`, `.slot255` | 844 bytes each | the slot's `SceAppUtilSaveDataSlotParam`: title `PHANTASY STAR NOVA`, subtitle such as `Nova/ハンターLv10/3:32`, detail (the chapter), icon path, modified time |

The runtime adds nothing to the game's files: `h_save_data_save` (`runtime/core/apputil.c`) writes the buffer the game
passes, at the offset it asks for. No header, checksum or id of the runtime's own. The `.slot<N>` files are the runtime's
copy of what the Vita keeps in its own slot list (below).

## What the Vita tools give you

On the Vita the save lives in `ux0:user/00/savedata/PCSG00351/`, encrypted by the system (PFS, keyed to the console).
The game never sees that layer. It mounts `savedata0:` and reads and writes plain files.

| Form | Usable? | Why |
| --- | --- | --- |
| VitaShell **Open decrypted**, then copy | yes | the plain files as the game wrote them, plus `sce_sys/` |
| Vita Save Manager decrypted backup | yes | the same plain files |
| Apollo Save Tool decrypted export (files or ZIP) | yes | the same plain files |
| The `PCSG00351` folder copied straight off the memory card | no | still encrypted: refused, with a message saying to use Open decrypted |
| Content Manager backup (PC or PS TV, `.psvimg`) | no | encrypted for the console's account: refused. The recomp decrypts nothing |

A decrypted export holds `savedata0.bin`..`savedata2.bin` (whichever slots you used), `system.bin`, and a `sce_sys/`
folder: `param.sfo` (names the game), `sdslot.dat` (the slot list) and the system's own files (`keystone`, `sealedkey`,
`safemem.dat` and so on, which the import ignores). The folder layout and the `sdslot.dat` layout here come from the tools'
documentation and Vita3K's reading of real saves. They have not been checked against a real export yet (see Status).

## Same bytes?

Yes, checked against the game's own code (the 1.05 eboot):

- **The data files.** The game writes `savedata<N>.bin` and `system.bin` through `sceAppUtilSaveDataDataSave`. On the
  Vita that call writes the plain bytes into the encrypted folder. In the recomp it writes the same plain bytes to disk.
  A decrypted export is therefore the file the game wrote, which is what the recomp's game reads. Same game code, same
  layout.
- **No console or account id.** The game's imports have no `sceKernelGetOpenPsId`, no `sceNpManager*` (no NP id or online
  id), no `sceAppUtilSystemParamGetString` (no user name) and no `sceRegMgr`. Its only NP calls are `sceNpInit` and the
  trophy functions. So the game has nothing to tie a save to, and nothing needs rewriting. (The runtime's `open_psid` in
  `apputil.c` and `np_account_id` in `np.c` exist for other games and Nova never asks for them. The binding to a console
  is the system's encryption only, and a decrypted export no longer has it.)
- **The game's own check.** Each `savedata<N>.bin` starts with a u32 made by `0x8142bd5e`: `version << 20 | size`. 1.05
  writes `0x08c8af1c` (version `0x08c`, size `0x8af1c` = the file's 569,108 bytes + 8). On load (`0x81424712`) the game
  accepts that value or anything lower, so a save from an older version (with a lower version number) loads too. No 1.00 save was at hand to confirm its number. A higher value (a newer version) is refused. The
  import makes the same test, and also requires the size field to match the file, which rejects encrypted files and
  other games' files.
- **The slot list.** The Vita keeps every slot's `SceAppUtilSaveDataSlotParam` (0x34c bytes) in `sce_sys/sdslot.dat`:
  `SDSL` magic at 0, one "exists" byte per slot at `0x200 + N`, slot N's param at `0x400 + N * 0x400`, 0x40400 bytes in
  all (as Vita3K reads it). That is the same 0x34c-byte structure the runtime keeps in `.slot<N>`, so the import copies
  each slot's block into `.slot<N>` and sets the status field to 0 (OK). The game reads only the status (`0x81424176`
  checks slot 255's) and the texts are for the save list. When an export has no `sdslot.dat`, the import writes a plain
  param ("PHANTASY STAR NOVA" / "Imported from PS Vita", or "SYSTEM DATA" for slot 255), and the game writes its own at
  the next save.

## What the import does

`runtime/ui/save_import.c` (`save_import_check`, `save_import_vita`), used by the Saves page (`runtime/ui/overlay.cpp`,
`import_section`):

1. Finds the save folder in the chosen folder (up to four levels down) or ZIP (stored or deflated, read with zlib). It
   refuses an export with more than one save in it.
2. Checks it is Nova's: `param.sfo` (when present) must name `PCSG00351`, every `savedata<N>.bin` must pass the game's
   header test above, `sdslot.dat` (when present) must name Phantasy Star Nova, and at least one slot must be there.
3. Backs up the current save (`save_backups_create_as`, "before Vita import"). If that fails, nothing changes.
4. Empties the save folder and writes the export's `savedata<N>.bin`, `system.bin` and a `.slot<N>` for each. If the export
   has no `system.bin`, the current `system.bin` and `.slot255` are kept.

Paths are UTF-8 and opened as UTF-16 on Windows, so an export in a folder with Arabic or Japanese letters works.

## Tests

- `dev/psnova/tests/save_import_test.py` with `dev/psnova/tests/save_import_cli.c` (build:
  `bash dev/psnova/tests/build_save_import_cli.sh`). The script lays a save the recomp wrote out the way the Vita tools
  export it (`PCSG00351/` with `sce_sys/sdslot.dat`, `param.sfo`, `keystone`), as a folder and as ZIPs, and imports it
  over a different save, on copies in a work folder:

  ```
  python dev/psnova/tests/save_import_test.py build/save_import_cli.exe <exported save copy> <current save copy> <work folder>
  ```

  34/34 passed (2026-12-07; the export was a copy of the source install's three-slot save, the current save a copy of
  `dump/saves/after-creation-2026-11-18`): same bytes for every file, the slot params from `sdslot.dat`, the backup equal
  to the replaced save, folder and ZIP (deflated and stored), a non-ASCII folder and ZIP, no `sdslot.dat`, no `system.bin`.
  Refused without touching the current save: an encrypted file, another game's `param.sfo`, a newer version, two saves in
  one folder, a `.psvimg` (alone, in a folder, in a ZIP), an empty folder, `system.bin` alone.
- Real files from a public save board (2026-12-07), on copies: a Nova 1.05 save posted there as `12736.zip` (a Lv100 save
  and an early one) turned out to be a Content Manager backup (`savedata.psvimg`, `.psvinf`, `.psvmd`), encrypted for the
  poster's account. The import refuses it with the Content Manager message. Another post's ZIP (Dungeon Travelers saves,
  PCSG00407 and PCSG00575) is refused as "no Phantasy Star Nova save files".
- `runtime/ui/overlay.cpp` compiles with the change (`-fsyntax-only`). The page has not been drawn or used in a running
  game yet.

## Status and open points

- **Not yet tried with a real Vita export.** Everything above was checked against the game's code and a save the recomp
  wrote. A real export confirms the `sce_sys/sdslot.dat` layout and the tools' folder layouts. A failure there would show
  as plain descriptions in the save list, not a lost save, because the data files don't depend on it.
- Setup (the Windows release window) has no import button. The F10 page works in both installs.
- Going the other way (recomp to Vita) would need the same files put back with a Vita tool. Not built.
