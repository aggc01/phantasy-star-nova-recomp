# Confirm with Cross, Xbox button pictures, keys for the item slots

6 and 7 December 2026. Roadmap objectives D1 and D2. All of it is Nova only.

## What you get

| Setting (settings.ini) | F10 > Controls | What it does |
|---|---|---|
| `confirm_button = circle` (default) / `cross` | Confirm button | `cross`: Cross confirms and Circle goes back in every menu, prompt and dialog. Gameplay keeps the buttons the game's Button Settings give it. |
| `button_icons = auto` (default) / `ps` / `xbox` | Button pictures | The buttons the game draws. `auto`: Xbox letters with an Xbox controller, PlayStation shapes otherwise (and with keyboard and mouse). |
| `bind_slot1` ... `bind_slot10` (keys `1` ... `9`, `0`) | Keys: Item slot 1-10 | A key taps its Subpalette slot, while you play. |

`confirm_button` is the game's own setting (its settings.ini only); the others are shared like every key binding.
Both rows only appear for a game that lists them in its `RECOMP_GAME_OPTIONS` (Nova's RUN_ENV:
`confirm_button,button_icons`); the item slot rows only for a game whose hooks place slots (`window_slot_pos`).

## How the game reads its buttons (1.05)

- The pad device `fn_81b1c958` turns each SceCtrlData into the engine's button word at device+0x1e: Cross 0x4000 -> 0x1000,
  Circle 0x2000 -> 0x2000, Square 0x8000 -> 0x4000, Triangle 0x1000 -> 0x8000, Start 8 -> 0x10, Select 1 -> 0x20, the D-pad
  1/2/4/8, L 0x100, R 0x200.
- Every button the game reacts to is an **action** with a list of buttons, kept in a map keyed by the action's number.
  Two paths check one: `fn_8196b440` (r1 the number, r2 held 1 / pressed 2 / repeated 4; 224 call sites) and `fn_8196b874`
  (the actions listeners registered, for example the title menu's). Both end in `fn_8196b232` with r1 = the button list,
  which turns each entry into a bit through the table at 0x823b9034 (3 and 4 the sticks, 5-8 the D-pad, 9 Circle,
  10 Cross, 11 Square, 12 Triangle, 13 L, 14 R, 1 Start, 2 Select).
- The menus' **Confirm is action 0x16** (Circle) and their **Back is 0x17** (Cross). Gameplay has its own actions, from
  Button Settings: 1 move, 3 Attack 1 (Square), 4 Attack 2 (Triangle), 5 Jump (Cross), 6 and 0xf Dodge (Circle), 9 and 0xa
  the weapon palette, 7 and 0xb L and R, 0x11 Select, 2 the camera.
- Swapping Circle and Cross where the pad is read does not work by itself: the menus read through the same table, and the
  table swap needed to keep gameplay in place cancels it (tried first, 2026-12-06).

`RECOMP_PSN_ACT_TRACE=1` lists each action asked for (number, how, caller); `RECOMP_PSN_ACT_COUNT=1` counts them per second;
`RECOMP_PSN_LIST_COUNT=1` counts, per second, which button lists were checked and from which path.

## D1: the confirm swap (packs/PCSG00351/hooks.c)

`psn_action` (entry of `fn_8196b440`) notes when 0x16 or 0x17 is asked for. `psn_buttons_check` (entry of `fn_8196b232`)
learns those two actions' button lists from that call (lr 0x8196b5dd) and, with `confirm_button = cross`, gives every check
of one list the other, whichever path asked. Nothing in the game's memory is changed.

Checked in scripted runs (dev/psnova/routes/d1-*.toml): with the option on, Cross on the title menu loads the save; in the
main menu Cross opens a page and Circle goes back and closes the menu; System > Save opens the Yes/No prompt and Circle
closes it (the run checks that the save files did not change). With the option off the game behaves as before.

## D1: the button pictures (packs/PCSG00351/buttons.c)

The game draws its buttons from two atlases, BC2 (DXT3) blocks in the Vita's Morton order:

- `tex_nova_ui_common.aif` (1024x1024): the menus' help bars, the weapon customization guide. Face buttons at 21 px
  (222,127 / 151 / 175 / 199: Circle, Square, Triangle, Cross), 16 px with the stick (100,96 ...), 21 px with the stick
  (646,658 ...), L and R pills (100,177 / 645,759 / 205,354), L1 R1 L2 R2 (3,446 ...), L3 R3 (3,396 / 3,422).
- `ui_field.aif` (1024x512): the battle HUD's palettes. 16 px (425,166 ...) and 18 px (5,339 ...) face buttons, L and R pills.

When the game uploads a texture, the runtime's `gfx_upload_hook` (runtime/gfx/gfx_gpu.c, a new generic hook) lets the
game's code look first. `buttons.c` recognises the two atlases by a hash of the blocks under their face buttons (the 1.05
update encoded `ui_field` again, so both hashes are listed), keeps a copy of every block it may change, and writes into the
game's own copy:

