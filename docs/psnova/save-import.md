# Importing a PS Vita save

If you played Phantasy Star Nova on a real Vita, you can bring that save over instead of starting again.

## How to use it

1. **On the Vita** (it needs the usual homebrew setup), export the save **decrypted**. Any of these works:
   - **VitaShell**: go to `ux0:user/00/savedata/`, select the `PCSG00351` folder, press Triangle, choose **Open
     decrypted**, then copy the files inside to the PC (USB or FTP). Copying the `PCSG00351` folder *without* Open
     decrypted gives the encrypted files, which can't be used.
   - **Vita Save Manager** (savemgr, or Vita Save Manager++ with decrypted backups): back up the save, then copy that
     backup's folder to the PC.
   - **Apollo Save Tool**: export the save decrypted (as files or as a ZIP), then copy it to the PC.
2. **In the game**, press F10, open **Saves**, and under **Import a PS Vita save** choose the folder (**Choose
   folder...**) or the ZIP (**Choose ZIP...**). You can also paste the path. You may choose the save folder itself or a
   folder above it (up to four levels), as long as only one save is inside.
3. The page checks the export at once and lists the slots it found. Click **Import** and confirm.
4. **Quit the game and start it again**, then load the save with **Continue**. The game keeps its system data in
   memory, so if you keep playing without a restart it can write its old options over the imported ones.

Your current save is backed up first, as `<date> before Vita import` in the backup list on the same page. Restore it
there if you want to go back ([save backups](save-backups.md)).

## What works and what doesn't

| What you have | Works? |
| --- | --- |
| VitaShell **Open decrypted**, then copied | yes |
| A Vita Save Manager decrypted backup | yes |
| An Apollo Save Tool decrypted export (files or ZIP) | yes |
| The `PCSG00351` folder copied straight off the memory card | no: still encrypted. The page tells you to use Open decrypted. |
| A Content Manager backup (PC or PS TV, `.psvimg`) | no: encrypted for your console's account. The recomp decrypts nothing. |

A save from version 1.05 or older loads. A save from a newer version would be refused, as the game itself does.

## Why it is the same save

On the Vita the system encrypts the save folder, but the game never sees that layer: it reads and writes plain files.
A decrypted export is exactly what the game wrote, and the recomp's game writes the same bytes. Nova doesn't tie a save
to a console or an account, so nothing needs rewriting. The import checks each file with the game's own header test,
copies `savedata0.bin`..`savedata2.bin`, `system.bin` and the slot descriptions, and ignores the Vita's system files.

## Not done yet

- It hasn't been tried with a real Vita export yet, only with recomp saves laid out the way the tools export them. If
  something in a real export differs, the slot descriptions in the save list may come out plain; the save data itself
  doesn't depend on them. Please report how it went in the
  [issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).
- Setup has no import button; use the F10 page.
- Moving a save the other way (from the recomp to a Vita) isn't built.
