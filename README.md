# Phantasy Star Nova Recomp

![Phantasy Star Nova Recomp 0.3.9 Beta](docs/media/0.3.9/00-banner.jpg)

*Phantasy Star Nova* (PS Vita, Japan, 2014) as a native Windows game, with an English translation.

It is not an emulator. Your PC translates the game's code to C once and builds a normal Windows program from it. You
bring your own copy of the game; nothing from the game is in this repository.

## Features

- The full game: title screen, gameplay, movies and saves.
- English menus, dialogue, UI art and movie subtitles.
- Up to 6× the Vita's resolution, 60 FPS and above, widescreen and 4:3.
- Co-op quests over the network (a first version).
- Keyboard and mouse as a PC game, or an Xbox or PlayStation controller.
- An in-game menu (**F10**) for graphics, controls, language and saves.
- Save backups, and import of a save from a real Vita.

## Status

**0.3.9 Beta.** Tested on Windows 11 with NVIDIA cards. Known problems are in the
[issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).

New in 0.3.9 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.9)):

- Much faster installs and updates: a first install takes about 10 minutes on a recent PC, and an update keeps the parts of the
  game that didn't change.
- It starts and ends like a PC game: full screen, your own keys or your controller's buttons on the title screen, the mouse there
  too, and **QUIT GAME**.
- A new F1 panel: a large frame rate, a graph, and how busy your graphics card, processor and memory are.
- Messages over the game are one short line instead of a box, and you can turn them off.
- The game has its own icon.
- Fixed: installs that stopped in a folder with a long path, or on a Russian, Greek or Thai Windows.

New in 0.3.8 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.8)):

- Fixed in co-op: a third player no longer drops out when two of you can't reach each other, and F10 no longer takes you out of
  your party.
- Fixed on AMD cards with a 4K screen: Fullscreen opens the same way as Borderless, so it should no longer freeze.

New in 0.3.7 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.7)):

- Fixed on ultra-wide screens: the markers over places, enemies and targets no longer slide away when you turn the camera.
- Fixed with the PC keys: Quick Weapon Switch uses the right attack from the back palette (Q and E).
- Fixed with keyboard and mouse: the camera follows the mouse right away when your character sits down.

New in 0.3.6 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.6)):

- Fixed: a loading screen that never ended on PCs with few processor threads.
- Co-op over the internet should find more players, F10 says what stands in the way, and there are two new settings: Open a port
  and Friend's address.
- F10 works fully with a controller.
- Fixed with the PC keys: standing still while attacking, and an aim camera that lagged behind the mouse.
- Fixed: a window mode that shows no picture no longer comes back at the next start.
- Every crew member has an English name, so the passwords at the Cold Sleep Counter show who you woke.

New in 0.3.5 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.5)):

- A new Setup window: it finds your game files by itself, shows what is new with pictures, and is made for light and dark mode.
- Add a translation you downloaded, such as Arks-Layer's English patch, and switch between them in F10.
- Updates no longer need your game files.
- Fixed above 60 FPS: story scenes that stood still, slow heads, wild hair, and sticks that jumped.
- Fixed: a menu press that moved two rows, the item palette's bottom row, and a HUD that changed its size, or on a wide screen its place, while a
  message was up.

New in 0.3.0 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.3.0)):

- Co-op, a first version: play quests together over the network. Off until you turn it on
  ([how to play together](docs/psnova/multiplayer.md)).
- Faster on NVIDIA cards at high resolutions, and less work for the processor on every PC.
- 4:3 screens, a smaller HUD, and your own field of view. 21:9 and 32:9 show more of the world, with nothing stretched.
- Setup shows its progress and about how long is left, repairs a damaged build, and puts the add-ons (DLC) in English.
- Fixed: dialogue choices with the mouse and keyboard, the costume colour editor's keys, the item slots' key names on
  wide screens, memory growing while the game is minimized, and safer saves.

