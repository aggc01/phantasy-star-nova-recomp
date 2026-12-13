# PSNova PC Overhaul (vendored)

Ships with 0.2.0 Beta (see `docs/psnova/pc-overhaul.md`).

* Source: https://github.com/caesarnothere/PSNova-PC-Overhaul, commit `94e0fa5` ("PSNova PC Overhaul Mod 0.1.0
  beta", 2026-12-10), by caesarnothere. Licence: GNU GPL version 2 (`LICENSE`).
* Copied unchanged, without `docs/media` (screenshots and GIFs only). Reviewed before it was added: no network
  access, downloads, encoded data or process launching beyond the compiler and the game.
* Not part of the normal build. `dev/psnova/pc_overhaul.py` builds a separate PC-controls client from it
  (`build/pc-overhaul/`). It applies `tools/build.py`'s patch recipe to a copy of this repository's engine and of
  your generated game code. The original installer (`install.ps1`, `tools/client.py`) targets a Setup-installed
  0.1.0 Beta 4 and is not used here.
* In the game, F10 > Controls > "Nova PC profile (preview)" turns the controls on. It is off by default (settings
  `nova_pc_profile`).
