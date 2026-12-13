# Phantasy Star Nova: work plan after Beta 2

Started 2026-12-06 from player reports and feature requests. Each objective has an ID. Start one only after a yes, and
update its **Status** line here when it moves (date, commit, what was checked). When an objective is done, keep its
entry and record the result, so the reasons stay findable.

Status words: **open** (not started), **waiting** (blocked on someone), **in progress**, **done** (with commit), **dropped**.

## Already done since Beta 2 (on `psnova`, not in a release yet)

| Commit | What |
| --- | --- |
| ebd1e8e | Logs: the program's version and build time as the first line of every session log (GitHub ZIPs stamp their commit through `pipeline/source_version.txt`, export-subst). |
| 5414e74 | Window: no presenting while the window is minimized or hidden. For the alt-tab crash: a GPU timeout and driver reset (nvlddmkm event 153, RTX 4070 Ti, mailbox, 3x). Checked here with a minute minimized; the crash itself did not reproduce here. |
| 333e223 | English movies: Setup's last step failed with an IndexError when the release folder sat at the top of a drive (`C:\Phantasy Star Nova Recomp`). |
| (0.2.0 Beta) | B2: sharp menus, HUD and text at 2x and up (F10 > Graphics > UI and text), English text cut between letters ([ui-upscale.md](ui-upscale.md)). |
| d306a29, 816be9d, c7a0060 | B2: Noto Sans ExtraCondensed Medium ships as the default English font, any font fits, optional sharp UI filter (`ui_filter`, no menu row). |
| 4839309 | A3: a step limit on data-driven shader loops (AMD on Linux). |
| 6caa0b2 | B1: the Bloom switch. |
| e516ba4 | G1: import a PS Vita save. |
| 8d5aed9 | D1 and D2: Western confirm/back, Xbox button icons, item-slot keys (new HOOKS: needs a recompile). |

Evidence for the alt-tab crash: `dump/support/alt-tab-crash-2026-12-03/` (git-ignored: the log, notes, the minimize test).

## A. Bugs

**A1. Alt-tab crash.** The game hangs the GPU a few seconds after an alt-tab and the driver resets.
Done when the reporter confirms that alt-tab no longer crashes on a build with 5414e74, or sends a new log.
Status: **waiting** on the reporter. If it still crashes: try `RECOMP_PRESENT_MODE=fifo`, then look at the mailbox
present path (`runtime/ui/window.c`).

**A2. Frame limiters make the game a slideshow.** With the Nvidia App or RivaTuner limiting frames, the game drops
below 1 fps. Suspected cause, not checked: with mailbox, the window loop holds the renderer's lock while it acquires
and presents (`window.c`, `wlock` with `self_paced`), so a limiter sleeping inside the present stalls the game's
rendering too.
Done when the cause is shown with a limiter running, a fix keeps the game at full speed under a limiter, and normal
play is unchanged. Size: 1-3 days. Status: **open**.

**A3. AMD on Linux hangs in character creation** (GitHub issues 6 and 7, RX 6700 XT, Proton/RADV). A player's RADV
dump points at the character skinning shader's data-dependent loop. A step limit (4096 per vertex/pixel) in
`runtime/gfx/usse_spirv.c` renders byte-identically on NVIDIA. On `psnova` as 4839309 (2026-12-07).
Done when the player confirms. Status: **waiting** on the player to test a build with it.
Issue 7 (a failed GPU reset) is a Linux kernel problem.

**A4. AMD stretched triangles.** Fix fa4f856 (in Beta 2). Status: **waiting** for an AMD player to confirm.

## B. Quick improvements

**B1. Option to turn bloom off.** Nova's bloom is drawn into two small targets (240x136 and 120x68,
`RECOMP_TARGET_NATIVE` in `packs/PCSG00351/pack.toml`). Add an F10 menu switch that leaves them empty.
Done when the switch removes the glow in the field, menus and story scenes without breaking any screen that reuses
those targets, with before/after pictures. Size: about 1 day.
Status (2026-12-06): **done**, on `psnova` as 6caa0b2 (2026-12-07). F10 > Graphics >
Bloom (settings `bloom`, Nova only through `RECOMP_BLOOM_TARGETS=240x136,120x68`): off makes every draw into the two
bloom targets write black, so the composite and its tone curve run as before but add no glow. On is byte-identical to
before (AMD capture replayed at 2x). Off checked headless at 2x in the arena, character creation, the save dialog and a
story scene: the glow is gone, the picture about 15-29/255 darker on average. The F10 row itself not yet seen on
screen. Notes: `docs/psnova/bloom.md` .

