# Phantasy Star Nova Recomp for Windows

**0.3.9 Beta**

Play the Japanese PS Vita release of *Phantasy Star Nova* on a Windows PC from your own game files. You extract this release, run one setup program, and point it at your copy of the game. Setup builds the game on your PC, applies the English localization and the graphics and performance enhancements, and creates **Phantasy Star Nova.exe**.

English is on by default and covers the menus, dialogue, UI art and movie subtitles that are implemented so far. Some lines and screens are still Japanese. To go back to the original Japanese game, open **F10 → Game → Language**, choose **Original**, and restart the game.

## Supported game versions

| What | Supported version |
| --- | --- |
| Game | *Phantasy Star Nova*, Japan, PS Vita. Title ID `PCSG00351`, content ID `JP0177-PCSG00351_00-NOVAAPPLICATION0` |
| Base game | version **1.00** |
| Update | version **1.05**, the official update for `PCSG00351` |
| Sony system software | PS Vita **3.74**, the file `PSVUPDAT.PUP` |
| Font | included: Noto Sans ExtraCondensed Medium (you can choose another) |

Other versions, other title IDs, and games that already carry a fan translation are not supported. Setup checks the original game archives, and it tells you if one has been changed. Use the unmodified base game and update.

## What you need

- 64-bit Windows 10 or 11 and a graphics driver with Vulkan support.
- **About 14 GB of free space** on the drive where you extract the release. Setup compiles the game on your PC, so it takes a while, and the first run is the longest.
- Your game, in **one of these layouts** (not a `.vpk`):
  - **Two PKG files**: the base-game package (version 1.00) and the official update package (version 1.05).
  - **One ZIP file** that holds both PKG files. Make it with Windows ("Send to > Compressed (zipped) folder"), 7-Zip or similar, with the default Store or Deflate compression and **no password**. Add-ons (DLC) in the ZIP are installed too (see below); other files are ignored.
  - **One ZIP file of extracted folders** (`app\PCSG00351` and `patch\PCSG00351`). Setup unpacks it into `NovaData` while it builds and deletes the copy afterwards, so it needs that much more free space. You can also extract it yourself and choose the folder that holds `app` and `patch`.
