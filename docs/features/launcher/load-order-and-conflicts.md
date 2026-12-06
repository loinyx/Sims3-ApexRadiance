# Apex Launcher: load order and conflicts

When two mods change the same game data, the game uses the one it reads first. The launcher finds these conflicts,
tells which mod wins, and lets the player give a mod priority without editing `Resource.cfg`. *Load order* (Mods >
Tools) lists the packages that are on in the order the game reads them, grouped by `Resource.cfg` line, with whom each
mod wins over or loses to. Copies that mean the same to the game are not reported.

## Status

| | |
|---|---|
| Availability | Conflicts compared by what the game reads, *Give priority*, ignore per conflict: Released in 4.1.1; *Load order* page: Released in 4.1.2; the same mod installed twice as a conflict, a scan that opens each package once and skips unreadable files, load order and priority moves that never strand or double a mod: Released in 4.3.5; identical and overriding script copies no longer a conflict: Released in 4.3.6; a copy inside a bigger mod named as the one to turn off: Released in 4.3.11; the mods inside a merge a conflict is about: Released in 4.3.12 |
| Default | Always available |
| Menu | Mods > Tools > Load order; a mod's *Conflicts* tab; Health > Mods |
| Configuration | `conflicts.json`, `hook-table.csv`, `settings.json` `IgnoredConflicts` ([data files](data-and-files.md)) |
| Source | [`MainWindow.ModOrder.cs`](../../../installer/ApexSetup/MainWindow.ModOrder.cs), [`ModConflicts.cs`](../../../installer/ApexSetup.Core/ModConflicts.cs), [`ModConflictsSame.cs`](../../../installer/ApexSetup.Core/ModConflictsSame.cs), [`ModConflictsHooks.cs`](../../../installer/ApexSetup.Core/ModConflictsHooks.cs), [`ModConflict.cs`](../../../installer/ApexSetup.Core/ModConflict.cs), [`ConflictCheck.cs`](../../../installer/ApexSetup.Core/ConflictCheck.cs), [`ModPriority.cs`](../../../installer/ApexSetup.Core/ModPriority.cs) |

## The problem

The game reads packages in an order set by `Mods\Resource.cfg` and file names, and silently keeps one version of each
resource. A mod that loses does nothing, or half of it works; the player sees neither the order nor the loser.

## How Apex Radiance solves it

### The order

`ModConflicts.ParseResourceCfg` reads `Mods\Resource.cfg`: `#` starts a comment (also after a line's folder),
`Priority N` applies to the
`PackedFile` lines after it, and `*` matches within one folder level. `ModConflicts.LoadKey` orders packages by a higher
`Priority` first, then the `PackedFile` line that reads them, then Windows' name order inside one line. The *Load order*
page shows each line as a heading with its priority and the packages under it with their place; packages no line reads
come last, under *Not read by the game*. *All mods* or *Only mods that clash* and a search narrow the list; *See
conflicts* opens the mod's *Conflicts* tab. Without `Resource.cfg` the page says the game reads no mods.

A load order change writes its new `Resource.cfg` line before any file moves and puts the file back if a move fails, so
a launcher that stops in between never leaves mods where no line reads them. A mod moved or numbered to a name a
turned-off mod has in that folder takes a free name instead. Undo of a load order, priority, new folder or make-read
change is refused when `Resource.cfg` was edited since, so the player's own lines stay.

### Conflicts

`ConflictCheck` scans the packages that are on and the ASI plugins and caches the result in `conflicts.json`, keyed by
each file's size and time and the rules' version; a scan longer than 60 s finishes in the background. What each script
assembly shows is kept in memory by its bytes (`ModConflicts.ScriptCache`) while the launcher runs, so a scan after a
mod moves reads none of them again; another game build or rules table reads them all. The kept result is scanned again
when the game's script packages, the hook table or the offline setting change.

The scan opens each package once and reads its entries through that handle, shared for delete so a mod moved during a
scan is not held, and closes them all when it ends; the copies of every shared key are compared on up to four threads,
and the report is built in the same order as one thread would. A package or ASI that Windows won't read, or a folder it
won't list, is noted and the rest is checked. Only a file held by another program keeps the result out of the cache,
so it is read again at the next check; a scan that failed for another reason is not run again until the mods change. A
scan that did not finish reads *Your mods were not checked* on the Mods page. A conflict is:

- the same resource key in two or more mods with a different meaning;
- the same mod installed twice: a package whole inside another (a merge next to its original) or one script build in
  two packages, tied to each copy's file so two copies with one name show their folders (*The same mod installed
  twice*; a script build twice must be fixed, resources twice are one to look at). A small package whole inside a bigger
  mod is *A mod already inside another*: only the small one does nothing, so only it has *Turn off*, and the bigger
  one reads *Keep this one*. A merge in a conflict names, under its row, the mods in it that hold a resource the
  other mods hold too (*In this merge: ...*), read from the originals the merge keeps (`ModMerge.Holding`);
