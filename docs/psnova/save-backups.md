# Save backups, and deleting a save

## Backups in the F10 menu

**F10 → Saves** keeps copies of the game's save folder, so you can go back to an earlier point.

- **The game's save now** shows the current save's own description (character, level, play time, chapter) and when it
  was saved.
- **Back up** copies the whole save. The name is optional (letters, digits and spaces).
- **Restore** asks first, keeps your current save as `<date> before restore`, then puts the backup in its place. The
  game reads its save only when it loads one, so load it from the title screen's **Continue** (restart the game first
  if you are playing).
- **Delete** asks first.

These are copies of the game's own saves, not save states: a backup holds what the game last saved, not the moment
you made it. A recompiled game runs as the PC's own code on its own threads, so its running state can't be written to
a file and resumed the way an emulator's can. The menu pauses the game, so it isn't writing its save during a copy. In co-op the game runs on behind the menu, so
this page waits until you have left the party.

## Deleting a save slot

In the save list (**Continue** on the title screen), click **Delete…** on a slot, or highlight it and press
**Delete** on the keyboard or **X / Square** on a controller. The question starts on **Cancel**: move to **Delete** to
confirm, or press **Esc / B / Circle** to go back.

A deleted slot isn't erased. Its two files move to a dated folder under `deleted_saves`. To get it back, close the
game and copy that pair back into the save folder while the slot is empty.

## Where the files are

| | Windows release | Build from source |
| --- | --- | --- |
| Saves | `NovaData\Player\savedata0` | `dump\decrypted\PCSG00351\recomp\fs\savedata0` |
| Backups | `NovaData\Player\save_backups` | `dump\decrypted\PCSG00351\recomp\save_backups` |
| Deleted slots | `NovaData\Player\deleted_saves` | `dump\decrypted\PCSG00351\recomp\fs\deleted_saves` |

To move your game to another PC, copy the whole `NovaData\Player` folder. To bring a save over from a real Vita, see
[importing a PS Vita save](save-import.md).
