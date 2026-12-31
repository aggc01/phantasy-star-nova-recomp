# Phantasy Star Nova: roadmap

What is done, what comes next, and what is only an idea. Each item keeps its ID, so a report or a release note can
name it. Ideas and bug reports are welcome in the [issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues).

## New in 0.3.9 Beta

- **Shorter installs and updates.** Setup does several steps at the same time, and an update compiles only what changed.
- **Controls.** The button pictures follow what you play with: your keys, or an Xbox, PlayStation or Nintendo controller
  ([controls.md](controls.md)).
- A start and an end like a PC game: full screen on new installs, the mouse on the title screen, QUIT GAME, Alt+Enter, a window
  that remembers its place, and a pause when the controller disconnects.
- A new F1 panel ([frame-rate.md](frame-rate.md)), and quieter messages over the game (F10 → Display → Messages).
- The game's own icon, taken from your copy of the game.
- Fixed: installs in a folder with a long path, and on a Russian, Greek or Thai Windows.

## New in 0.3.8 Beta

- **Co-op** with three or four players: it's enough that everyone reaches one of you, whose PC passes the rest on. The game runs on
  behind F10 while you play together ([multiplayer.md](multiplayer.md)).
- Fullscreen on AMD cards opens the way Borderless does.
- The support report has a page about playing together, and internet addresses are taken out of it.

## New in 0.3.7 Beta

- **E1.** On 21:9, 32:9 and 4:3 screens the markers over places, enemies and targets stay on them as the camera turns
  ([widescreen.md](widescreen.md)).
- PC keys: Quick Weapon Switch, and a normal attack that is only on the back palette, work from Q and E as they do with a
  controller ([controls.md](controls.md)).
- PC keys: the mouse keeps the camera when your character sits down, without a wait of about two seconds.

## New in 0.3.6 Beta

- A loading screen that never ended on PCs with four processor threads: the cause is found and fixed. Two players who
  had it say it's gone.
- **Co-op** over the internet: a forwarded port is used, a party code can be changed while you play, and F10 → Game says what
  stands in the way. New there: Open a port and Friend's address ([multiplayer.md](multiplayer.md)).
- F10 with a controller: every row can be reached.
- PC keys: you can move while you attack, and the aim camera keeps up with the mouse ([controls.md](controls.md)).
- Older graphics cards start at the Medium preset.
- Every crew member has an English name. A password at the Cold Sleep Counter gave the right one, with a name in Japanese.

## New in 0.3.5 Beta

- A new Setup window, with patch notes in pictures.
- **Languages** in Setup: add a translation made by others ([english.md](english.md#adding-a-translation-made-by-others)).
- An update or a new release no longer needs your game files.
- **F2. Above 60 FPS:** story scenes no longer stand still, and heads, camera pans, hair and the sticks run as they do at 60
  ([frame-rate.md](frame-rate.md)).
- **E1, E2.** The HUD keeps its size, and its place at the edges of a wide screen, while a message or a menu panel is up.
- Fixed: a menu press that moved two rows, and the item palette's bottom row.

## New in 0.3.0 Beta

- **Co-op**, a first version: quests together over the network ([multiplayer.md](multiplayer.md)). Still to do: a test over
  the internet.
- **E1. 4:3** in F10 → Display, and 21:9 and 32:9 without stretching ([widescreen.md](widescreen.md)).
- **E2.** HUD size, on F10 → Display ([widescreen.md](widescreen.md)).
- **E3.** Field of view, on F10 → Game ([widescreen.md](widescreen.md)).
- **E4.** More detail at a distance: nothing to turn up was found. The engine can swap in simpler models far away, but the
  maps don't use it.
- **F1.** The add-ons' (DLC) quests and items in English ([setup-dlc.md](setup-dlc.md)).
- Setup shows its progress and repairs a damaged build.
- Less work for NVIDIA cards at high resolutions, and for the processor on every PC.

## Done in 0.2.0 Beta

- **D3. Controls as a PC game.** Keyboard and mouse with a mouse camera, Xbox and PlayStation layouts, a weapon wheel,
  the touch features on keys and buttons, the mouse in every menu, and PC key rebinding. Much of it adapted from
  caesarnothere's PSNova PC Overhaul ([controls](controls.md), [pc-overhaul.md](pc-overhaul.md)).
- **F2. Above 60 FPS.** 120, 144, 165, 240 and Unlimited in F10 → Display ([frame rate](frame-rate.md)).
- **B2. Sharp menus, HUD and text** at 2× and up ([ui-upscale.md](ui-upscale.md)).
- **E1. Widescreen** 21:9 and 32:9, with the HUD kept at the edges ([widescreen.md](widescreen.md)). Still to do: a test
  on a real ultra-wide monitor.
- **F1. Add-ons (DLC)** installed by Setup ([setup-dlc.md](setup-dlc.md)).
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

## Known problems being worked on

- **A2.** An outside frame limiter (the NVIDIA App, RivaTuner) could make the game crawl. A fix is in, waiting for a
  player with one to confirm it. The F10 frame rate is still the better way.
- **A4.** Stretched triangles on AMD cards: a fix is in since Beta 2, waiting for an AMD player to confirm it.
- Fullscreen on AMD cards with a 4K screen could freeze the game. Since 0.3.8 Beta it opens the way Borderless does there, which
  an AMD player says works; waiting for them to try Fullscreen itself.
- Co-op between two networks that both hide their players (most mobile internet, some providers) needs a VPN
  ([multiplayer.md](multiplayer.md#if-you-dont-find-each-other)).
- A frame rate that drops near the end of a mission and stays low, for one player. Not seen here yet.
- **E1.** On an ultra-wide screen the bottom left of the HUD looks stretched for one player. It has the same shape as at 16:9 here,
  so a screenshot would help.
- On a PC whose CPU is kept busy by other programs, the frame rate can fall to about 45.

## Next

- Controls: controller button rebinding, the "Cursor" controller layout, tutorials and tips that name your own keys and
  buttons.
- Add-ons: a list of what each add-on adds.

## Ideas, not started

A mods folder, cheats from a file, Discord Rich Presence, picture extras (MSAA, fewer colour bands, HDR), FSR for
Nova, and small comforts (mute in the background, stick deadzones in the menu).

## Dropped

- **DLSS.** FSR 3.1 is already in the runtime and works on every GPU, and Nova's own resolution is small, so drawing at
  3× or 4× is cheap.
