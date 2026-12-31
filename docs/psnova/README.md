# Phantasy Star Nova (PCSG00351)

*Phantasy Star Nova* (tri-Ace / SEGA, PS Vita, Japan, 2014) as a native Windows game. To install it, follow the
[main page](../../README.md) or the [release guide](../../dev/psnova/release/README.md).

## Where things stand

| Area | State |
| --- | --- |
| The game | Title, character creation, the story, missions, movies and saves all run. |
| English | Menus, dialogue, UI art and movie subtitles. Some lines and screens are still Japanese. From 0.3.5 Beta, Setup can add a translation made by others. |
| Frame rate | A steady 60 FPS on the PCs it was tested on. From 0.2.0 Beta, also 120, 144, 165, 240 and Unlimited; from 0.3.5 Beta, story scenes, hair and the sticks run right at them too. From 0.3.9 Beta, F1 shows a graph and how busy your PC is. |
| Picture | Up to 6× the Vita's resolution, Bloom and Brightness sliders. From 0.2.0 Beta: graphics presets picked for your PC, sharp menus and text, and widescreen. From 0.3.0 Beta: 4:3, HUD size and field of view. |
| Co-op | From 0.3.0 Beta, a first version: quests together over the network. Tried on one local network. From 0.3.6 Beta it should find more players over the internet, and from 0.3.8 Beta it's enough that everyone in a party reaches one of you; tell us how it goes. |
| Controls | Keyboard and mouse, Xbox, PlayStation and Nintendo controllers, every touch feature on a key and a button. From 0.3.9 Beta, the button pictures follow what you play with, and you can quit from the title screen. |
| Saves | The game's own saves, backups in the F10 menu, and import of a save from a real Vita. |
| Add-ons (DLC) | From 0.2.0 Beta, Setup installs them. From 0.3.0 Beta, their quests and items are in English. Not every add-on's story and costume has been seen in the game yet. |

Known problems are in the [issues](https://github.com/aggc01/phantasy-star-nova-recomp/issues). If something goes
wrong, save a support report from Setup (**Support report**) and attach it to an issue.

## Pages

Playing:

- [Controls](controls.md): keyboard and mouse, controllers, the weapon wheel, the mouse in menus.
- [PSNova PC Overhaul](pc-overhaul.md): what the controls took from caesarnothere's mod.
- [Frame rate](frame-rate.md): 60 FPS and above, and what to do if the game runs slow.
- [Bloom and Brightness](bloom.md): turning down the glow, and keeping the picture bright.
- [Sharp menus and text](ui-upscale.md) and [widescreen, 4:3, HUD size and field of view](widescreen.md).
- [Playing together](multiplayer.md): co-op, step by step (0.3.0 Beta).
- [The English localization](english.md): how Setup builds it, fan-translated copies, and fonts.
- [Save backups](save-backups.md) and [importing a PS Vita save](save-import.md).
- [Add-ons (DLC) in Setup](setup-dlc.md).

The plan: [roadmap.md](roadmap.md).

For developers: [build from source](../build-from-source.md), [bringing up a game](../developers.md),
[architecture](../architecture.md), and how Nova stores its text ([text-format.md](text-format.md)).
