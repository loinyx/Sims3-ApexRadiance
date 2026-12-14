# Sky Clock Guard: validation

The feature is described in [features/sky-clock-guard.md](../features/sky-clock-guard.md). The sky must keep its hour
when its clock read gives 00:00 away from midnight, and read exactly the game's clock otherwise.

## Automated tests

`tools/sky_clock_guard_test` (x86):

```powershell
powershell -File tools/sky_clock_guard_test/run.ps1 [-Exe <TS3W.exe>]
```

It checks `Guard::Read`: 00:00 or no scene right after 10:42 keeps 10:42 until a clock comes back or 120 s pass (then
the game's 0 until a clock comes back, and the next hold is timed afresh); a real midnight
(23:59 then 00:00), a last clock within 30 minutes of midnight, a sky with no clock yet, another sky and NaN are the
game's. The hook, called as the game calls `0x006FAD00`, returns the game's scene for normal reads, the stand-in at the
kept clock while it is kept (the game's scene untouched) and nothing for a sky with no history. With `-Exe` it checks
that exactly seven clock reads call the scene / clock getter pair.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-08 | `faedecbd` (`release/5.0.0`) | `tools/sky_clock_guard_test -Exe` on the installed TS3W.exe (Steam 1.67.2) | All checks pass; exactly seven clock reads call the scene / clock getters | None |
| 2026-12-08 | branch `release/5.0.0` | `tools/sky_clock_guard_test -Exe` on the installed TS3W.exe (Steam 1.67.2) | All checks pass; reads at `0x00C117F4`, `0x00C1199D`, `0x00C11B61`, `0x00C122A7`, `0x00C130C8`, `0x00C1503D`, `0x00C152B2`, scene getter `0x006FAD00` | None |

## In-game test plan

Not run yet. On the test save, in the morning, with nobody playing:

1. Start: the log has `[SkyClockGuard] On`.
2. Build mode: draw and delete walls, then floor tiles on two stories, for two minutes.
3. Pass: no `[SunShadows] Day/night flip (00:00)` line; the sky stays day. If `[SkyClockGuard] The sky's clock read
   00:00` appears, it is followed by `is back`, and its scene field tells which case the game gives. No
   `is read on thread` warning.
4. Leave to the main menu and enter CAS: no hold line without `is back` or `hold ended` after it.
5. Midnight: let the clock run through 00:00 in Live mode; the sky turns to night and back at the usual edges.
