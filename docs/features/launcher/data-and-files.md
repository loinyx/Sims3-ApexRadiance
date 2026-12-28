# Apex Launcher: data folders and files

Everything the launcher keeps for itself is in one folder of the player's, `%LOCALAPPDATA%\Apex Launcher`: settings,
the language, notes on mods, profiles, the gallery's albums, thumbnails, the session history and the logs. What it
installs in a game is recorded in that game's `Game\Bin\Apex Radiance backup\setup.json`, with restore points next to
it. Nothing it keeps for itself goes into the game folder or into Documents.

## Status

| | |
|---|---|
| Availability | `%LOCALAPPDATA%\Apex Launcher`: Released in 4.1.0 (Apex Radiance Setup 1.x used `%LOCALAPPDATA%\Apex Radiance Setup`); `profile-switch.json`, `mods-at-play.txt`, a cache copy per game, Documents bound to its Backups folder without its id file: Released in 4.3.5; `setup.json` `Sha256` and `PlayerCopies`: Released in 4.3.6 |
| Default | Created at first start |
| Menu | Settings > General > Logs (*Open log folder*) |
| Configuration | `APEX_LAUNCHER_LOCALAPPDATA` points a test run at another folder |
| Source | [`Paths.cs`](../../../installer/ApexSetup.Core/Paths.cs), [`LauncherSettings.cs`](../../../installer/ApexSetup.Core/LauncherSettings.cs), [`Engine.cs`](../../../installer/ApexSetup.Core/Engine.cs) (`Manifest`), [`RestorePoints.cs`](../../../installer/ApexSetup.Core/RestorePoints.cs) |

## The problem

A launcher that manages mods, saves and pictures keeps a lot of its own state. It must not mix it with the game's files,
lose it when the game is reinstalled, or read the wrong folder when it runs as administrator.

## How Apex Radiance solves it

`Paths.Data` is `%LOCALAPPDATA%\Apex Launcher`, with `%LOCALAPPDATA%` read from the player's shell folder (it stays the
player's when the administrator copy runs) or from `APEX_LAUNCHER_LOCALAPPDATA`. A damaged JSON file is kept as
`.corrupt` and a new one started. One held by another program for a moment is tried again. `settings.json` is read again
before it is written and only what changed in this window goes into it, so the player's window and the administrator one
keep each other's choices; a `gallery.json` that could not be read is not written over.

### `%LOCALAPPDATA%\Apex Launcher`

