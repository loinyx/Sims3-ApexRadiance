# Apex Launcher saves and backups: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current behaviour is
described in [features/launcher/saves-and-backups.md](../features/launcher/saves-and-backups.md).

### 2026-12-04: audit of every way a save or backup could be lost

**Context:** the launcher moves, cleans, restores, prunes and uninstalls the player's saves and their zips. An audit
went through each path looking for a case where the only copy of a save, or of its latest play, is removed.

**Finding:** several were found, each reproduced by a test before the fix:

- Choosing the old `Saves backups (Apex Launcher)` folder while it held zips counted them as already copied and then
  deleted them.
- Going back to an older point three or more times pruned the first *Before restoring* zip, the only copy of the latest
  play; zips were ordered by the local time in their names, so a clock set back pruned the real newest and stopped
  automatic backups; an empty folder in a save stamped its zip with the time it was made.
- A restore whose swap failed and could not put the save back deleted the zip made before it.
- Uninstalling without *Keep my settings* deleted `settings.json` and `backups.json`, the only records of a chosen
  Backups or save-backup folder, and a Backups folder chosen inside the launcher's folders was removed whole.
- A missing or held `Apex Launcher.id` in Documents opened a new empty game folder that hid every backup and
  turned-off mod; a Documents folder moved by Windows lost its chosen save-backup folder.
- A flat zip imported every entry, mods' data included, into the save; an imported save could take the name of a save
  kept out of the game and share its backups and mods' data.
- A world or package cut short was backed up over a good zip; a crash that left a save folder empty hid the game's
  `.backup`.
- The clean's default choices took Sim portraits, repeated memories and every `.sims3` folder inside a save; its zip
  could leave out a file the clean then replaced.
- A cache clear whose copy took the name of an older one (the clock set back, a repeated hour) deleted what it had just
  moved; every game shared one cache copy, so one game's normal end dropped another's.
- Save companions: an invalid declaration stopped every backup; a key could name Saves or Mods.

**Outcome:** each fixed as described in the feature page, with `SavesLoseTests`, `SavesLoseMoreTests` and
`SavesCacheLoseTests` (power cuts at each step of a clean, failed rollbacks, clock changes, zip slip, damaged zips, no
Recycle Bin, read-only and held files, names in other case, two Documents folders). Independent reviews of the result
found the remaining cases fixed last: a Documents folder whose id can't be read, save-backup folders inside the
launcher's folders, a restore cut short whose name was taken since, a save folder that can't be read for a moment, and
the experiences file. Released in 4.3.5.

### 2026-12-04: what the clean takes by default

**Context:** cleaning removed Sim portraits and all but one copy of each memory picture by default, described as made
again by the game.

**Finding:** the game makes portraits again only for Sims in town; others, such as those in the family tree, may stay
blank. A memory picture removed from one Sim leaves the other Sims' copies of that memory without a picture.

**Outcome:** only *Lot and household thumbnails* is chosen at first; the other rows say what is lost; *All memories*
and the Sims' own pictures are chosen for one save only. Whether portraits come back in game is an open check
([validation](../validation/installer.md#open-checks)).
