# Phantasy Star Nova Recomp

*Phantasy Star Nova* (PS Vita, Japan, 2014) as a native Windows game, with an English translation.

It is not an emulator. Your PC translates the game's code to C once and builds a normal Windows program from it. You
bring your own copy of the game; nothing from the game is in this repository. Based on
[Project Nativ](https://github.com/TheLostPantheon/nativ).

## Features

- The full game: title screen, gameplay, movies and saves.
- English menus, dialogue, UI art and movie subtitles.
- Up to 6× the Vita's resolution, and 60 FPS.
- Keyboard and mouse, or an Xbox-style controller.
- An in-game menu (**F10**) for graphics, controls, language and saves.
- Save backups, and import of a save from a real Vita.

## Status

**0.1.0 Beta 4.** Tested on Windows 11 with NVIDIA cards. Known problems are in the
[issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).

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

**[Download the latest release](https://github.com/aggc01/phantasy-star-nova-recomp/releases/latest)** (about 255 MB;
you need 14 GB of free space).

You need:

- *Phantasy Star Nova* for the Japanese PS Vita (`PCSG00351`): the **1.00** game and the **1.05** update, as PKG
  files or one ZIP.
- Your licence file: `work.bin` or a `.rif`.
- The Vita system software **3.74** (`PSVUPDAT.PUP`) from
  [PlayStation's site](https://www.playstation.com/en-us/support/hardware/psvita/system-software/).

Then:

1. Extract the ZIP to a folder such as `C:\Games\Phantasy Star Nova`.
2. Open **Setup Phantasy Star Nova.exe** and choose your files.
3. Click **Build and install**. It takes about 30 minutes.
4. Click **Play**. Later, open **Phantasy Star Nova.exe**.

Windows may warn you because the programs aren't signed. Your saves and settings are in `NovaData\Player`.

**Updates** appear in Setup's **Updates** panel. They are signed, and **Roll back** returns to your previous build.

More help: the [release guide](dev/psnova/release/README.md) (it is also `README.md` in the download).

## Controls

| Action | Keyboard and mouse | Controller |
| --- | --- | --- |
| Move | W A S D | Left stick |
| Camera | Mouse | Right stick |
| Confirm / Back | C / Space | B / A |
| Square / Triangle | F / E | X / Y |
| L / R | Q / R, or the mouse buttons | LB / RB |
| D-pad | Arrow keys | D-pad |
| Start / Select | Enter / Tab | Menu / View |
| Item slots | 1 to 0 | |
| In-game menu | F10 | |

Change them in **F10 → Controls**, where you can also make Cross confirm.

## Documentation

- [Build from source](docs/build-from-source.md): for changing the code.
- [The English localization](docs/psnova/english.md): how it is built, and fan-translated copies.
- [Nova notes](docs/psnova/README.md): current state, investigations and the [roadmap](docs/psnova/roadmap.md).
- [Architecture](docs/architecture.md): how the recompiler and runtime work.

## Licence and credits

GPL version 2 or later, like Project Nativ: see [LICENSE](LICENSE). Third-party code keeps its own licence
([THIRD_PARTY.md](THIRD_PARTY.md)). This repository contains no Sony or game code.

- Built on [Project Nativ](https://github.com/TheLostPantheon/nativ) ([support it on Ko-fi](https://ko-fi.com/kingtorro)).
- The English text started from Arks-Layer's fan translation and was revised and extended here.
- Font: Noto Sans ExtraCondensed Medium by the Noto Project Authors (SIL Open Font License). The layout was first made
  with Glenth Regular by OWPictures.
- Movie subtitles are encoded with [FFmpeg](https://ffmpeg.org/) (Gyan Doshi's Windows build).