| File or folder | Holds | Page |
|---|---|---|
| `settings.json` | Launcher settings, ignored Health notices and conflicts, game options waiting for `Options.ini` | [Settings](settings.md#settings) |
| `save-experiences.json` | Each save's own experience, and the `Options.ini` values Play replaced until the game closes | [Saves and backups](saves-and-backups.md#a-saves-experience) |
| `language.txt` | The chosen language (absent: automatic) | [Languages](languages.md) |
| `games.txt` | The games the launcher knows | [Components](../installer.md) |
| `install-folder.txt` | A chosen install folder (absent: the default) | [Self-update](self-update.md) |
| `ApexLauncher.log` | The launcher's log: errors and each play session's start and end. Above 5 MB it moves to `ApexLauncher.1.log` (then `.2.log`) | [README](README.md#technical-reference) |
| `sessions.json` | The last 20 game sessions, with each session's name and the game's pid | [Bug reports](../bug-reports.md#sessions-and-logs-frameworkapex_sessioncpp-frameworkapex_logcpp-frameworkcrash_reportcpp) |
| `gallery.json`, `thumbs\` | Albums, favourites, captions, the Home picture, scrapbook looks; picture thumbnails | [Gallery](gallery.md) |
| `backups.json`, `save-stars.json`, `save-sizes.json` | Automatic backup choices, pictures kept by a clean, save size history | [Saves and backups](saves-and-backups.md) |
| `mod-notes.json`, `mod-pictures\` | Notes, tags, creator, kinds, page address and picture of each mod | [Mods](mods.md) |
| `mod-profiles.json` | Mod profiles | [Mods](mods.md#profiles) |
| `profile-switch.json` | A profile switch still moving mods: the profile and the mods to turn on and off, until every one is moved | [Mods](mods.md#profiles) |
| `mods-at-play.txt` | The mods as the last game started with them, for Send logs | [Health](health.md) |
| `mods-view.txt` | The Mods screen's view, sort and the last Play time | [Mods](mods.md) |
| `hunt.txt` | A running *Find a problem mod* and the mods that were on before it | [Mod tools](mod-tools.md) |
| `conflicts.json`, `hook-table.csv` | The conflict scan's cache; the native hook table | [Load order and conflicts](load-order-and-conflicts.md) |
| `game-keys.bin`, `game-names.bin` | The index of the game's own resource keys and names | [Mods](mods.md) |
| `release-notes\` | Release notes read from GitHub | [Settings](settings.md) |
| `logs\` | One log per merge, split, take out and put back | [Mod tools](mod-tools.md#merge) |
| `ops\` | Plans for the administrator copy, files handed from a second launcher | [Elevation](elevation.md) |
| `kits\` | The test kit in the game as the launcher shows it (`active.json`: counters, answer) and one folder per kit read; what a kit changed is in `Game\Bin\Apex Radiance backup\kit` | [Test kits](test-kits.md) |

### Other places

| Place | Holds |
|---|---|
| `%LOCALAPPDATA%\Programs\Apex Launcher\ApexLauncher.exe` | The installed launcher (or a chosen folder) |
| `%TEMP%\.net\ApexLauncher\<hash>\` | The libraries .NET unpacks the one-file launcher into. .NET puts back a missing one when the launcher starts; while it is open the launcher holds every library of that folder open for reading (`RuntimeFiles`), because disk cleaners and Storage Sense deleted the ones not loaded yet from a launcher left open for days, and installing an update then missed `System.IO.Compression.ZipFile`. A missing launcher library during an install or update says "A part of Apex Launcher is missing ... Close the launcher and open it again", not the antivirus |
| `Game\Bin\Apex Radiance backup\setup.json` | What the launcher installed in this game, the versions, the copy of `Options.ini`, the Sims 3 Modernization channel; for a package in Mods, its SHA-256 as placed (`Sha256`) and, by file name, the release's SHA-256 of a player's own copy used in place of the launcher's (`PlayerCopies`); both are left out when empty, so older files still load ([Components](../installer.md)) |
| `Game\Bin\Apex Radiance backup\*.bak` | Files a component replaced |
| `Game\Bin\Apex Radiance backup\restore\<time>\point.json` | Restore points, the newest 5 |
| `Game\Bin\Apex Radiance backup\game settings\` | The `Game\Bin` game settings files before the first change |
| `Backups\<game>\Game settings\` | `Options.ini` before the first change |
| `Backups\<game>\Mods turned off\` | Mods turned off |
| `Backups\<game>\Merges\` | The originals of each merge, with `merge.json` |
| `Backups\<game>\Saves kept\` | Saves kept out of the game (beside the game's Saves, in `Saves kept (Apex Launcher)`, when Backups is on another drive: a save folder moves whole) |
| `Backups\<game>\Save backups\` | Save backups (or a chosen folder) |
| `Backups\<game>\Game caches\` | Game caches moved aside, until a normal session of that game ([Mod tools](mod-tools.md#game-caches)) |
| `Backups\<game>\Kit leftovers\` | The player's original of a file a [test kit](test-kits.md) replaced, when its removal found the place gone or changed |
| `Documents\...\Save companions (Apex Launcher)\` | Mods' declarations of the data they keep for each save ([Saves and backups](saves-and-backups.md#mods-data-beside-a-save)) |
| `%ProgramData%\Apex Radiance Setup\` | Records that the launcher turned NVIDIA Smooth Motion or AMD Fluid Motion Frames on |
| `%TEMP%\ApexLauncher-update\` | A launcher update while it downloads |

`Backups` is `Documents\Apex Launcher\Backups`, or the folder chosen in Settings (`LauncherSettings.BackupsDir`); a launcher
with a data folder of its own (`APEX_LAUNCHER_LOCALAPPDATA`) keeps it in that folder. `<game>` is the game's Documents
folder name, with its parent's name when that is not `Electronic Arts`. At start the launcher moves what older versions kept
next to the game's folders (`Saves backups (Apex Launcher)`, `Saves kept (Apex Launcher)`, `Mods\Disabled (Apex Launcher)`,
`Merged (Apex Launcher)`, `Apex Radiance\game settings`, `%LOCALAPPDATA%\Apex Launcher\cache-backup`) file by file; a file
already there, or in use, stays and is still read where it is. The `Game\Bin` backup and the `.apex-backup` copies stay with
the game: the administrator copy writes them. Each game Documents folder holds an `Apex Launcher.id`; the
same id, with the folder's path, is in the Backups folder it owns, so a Documents folder renamed or swapped with another
keeps its own, and a copy of one gets a new id. A Documents folder whose id file is gone finds its Backups folder again
by the owner path written there; one whose id file can't be read is retried, gets only the Backups folder that names it
as owner, and with none the action stops and asks to try again, so it never opens a new empty folder or uses another
game's. A Backups folder whose own id can't be read is never claimed by another Documents folder. Settings' *Change* moves the whole folder (an empty folder picked, or the
usual one, as it is; another one gets an `Apex Launcher backups` folder of its own); a file in use puts everything back
and removes the folder made for it. Picking the folder it is in already does nothing, and no save backup is written while
it moves. The move holds the window as busy work, so closing it or a newer copy cannot stop it halfway; a stopped move
that cannot put every file back says how many and where, and files already in the new folder never go back to the old
one. The save backups' own folder (Saves, *Where and how*) moves its zips one by one, each checked where it lands: a
different zip of the same name already there goes to the Recycle Bin, and a copy still in use in the old folder is counted
and told (*Open old folder*).
What a move at start left in an older folder (save backups, saves kept, the first copy of `Options.ini`, mods turned off,
merges) is still read there. The administrator window and a dry run move nothing.

`Documents\...` is the game's own Documents folder, `Documents\Electronic Arts\<game folder>`, in the game's language
([architecture.md](../../architecture.md#53-config-file-apexradiancetoml)).

## Settings

None.

## Compatibility and interactions

- At first start the launcher moves Apex Radiance Setup's data folder here ([self-update](self-update.md)).
- The [uninstall](uninstall.md) deletes this folder, or all but its settings, albums and notes when they are kept; where
  the backups are (`backups.json`, the Backups folder in `settings.json`, a backup folder chosen inside it) always
  stays.

## Limitations

- The data folder is per Windows user; a second account on the same PC starts with its own settings and notes.

## Technical reference

Environment variables for test runs (they never change a normal start):

| Variable | Effect |
|---|---|
| `APEX_LAUNCHER_LOCALAPPDATA` | Another data folder, and with it another single-instance mutex and its own record of the driver settings turned on |
| `APEX_SETUP_DOCUMENTS` | A fake Documents folder |
| `APEX_SETUP_DRY_RUN=1` | Shows what the launcher finds and would change, writes nothing, never starts the game; also keeps the copy portable |
| `APEX_LAUNCHER_PORTABLE=1` | Runs as a portable copy |
| `APEX_LAUNCHER_LANG`, `APEX_LAUNCHER_THEME` | A language; `light` or `dark` |
| `APEX_LAUNCHER_NO_DETECT=1` | No automatic game detection; only games the launcher already knows or is given. No administrator window opens |
| `APEX_LAUNCHER_FAKE_UPDATE` | A fake newer launcher |
| `APEX_LAUNCHER_AUDIT`, `APEX_LAUNCHER_AUDIT_TOUR` | Layout checks and the tour of screens at several window sizes |
| `APEX_SETUP_FAKE_GPU`, `APEX_SETUP_FAKE_NV`, `APEX_SETUP_FAKE_AMD` | Stand-ins for the Vulkan driver, NVAPI and ADLX ([installer/README.md](../../../installer/README.md#build-and-test)) |
| `APEX_SETUP_PREVIEW_LATEST` | Treats the latest Apex Radiance release as the version given (for screenshots of the update screens) |

## Rejected approaches

None recorded.

## See also

- [Apex Launcher](README.md), [Uninstall](uninstall.md)
- [Validation](../../validation/installer.md)
