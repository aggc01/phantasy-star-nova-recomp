# Add-ons (DLC) in Setup

Setup now installs your game's add-ons (DLC) along with the game. They are optional: without them you get the same game.

Keep them with your game files, and Setup finds them in and next to what you chose:

- an `addcont\PCSG00351` folder with one folder per add-on (`DITM000000000027`, `DQST000000000001` and so on), or those
  add-on folders on their own;
- add-on folders and add-on PKG files inside your game ZIP;
- add-on PKG files next to your game PKG.

Only *Phantasy Star Nova* (`PCSG00351`) add-ons are taken. An encrypted add-on needs its license: its
`sce_sys\package\work.bin`, or `<content ID>.rif` next to it. Setup's log says how many add-ons were installed.

Setup keeps them in `NovaData\Addons` and gives every build a copy, with their quests and items in English (the
next release; in 0.2.0 Beta they show in Japanese). Running Setup again, an update or a rollback keeps
them. To add more later, run Setup again with them next to your game files.
