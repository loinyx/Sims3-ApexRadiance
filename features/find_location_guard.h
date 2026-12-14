#pragma once
// Game fix: the game's find-good-location search no longer crashes on an object it cannot find
// (docs/features/find-location-guard.md).
//
// The search (Steam 1.67.2: 0x00B10AB0, seen with PlayInOcean.TryPlaceJig) walks a list of object ids, looks each up
// (0x00939560, NULL when the id has no object) and, when it has an ignore list ([ebp+0x50] items, [ebp+0x54] count),
// reads obj+8 to compare before its own NULL check at 0x00B11ABF: an access violation at 0x00B11A9C (ESI = 0).
// Guard: the ignore-list count check at 0x00B11A8F (cmp [ebp+54h],0 / je) becomes test esi,esi / je 0x00B11ABF, so a
// NULL object takes the game's own skip path; a count <= 0 is still caught by the cmp / jle at 0x00B11A97.
// Always on, no menu row. Found by byte pattern; not found once: off, logged.
namespace FindLocationGuard {

// After GameAddr::Resolve (game code readable). Once per process; logs the result.
void Install();

} // namespace FindLocationGuard
