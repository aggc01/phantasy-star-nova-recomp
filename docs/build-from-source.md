# Build from source

Use this if you want to change the code or follow development between releases. To play, the
[Windows release](../README.md#download-and-play) is simpler.

In a source build your saves, settings and log are in `dump\decrypted\PCSG00351\recomp\` (`fs\savedata0`,
`settings.ini`, `session.log`).

You set up once, in six steps. It takes 40 minutes to an hour, most of it waiting while your PC builds the game. After
that you start the game with a double-click.

| Step | What it does | Time |
| --- | --- | --- |
| [1. Download the project](#1-download-the-project) | Gets the code and its Python packages | 2 min |
| [2. Install the build tools](#2-install-the-build-tools) | Downloads the compiler and libraries | 5–30 min |
| [3. Add the Vita system software](#3-add-the-vita-system-software) | Takes the modules the game needs from Sony's firmware file | 1 min |
| [4. The English font (optional)](#4-the-english-font-optional) | Only if you want a font other than the bundled one | 1 min |
| [5. Add your game](#5-add-your-game) | Builds the Windows game and its English | 30 min |
| [6. Play](#6-play) | | |

### Before you start

Get these ready. Everything else is downloaded for you.

- [ ] **A Windows PC:** Windows 10 or 11 (64-bit), a graphics card with an up-to-date driver, and about 12 GB of free
  disk space.
- [ ] **[Git for Windows](https://git-scm.com/download/win)** and
  **[Python 3.15](https://www.python.org/downloads/windows/)**, installed with their default options. On Python's page,
  choose the newest 3.15 release's **Windows installer (64-bit)**: the 32-bit and ARM64 versions can't install what
  setup needs. Python 3.12 to 3.14 work too. Versions newer than 3.15 don't work yet.
- [ ] **Your copy of the game:** *Phantasy Star Nova* for the Japanese PS Vita (`PCSG00351`), both the **1.00** game
  and the official **1.05** update. PKG files work, and so do the `app` and `patch` folders copied from a Vita.
- [ ] **Your game's licence file:** `work.bin` or a `.rif` file. In a game folder copied from a Vita it is in
  `sce_sys\package\`.
- [ ] **The Vita system software:** `PSVUPDAT.PUP` version 3.74, from
  [PlayStation's download page](https://www.playstation.com/en-us/support/hardware/psvita/system-software/).
- [ ] **For English:** nothing more. The font, Noto Sans ExtraCondensed Medium, is in the repository
  (`packs\PCSG00351\english\fonts\`, SIL Open Font License). You can use another font instead (step 4).

Other regions and versions don't work. A copy that already has a fan translation works: setup removes the fan
translation and puts this English in its place, with a few limits (see [English](psnova/english.md)).

> [!TIP]
> **Running the commands.** To open PowerShell in a folder, open the folder in File Explorer, click the address bar,
> type `powershell` and press Enter. Copy a whole code block, paste it into the window with Ctrl+V, and wait
> until the prompt comes back before the next one. Where a command says `C:\path\to\…`, put the path of your own file
> between the quotes. Dragging the file onto the PowerShell window types its path for you.

### 1. Download the project

Open PowerShell in the folder where you want the project, for example your Documents folder, and run the commands
below. The third one makes the project's own Python environment with Python 3.15. If you have an older one instead
(3.12 to 3.14), change its number, for example to `py -3.14`.

```powershell
git clone https://github.com/aggc01/phantasy-star-nova-recomp.git
cd phantasy-star-nova-recomp
py -3.15 -m venv .venv
.\.venv\Scripts\python.exe pipeline\check_python.py
```

**It worked if** the last line says `64-bit: ready`. If it says this Python can't be used, follow its
instructions before going on.

Then install the Python packages setup uses and make a `dump` folder:

```powershell
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
New-Item -ItemType Directory dump
```

**It worked if** the last line shows a new folder named `dump`. That folder holds your game library, the build and
your saves. Keep this PowerShell window open for steps 3 to 5.

### 2. Install the build tools

This step uses **Git Bash**, which came with Git. In File Explorer, open the new `phantasy-star-nova-recomp` folder,
right-click an empty spot and choose **Open Git Bash here** (on Windows 11 it is under **Show more options**). Run:

```bash
ATIV_WIN_TOOLCHAIN="$PWD/toolchain" bash runtime/platform/win/setup-toolchain.sh
```

It downloads about 280 MB into a `toolchain` folder inside the project, then unpacks the compiler and builds part of
FFmpeg. **That part shows nothing on screen for 5 to 30 minutes, depending on your PC.** It hasn't stopped: leave the
window open and let it finish. Each stage prints a line starting `==` when it begins.

**It worked if** the last line starts with `toolchain:` and doesn't say `MISSING`. You can close Git Bash now. If you
closed it early, run the same command again: it skips what's already downloaded.

### 3. Add the Vita system software

Back in PowerShell, with the path of your `PSVUPDAT.PUP`:

```powershell
.\.venv\Scripts\python.exe pipeline\vitarecomp.py firmware "C:\path\to\PSVUPDAT.PUP"
```

**It worked if** the last line starts with `firmware 3.74`.

### 4. The English font (optional)

The English is drawn with Noto Sans ExtraCondensed Medium, which comes with the project. Nothing to do here unless you
want another font:

- Any TrueType or OpenType font works. Each font gets its own size, and a menu line that would come out wider than the
  original layout's is drawn smaller, so the text fits the game's boxes. To use one later, run
  `vitarecomp localize PCSG00351 --font "C:\path\to\font.ttf"`.
- To see first how a font fits, after step 5: `.\.venv\Scripts\python.exe packs\PCSG00351\english\check_font.py
  "C:\path\to\font.ttf" dump\decrypted\PCSG00351`. It writes a report and preview pictures to a `font-check-…` folder.
- If you have Glenth Regular, the font the English layout was first made with, copy `glenthregular.ttf` into
  `packs\PCSG00351\english\fonts\`. It is then used instead of Noto. Git never uploads it.

### 5. Add your game

Run the first command with your base game and its licence file, then the second with the 1.05 update:

```powershell
.\.venv\Scripts\python.exe pipeline\vitarecomp.py add "C:\path\to\base-game.pkg" --license "C:\path\to\work.bin" --no-build
```

```powershell
.\.venv\Scripts\python.exe pipeline\vitarecomp.py add "C:\path\to\update-1.05.pkg"
```

The first takes a minute. The second builds the game (about 15 minutes), then the English (about 15 minutes), and
prints a lot as it goes. **It worked if** it ends with a line starting `English localization ready`. Without the
font, it ends with a message about the font instead, and the game is built in Japanese.

Your game files are only read, never changed.

<details>
<summary>Your game is in folders or a ZIP, not PKG files</summary>

Unpack a ZIP first. Then give the folders instead of the PKG files: the folder ending `app\PCSG00351` for the base
game, and the one ending `patch\PCSG00351` for the update.

</details>

<details>
<summary>Red text appears while it runs</summary>

PowerShell shows some of the tools' notes in red, for example one saying `sce_sys\about\right.suprx` is skipped. That
is expected. A step has worked if it ends without an error message.

</details>

<details>
<summary>You added the font later, or the English stopped</summary>

Build only the English (about 15 minutes):

```powershell
.\.venv\Scripts\python.exe pipeline\vitarecomp.py localize PCSG00351
```

</details>

### 6. Play

Double-click **`Play Phantasy Star Nova.bat`** in the project folder. The controls and the in-game menu are in the
[README](../README.md#controls).

If something went wrong, see [Troubleshooting](#troubleshooting-a-source-build).

<details>
<summary>Rebuilding after you change the code</summary>

Run `bash dev/psn_build_all.sh` from Git Bash. It runs the import, analyze, recompile and build stages again and
writes a log for each to `dev/psn-logs/`.

</details>

## Updating a source build

Get the new version into the same project folder, keeping your `dump` folder:

- **If you cloned with git:** run `git pull` in the project folder.
- **If you downloaded a ZIP:** unpack the new ZIP over your project folder and let it replace the files. Don't unpack
  it to a new folder: the `dump` folder in your current one holds your game, the build and your saves.

Then, in PowerShell in the project folder, run:

```powershell
.\.venv\Scripts\python.exe pipeline\vitarecomp.py update PCSG00351
```

It rebuilds only what the new version changed. Your game isn't imported again, and the English is rebuilt only when
the English files changed. Most updates take a few minutes; one that changes the recompiler takes longer, about as
long as the first build. Don't use step 5's `add` commands to update: they redo everything from the start.

## Troubleshooting a source build

| Problem | What to do |
| --- | --- |
| `no Windows toolchain at …` | Run step 2 again, and check that `toolchain\llvm-mingw` exists. |
| The firmware or the game went to `%LOCALAPPDATA%\ProjectNativ` | The `dump` folder was missing. Create it (step 1) and run steps 3 and 5 again. |
| `No suitable Python runtime found`, or `py` asks you to run `py install`, in step 1 | You don't have the Python the command names. If `py -0p` lists 3.12, 3.13 or 3.14, use that number (for example `py -3.14`). Otherwise install Python 3.15 (with Python's install manager: `py install 3.15`). Then run step 1 again from its `py` line. |
| `pip` fails in step 1: on `numpy`, with `Building wheel for capstone … did not run successfully`, or with `'cmake' is not recognized` | Your Python is newer than 3.15, 32-bit or ARM64. Install Python 3.15 with the **Windows installer (64-bit)** if you don't have it, delete the `.venv` folder and run step 1 again from its `py -3.15` line. `py -0p` lists the Pythons you have: a 32-bit one shows `-32`. |
| `Python not found` when starting the game | Create `.venv` as in step 1. |
| The update is refused or asks for a licence | Add the base game first (step 5), with its `work.bin` or `.rif`. |
| `English localization: The English font was not found` | Restore `NotoSans-ExtraCondensedMedium.ttf` in `packs\PCSG00351\english\fonts\` (`git checkout -- packs`), or pass another font with `--font` (step 4). |
| `English localization: this copy carries a fan translation` | Expected with a fan-translated copy: the fan translation is removed and this English applied, with the limits the message lists. For the full result, add an unmodified copy (step 5). |
| `… is not the original Japanese base game archive` | The base game itself is modified. Add an unmodified copy (step 5). |
| The game is in Japanese after setup | Check the end of step 5's output for a line starting `English localization`, which says what stopped it. |
| A stage fails during the build | Read its log in `dev/psn-logs/`, or the command's output. Most failures name the file or setting at fault. |
| Black screen or crash at start | Update your GPU driver. Check `session.log` for the last lines before the problem. |