- PlayStation pictures, Circle confirming: the original blocks (the game as it is).
- `confirm_button = cross`: in the menu atlas only, Circle's and Cross's pictures trade places, as the actions do. The HUD
  keeps its pictures, because gameplay keeps its buttons.
- Xbox: A, B, X and Y drawn in their colours on a dark disc; LT / RT (or LB / RB when "L and R buttons" is Bumpers) for L and
  R, LB RB LT RT for L1 R1 L2 R2, LS / RS for the stick clicks. Drawn with distance fields at each picture's own size, then
  encoded back to BC2.

The renderer sees the write as any change to the game's memory and uploads the atlas again, so a change of setting or
controller shows at once. Before each write the atlas is checked to still be there (the original or what was last written),
so memory the game has reused is never written. `RECOMP_PSN_ICON_TRACE=1` logs candidates and writes;
`RECOMP_PSN_ICON_DUMP=<folder>` writes each candidate atlas and each result as raw BC2.

Checked: the atlases dumped after the write (`button_icons = xbox`), the Items menu's help bar ("X Lock", "Y Switch Info"),
and the HUD palettes in game. Open:
- `auto` with a real Xbox controller has not been tried (only `button_icons = xbox`).
- The button marks inside tutorial text (`{8099:XX}`) were not looked at.
- Start, Select, the PS logo and the small L/R tabs in the Items menu are not redrawn.
- The main menu and the Yes/No prompt show no button pictures in this game, so the swap is only visible where help bars
  show Circle or Cross.

## D2: keys for the item slots

Nova uses an item or a skill when you touch its icon on the **Subpalette** (its tutorials: "Touch an icon to use the item
or skill assigned to it"): five slots down the right edge and five along the bottom, three Subpalettes switched with buttons.

- runtime/ui/window.c: ten bindings after the others, `bind_slot1` ... `bind_slot10` (keys 1-9, 0). A game's hooks set
  `window_slot_pos(slot, &x, &y)`: the slot's centre in panel points and whether a tap is taken now. A key then holds a touch
  (contact key 7) on that spot for 100 ms. `window_kb_count` hides the rows for a game without slots.
- Nova (hooks.c `psn_slot_pos`): keys 1-5 the right column top to bottom (the first holds the Monomate the game starts you
  with), 6-0 the bottom row left to right. Measured at 960x544: right column x 929, y 190 245 300 357 412; bottom row y 512,
  x 598 653 708 763 818 (the panel's points are twice that).
- In play only: Attack 1's button list is checked every frame the field is up, and the menus' Confirm and Back lists are
  checked every frame a menu or prompt is up and never in the field. A tap is taken when the first was checked within 4
  frames and the second not. A key pressed in a menu does nothing (the log says "not now").
- Labels: with the keyboard in use and the game in play, the overlay draws each slot's key in a small cap at its top left
  corner (window.c `window_slot_label`, overlay.cpp `build_slot_labels`).
- `RECOMP_KEY_SCRIPT="frame:down|up:key;..."` (window.c): key events at given frames, for scripted runs, as
  `RECOMP_FINGER_SCRIPT` does for touches. `RECOMP_PSN_SLOT_TRACE=1` logs "in play" once a second.

Checked (dev/psnova/routes/d2-slots.toml): key 1 in the field gives the same response as a real finger touch on that slot
(the icon pops); key 6 lights the empty slot; key 1 with the main menu open does nothing. The Monomate count stayed at 10
for both the key and the real touch: HP was full. Open:
- An item used with HP below full (no enemy at the base).
- The labels have not been seen on screen yet (scripted shots hold the game's frame, not the overlay).
- The slot order against the game's Equip Subpalette page.

## Test routes

`d1-confirm`, `d1-pic-orig`, `d1-pic-ps`, `d1-pic-xbox`, `d2-slots`, `d2-labels` (and research ones `d1-trace`, `d1-off-*`,
`d1-xbox`, `d1-xprompt`). Note: `base-walk.toml` has its `buttons` after `[settings]`, which TOML reads as part of the
settings table, so that route presses nothing and never loads its save. Put `buttons` before `[settings]`.

Later (2026-12-13): the controller and keyboard layouts changed (Recommended and PC are now the defaults; the item
slot keys use their slots directly instead of a touch). The current controls are in [controls.md](controls.md).
