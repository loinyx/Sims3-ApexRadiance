# Floor Draw Guard: validation

The feature is described in [features/floor-draw-guard.md](../features/floor-draw-guard.md). It must never draw a
freed floor piece and must draw every piece its floor owns.

## Automated tests

`tools/floor_draw_guard_test` (x86):

```powershell
powershell -File tools/floor_draw_guard_test/run.ps1 [-Exe <TS3W.exe>]
```

It builds a floor object with the game's layout: pieces in the map are live and others are not; the rebuild runs the
game's function once and points every slot up to the capacity at the empty piece (none past it); the callback, called
as the game calls it (cdecl, one argument), draws a live piece, skips a freed one and keeps the stack balanced. With
`-Exe` it checks that every pattern matches once, that the call site calls the free function and that the draw pushes
the callback four times.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-06 | branch `release/4.3.9` | `tools/floor_draw_guard_test -Exe` on Steam 1.67.2 TS3W.exe | All checks pass; free `0x00A89CB0`, call site `0x00A9EE60`, callback `0x00A84D00`, draw `0x00A851F0`, 4 pushes | None |
| 2026-12-06 | before the fix | Two crash reports and their minidumps | `TS3W.exe+0x20EFB8` reading `0x15`: piece `[floor+0x2E0][6]` holds another object (vtables `0x00FE3EA0`, `+0x6C` = 1); and `d3d9.dll+0x3C997` after `0x0060EFDC` with declaration `0xF12E2700`; same path through `0x00A84D00` | None |

## In-game test plan

1. Start the game with the fix. **Expected log:** `[FloorDrawGuard] On: ...`.
2. Load a save, enter a lot with several stories, and build or remove floors in Build mode. **Expected:** floors drawn
   as before (no missing floor after the rebuild settles), `remade its pieces` lines; no crash at
   `TS3W.exe+0x20EFB8` or `0x00A84D1B` on the stack.

## Confirmed in game

None yet.

## Open checks

- The log lines in a real session; whether `not in its piece map` ever appears (a second free path).
- The EA app 1.69 build (patterns not checked on it).
