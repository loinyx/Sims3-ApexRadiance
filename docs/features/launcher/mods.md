# Apex Launcher: Mods

The Mods screen lists every package and script mod in the game's Mods folder and every ASI plugin in `Game\Bin`, with
what it is, its folder, size, tags and notes, and an on/off switch. A mod's details show its content, its conflicts,
what it replaces and its problems. Files of any kind the game reads (packages, Sims, lots, households, worlds, archives
and folders) can be added from the screen, from a drop or from *Open with*, and go to the place the game reads them from.
Profiles keep which mods are on and switch between sets in one step.

## Status

| | |
|---|---|
| Availability | Released in 4.1.0; columns, filters, details, adding files, profiles, mod page address, *Open in s3pe*: Released in 4.1.1; never a second loaded copy of a mod, store content already in `DCCache` left off, archives that keep their `Resource.cfg` tier, a stopped profile switch finished or undone, every moved file in the launcher log: Released in 4.3.5; a duplicate script warning only for builds that differ, the Tiny UI Fix check, the finding count first on a row: Released in 4.3.6; changes made outside shown by themselves, the search cleared on another place: Released in 4.3.7 |
| Default | Always available |
| Menu | Mods |
| Configuration | `mod-notes.json`, `mod-pictures\`, `mod-profiles.json`, `profile-switch.json`, `mods-view.txt`, `mods-at-play.txt` ([data files](data-and-files.md)) |
| Source | [`MainWindow.Mods.cs`](../../../installer/ApexSetup/MainWindow.Mods.cs), [`MainWindow.ModDetails.cs`](../../../installer/ApexSetup/MainWindow.ModDetails.cs), [`MainWindow.ModContent.cs`](../../../installer/ApexSetup/MainWindow.ModContent.cs), [`MainWindow.ModInstall.cs`](../../../installer/ApexSetup/MainWindow.ModInstall.cs), [`MainWindow.ModProfiles.cs`](../../../installer/ApexSetup/MainWindow.ModProfiles.cs), [`Mods.cs`](../../../installer/ApexSetup.Core/Mods.cs), [`ModLibrary.cs`](../../../installer/ApexSetup.Core/ModLibrary.cs), [`ModKinds.cs`](../../../installer/ApexSetup.Core/ModKinds.cs), [`ModAdd.cs`](../../../installer/ApexSetup.Core/ModAdd.cs), [`ModProfiles.cs`](../../../installer/ApexSetup.Core/ModProfiles.cs) |

## The problem

The game reads every package that `Mods\Resource.cfg` names and gives no list of them. Turning a mod off means moving
it by hand to a folder the game does not read; a package's file name rarely says what it holds; and a file dropped in
the wrong folder, a duplicate or a package from another game silently does nothing or breaks a save.

## How Apex Radiance solves it

### The list

- **What is listed** (`Mods.List`): every `*.package` under `Documents\...\Mods` (packages kept by a merge left out), and
  every `*.asi` in `Game\Bin`, `Bin\scripts` and `Bin\plugins`. A mod's place is its path as the game sees it, the same
  whether it is on or off.
- **On and off.** Off moves the file to `Backups\<game>\Mods turned off\<same relative path>`
  ([Data and files](data-and-files.md)), a folder no `Resource.cfg` line reads; on moves it back. Switching is refused
  while the game runs, and when a `PackedFile` line would also load the switched-off folder. The row switch moves its
  file off the window's thread, like the other mod actions.
- **Never loaded twice** (`Mods.SetEnabled`). Every way of turning a mod on (the row switch and a selection, profiles,
  *Find a problem mod*, Health's Undo, the [uninstall](uninstall.md), a merge's *Put back*, *Split* and *Take out*)
  first looks for the same mod already loaded from anywhere in Mods. A copy with the same bytes makes the turned-off
  copy go; another version loaded from another folder keeps the mod off, and the message names that folder. A mod is
  never renamed to `name (2)` beside another version. Turning many mods on skips a mod with a copy on elsewhere and goes
  on with the rest; only the game running stops it. A read-only copy does not block it.
- **Locked mods.** Files the launcher installed from Components, ASI plugins and the files of a
  [test kit](test-kits.md) carry a lock; they are never moved, turned off or merged. The button of a Components file is
  *Open in Components*.
- **What it is.** A coarse kind from the resource types in the package index (script, Create a Sim, objects, lighting,
  sound, textures, tuning, interface; `Mods.KindOf`) and fine kinds read from the catalog data (`ModKinds.cs`, in the
  groups Gameplay, Create a Sim, Buy mode, Build mode, Look and sound, Other). The player can set it by hand (*Back to
  detected* resets it).
- **Default replacements** are mods that replace an object, a Create a Sim part or a texture the game ships
  (`Replacements.IsDefault`, against an index of the game's own resource keys); a mod that only overrides tuning or
  scripts is not one.
- **Places** in the side pane: All, New since last play, Needs a look (a mod check finding, or a mod that is on in a
  folder `Resource.cfg` does not read), Duplicates (copies that are on with the same size and SHA-256), Off, Merged, the player's folders, tags and
  ASI plugins. Profiles sit at the top of the pane.
- **Views.** A list with Name, Type and Size columns (click a header to sort; also by folder, newest added and problems
  first) or a grid of square tiles. Narrow windows drop the Type and Size columns and turn the pane into a menu.
- **Search and filters.** The search covers the name and path, notes, tags, creator, kinds and content names. Filters
  combine as "any value inside a group, every group in use": file type, what it is, state (on, off, needs a look, new,
  duplicate, default replacement), tags, creator, added (today, 7, 30, 90, 182 or 365 days, over a year) and size (over
  10, 50 or 200 MB). Picking another place in the side list (or the narrow menu) clears the search.
- **Changes made outside.** The launcher watches `Mods` (with its subfolders) while it runs. A mod added, removed or
  renamed by another program while the launcher is behind another window shows by itself once the changes settle
  (1.2 s); one made while the launcher is in front, or hidden in the notification area, is read when the window comes
  back. Nothing is read again when nothing changed.
- **Notes, tags, picture, creator and page address** are kept in `mod-notes.json` by the mod's place and follow the mod
  when the launcher moves or renames it. Tags take one of 8 colours. The creator is guessed from the file-name prefix
  when two or more mods share it or it is a known maker; the player's choice wins.
- **Folders.** Create, rename, move and delete folders; remove a mod to the Recycle Bin. Paths longer than 259
  characters are refused (the game is 32-bit). Every change offers Undo.
- **Loads twice.** A loose copy of a mod that a merge which is on already holds (the same bytes or an older version)
  is marked as loading twice, with *Turn off*, and written once to the launcher log.
- **Mod checks** (`ModChecks.cs`, `IModCheck`): a script mod that references an assembly no installed package provides
  (`MissingAssembly`); one script assembly in two packages that load with different code (`DuplicateAssembly`): the
  game uses only one of them, so an older build may win; and Tiny UI Fix made for an older build of a mod it patches
  (`TinyUiFixStale`). The duplicate check follows the game, which keeps one script image per resource key, the one of
  the highest `Resource.cfg` priority: byte-identical copies (one script inside several CC objects) are one copy, and a
  build under the same key at a strictly higher priority than every other is an override on purpose (Tiny UI Fix's
  patched copies), so neither is reported. Two builds under different keys, or at the same top priority, are. The
  game's own assemblies, as core mods carry them, are left out. The warning names each file by its place in Mods; when
  one copy is the launcher's own (turned off only in Components), it names that one as the copy to keep. Priority is
  read as the load order reads it (`ModLibrary.PriorityOf`, the first `Resource.cfg` line that reaches the file), so
  the check and the conflict scan agree. Tiny UI Fix keeps the MVID of the build it patched: a loaded copy it replaces
  (the highest copy below it that is not another Tiny UI Fix package) with another MVID means the mod was updated
  since, and one warning per Tiny UI Fix package names those mods and asks to run Tiny UI Fix again. A patched copy
  that another copy outranks never loads and is skipped.
- **Findings on a row.** A row shows its first finding; with more than one, the count (`+N`) comes first so a long
  finding never hides it. Ignoring a duplicate script card in Health (the conflict scan's *assembly* or *duplicate*
  card for those files) also clears the mark on the Mods screen; ignoring another card between the same mods does
  not.
- **Action log.** Each file a Mods action moves writes one line to the launcher log
  (`mods: on|off|moved|recycled <from> -> <to>`, paths relative to Documents): the row switch and a selection, Health's
  *Turn off* and its Undo, profile switches, moves to a folder, priority and load order moves, renames, folder moves and
  removals. A problem-mod round writes one line. Each game start writes the mods list to `mods-at-play.txt`, which
  [Send logs](health.md) takes.

### Details

A mod's pane shows only the tabs that have something: *Mods* (for a merge), *Overview* (size, added, folder, file,
creator, what it is, tags, *Open in s3pe*, *Show in Explorer*), *Content* (items and resources with a search; resources
export as text), *Conflicts* (mods it replaces and is replaced by, with *Give priority*, see
[Load order and conflicts](load-order-and-conflicts.md)), *Replaces* (for a default replacement), *Problems* and
*Notes*. A mod that is off and holds items warns that saving the game removes them. The footer turns the mod on or off
or moves it to the Recycle Bin; a merge's footer leads with *Add mods*, with *Split into mods*, on or off and the
Recycle Bin as icon buttons beside it, and while a change waits it shows *Discard*, *Save* and *Add mods*. A merge's
list of mods takes the room left in the pane and scrolls on its own; each row lights up whole. A new mod opens the pane
at its top; Esc goes back from a mod inside a merge to its row in the list, or closes the pane.

### Adding files

*Add mods*, a drop from Explorer or *Open with* on a `.package` (`ModAdd.cs`, `ModInstall.cs`):

| File | Goes to |
|---|---|
| `.package` (a mod) | The chosen Mods folder, else `Mods\Packages`; `Resource.cfg` is created when missing |
| `.package` holding an export, lot or household | `Documents\...\Library` |
| `.sim` | `Documents\...\SavedSims` |
| `.world` | `Documents\...\InstalledWorlds`, where the game's own launcher installs custom worlds (no administrator needed) |
| `.zip`, `.rar`, `.7z`, a folder | Opened (one archive inside another at most, 20,000 files and 2 GB unpacked; an archive holding a `.world` may unpack up to 20 times its own size while the temporary folder's drive keeps 1 GB free; a `.rar` or `.7z` is measured while it is extracted and stopped past its cap) and each file sorted as above |

- A package must be DBPF 2.0 with its index inside the file; protected packages and Sims 4 packages are refused. A
  package that looks damaged shows unticked with the reason and is added only when ticked; a script mod carries a
  warning to add it only from a trusted page.
- Each add compares with the Mods folder read again, not with the list from when the screen was read. A file with the
  same bytes as an installed one (also inside a merge) is *already there* and cannot be ticked. A file with the same
  name and other bytes, or a renamed update (the same name once versions are left out, with shared resources), is
  offered as a replacement, ticked when the two share resource keys; *Replace* also recycles the other copies, sharing
  resources with it, of a mod installed twice. A version of a mod inside a merge comes unticked. *Keep both* beside a
  version that is on and shares resources adds the new one turned off, and so does the second of two versions of one
  mod ticked in the same add (listed under *Turned off*). Two files of one name in a drop are taken for versions only
  when they share resources, and the unticked one says why. A world, a locked file and a merged file are never
  replaced.
- **Installed with the game's launcher.** A package (loose or from a Sims3Pack) whose every resource the game's
  installed content (`DCCache\*.dbc`) already holds with the same bytes under the same full key, group included (the
  manifest and name map aside), reads *Installed with the game's launcher* and is left off, so the game never loads it
  twice. A fix or default replacement of a store item differs from it and can be added.
- **Archive tiers.** A mod whose path inside an archive holds a folder that `Resource.cfg` reads at a higher `Priority`
  than the folder chosen (`Overrides`, `ApexLoadOrder`, a player's own folder) goes to that folder, under the archive's
  subfolders only as deep as `Resource.cfg` reads them, else at its top. A tier only lifts a mod, never below the folder
  chosen, and launcher folder names are never made under a tier. Loose mods, mods packed for the chosen folder's own
  tier and files given alone go to the folder chosen. Each row shows its own destination, and the warning that the game
  does not load a folder counts only the mods that go there.
- A world whose name is taken in `InstalledWorlds` or the game's `Worlds` folder is added as `<name> (2).world`, so saves
  made in the other one keep using it.
- **World sets.** An archive with a `*.worldset.json` holds a world made of several files: its worlds go in as one unit
  with their names unchanged and the `.worldset.json` beside them. A name another world already has, or a world of the
  set that can't be added, refuses the whole set; a failure while copying removes what of it was added. A world of the
  set already there with the same bytes stays as it is.
- Each file is copied under a temporary name, checked against the hash that was inspected, and renamed into place,
  never over a file; a replaced file goes to the Recycle Bin. Undo sends the added files to the Recycle Bin, worlds
  excepted.
- A `.sims3pack` (also inside a zip) is opened: each package of custom content in it (objects, clothes, hair,
  patterns) is taken out as a mod named after its item (the package's manifest `PackageTitle`, else the Sims3Pack's
  name) and checked as any package; a store item's protected package (`DBPP`) has its header written again from the
  index at the end of the file. Lots, worlds and Sims are listed as left out, with a pointer to the game's own
  launcher. The Sims3Pack itself stays where it was. Programs (`.exe`, `.dll`, `.asi`, scripts) are refused.

### Profiles

A profile keeps the on/off state of every package of the player's (launcher-installed mods are never part of one) in
`mod-profiles.json`. Switching turns mods on and off all at once or not at all, warns that saves can lose items, offers
to save the mods that are on now as a profile first (*Before X*), and has Undo. Mods added after a profile was made are
left as they are. Moves, renames, merges and splits update every profile. Profiles cannot be switched during *Find a
problem mod* or while the game runs.

A switch leaves a mod off, and goes on with the rest, when the same mod (the same bytes, or the same name with its version
left out and a shared resource) is on and stays on, or goes on first: a profile saved with two versions on turns one of
them on. Undo, and putting a stopped switch back, turn on both when both were on. Before the first move, `ModProfiles.Apply` writes `profile-switch.json` (atomically) with the
profile and the mods to turn on and off, and the launcher log gets the same list; the record goes once every mod is
switched or put back. A switch stopped halfway (the launcher closed, a file held open) is offered when the Mods screen
opens: finish it, so the profile is the one in use, or put every mod back. Both run through `ModProfiles.Resume`, which
moves only the mods not yet where they should be; one that fails keeps the record, so it can be tried again. While the
record is there, switches, new or updated profiles, other mod moves and the hunt are refused. A damaged record is
logged and blocks nothing.

## Settings

None. The view (place, list or grid, sort, collapsed groups) is remembered in `mods-view.txt`.

## Compatibility and interactions

- Mods turned off by the launcher are turned on again by the [uninstall](uninstall.md).
- The Mods screen's tools are on [Mod tools](mod-tools.md) and [Load order and conflicts](load-order-and-conflicts.md).
- [Health](health.md) lists the mod checks and conflicts on its Mods tile.

## Limitations

- Only packages under the Mods folder and ASIs in `Game\Bin` are listed; Sims3Pack content installed by the game's own
  launcher (`DCCache`) is not. Adding compares with it by resource keys and bytes only: the format of `dcc.ent` is not
  known, so a Sims3Pack's `PackageId` is not used.
- Duplicates larger than 512 MB are not hashed.
- Only the first 200 files of an add get a row in the dialog.

## Technical reference

- `Dbpf.cs` reads package headers and indexes; `ModInspect.cs` and `ModContents.cs` read names from string tables,
  object definitions and Create a Sim parts within fixed limits (`MaxTables` 60, 400,000 strings and names).
- `DefaultReplacements.cs` keeps a hashed index of every resource key the game ships.
- Archives are unpacked with Windows' `tar.exe`, then 7-Zip when installed; entry paths are stripped and nothing
  extracted is run.

## Rejected approaches

- Installing `.sims3pack` files through the game's installer (lots, worlds, Sims): removed; they are left to the game's
  own launcher. Custom content inside one is added as mods.
- Telling store content already installed by a Sims3Pack's `PackageId` in `dcc.ent`: the format is unknown; resource
  keys and bytes are compared instead ([history](../../history/launcher-mods.md)).
- Reporting a duplicate script only when its copies are under different resource keys: an S3SA instance is the FNV
  hash of a name the author picks, so two builds of one mod usually share the key and would never be reported
  ([history](../../history/launcher-mods.md)).

## See also

- [Mod tools](mod-tools.md), [Load order and conflicts](load-order-and-conflicts.md)
- [Validation](../../validation/installer.md), [history](../../history/launcher-mods.md)
