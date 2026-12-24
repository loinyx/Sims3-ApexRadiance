# Find Location Guard

A game fix that stops a crash when the game looks for a free spot to place an object (seen with the ocean's
`PlayInOcean.TryPlaceJig`): the search read an object it could not find before checking that it existed. With the fix
the search skips that object, as the game already does a few instructions later.

## Status

| | |
|---|---|
| Availability | Released in 5.0.0 |
| Default | Always on; no menu row |
| Menu | None |
| Configuration | None |
| Source | [`features/find_location_guard.{h,cpp}`](../../features/find_location_guard.cpp) |

## The problem

The game's find-good-location search (Steam 1.67.2: `0x00B10AB0`) walks a list of object ids. For each it looks the
object up (`0x00939560`, NULL when the id has no object) and, when the search has an ignore list (`[ebp+0x50]` items of
8 bytes, `[ebp+0x54]` count), compares the object's id (`+8`, `+0xC`) with each entry. That loop reads `[esi+8]` at
`0x00B11A9C` before the game's own NULL check at `0x00B11ABF`, so a missing object with an ignore list is an access
violation at `0x00B11A9C` with `ESI = 0`.

## How Apex Radiance solves it

1. At start-up one byte pattern (`0x00B11A80`, 31 bytes from `cmp esi,[ebp+8]` to `mov ecx,[esi+8]`) is searched in
   the game executable; it must match exactly once, otherwise the fix stays off.
2. The six bytes at `0x00B11A8F`, `cmp dword ptr [ebp+0x54],0` / `je 0x00B11ABF` (`83 7D 54 00 74 2A`), become
   `test esi,esi` / `je 0x00B11ABF` / `nop` / `nop` (`85 F6 74 2C 90 90`). The jump lands where the replaced one did
   (`0x00B11A93 + 0x2C`).
3. A NULL object now takes the game's own path: `0x00B11ABF` `test esi,esi` / `je 0x00B11AF4`, then `0x00B11B1D`, the
   next id. A count of 0 or less is still caught by `cmp [ebp+0x54],eax` / `jle 0x00B11ABF` at `0x00B11A97`.

## Settings

None.

## Compatibility and interactions

- Only the search's ignore-list check changes; a found object is compared and placed as before.

## Limitations

- EA app 1.69: pattern not checked yet; a build where it is not found once keeps the fix off and logs it.
- The patch is not undone at shutdown (as the other game-fix guards).

## Technical reference

- Log: `[FindLocationGuard] On: the find-good-location search at 0x... skips a missing object`, or `... not found once
  in this game build (...): off`.
- Installed in `InitBody` after the floor draw guard (`apex_main.cpp`), with `MemPatch::WriteCodeBatchSuspended`.

## See also

- [Validation](../validation/find-location-guard.md)
