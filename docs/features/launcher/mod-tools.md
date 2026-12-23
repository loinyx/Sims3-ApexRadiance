# Apex Launcher: mod tools

The Mods screen's *Tools* menu holds the jobs a player does with many mods at once: *Merge mods* writes several packages
as one file the game loads faster, *Find custom content* tells which mods a Sim, lot, save or list needs and which are
missing, *Load order* shows which mod the game reads first ([Load order and conflicts](load-order-and-conflicts.md)),
*Find a problem mod* finds the mod behind a problem by testing half of the mods at a time. The game's caches are
cleared from Saves > *Game caches* ([saves and backups](saves-and-backups.md#game-caches)). The menu also opens the game's Mods, Saved Sims,
Library and Worlds folders, and a package in s3pe when it is installed.

## Status

| | |
|---|---|
| Availability | Merge and split, Find a problem mod: Released in 4.1.0; Find custom content, Clear game caches by group, merges edited in one go: Released in 4.1.1; Load order: Released in 4.1.2; game caches moved to Saves: Released in 4.1.3; merges, the hunt and caches that never leave a mod loaded twice or lose a file, a split cut short undone, one cache copy per game: Released in 4.3.5; the script mods' package split in parts too: Released in 4.3.7 |
| Default | Always available |
| Menu | Mods > Tools |
| Configuration | `hunt.txt`, `logs\`, `Backups\<game>\Game caches\` ([data files](data-and-files.md)); `merge.json` in each merge's folder |
| Source | [`MainWindow.ModsMenu.cs`](../../../installer/ApexSetup/MainWindow.ModsMenu.cs), [`MainWindow.ModTools.cs`](../../../installer/ApexSetup/MainWindow.ModTools.cs), [`MainWindow.ModFind.cs`](../../../installer/ApexSetup/MainWindow.ModFind.cs), [`MainWindow.MergeDialog.cs`](../../../installer/ApexSetup/MainWindow.MergeDialog.cs), [`MainWindow.MergePanel.cs`](../../../installer/ApexSetup/MainWindow.MergePanel.cs), [`ModMerge.cs`](../../../installer/ApexSetup.Core/ModMerge.cs), [`ModMergeTakeOut.cs`](../../../installer/ApexSetup.Core/ModMergeTakeOut.cs), [`ModMergeUpdate.cs`](../../../installer/ApexSetup.Core/ModMergeUpdate.cs), [`ModFind.cs`](../../../installer/ApexSetup.Core/ModFind.cs), [`ModHunt.cs`](../../../installer/ApexSetup.Core/ModHunt.cs), [`GameCaches.cs`](../../../installer/ApexSetup.Core/GameCaches.cs) |

## The problem

Thousands of small packages make the game slow to start; merging them by hand loses track of what is inside and cannot
be undone safely. A downloaded Sim or lot shows missing items with no hint of which mod they came from. A broken mod is
found only by moving half of the folder out and back, again and again. Stale caches make items look wrong after mods
change.

## How Apex Radiance solves it

### Merge

1. **Plan** (`ModMerge`). The chosen packages are read once. A resource held identically by several packages goes in
   once. Mods that change the same game data in different ways go in, the first in the order winning; the dialog's
   first step (*Choices*, shown only when there are clashes or script mods) asks for each group which one counts, or to
   leave them all out, and the second (*Confirm*) shows the name, the totals and the order, folded. Script mods are asked about first, above the order: in a separate package (the
   default when there are several), in the merge, or left out; the last way chosen is remembered
   (`LauncherSettings.MergeScripts`). Name maps are joined. The output is split into
   parts of 1 GB (`PartBytes`; *Name 1*, *Name 2*), and mods that clash share a part. With the split on, the script
   mods' separate package is split the same way (*Name scripts 1*, ...), so script mods over 2 GB in all merge too.
2. **Run.** Check, Write (every stored byte copied as it is), Verify (the new file read back and every resource hashed
   against the originals), Move originals, Finish (rename into place). Cancel works until the move; after that a
   failure rolls back. Each merge, split, take out and put back writes its log in `logs\` in the data folder, which
   [Send logs](health.md) takes.
3. **Where things go.** The originals move to `Backups\<game>\Merges\<name>` ([Data and files](data-and-files.md)),
   which no `Resource.cfg` reads, each right in that folder (`a (2).package` when two have one name; `Stored` in
   `merge.json` names it), with `merge.json` recording the merged file, its SHA-256 and each original's place in Mods. Merges
   of launchers up to 2.4.0 keep their originals under their places (`<name>\Packages\...`) and are read there. A merge
   that is off lives in `Mods turned off`. A change still waiting names its paths under the game's folder in Backups as
   `@backups\...`. Launchers up to 2.1 kept the originals under `Mods\`, and up to 2.3 in `Merged (Apex Launcher)` next
   to it; each merge moves whole on start, except one with a change still waiting, which is read where it is.
4. **Edit in one go** (`ModMergeTakeOut`, `MergeDraft`): take mods out (back on, back off, or to the Recycle Bin), add,
   replace, reorder and rename, held as a draft until *Save* or *Discard*. The planned moves are written to
   `merge.json` before any file moves; a merge left with fewer than 2 mods is dissolved. *Add mods* lists the player's
   enabled packages not yet inside: first those of the merge's own folder (a switch shows *All mods*), searchable by
   name or folder, with *Select all* and Ctrl+A for every mod shown.
5. **Newer versions** (`ModMergeUpdate`): a package outside the merge that matches a mod inside by name without its
   version and shared resources is offered as an update; *Later* is remembered per file.
6. **Split** puts the originals back (checked by hash) and the merged file in the Recycle Bin. Its moves are written to
   `merge.json`, marked as a split, before the first one; a split of a merge with an unfinished change undoes that
   change first.
7. **Recovery.** A merge, edit or split interrupted by a crash or a closed launcher is undone at the next start
   (`ModMerge.Recover`), never leaving its mods loaded beside the merged file; a split whose merged file is already gone
   stays made. A rollback that could not finish stays written down for the next start, and a read-only file copied in
   by a change that fails is taken out again. A merge whose file is gone offers its originals back (*Put back*); a
   merged package moved or renamed in Explorer while the launcher is open is found again by size and hash first.
8. **Never a second copy.** *Put back*, *Split* and *Take out* (back on) look for the same mod loaded anywhere in Mods:
   with the same bytes the kept copy goes (to the Recycle Bin for *Take out*), another version comes back turned off
   ([Mods](mods.md#the-list)). *Put back* also drops a kept copy cut short while the mod is whole at its place. A merge
   leaves out a copy of a mod another merge keeps and a second build of a script assembly another input has; a mod
   listed twice, or under a name in other case, goes in once. Merge, Split, Put back, Take out and Remove wait while a
   problem-mod hunt or other mod work moves files. Merge stores older versions kept inside Mods move to Backups on
   another drive by a checked copy.

### Find custom content

`ModFind` reads a list (`.xml`, `.txt`, `.csv`, `.html`, `.json`, `.log`) or a game file (`.package`, `.sim`, `.nhd`,
`.world`, a save) for resource keys, package names and item names, and sorts each into *Found*, *Off*, *Missing*,
*Comes with the game* and *Installed with the game's launcher*. Items inside a merge name their original mod. The page
has a search and *Save report*.

### Find a problem mod

`ModHunt` takes the player's own packages that are on (at least 2). Each round turns the first half of the suspects off;
the player starts the game and answers whether the problem is still there, which keeps the half that matters. Mods named
by Health's findings go first. The state, including which mods were on before, is in `hunt.txt`, so *Stop*, a crash or
a restart puts every mod back. At the end: *Turn it off* or *Show it*. The page warns not to save the game during a
round.

Rounds, *Stop* and the end turn mods on through the same guard as the Mods screen, so a mod got again into another
folder since the search began stays off, and leaves the suspects; two versions of a mod that were both on go on together. The last answer puts every mod
back before the search is recorded as finished: a held file or the game running keeps the last round, and the answer
can be given again. A mod whose place holds another version since stays off and the search still ends. An answer on a
round whose mods were switched by hand, or left half done by a launcher closed mid-round, sets the round up again and
asks to play it again. *Turn it off* keeps the result when the mod could not be moved. Each round writes one line to
the launcher log.

### Game caches

The caches are cleared from Saves > *Game caches* ([saves and backups](saves-and-backups.md#game-caches)), the page the
Health action opens. `GameCaches.Clean` never deletes: behind the Saves progress window, it moves the chosen groups to
a copy in that Documents folder's own Backups folder (`Backups\<game>\Game caches\`, [Data and files](data-and-files.md)),
and the result says the space is set aside until the game closes normally. The copy is dropped, off the window's
thread, after the next session of that game that ends normally; a drop retries the folders it renamed but could not
delete, and a copy held after Undo is dropped on its own while the older copies stay. *Put the caches back* and Undo
return caches only to the folder they came from, unfinished content files (`*.dbc.tmp`) included. A clean stopped
halfway that leaves a cache in the copy says so (*Not every cache was cleared*). A copy never counts as stale to
itself, also when the clock went back. Copies older versions kept for every game move to their own game's folder at
start. The groups, each shown only when it holds a file where noted:

| Group | Files | Chosen at first |
|---|---|---|
| Create a Sim, Scripts | `CASPartCache`, `compositorCache`, `simCompositorCache`, `scriptCache` packages | yes |
| Worlds, Thumbnails | `WorldCaches\*.package`, `Thumbnails\*.package` | Worlds yes, Thumbnails no |
| Online (when not empty) | `socialCache.package`, `FeaturedItems\*`, `IGACache\*` | no |
| Downloads index | `DCCache\dcc.ent`, `DCCache\missingdeps.idx`, `SavedSims\Downloadedsims.index` | yes |
| Unfinished content files (when not empty) | `DCCache\*.dbc.tmp`: a content database the game wrote half way; `TS3W.exe` reads only `dcdb*.*bc` | yes |
| Backups of installed content (when not empty) | `DCBackup\*.package` except `ccmerged.package` | no |
| Old error logs | script error logs from before the last game start, and the game's `*.log` except `DeviceConfig.log` (Health reads the graphics card from it); once the copy is dropped, Send logs no longer has them | no |

The content database itself (`DCCache\dcdb*.dbc`) and `DCBackup\ccmerged.package` are never touched.
Health suggests it when the caches pass 2 GB or after a crash (not after running out of memory, when caches rebuilt at
the next start only add to the load).

## Settings

None.

## Compatibility and interactions

- A merged file counts as one mod in [profiles](mods.md#profiles); a merge made after a profile follows its mods when
  they all agree.
- *Open in s3pe* asks before opening a merge, since changes saved there are lost when the merge is edited or split.
- Clearing the caches is refused while the game runs.

## Limitations

- A merged file is at most 2 GB (`int.MaxValue`, the 32-bit game) and 200,000 resources.
- *Find custom content* reads at most 16 MB of text and 20,000 items.
- Not yet verified in game: a package merged by 2.3; the merge on a hard disk and with a player's own thousands of mods
  ([validation](../../validation/installer.md#open-checks)).

## Technical reference

- `ModMergeSafe.cs` holds the journal and the recovery; `ModMergeChoices.cs` the clash choices; `MergeDraft.cs` the
  draft of an edit.
- `GameCaches.Forget` drops the cache copy after a normal session (`SessionHistory`).

## Rejected approaches

None recorded.

## See also

- [Mods](mods.md), [Load order and conflicts](load-order-and-conflicts.md)
- [Validation](../../validation/installer.md), [history](../../history/launcher-mods.md)