- Your game's **license**: the `work.bin` (or a `.rif`) for *Phantasy Star Nova*. Most PKG files do not carry one. If the base-game PKG already has a license inside it, setup uses that.
- **Vita system software 3.74** as `PSVUPDAT.PUP`. Setup uses it to prepare five system modules the game needs. [PlayStation's download page](https://www.playstation.com/en-us/support/hardware/psvita/system-software/) has it, and **Get it from Sony** in Setup opens that page.

The English font comes with the release: **Noto Sans ExtraCondensed Medium** (SIL Open Font License, in `localization\fonts`).

## Setup

1. **Extract** the whole release to a folder you can write to, such as `C:\Games\Phantasy Star Nova`. A short path is best: Windows can't open files whose whole path is too long. Do not run setup from inside the zip.
2. Open **Setup Phantasy Star Nova.exe**. It looks for your game files beside itself and in your Downloads folder.
3. If it did not find them all, click **Choose a folder…** and pick the folder they are in, or drop the files or the folder on the window. You don't have to say which file is which. The list shows what was found, and the line beside **Install** says what is still needed.
4. Click **Install**. You see the percent, the time left and the step it is on, and you can keep using your PC. If you click **Stop** or close the window, the next start goes on from the last finished step.
5. When it is ready, click **Play**, or open **Phantasy Star Nova.exe** from the release folder. Use that file from now on.

**Text font** (optional) is at the bottom of that page: the included Noto Sans, Segoe UI from your own Windows, or any `.ttf` or `.otf` file. Each font gets its own size, so the text fits the game's boxes. You can change it later from Setup's first page.

### Your game files

Setup tells the files apart by what is in them, not by their names. It needs exactly one *Phantasy Star Nova* base game 1.00 and one update 1.05; a different game, a different version or a damaged file is reported by name before anything is built. Your files are only read. A PKG inside a ZIP is unpacked to `NovaData\scratch` while it is imported and deleted right after, so the drive needs room for that (the 14 GB above covers it). Setup remembers in `NovaData\setup-inputs.json` where your files were, and says so when one is not in the same place any more. A support report never includes these paths.

**You don't have to keep the game files on your PC.** Once the game is installed, Setup can take the game and the firmware from the installed build. So an update, a new release extracted over the old folder, another English font and new add-ons work without them. Keep a copy somewhere all the same, such as an external drive. You need the files again to install into a new folder, or if the installed build's own copy of the game is damaged; Setup tells you when that is the case.

**Add-ons (DLC).** They are optional: without them you get the same game. If you have the game's add-ons, keep them with your game files and Setup installs them as well. It looks in and next to what you chose for the game and the update:

- an `addcont\PCSG00351` folder with one folder per add-on (`DITM000000000027`, `DQST000000000001` and so on), as in a dump;
- add-on folders on their own, next to or inside the game folder;
- add-on folders and add-on PKG files inside the game ZIP;
- add-on PKG files next to the game PKG.

Only add-ons that belong to *Phantasy Star Nova* (`PCSG00351`) are taken; anything else is skipped and named in the log. An encrypted add-on needs its license: its `sce_sys\package\work.bin`, or `<content ID>.rif` next to it. Setup decrypts each add-on into `NovaData\Addons` and gives every build a copy, with the add-ons' quests and items in English (`Original` in the F10 menu shows them in Japanese), and the log says how many were installed. Running Setup again, an update or going back to an earlier version keeps them. To add more later, open **Add-ons and game files** in Setup and choose them; that does not need your game files.

**Command line.** Setup also runs from a command prompt, which shows the same messages:

```
"Setup Phantasy Star Nova.exe" --game "D:\Nova\Phantasy Star Nova (Japan).pkg" --update "D:\Nova\Nova update 1.05.pkg" --license "D:\Nova\work.bin" --firmware "D:\Nova\PSVUPDAT.PUP"
"Setup Phantasy Star Nova.exe" --game "D:\Nova\Nova both packages.zip" --license "D:\Nova\work.bin" --firmware "D:\Nova\PSVUPDAT.PUP"
```

Add `--font "C:\path\to\font.ttf"` for another English font. `--add-translation`, `--languages` and `--language` do what the **Languages** page does (`--help` lists every option). An option you leave out is taken from your last setup when that file is still there (the update and license only together with the same game); add `--ignore-remembered` to use only what you type. If the game or the firmware is still missing then, Setup uses the installed build's. Extracted game folders (`--game` with `app\PCSG00351` and `patch\PCSG00351` inside, or a `--game` folder and an `--update` folder) still work from the command line, and a PKG can be mixed with a folder.

Windows or your antivirus may ask about the program you just built, because it was made on your PC and is not signed. Allow it. If the game does not start because a file went missing or was quarantined, restore or allow the file and run setup again. Setup rebuilds anything that is gone.

## Playing

The first launch is in English at 60 FPS, with graphics settings picked for your PC. It opens in full screen; **Alt+Enter** (or **F11**) switches to a window, which remembers its size and place. Press **F10** at any time to open the overlay, where you can change the controls, resolution, frame rate and language.

To leave, choose **QUIT GAME** on the title screen, or **End Game** in the main menu's System tab. Save first: the game does not save when you leave.

**Keyboard and mouse** (the **PC** layout; change any key in F10 → Controls → PC keys)

| Action | Key |
| --- | --- |
| Move | W A S D |
| Camera | the mouse |
| Weapon actions 1 / 2 | left / right mouse button (hold to charge) |
| Weapon actions 3 / 4 | Q / E |
| Jump / Dodge | Space / Left Shift |
| Talk, use | F |
| Lock on | middle mouse button |
| Item palette slots | 1 to 0; R the next page |
| Weapon wheel | hold Tab, point with the mouse, let go |
| Main menu | Esc |
| Recomp menu | F10 |

In menus the mouse points and clicks, the right button goes back, and the wheel scrolls. **Classic** in F10 → Controls is the layout of the earlier betas. Every key is in `docs\psnova\controls.md` in the source, or on the project page.

**Controller**: plug in an Xbox, PlayStation or Nintendo pad at any time. The default **Auto** input mode follows the device you used last, and so do the button pictures, so you can swap between controller and keyboard and mouse without changing a setting. If the controller disconnects, the game pauses. Plug it back in, or press any key to go on with the keyboard. In the **Recommended** layout, hold **LB** for the item palette and **RB** for the weapon wheel. **A / Cross** confirms and **B / Circle** goes back. If you installed the game before this release, yours stays as it was, the other way round, as in the original Japanese game (F10 → Controls → Confirm button swaps them).

**Messages** from the recomp are one short line at the left edge of the picture. **F10 → Display → Messages** keeps them up longer or turns them off.

**Character names** can be typed on the keyboard, or entered with the controller on the on-screen grid.

**Playing together** (a first version): turn on **F10 → Game → Play online**, type the same **Party code** as your friends, and start the game again. Then meet at the Multiplayer Counter in the ship's Multiplayer Room. Other players can see your online name and your computer's IP address. The steps are on the [multiplayer page](https://github.com/aggc01/phantasy-star-nova-recomp/blob/psnova/docs/psnova/multiplayer.md).

## Languages, and translations made by others

**Languages** in Setup sets the language the game starts in: this release's English, the original Japanese, or a translation you add. In the game you change it in **F10 → Game → Language**, and it applies at the next start.

To add a translation, such as [Arks-Layer's English patch](https://arks-layer.com/nova.php), download it from its makers. Then open **Languages**, choose the ZIP, folder or `.cpk` file as they packed it (extract a `.7z` or `.rar` first), and give it a name for the menu. Setup checks that it is made for this game. The original files and this release's English stay as they are, so you can switch between them, and **Remove** takes the translation out again. What a translation leaves out comes from this release's English if it is an English one, and stays Japanese if it is not. Updates, repairs and going back to an earlier version keep it.

No such translation comes with this release. For questions about one, ask the people who made it.

## Saves, settings and logs

Everything that is yours lives in **`NovaData\Player`** inside the release folder:

| What | Where |
| --- | --- |
| Saves | `NovaData\Player\savedata0` |
| Save backups and deleted saves | `NovaData\Player\save_backups`, `NovaData\Player\deleted_saves` |
| Settings | `NovaData\Player\settings.ini` |
| Graphics debug captures (F12, when **F10 → Help → Test keys** is on) | `NovaData\Player\captures` |
| Last two game logs | `NovaData\Player\session.log`, `NovaData\Player\session.prev.log` |
| What happened at each game start and exit | `NovaData\Player\launch.json`, `launch.prev.json` (no file paths in them) |
| Setup logs | `NovaData\installs\<build-id>\logs` |
| The latest setup attempt | `NovaData\setup-attempt.json` |
| Support reports you exported | `NovaData\Reports` |
| Downloaded updates (checked, then unpacked) | `NovaData\Updates` |
| Installed add-ons (DLC) | `NovaData\Addons` |
| Translations you added | `NovaData\Languages` |

Your game files are only read, never changed. The saves use the game's own save format. To move to another PC, copy the `NovaData\Player` folder.

## Resuming, updating and going back

Run **Setup Phantasy Star Nova.exe** again to resume an interrupted setup. Finished stages are skipped. Your saves and settings in `NovaData\Player` are kept, and your game files stay where you chose them.

**Updates inside the game folder.** When update checks are on in your release, Setup asks the update feed when it opens, and the game's launcher asks after you quit normally, **at most once a day** between them. Setup's first page then shows the new version, the download size and how long the build takes, and **See what's new** shows its notes, with pictures when it has them. Nothing is downloaded before you ask for it. How much is rebuilt depends on what changed:

| The update changes | Setup rebuilds | About |
| --- | --- | --- |
| English menus and dialogue | only the English text archive | a few minutes |
| English movie subtitles | only the English movie archive | a few minutes |
| The game's engine | the game program, from the game data already on your PC. The parts of the game's code that stay the same are kept | from one minute to about 20, depending on your PC and on how much changed |

Nothing is installed until you click **Update**, and the game has to be closed. The new build is made next to your working one and only switched on when it is complete and checked, so a stopped or failed update leaves the build you were playing untouched. **Check for updates** asks the feed again right away. With no connection the check fails quietly and the game starts as usual. Updates are signed: Setup checks the signature and every download's SHA-256 before it unpacks or runs anything, and ignores an older release than one it already took. Changes to Setup's own programs, the bundled Python or the build tools come only with a new release download: extract it over the old folder, open Setup and click **Update the game**. It does not need your game files if they are gone.

Setup keeps your **previous build** as well as the current one. If a new build misbehaves, close the game and choose **Go back to an earlier version** (choose it again to return). **Repair the game** checks every file of the installed build and makes only the damaged ones again. Your saves and settings are never touched. An update needs room for a second build on the release drive: Setup works out the figure (about 8 GB) and checks it before it downloads anything.

If update checks are off ("Update checks are off in this release"), the release you have does not point at a feed yet. Everything else works the same.

An update that only changes English text or movies rebuilds them with the font you chose (or the included one). If Setup cannot find a font you chose, it says so and leaves the installed game alone: choose it again, or the included one, under **Text font**, then update again. If your installed build was made by an early version of Setup, open **Add-ons and game files**, choose your game files and click **Install again** once; after that, updates and new releases reuse your build.

## If the game or setup has a problem: support reports

Click **Support report** on Setup's first page. The window also offers it when setup fails, even before the first successful install, and the game's launcher offers it when the game fails to start, crashes or closes abnormally (a normal quit stays quiet). Setup writes a ZIP to `NovaData\Reports` and shows where it is. **Nothing is sent anywhere**: you decide whether to share the file.

The report holds a readable summary (release and build numbers, Windows and graphics card, your graphics and input settings), what the latest setup attempt did and where it stopped, whether the game last ended normally, crashed or was interrupted, and short excerpts of the setup and game logs. It also says which build you can still play when an update failed. If you played online, it says who was found, linked and lost. Your user name, folder paths, the names of the files you chose, the internet addresses of you and your friends and any license values are replaced with markers such as `<path>`, and setup refuses to write a report that still contains them. It never holds saves, game files, packages, licenses, fonts, screenshots or memory dumps.

From a command prompt: `"Setup Phantasy Star Nova.exe" --export-report`.

## If setup stops

| Setup says | What to do |
| --- | --- |
| Only the base game was found | Choose the update PKG as well, or a ZIP that holds both packages. |
| The base game was not found | Choose the base-game PKG (version 1.00), or a ZIP that holds it. |
| A package is another game, an add-on, or reports another version | Use the Japanese base game 1.00 and update 1.05 for `PCSG00351`. The message names the file. |
| More than one package matches | Keep one base and one update. The message lists the files, including the names of the PKGs inside a ZIP. |
| A package is damaged or incomplete | Copy or download that file again. If it is inside a ZIP, make the ZIP again. |
| The ZIP is password protected, or uses a compression method setup cannot read | Make the ZIP again with Store or Deflate and no password. |
| The base package does not contain a game license | Choose your game's `work.bin` or `.rif`. |
| The license is for another game, or the wrong size | Choose the `work.bin` or `.rif` of *Phantasy Star Nova* (`PCSG00351`). |
| Importing a package failed | The package may be damaged, or the license may not belong to it. The message names the log. |
| A file differs from the supported game | Use the original, unmodified packages from your base game and update. |
| It cannot find the base game or the update in a folder (command line) | Choose the folder that contains `app\PCSG00351` and `patch\PCSG00351`, or choose the two folders separately. |
| Required files are missing or empty (folders) | Copy the listed files from your dump into the matching folder, then run setup again. |
| The firmware is not the supported file | Download `PSVUPDAT.PUP` for system software 3.74 from the PlayStation page above. |
| This folder's path is too long for Windows | Close Setup, move the whole release folder to a shorter place, such as `C:\Games\Phantasy Star Nova`, and open Setup there. |
| Not enough free space | Free up space on the release drive and run setup again. |
| The update needs more free space | An update makes a second build before it switches. Free up the space it names. Nothing was downloaded and your build is untouched. |
| Close Phantasy Star Nova, then try again | An update, a repair or going back only runs while the game is closed. |
| The update does not match the signed manifest, or its signature does not match | The download was damaged or changed. It was deleted and nothing was installed. Try again later; if it keeps happening, do not install it and send a support report. |
| The installed build was made before build records were kept | Open **Add-ons and game files**, choose your game files and click **Install again** once. After that, updates reuse your build. |
| Setup needs your game files for this | They are gone, and the installed build cannot be used instead (its files changed, or it was made by an early version of Setup). Open **Add-ons and game files**, choose the game, update, license and firmware, then click **Install again**. |
| The English text font was not found | Choose the font again, or the included one, under **Text font**, then update again. If the included font itself is missing, extract the release again. |
| A translation is not made for this game, or is a 7z or RAR file | Choose the file as its makers packed it for *Phantasy Star Nova* (`PCSG00351`). Extract a 7z or RAR first and choose the folder. |
| The new build is ready, but the game is running | Close the game and run setup again to switch to it. |
| A stage failed | The message says what to do. **Show details** shows the end of the log, and **Save a support report** makes a file you can share. |

## Credits and licenses

Most of the English text is [Arks-Layer](https://arks-layer.com)'s fan translation, nearly all of it word for word. This project added the messages it left in Japanese, the UI art, the movie subtitles and the add-ons. Thank you to everyone at Arks-Layer who worked on it.

The project license is in `engine\LICENSE`. Third-party software is listed in `engine\THIRD_PARTY.md`, and the toolchain and FFmpeg notices are in `engine\release\TOOLCHAIN.md`. The font's attribution is in `localization\fonts\ATTRIBUTION.md` and its license in `localization\fonts\OFL.txt`. *Phantasy Star Nova* is the property of its owners. This project does not include any game files.
