# Apex Launcher: saves and backups

The Saves screen lists the game's saves with their household photo, world, size and backups, and the saves the player
kept out of the game or that are gone from it, and *Game caches*, the caches the game makes again by itself for every
save. Each save can be renamed, duplicated, kept out of the game, deleted to
the Recycle Bin and cleaned of the pictures and memories that make it large. Backups are zips of a save's folder, made
on request or automatically when the game closes, before Play or once a day; each can be restored over the save or
opened as another one, named, pinned, checked, exported and imported. Every change that moves a save offers Undo.

## Status

| | |
|---|---|
| Availability | Saves with their household photo and a backup: Released in 4.1.0; cleaning, rename, duplicate, kept-out and gone saves, automatic backups, restore, import and export: Released in 4.1.1; Game caches, the Clean panel's parts as rows, copies of a save inside it: Released in 4.1.3; a save's own experience and one Backups folder: Released in 4.2.0; safe cleaning defaults and a before-clean zip that covers every changed file, backups kept through a moved Documents folder, a lost id file, clock changes and failed restores, kept-out saves put back by the uninstall: Released in 4.3.5; saves changed outside shown by themselves: Released in 4.3.7 |
| Default | Automatic backups off |
| Menu | Saves |
| Configuration | `backups.json`, `save-stars.json`, `save-sizes.json`, `save-experiences.json` ([data files](data-and-files.md)) |
| Source | [`MainWindow.Saves.cs`](../../../installer/ApexSetup/MainWindow.Saves.cs), [`MainWindow.SaveDialogs.cs`](../../../installer/ApexSetup/MainWindow.SaveDialogs.cs), [`MainWindow.SaveBackups.cs`](../../../installer/ApexSetup/MainWindow.SaveBackups.cs), [`Saves.cs`](../../../installer/ApexSetup.Core/Saves.cs), [`SaveInfo.cs`](../../../installer/ApexSetup.Core/SaveInfo.cs), [`SaveHealth.cs`](../../../installer/ApexSetup.Core/SaveHealth.cs), [`SaveClean.cs`](../../../installer/ApexSetup.Core/SaveClean.cs), [`SaveContents.cs`](../../../installer/ApexSetup.Core/SaveContents.cs), [`SaveCopies.cs`](../../../installer/ApexSetup.Core/SaveCopies.cs), [`SaveBackups.cs`](../../../installer/ApexSetup.Core/SaveBackups.cs), [`MainWindow.SaveExperience.cs`](../../../installer/ApexSetup/MainWindow.SaveExperience.cs), [`SaveExperiences.cs`](../../../installer/ApexSetup.Core/SaveExperiences.cs), [`Backups.cs`](../../../installer/ApexSetup.Core/Backups.cs) |

## The problem

A Sims 3 save is a folder that grows with every portrait, thumbnail and memory the game keeps, and the game keeps only
one `.backup` of it. A save broken by a mod or a crash has no older copy, and renaming or copying a save by hand easily
leaves the game's files out of step.

## How Apex Radiance solves it

### Saves

