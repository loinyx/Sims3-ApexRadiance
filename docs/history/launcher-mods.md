# Apex Launcher mods: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current behaviour is
described in [features/launcher/mods.md](../features/launcher/mods.md),
[mod-tools.md](../features/launcher/mod-tools.md) and
[load-order-and-conflicts.md](../features/launcher/load-order-and-conflicts.md).

### 2026-12-04: script mods installed twice in players' crash reports

**Context:** four reports sent from Apex Launcher (#189, #191, #193, #194) were crashes and script errors that named no
mod. The game's own crash log names addresses, and Apex Radiance's crash report listed native modules only.

**Finding:** read by hand, the Sims 3 Modernization log showed the same script package in two folders
(`ld_MonoPatcher.package`) and a store object installed twice. The game loads one copy of a script assembly name, so the mods built against the other build
break or crash. Nothing in the reports listed the player's mods, and the launcher itself could put a second copy in:
turning a mod on renamed it to `name (2).package` beside another version, and merges, profiles, the hunt and the
uninstall each turned mods on without looking elsewhere in Mods.

**Outcome:** Send logs adds `mods/mods-inventory.txt` with the duplicates first, the launcher's move logs,
`Resource.cfg` and the mods at the last game start; the crash report names the script methods on the crashing thread
([bug-reports history](bug-reports.md)). Every path that turns a mod on goes through one guard (`Mods.SetEnabled` with
the loaded packages): the same bytes drop the extra copy, another version stays off. Adding compares with the Mods
folder read again and with `DCCache`; Health reports *The same mod installed twice*; a duplicate script assembly is a
mod check. Released in 4.3.5.

### 2026-12-04: telling store content already installed

**Context:** a Sims3Pack added as mods could duplicate content the game's launcher had already installed in `DCCache`,
the second way a store object ends up loaded twice.

**Finding:** the format of `dcc.ent` is not known, so the Sims3Pack's `PackageId` cannot be looked up there. The
content databases (`dcdb*.dbc`) are DBPF files whose resource keys and bytes can be read. A first match by resource
keys alone also caught a fix or default replacement of a store item, which shares its keys.

**Outcome:** a package is *Installed with the game's launcher* only when `DCCache` holds every resource with the same
bytes under the same full key, group included, the manifest and name map aside. Matching by `PackageId` is rejected
until `dcc.ent` is understood.

### 2026-12-04: break tests of the mods actions

**Context:** each duplicate fixed above came from a path that moved files without the others' guards. Tests per feature
had not found them.

**Finding:** new break tests (`ModAddBreakTests`, `ModMergeBreakTests`, `ModHuntBreakTests`) fail a step or end the
launcher at every move of adding, profile switches, merge, split, take out, update, the hunt, load order, priority and
the uninstall, with held, read-only, empty, damaged and cut files, copies with the same and other bytes, names in other
case, and up to 300 files. Each asserts that no mod loads twice, none is lost and none stays off without an error. They
found: a profile switch stopped halfway left mods half switched with no record; a split cut short could leave its mods
beside the merged file; a `Resource.cfg` line with a comment after its folder read as no folder; the uninstall's
put-back stopped at the first held mod; load order collided with a turned-off mod's name; an empty package was taken
for a copy of another empty one; two versions ticked in one add both went in on; a held package kept a failed conflict
result until a mod changed.

**Outcome:** all fixed: `profile-switch.json` with *finish* or *put back*, split moves written to `merge.json` before the
first one, comments read after a folder, a put-back that goes on past a held mod, free names in load order. The
conflict scan, measured on 1500 synthetic packages (1.6 GB), went from about 10 s to 1.2 to 1.9 s with an identical
report by opening each package once and comparing shared keys in parallel. Released in 4.3.5.
