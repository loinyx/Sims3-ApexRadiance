# Find Location Guard: validation

The feature is described in [features/find-location-guard.md](../features/find-location-guard.md). The search must
skip an object it cannot find and handle every found object as before.

## Automated tests

`tools/find_location_guard_test` (x86):

```powershell
powershell -File tools/find_location_guard_test/run.ps1 [-Exe <TS3W.exe>]
```

It runs the install on a buffer holding the pattern once (patched to `test esi,esi` / `je` landing where the replaced
`je` landed) and twice (not patched). With `-Exe` it checks that the pattern matches once in the game executable and
is patched the same way.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-08 | `faedecbd` (`release/5.0.0`) | `tools/find_location_guard_test -Exe` on Steam 1.67.2 TS3W.exe | All checks pass (pattern found once and patched) | None |
| 2026-12-07 | branch `release/5.0.0` | `tools/find_location_guard_test -Exe` on Steam 1.67.2 TS3W.exe | All checks pass; pattern at `0x00B11A80` (file offset `0x711A80`), patch at `0x00B11A8F` | None |

## In-game test plan

1. Start the game with the fix. **Expected log:** `[FindLocationGuard] On: ...`.
2. Load a world with an ocean and let Sims play in it (`PlayInOcean`). **Expected:** no crash at `0x00B11A9C`.

## Confirmed in game

None yet.

## Open checks

- In-game run on Steam 1.67.2; EA app 1.69 pattern.
