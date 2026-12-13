# PC controls: the PSNova PC Overhaul mod (optional, off by default)

> **Note (2026-12-13):** most of the mod is now built into the game ([controls.md](controls.md)), and that work changed
> the engine lines the separate client's patch recipe looks for (packs/PCSG00351/buttons.c among them). `pc_overhaul.py
> build` therefore stops at "expected one patch site" on this tree until its recipe is ported or the client is retired.

**Credit:** the controls, HUD and patch recipe are the work of **caesarnothere**, from
[PSNova PC Overhaul](https://github.com/caesarnothere/PSNova-PC-Overhaul) (0.1.0 beta, commit `94e0fa5`), released
under the GNU GPL version 2. The mod credits Phantasy Star Nova Recomp and Project Nativ, which it builds on. Report
problems with the controls here first: the mod's author supports only its own 0.1.0 Beta 4 install.

## What it adds

Keyboard and mouse in the field:
- a mouse camera (Normal and over-the-shoulder; Left Ctrl switches between them);
- weapon actions on the left and right mouse buttons and Q/E;
- lock-on on the middle button (the wheel switches targets);
- the weapon wheel on Tab (the game pauses while you pick);
- the subpalette on 1-5 and F1-F5 (R for the next page).

The mouse also works in the main menu, the base's shops and counters, conversations and settings. A PC HUD shows your
keys, and every key can be rebound in F10 > Controls. A gamepad keeps working. It was made for single player; co-op
and online play are untested. The full key table is in `third_party/psnova-pc-overhaul/README.md`.

## How to use it

Most of it is now **built into the normal game** (F10 > Controls > Keyboard layout: PC; see [controls.md](controls.md)): the mouse camera, the weapon actions on the mouse, the weapon wheel, the key pictures and the mouse in menus. What stays in the separate client only is its PC HUD and its rebinding of every key. The separate client below is still the mod as its author ships it.

```
python dev/psnova/pc_overhaul.py build            (about 2 minutes; build the game once first)
python dev/psnova/pc_overhaul.py run --import-saves
```

- `build` works only with the Japanese 1.05 game, and stops on anything else.
- `run` keeps its own saves and settings in `build/pc-overhaul/Player/`. `--import-saves` copies your saves in once.
  Your normal saves are never written.
- In that client the controls stay **off** until you switch on F10 > Controls > "Nova PC profile (preview)". The
  author's credit is shown under that row.

Not tested yet: combat, the weapon wheel, the subpalette keys and every shop. If something looks wrong, compare with
the normal game.

The mod is in `third_party/psnova-pc-overhaul/` (see `SOURCE.md`, `LICENSE` and `THIRD_PARTY.md`).
