# PSNova PC Overhaul (vendored)

Its controls are built into the game (see `docs/psnova/pc-overhaul.md`).

* Source: https://github.com/caesarnothere/PSNova-PC-Overhaul, commit `94e0fa5` ("PSNova PC Overhaul Mod 0.1.0
  beta", 2026-12-10), by caesarnothere. Licence: GNU GPL version 2 (`LICENSE`).
* Copied unchanged, without `docs/media` (screenshots and GIFs only) and `tools/` (the installer's client builder).
  Reviewed before it was added: no network access, downloads, encoded data or process launching beyond the compiler
  and the game.
* The game uses parts of it, adapted or copied with a credit line: `packs/PCSG00351/pcplay.c`, `wheel.c`,
  `key_icons.c`, `nova_menu.c`, `nova_layout.c`, `pcmenu.c`. The rest is kept as the source they came from; it is not
  built. The separate client that `dev/psnova/pc_overhaul.py` once built from it is retired (2026-12-13). The original
  installer (`install.ps1`) targets a Setup-installed 0.1.0 Beta 4 and is not used here.