New in 0.2.0 Beta ([with pictures](https://github.com/aggc01/phantasy-star-nova-recomp/releases/tag/v0.2.0)):

- PC controls: a mouse camera, weapon actions on the mouse, your keys on screen, a weapon wheel, the mouse in every
  menu, and your own keys. Xbox and PlayStation controllers get a Recommended layout. Much of it comes from
  caesarnothere's PSNova PC Overhaul.
- 120, 144, 165, 240 and Unlimited FPS, and widescreen.
- Sharp menus, HUD and text at 2× and up.
- Graphics presets, picked for your PC at the first start, and a new F10 menu.
- Setup installs the game's add-ons (DLC).
- Fixed: a freeze of up to 80 seconds when the game loaded certain shaders.

New in Beta 4:

- Bloom is a strength from 0 to 100%, and a Brightness slider makes up for less bloom.
- The item cursor has its own button (the mouse wheel, G or L3), so the right mouse button and LT only lock on. F10 >
  Controls > Item cursor > With L brings back the Vita's way.
- Setup remembers your game files, and takes a ZIP of extracted game folders.
- Smoother logos and movies, no frame drops with programs running in the background, and far less memory while Setup
  builds.

New in Beta 3:

- The English font comes with the download, and you can choose any other font.
- Confirm with Cross, Xbox button pictures, and keys for the item slots.
- A switch to turn off bloom (the glow).
- Import a PS Vita save.
- Fixed: a crash when you switch away from the game (Alt+Tab).

## Download and play

**[Download the latest release](https://github.com/aggc01/phantasy-star-nova-recomp/releases/latest)** (about 260 MB;
you need 14 GB of free space).

You need:

- *Phantasy Star Nova* for the Japanese PS Vita (`PCSG00351`): the **1.00** game and the **1.05** update, as PKG
  files or one ZIP.
- Your licence file: `work.bin` or a `.rif`.
- The Vita system software **3.74** (`PSVUPDAT.PUP`) from
  [PlayStation's site](https://www.playstation.com/en-us/support/hardware/psvita/system-software/).

Then:

1. Extract the ZIP to a folder such as `C:\Games\Phantasy Star Nova`.
2. Open **Setup Phantasy Star Nova.exe** and choose the folder your files are in, or drop them on the window.
3. Click **Install**. It takes about 10 minutes on a recent PC, up to 30 on an older one.
4. Click **Play**. Later, open **Phantasy Star Nova.exe**.

Windows may warn you because the programs aren't signed. Your saves and settings are in `NovaData\Player`.

**Updates** appear on Setup's first page, with what is new in them. They are signed, and **Go back to an earlier
version** returns to your previous build. They use the installed game, so you don't have to keep your game files on
the PC (a backup elsewhere is still wise).

More help: the [release guide](dev/psnova/release/README.md) (it is also `README.md` in the download).

## Controls

| Action | Keyboard and mouse (PC layout) | Controller (Recommended) |
| --- | --- | --- |
| Move / camera | W A S D / the mouse | left / right stick |
| Weapon actions | left / right mouse button, Q / E | X / Y (RT switches the palette) |
| Jump / dodge | Space / Left Shift | A / B |
| Lock on | middle mouse button | LT |
| Item palette | 1 to 0, R the next page | hold LB |
| Weapon wheel | hold Tab | hold RB |
| Talk, use | F | the game's confirm button |
| Main menu / recomp menu | Esc / F10 | Menu / Guide |
| Full screen or window | Alt+Enter or F11 | |

Every key and button is on the [controls page](docs/psnova/controls.md) (the game's own Button Settings can move
the controller's face buttons). Change them in **F10 → Controls**, where you
can also pick the earlier **Classic** layouts and choose whether A / Cross or B / Circle confirms. **QUIT GAME** on the
title screen and **End Game** in the main menu take you back to the desktop.

## Documentation

- [Build from source](docs/build-from-source.md): for changing the code.
- [The English localization](docs/psnova/english.md): how it is built, and fan-translated copies.
- [Phantasy Star Nova pages](docs/psnova/README.md): where things stand, the player pages and the
  [roadmap](docs/psnova/roadmap.md).
- [Architecture](docs/architecture.md): how the recompiler and runtime work.

## Licence and credits

GPL version 2 or later: see [LICENSE](LICENSE). Third-party code keeps its own licence
([THIRD_PARTY.md](THIRD_PARTY.md)). This repository contains no Sony or game code.

- The engine began as [Project Nativ](https://github.com/TheLostPantheon/nativ) by TheLostPantheon (GPL version 2 or later).
- Most of the English text is [Arks-Layer](https://arks-layer.com)'s fan translation, nearly all of it word for word.
  This project added the messages it left in Japanese, the UI art, the movie subtitles and the add-ons
  ([details](docs/psnova/english.md#whose-translation-it-is)).
- Fonts: Noto Sans ExtraCondensed Medium and Noto Sans Medium by the Noto Project Authors (SIL Open Font License).
- Movie subtitles are encoded with [FFmpeg](https://ffmpeg.org/) (Gyan Doshi's Windows build).

**Forks, reuse and launchers.** You're welcome to fork this project, reuse any part of it under the GPL, or list or
bundle it in a launcher or catalog such as Recomp Launcher or Decomp Buddy. If you do, please credit
*Phantasy Star Nova Recomp* by aggc01 with a link to [this repository](https://github.com/aggc01/phantasy-star-nova-recomp),
and keep the credits above.
