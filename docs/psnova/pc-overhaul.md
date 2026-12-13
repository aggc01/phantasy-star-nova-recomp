# PSNova PC Overhaul: built into the game

**Credit:** the PC controls are the work of **caesarnothere**, from
[PSNova PC Overhaul](https://github.com/caesarnothere/PSNova-PC-Overhaul) (0.1.0 beta, commit `94e0fa5`), released
under the GNU GPL version 2. The mod credits Phantasy Star Nova Recomp and Project Nativ, which it builds on. Report
problems with the controls here first: the mod's author supports only their own 0.1.0 Beta 4 install.

Since 2026-12-13 its controls are part of the normal game: F10 > Controls > Keyboard layout: **PC** (the default with a
keyboard). How to play with them: [controls.md](controls.md).

| From the mod | In the game now |
|---|---|
| Mouse camera, weapon actions on the mouse and Q / E, lock-on on the middle button, dodge, talk, autorun | `packs/PCSG00351/pcplay.c`, `runtime/ui/window.c` (PC layout) |
| Weapon wheel (the game pauses while you pick) | `packs/PCSG00351/wheel.c`, drawn by `runtime/ui/overlay.cpp` |
| Key pictures in the HUD and the menus | `packs/PCSG00351/key_icons.c`, `buttons.c` |
| The mouse in menus, shops, conversations and settings | `packs/PCSG00351/nova_menu.c` and `nova_layout.c` (copied, with its credit line), `pcmenu.c` |
| Rebinding the keys you play with | F10 > Controls > PC keys |

Not taken: its PC HUD (your keys drawn on the game's own art, from a `nova-hud.bin` made from your game files), F1-F5
as second item-palette keys, and rebinding the menu keys.

## The separate client is retired

Until 2026-12-13 `dev/psnova/pc_overhaul.py` built the whole mod as a separate client, by applying the mod's patch
recipe to a copy of the engine. The built-in controls changed the engine lines that recipe looks for, and the client
gave little the game doesn't now have, so the script is gone. The last commit it can build from is `62dadf7`
(untested there).

If you built and played that client, its saves and settings stay in `build/pc-overhaul/Player/`; it never wrote your
normal saves. You can delete `build/pc-overhaul/` once you no longer need them.

The mod's source stays in `third_party/psnova-pc-overhaul/` (`SOURCE.md`, `LICENSE`) as the origin of the code above.
