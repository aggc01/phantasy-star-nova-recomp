# Phantasy Star Nova: roadmap

What is done, what comes next, and what is only an idea. Each item keeps its ID, so a report or a release note can
name it. Ideas and bug reports are welcome in the [issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).

## New in 0.2.0 Beta

- **D3. Controls as a PC game.** Keyboard and mouse with a mouse camera, Xbox and PlayStation layouts, a weapon wheel,
  the touch features on keys and buttons, the mouse in every menu, and PC key rebinding. Much of it adapted from
  caesarnothere's PSNova PC Overhaul ([controls](controls.md), [pc-overhaul.md](pc-overhaul.md)).
- **F2. Above 60 FPS.** 120, 144, 165, 240 and Unlimited in F10 → Display ([frame rate](frame-rate.md)).
- **B2. Sharp menus, HUD and text** at 2× and up ([ui-upscale.md](ui-upscale.md)).
- **E1. Widescreen** 21:9 and 32:9, with the HUD kept at the edges ([widescreen.md](widescreen.md)). Still to do: a test
  on a real ultra-wide monitor.
- **F1. Add-ons (DLC)** installed by Setup ([setup-dlc.md](setup-dlc.md)). Their quests show in Japanese in 0.2.0 Beta;
  the English text comes with the next release.
- Graphics presets in F10 → Graphics, picked for your PC on the first start.
- Fixed: a freeze of up to 80 seconds when the game loads certain shaders.
- Smoother frame pacing on Windows.

## Done in earlier betas

- **A1.** The crash after Alt+Tab (Beta 3).
- **A3.** AMD on Linux hanging in character creation (Beta 3).
- **B1.** Bloom off (Beta 3), then Bloom and Brightness sliders (Beta 4) ([bloom.md](bloom.md)).
- **B2.** A free English font that ships with the game, and any other font you choose (Beta 3).
- **D1.** Confirm with Cross, and Xbox button pictures (Beta 3).
- **D2.** Keys for the item slots (Beta 3).
- **G1.** Import a PS Vita save (Beta 3) ([save-import.md](save-import.md)).

## Done, in the next version

- **E2.** HUD size, on F10 > Display ([widescreen.md](widescreen.md)).
- **E3.** Field of view, on F10 > the game's page ([widescreen.md](widescreen.md)).
- **E4.** More detail at a distance: nothing to turn up was found. The engine can swap in simpler models far away, but the
  maps don't use it.

## Known problems being worked on

- **A2.** An outside frame limiter (the NVIDIA App, RivaTuner) could make the game crawl. A fix is in, waiting for a
  player with one to confirm it. The F10 frame rate is still the better way.
- **A4.** Stretched triangles on AMD cards: a fix is in since Beta 2, waiting for an AMD player to confirm it.
- Holding a direction in a menu scrolls too slowly.
- On a PC whose CPU is kept busy by other programs, the frame rate can fall to about 45.

## Next

- Controls: controller button rebinding, the "Cursor" controller layout, Start / Select pictures for Xbox, button
  marks inside tutorial text, Nintendo button pictures.
- Add-ons: a list of what each add-on adds.

## Ideas, not started

A mods folder, cheats from a file, Discord Rich Presence, picture extras (MSAA, fewer colour bands, HDR), FSR for
Nova, and small comforts (mute in the background, stick deadzones in the menu).

## Dropped

- **DLSS.** FSR 3.1 is already in the runtime and works on every GPU, and Nova's own resolution is small, so drawing at
  3× or 4× is cheap.