**B2. English fonts and a sharper UI.** Players do not want to buy Glenth Regular. Compare M PLUS 1p, M PLUS 2, Noto
Sans, Noto Sans JP, Selawik (free, can ship), Segoe UI, Tahoma, Dotum (read from the player's Windows, never shipped)
and Wine's Tahoma for fit in menus, dialogue, UI art and movie subtitles; pick a free default that ships so no one
needs Glenth. Also try a nearest-neighbour option against the UI blur at 2x and 4x. Setup already accepts any TTF.
Update (2026-12-06, later): **on `psnova`** (2026-12-07): d306a29 (ship Noto,
fit any font, Setup changes) and 816be9d (optional `ui_filter = smooth|sharp` for 2D UI draws, default smooth, no menu
row yet). Menu lines that would come out wider than Glenth's widest line for that message are drawn smaller
(`text/reference-widths.json`, regenerated by `make_reference_widths.py`, which needs Glenth, after any change to
`messages.json`). `check_font.py <font> <library>/decrypted/PCSG00351` reports fit: Noto and Segoe UI 0 of 878 UI
labels out of their box, all subtitles fit. Still not done: a full Setup install, a movie build with Noto, dialogue
boxes seen in a game run.

Status (2026-12-06): **fonts done**.
Noto Sans ExtraCondensed Medium (OFL) becomes the default English font and ships in `localization\fonts` with
`OFL.txt`; a `glenthregular.ttf` already there still wins; Setup's font row is optional, with a "Use Segoe UI" button
(read from Windows). `packs/PCSG00351/english/text/font_fit.py` sizes any font (Glenth 18, byte-identical archive;
Noto 17; Segoe/Tahoma 15). Checked: 0 UI labels out of their box with Noto (Glenth has 14), subtitles fit at 26 px, a
2x run of character creation looks right. Not run: a full Setup install end to end. Beta 2 still asks for Glenth.
Full record: `docs/psnova/english-font-2026-12-06.md` . The UI filter (smooth/sharp) test in
`runtime/gfx/gfx_gpu.c` is left out of the commit.

## C. Release

**C1. Beta 3.** Players on Beta 2 get nothing until a release goes out. Build the release folder from current
`psnova` (A-fixes, B1, B2 when done), test a clean install and an update from Beta 2, publish it on GitHub and in the
update feed. The feed's next release number must be **4** (3 was a signed test). The font is never in the ZIP.
Done when Beta 2 installs see the update in Setup and install it. Size: about 1 day plus a half-hour clean install.
Status: **open** (after A2 and B1, or sooner if needed).

## D. Controls

**D1. Western confirm/back, with Xbox button icons.** Nova is Japan-only and ignores the Vita's confirm-button setting
(the runtime already reports Cross), so Circle confirms in its code. Find where the game decides confirm/back and
offer a swap that leaves gameplay bindings alone; swap the in-game button icons to match, and offer Xbox icons for
Xbox pads (the F10 menu already knows the pad family). Size: several days.
Status (2026-12-06): **built**, on `psnova` as 8d5aed9 (2026-12-07).
`confirm_button = cross` trades the menus' Confirm/Back actions (0x16/0x17) at the action check (fn_8196b232); checked
on the title, the main menu and the Save Yes/No prompt, with gameplay buttons unchanged. Xbox and swapped icons are
drawn into the `tex_nova_ui_common` and `ui_field` atlases at upload (`button_icons = auto|ps|xbox`); no game files
shipped. Both settings on the F10 Controls page, Nova only. Open: the automatic pick with a real Xbox pad, button marks
inside tutorial text, Start/Select/PS pictures. Side note: the `base-walk.toml` route has its `buttons` after
`[settings]`, so no button reaches the game (not fixed).

**D2. Keyboard hotkeys for item slots (1, 2, 3 ...), with key icons.** First find how Nova uses items (touch screen
buttons, or the palette menu). If touch: each key becomes a tap on its slot, about a day. Otherwise a button sequence
or a hook on the game's item-use function, several days. Key icons drawn by the overlay over each slot, hidden in
menus and story scenes.
Status (2026-12-06): **researched**. Items and skills are touch taps on the Subpalette (5 slots on the right, 5 at the
bottom, 3 palettes switched by buttons). Plan: keys 1-0 tap those spots, only while the HUD is up; about a day, key
labels half a day more.
Status (2026-12-07): **built**, on `psnova` with D1 as 8d5aed9 (2026-12-07). Keys
1-9 and 0 (rebindable, F10 Controls) tap the 10 Subpalette slots (1-5 the right column, 6-10 the bottom row), only in
play; a key tap gave the same response as a real touch, and a key with a menu open did nothing. Key labels are drawn by
the overlay for keyboard play, not yet seen on screen. Open: an item used with HP below full, the slot order against
Equip Subpalette. D1 and D2 add Nova HOOKS (`psn_action`, `psn_buttons_check`), so they need a recompile and a full
rebuild. Write-up: `docs/psnova/controls-confirm-icons-items-2026-12-07.md` .

**D3. Controls as a PC game: keyboard and mouse, controllers, the touch features on buttons.** Status (2026-12-13):
**built** (psnova 1303eca..0519233, PC key rebinding on branch `controls`). The game's own PS TV buttons for the view
switch, the radar and the item palette; the item slot keys use their slots directly (held, so techniques charge);
controller layouts Recommended (LB item palette layer, RB weapon wheel) / Classic / Vita TV; a weapon wheel; a PC
keyboard and mouse layout (mouse camera, weapon actions on the mouse); key pictures; the mouse in every menu (the
recompiler's new PREHOOKS); PC key rebinding. Much of it adapted from caesarnothere's PSNova PC Overhaul. Open: the
"Cursor" controller layout (issue 9), controller button rebinding, Start / Select / PS pictures for Xbox, button marks
in tutorial text, Nintendo button pictures. Player page: `docs/psnova/controls.md`.

## E. Picture and camera (one project: they share the camera and the HUD split)

**E1. Widescreen.** The F10 Widescreen row (Off, 21:9, 32:9, Window) is shared by every game and is disabled for
Nova. Make Nova's camera show more at the sides and keep the HUD at its own shape (edges or a 16:9 frame), as done for
Killzone. Any resolution at that shape works (2560x1080, 3440x1440, 5120x2160, 3840x1080, 5120x1440). A player with
an ultrawide offered to test. Size: about a week. Status: **done, waits for a test on a real ultra-wide monitor**
(`docs/psnova/widescreen.md`).

**E2. HUD size.** A setting to scale the HUD, built on E1's HUD split. References: the MHGU and MH4U recomps.
Status: **open** (after E1).

**E3. Field of view.** The FOV slider exists for Killzone and Unit 13 only (`RECOMP_GAME_OPTIONS`); Nova needs a camera
hook. Status: **open** (with E1).

**E4. More detail at a distance (LOD).** Find where Nova picks its level of detail and draw distance; add an option.
Status: **open**.

## F. Research only

**F1. DLC.** The runtime licenses every add-on. Setup now installs the add-on files too, from folders, the ZIP or DLC
PKGs (see `setup-dlc.md`). Status: **done in Setup** (branch `setup-dlc`, ships with 0.2.0 Beta); what each add-on adds in
the game is not yet listed.

**F2. Above 60 fps.** Studied 2026-11-30 (no code changed): the game's limiter divides 60 by the frame rate in whole
numbers, so values above 60 fail. Advice: driver frame generation first (no code), then a 120 Hz logic prototype behind
an environment switch (3-5 days), frame generation in the runtime only later (weeks). Status: **open**.

**Dropped: DLSS.** FSR 3.1 is already in the runtime and works on every GPU. Nova's native resolution is small, so
3x-4x rendering is cheap.

## G. Saves

**G1. Import a PS Vita save.** Players far into the game on a Vita want to keep their progress. Find the forms a
player can export (decrypted with their own tools), compare them with the recomp's save, and add an import that backs
up the current save first.
Status (2026-12-07): **built**, on `psnova` as e516ba4 (2026-12-07). F10 > Saves >
"Import a PS Vita save" takes a decrypted Vita export (VitaShell "Open decrypted", Vita Save Manager, Apollo; a folder
or a ZIP), checks it with the game's own header test (version 1.05 or older), lists the slots, backs up the current
save as "before Vita import", then copies `savedata0..2.bin`, `system.bin` and the slot files in. Encrypted copies
(straight from the memory card, Content Manager) are refused with an explanation; nothing is decrypted. The bytes are
the same as the recomp's save and hold no console or account id. 32/32 checks on a recomp save laid out as a Vita
export (folder, ZIP, Arabic folder name, and every refusal leaving the current save untouched). Not done: a real Vita
export, the page seen in a running game, a Setup button. A player's save offered for testing (`12736.zip`) turned out
to be an encrypted Content Manager backup (`savedata.psvimg`): it cannot be imported, and the import now refuses it
with a clear message (34/34 checks). Notes: `docs/psnova/save-import.md` .

## H. Ideas from the MHGURecomp port (2026-12-07)

A feature list of MHGURecomp (Monster Hunter Generations Ultimate) was compared with Nova. Nova already has: the F10
ImGui settings menu with settings.ini, anisotropic filtering, volume, F12 captures, pausing with the menu, save
backups, a signed updater, keyboard rebinding and mouse look. MHGU has no general HUD scale either (its HUD option is
re-anchoring for ultrawide, which is E1's approach) and no frame generation.

Candidates, none started:

- **H1. Keyboard prompts.** On keyboard and mouse, the game's button glyphs become key caps (MHGU redraws cells of the
  glyph atlases at upload). Same technique as D1's icons: small once D1 is in.
- **H2. Mods folder.** One folder per mod, files layered over the game's CPK files, with a load order in the menu.
  Nova's runtime already overlays language folders (`fs/lang`), so the file side is close. Medium.
- **H3. Cheats.** Toggle cheats from a file in the F10 menu, in a Vita cheat format. Code-changing cheats need the
  recompiled function to fall back. Medium to large.
- **H4. Small comforts.** Mute in background, stick deadzones in the menu, window size and position remembered,
  Alt+Enter fullscreen, a loading indicator. Check which exist first. Small each.
- **H5. Mouse pointer in the game's menus.** MHGU learns menu rows from HUD draws. Large.
- **H6. Discord Rich Presence.** The IPC client is generic; location and quest details need game structs. Small to
  medium.
- **H7. Picture extras.** MSAA, 16-bit targets against banding, HDR output. Medium each; HDR needs the game's grading
  pass.
- **H8. FSR for Nova.** The runtime's FSR 3.1 is on for Killzone only; Nova needs camera jitter and the scene/HUD split.
  Large, and with E1.