- **The list** (`Saves.List`): every `*.sims3` folder in `Documents\...\Saves`, newest first ("last played" is the
  newest file in it, `.backup` and `.tmp` files left out). The side list groups them as *In the game*, *Kept out of the
  game* and *Gone from the game*, under a *Backups* group (*All backups*, *Automatic* on or off) and a search. A save
  the game writes or a folder copied in from outside shows by itself, like on the Mods screen
  ([Mods](mods.md#the-list)).
- **Details** (`SaveInfo.Read`): world, household and description from the save's `Meta.data`, the household photo
  (resource type `0x6B6D837E`), last played, size, backups and the last backup.
- **Save health** (`SaveHealth`): a save over 300 MB, one that grew by more than half in 30 days, one without a backup
  for 14 days, or one missing its world file or `Meta.data`, is listed in Health's Saves tile; not while the game
  runs. A world or package file whose index lies past its end counts as cut short. Sizes are kept in
  `save-sizes.json`. `1a5tf1l3.dat` is read shared, so the game can still write or rename it.
- **Menu:** *Open folder*, *Duplicate save* (the next free name, checked file by file), *Rename save* (the folder, its
  `.backup`, its backups, stars, size history and gallery household move with it; names past 259 characters in the
  path are refused), *Keep out of the game* (moved to `Saves kept (Apex Launcher)` next to Saves, back with *Put back in
  the game*), *Move to the Recycle Bin* (backups stay). A save gone from the game comes back from its newest zip or from
  the game's `.backup` (*Bring back*), or is deleted with what is left of it.
- **A save left only as its `.backup`.** A `.sims3.backup` whose save folder a crash left empty is listed as lost, with
  *Bring back* as its main button, which recycles the empty folder. A folder that can't be read for a moment is not
  taken for empty: it is not offered for rescue, and Rescue leaves it.
- **Names.** A save imported, opened beside another one, duplicated or renamed takes the next free name, also beside a
  save kept out of the game, so two saves never share backups, stars or mods' data. Keeping out or putting back under a
  free name copies the experience and leaves the Gallery's household with the save that has the name.
- Deleting a save, or a save kept out of the game, on a drive without a Recycle Bin says it can't be brought back.
  Windows' question before a delete for good belongs to the launcher's window. Errors from the Saves menus show on
  Saves and the list is read again; saves that could not be read are read again when the screen is built.
- Every change is refused while the game runs: "Close The Sims 3 to clean, back up or restore your saves."

### Cleaning

`SaveClean` removes, by the player's choice, each part on its own row with its size (*Empty* and its switch off when
there is nothing to take): *Sim portraits* (made again for Sims in town; others, such as the family tree's, may stay
blank), *Lot and household thumbnails*, *Repeated memories* (one Sim keeps each picture; the other Sims' copies of
that memory show none), *All memories* and *Selfies, cards and photo booth* (only the pictures the player chose to keep
stay), and *Copies of the save inside it* (the save's own folder again inside it, `X.sims3\X.sims3`, which the game
does not read; it goes to the Recycle Bin, and a folder of another name, which may be the player's own copy, stays).
Only *Lot and household thumbnails* is chosen at first, since the game is known to make them again. *All memories* and
*Selfies, cards and photo booth* stay chosen for one save only and are never part of *Clean several*. *Unused space* in the files is always reclaimed. Game data, lot textures, the save's own household picture and starred pictures (*Choose the pictures that stay*,
`save-stars.json`) are never removed. It rewrites the world `.nhd` files and `TravelDB.package`; a package with a part
it does not know refuses the whole save. The plan is exact to the byte before anything is written, and a gain under
50 KB is not offered.

1. The room for the zip and for the largest new file is checked on each drive, then a full, checked zip backup
   (*Before cleaning*) is made. The zip is opened again: every file the clean replaces or moves aside must be in it at
   its size (a link or a cloud file it left out would be lost), or the clean stops and leaves the save as it is.
2. Each new file is written as `.apex-new` and read back: header, index and every kept resource's bytes compared with
   the original. The file time is kept.
3. The files swap through `.apex-old`; any failure puts every original back.
4. *Undo* restores the zip, unless the save was played since.

A clean cut short whose files could not be put back yet refuses to start again until the start-up recovery, which runs
per save, has put them back. After a clean only that save's own backups are thinned; the space limit never removes
other saves' backups then. The result reads *<size> smaller; a backup was made first*. *Clean several* cleans more
than one save, each with its own backup first.

### Game caches

A place in the Saves side pane (*Look after your saves*) with the game's caches, grouped by when to clear them (*When
something looks wrong*: Create a Sim, Scripts, Worlds, Thumbnails, Downloads index, Online) and by *Disk space*
(unfinished content files, backups of installed content, old error logs). Each group is a row with its size and a
switch; *n files* opens its files, the ten largest first with *Show more*, each a checkbox (an unticked file stays),
with *Select all* and *Clear all*. *Move <size> aside* moves what is chosen to a copy kept until the game closes
normally; *Put the caches back* restores the last copy of this game. *Old error logs* is off at first. The groups,
their files and what is never touched: [mod tools](mod-tools.md#game-caches).

### Backups

- **Format.** `<save> yyyy-MM-dd HH.mm.ss.zip` holding the `<name>.sims3` folder, in `Saves backups (Apex Launcher)` in
  the game's Documents folder or a folder the player picks. The zip is written as `.part`, reopened, compared file by
  file by hash (when *Check each backup* is on, and always before a clean or a restore), then renamed. The zip's comment
  holds the reason (automatic, made by the player, before cleaning, before restoring), an optional name (up to 120
  characters) and a pin; `apex-mods.txt` inside lists the packages that were in `Mods\Packages` (merges expanded), so a
  restore can say which mods from that day are not on now. It is never written into the restored save. Files and folders
  marked by OneDrive are in every copy; only a folder that is really a link is not entered (`Saves.Under`).
- **Restore** (`SaveCopies.Restore`): *Replace the current save* (the current one becomes a *Before restoring* backup,
  with Undo) or *Open as another save*. The zip is unpacked into a work folder and checked before the folders swap; the
  old folder goes to the Recycle Bin. A swap that fails and cannot put the save back keeps the zip made before it while
  the save is set aside. A save set aside by a restore cut short, whose name was taken since, goes to the Recycle Bin
  only while that zip holds it; otherwise it comes back under a free name. Undo is refused once the restored save was
  played. A restore whose mods' data is damaged still restores the save.
- **Actions:** *Give it a name*, *Pin so it is never deleted*, *Check this backup* (CRC of every entry, a world file
  present), *Export* (copied and compared by SHA-256), *Open as another save*, delete to the Recycle Bin. Deleting
  several backups, a pinned or named one, or the game's copy of a gone save asks first. *Import* takes a zip with one
  save and adds it under the next free name; a zip whose save files sit at its top unpacks like a restore, without the
  mods' data. A stop after some exports or backups says the finished ones stay.
- **All backups** lists every backup with filters by save and by reason (automatic, made by you, before cleaning,
  before restoring, by the game) and actions for a selection.
- **Folder.** A new folder receives a checked copy of every zip before they leave the old one; any failure rolls back. A
  folder inside Saves or Mods, or one another game uses, is refused. Zips already in the chosen folder (the old
  `Saves backups (Apex Launcher)` folder chosen again, or a folder reached by another path) are neither copied nor
  removed. When the old folder is not there (a drive taken out), new backups go to the new one and the launcher says where
  the earlier ones are; choosing that folder again later brings them together. The choice is kept by the Documents folder's path and by its id, which moves with it, so a Documents folder
  that Windows moves (to OneDrive or another drive) keeps its backups; a copy of a Documents folder that is still there
  never takes the original's folder ([Data and files](data-and-files.md)).

### Mods' data beside a save

The game writes a save's folder anew on every save, so a mod that keeps data for each save keeps it elsewhere in the
Documents folder. Such a mod declares it in `Documents\...\Save companions (Apex Launcher)\<mod>.json`
(`SaveCompanions`):

```json
{ "paths": ["MyMod/{key}", "MyMod/{key}.dat"],
  "key": { "allowed": "A-Za-z0-9._-", "replace": "_", "maxLength": 100 } }
```

- `paths`: folders or files relative to the Documents folder, each with `{key}`; one inside `Saves`, `Mods`, a launcher
  folder or another of its paths makes the declaration unused (logged). `key`, optional: how the save's folder name
  (`<name>.sims3`) becomes `{key}`: characters outside `allowed` (letters, digits, ranges such as `A-Z` and plain
  punctuation; anything else makes the declaration unused) and a leading `.` become `replace`, then the key is cut to
  `maxLength`. Without it the key is the folder name.
- A backup holds the data under `apex-companions/<mod>/<path>` beside the save's folder. A mod's data that can't be read
  (the game holds a file) or changes while it is copied is left out of that backup, which names the mod in its list
  entry; the backup is still made. *Restore* over the save puts it back (what it replaces is in the *Before restoring*
  backup); a backup made before the declaration leaves the data as it is. *Open as another save* and *Import* write it
  under the new save's key, never over data already there.
- *Rename* moves the data, *Duplicate* copies it, *Move to the Recycle Bin* recycles it, and *Export* of the save as it
  is includes it. Data that another save's name maps to as well is never moved, replaced or removed. A backup holds up
  to 100,000 files of mods' data beside the save's own 10,000. What a replace cut short set aside
  (`<place>.apex-old-<id>`) goes back at the next start, or to the Recycle Bin when the new data is in place. Two mods
  that declare the same place are logged at start; on a restore the later one's data stays.
- A declaration that is not valid in any way (a null path, a mod name of dots) is logged and left out, so it never
  stops a backup or the start-up recovery. A key that would name Saves, Mods, Apex Radiance, a launcher folder or a
  device name gives the save no place, so delete, rename and restore never touch those folders. Keys compare without
  case, as Windows does. A save whose `.backup` the game still keeps keeps its mods' data, which Rescue needs.
- *Import*, *Open as another save* and *Duplicate* replace a gone save's leftover data (to the Recycle Bin) instead of
  using it. Duplicates and moves to another drive copy beside the place and rename in, so a copy cut short never stands
  in for the data; one found at start goes to the Recycle Bin.

### A save's experience

The save's page has *This save's experience*, three rows in one card:

- **Mods**: a mod profile Play switches to ([Mods](mods.md)), or the mods as they are.
- **Game**: the game's options, or the save's own. Its own start as the game's options of that moment and show switches
  for aging, seasons, weather, lunar cycle, supernaturals, story progression, celebrities and pets, in two columns; the lifespan is changed in
  the game's own Options while the save is played.
- **Graphics**: the game's, or the save's own (the graphics keys of `Options.ini` of that moment).

The game keeps these options in one `Options.ini` for every save, so Play writes the save's values there first, after a
dialog that lists only what differs (with *Go back to the game's options when it closes*, on by default). When the game
closes, what the player changed in the game's Options while playing stays with the save, and the earlier values go back.
A restore still due from a session the launcher did not see end (it was closed, the game was started again) runs at the
next start or when the game is seen closed. A switch on the section turns the experience off without forgetting it;
*More options* copies another save's or goes back to the game's options (with Undo). Rename, Duplicate and Keep out of
the game carry it. Stored in `save-experiences.json` in the data folder, by save folder name.

Play records every option the save owns, also when nothing differs, and stores that record before it writes
`Options.ini`; when that fails it asks before playing, and a restore still due is kept when this Play is not to go
back. The save's mod profile is switched back when the game closes; what was on before is in `save-experiences.json`
before any mod moves, so a launcher closed meanwhile, or a mod another program held open, is put back at the next start, and
*Open this save again* switches to the profile again. A profile chosen by hand meanwhile stays. A held `save-experiences.json` is retried, then
fails the change instead of being written over every save's experience; it is reported as a warning that never hides a
move, copy or rename that worked. A damaged one is kept aside under its own name. Copying another save's experience
offers Undo. A deleted save keeps its experience while its zips are kept; one deleted with nothing left to bring back
loses it.

### Automatic backups

When chosen, a backup is made of each save that changed since its newest zip: 10 s after the game closes, before Play
(a dialog with *Play without waiting*), or once a day (first check 60 s after start, then every 10 minutes while the
launcher is open and the game closed). A save that looks incomplete or cut short is skipped and reported, so a
damaged copy never pushes a good one out; only zips that open count, so a damaged newest zip does not stop new ones.
The daily backup waits while the one for the game's close is due, and that one waits for a backup being made.
Each save can have its own times (*Only for this save*). Past the number to keep, and then past the space limit, the
oldest automatic backups go to the Recycle Bin (deleted for good on a drive without one, which the page says); the ones
the player made, named or pinned, each save's newest, and the zip holding a save's newest play (the newest file time
inside it, folder entries aside) never do. Backups are ordered by when the zip was written (UTC file time), not by the
time in their names, and zips from ahead of the clock sort after the rest and do not count as the newest, so a clock
set back prunes nothing new. A backup before Play that fails is said before the game starts, with *Play anyway* or
*Cancel*; an incomplete save does not ask there (Health tells it).

## Settings

| Menu label | Key (`backups.json`) | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| When the game closes | `OnClose` | switch | Off | | A backup of each save played lately that changed |
| Before playing | `BeforePlay` | switch | Off | | The same before the game starts; *Play without waiting* skips it |
| Once a day | `Daily` | switch | Off | | The same once a day, while the launcher is open and the game closed |
| Backups of each save | `Keep` | choice | 5 | 1, 3, 5, 10, 20 (stored 1 to 50) | How many automatic backups of a save stay |
| Space limit | `LimitGb` | choice | 10 GB | 2, 5, 10, 20, 50 GB, No limit (0) | Past it the launcher's own oldest automatic backups leave first |
| Folder | `Folders` | folder | `Backups\<game>\Save backups` ([Data and files](data-and-files.md)) | | Where the backups are, per Documents folder |
| Check each backup | `Check` | switch | On | | Compares the zip with the save after copying |
| Remember the mods that are on | `RememberMods` | switch | On | | Writes `apex-mods.txt` into each backup |

Per-save choices are kept under `Saves` in the same file.

## Compatibility and interactions

- A save renamed by the launcher keeps its backups (each zip moves by itself: one in use does not hold back the others),
  Gallery household and stars; one renamed outside the launcher
  shows its old backups under *Gone from the game*.
- Home shows how many of the newest saves have no backup ([Home and Play](home-and-play.md)).
- The [uninstall](uninstall.md) puts saves kept out of the game back in Saves and keeps every backup.

## Limitations

- A save's experience changes the game's options only when the save is played from the launcher; a save opened from
  the game's own menu uses the options as they are. The lifespan is not set in the launcher: how the game's lifespan
  choice maps to the stage lengths is unverified.
- The save health limits (300 MB, 50% in 30 days, 14 days) are marked unverified in the code.
- Keeping a save out of the game is refused when the Saves folder is on another drive.
- *Sim portraits* and *Repeated memories* take pictures the game may not make again: portraits of Sims outside the
  town (the family tree) can stay blank, and other Sims' copies of a memory show no picture. Neither is chosen at
  first.
- Not yet verified in game: a save restored from a backup made by 2.3, a cleaned save and its portraits; automatic
  backups when a real game closes and before Play; a backup folder on a USB or network drive
  ([validation](../../validation/installer.md#open-checks)).

## Technical reference

- `SaveCopies.Recover` finishes or undoes interrupted work (a swap, a move) at start.
- A backup's name and pin are written by rewriting only the zip's end record (`SaveBackups.Mark`); the file date stays.
- Backups are removed to the Recycle Bin, or deleted on drives without one.

## Rejected approaches

None recorded.

## See also

- [Home and Play](home-and-play.md), [Gallery](gallery.md)
- [Validation](../../validation/installer.md), [history](../../history/launcher-saves-and-backups.md)