- two core mods replacing one game assembly, or one assembly name in different builds (scripts are grouped by their
  assembly name, as the game resolves them; two builds inside one package count too). Copies of one name in several
  mods are a conflict only when they differ in what loads (`DuplicateAssembly.Differ`, the rule the mod check uses):
  byte-identical images are one copy, and a build under the same S3SA key at a strictly higher `Resource.cfg` priority
  than the others overrides them on purpose, since the game keeps one image per key (Tiny UI Fix's patched copies).
  Both are listed as information only;
- the same interaction registered by two mods;
- two ASI plugins hooking the same address in the game's exe (from a hook table shipped with the launcher and refreshed
  from Sims 3 Modernization's repository, `ModConflictsHooks.cs`).

"Same meaning" (`ModConflictsSame`) compares what the game reads: XML tuning by elements and attributes (layout and
comments ignored), string tables by text id, settings files by section, name and value (`1` = `1.0` = `1.0f`), window
layouts without their size; everything else byte for byte. Identical copies are no conflict, two copies of one damaged
resource are one copy, and two mods that only share a resource are not called duplicate copies.

Health and the *Conflicts* tab rank each conflict (`ModConflict.ConflictLevel`): *Fix* (assembly versions, core mods,
native hooks), *Look* (the same game data) and *Small* (a menu command, a translation, an add-on, a mod set to load
first, pictures or text only). Small ones do not count in Health's state. A mod that another mod replaces completely is
marked as likely doing nothing. Conflict ids stay the same across mod versions, so an ignored conflict stays ignored.
In a conflict a merged package reads *Merged*: it is never judged the newest by the merge's date and has no *Turn off*,
which would turn off every mod in it.

### Give priority

On a mod's *Conflicts* tab, *Give priority* (`ModPriority.Moves`) moves files between folders that `Resource.cfg`
already reads (for example `Overrides` and `Packages`), first only among the folders the conflict's mods are in, so
switching back and forth swaps them there and never walks a mod into a folder another mod has to itself or one kept
for tests; the other folders only when those cannot do it. Of the ways that make the mod win, it takes the one that
moves the fewest other mods, then the fewest moves, then the lowest folder that is enough. `Resource.cfg` itself is never edited. The moves happen all together or not at all, with Undo. A
file that moved since the list was read stops the change. Locked mods, mods that are off and packages no line reads
cannot be given priority. A priority move never picks a folder that holds a file of the mod's name, on or off, so no
`name (2)` copy lands beside it, and a new priority folder that `Resource.cfg` already reads is refused. Health's
conflict cards offer the same button; after a change their buttons wait, beside a progress bar, until the next check is
done.

## Settings

None. Ignored conflicts are kept in `settings.json` (`IgnoredConflicts`) and shown again from Health.

## Compatibility and interactions

- The conflict scan is a port of Sims 3 Modernization's compatibility scan.
- A merged file is scanned as one package; `ccmerged.package` is never a conflict.

## Limitations

- The order between `Priority` values and lines follows the game's code; the order of files inside one `PackedFile`
  line (Windows' name order) is unverified in game, so the winner there is "likely".
- *Give priority* works only with the folders `Resource.cfg` already reads; with a single line it has nothing to move
  between.

## Technical reference

- `LoadKey` = (minus `Priority`, line index, upper-case name with `/` as `\0`).
- Without `Resource.cfg` the scan assumes the game's default: `Priority 500` and `*.package` up to six folders deep.
- The rules table for behaviour areas (`ModConflicts.json`) produces warnings that are not shown.

## Rejected approaches

- A script assembly twice reported only under different resource keys: builds of one mod share their key
  ([history](../../history/launcher-mods.md)).

## See also

- [Mods](mods.md), [Health](health.md)
- [Validation](../../validation/installer.md), [history](../../history/launcher-mods.md)
