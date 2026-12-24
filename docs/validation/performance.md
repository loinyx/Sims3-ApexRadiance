# Performance: validation

Group-level checks for the Performance switches. Each switch has its own validation page (linked below); the group is
described in [features/performance/README.md](../features/performance/README.md). The group must:

- Load all fifteen switches on when no saved choice exists, and keep an explicit saved `enabled = false`.
- Toggle all fifteen from Overview > Performance, enabling *Faster game file lookups* before *Remember missing files* and
  disabling in the reverse order.
- Load a configuration that still contains `[ui] performance_mode`, ignore the key and drop it at the next save.
- Resolve every performance address on Steam 1.67.2 and refuse cleanly elsewhere.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `research\port169\sigcheck.pl` (outside the repository) | Every `GameAddr` signature matches once at the expected place, alternates included | Perl, against `TS3W.exe` | Game executable |
| `perl tools/menu_audit.pl .` | Menu texts, translations, documented keys, ResetDefaults | From the repository root | Perl |

Per-switch harnesses (`tools/dxt_test`, `tools/refpack_test`, `tools/cas_sort_test`) are listed on their switch's page.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-10-22 | `7d69737` | `tools/development/check.ps1 -Suite Smoke` (DXT, RefPack and CAS sort quick checks) | Passed | Offline CPU harnesses |
| 2026-10-22 | `715a410` | `tools/development/check.ps1 -Suite Smoke`; development, public and standard builds | Passed; the three builds without warnings | Offline CPU harnesses, MSVC v143 x86 |
| 2026-09-29 | first performance round | `sigcheck.pl` | 140 of 140 ok, each alternate matches once at the same place | None |
| 2026-09-29 | round 3 ids | `sigcheck.pl` | 147 of 147 ok (every new primary signature and alternate) | None |
| 2026-09-29 | v1.5.0 merge with C6 / C8 | `sigcheck.pl` | 153 of 153 ok | None |
| 2026-09-29 | C6 lifetime hook ids | `sigcheck.pl` | 158 of 158 ok | None |

## In-game test plan

1. Delete the fifteen `[patches.*]` tables of the switches, start the game. **Expected:** all fifteen rows on.
2. Set one switch off, restart. **Expected:** it stays off; Overview > Performance shows off.
3. Overview > Performance off, then on. **Expected:** all fifteen follow; no error notes under the rows.
4. Start with a 2.5.6 configuration that has `[ui] performance_mode`. **Expected:** loads; the key is gone after the
   next save.
5. Turn the Frame Profiler on and off with all switches on (either order). **Expected:** every switch keeps working; the
   profiler's Hooks table names the inner layers.

## Confirmed in game

- 2.5.3: the Performance page split into four cards; Experimental badges removed. This labelling change did not add
  gameplay validation.

## Open checks

- In-game visual and performance validation of the removal of the *Optimize rendering* mode (released in 2.6.0).
- Group switch of fifteen (2.7.0), profile behaviour and default-on loading (not yet confirmed in game).
- Lot Streaming off by default and left alone by the built-in profiles (2.7.0).
- Gameplay frame times of the start-up, lookup, room solve, motion pacing and shared scene copy changes from
  `0405517` to `715a410` together: record frame times while moving the camera over a loaded neighbourhood at night, and
  compare the Tester switches *Window light channel memo* and *Paced relight while moving* off and on. Not yet measured;
  the offline harnesses do not cover it.
- Start-up with developer mode off on Steam 1.67.2 (`70ad305`): the log shows `[Addr] Steam 1.67.2: the fixed addresses
  are used ...` with no signature lines, and the features install earlier in the world load than before; a suspended
  code write after the first takes no new thread snapshot within 1 s.

## Per-switch validation

[Room lighting](performance-room-light-queue.md), [lot lighting](performance-lot-lighting-motion.md),
[wall shading](performance-wall-shading-while-moving.md), [scene nodes](performance-scene-node-budget.md),
[file lookups](performance-resource-lookup-cache.md), [missing files](performance-remember-missing-files.md),
[file lists](performance-file-list-cache.md), [object lookups](performance-object-lookup-index.md),
[text lookups](performance-faster-text-lookups.md),
[texture compression](performance-fast-texture-compression.md), [cache compression](performance-fast-cache-compression.md),
[Sim building](performance-fast-cas-sort.md), [memory](performance-fast-memory.md),
[room to save](performance-room-to-save.md), [window updates](performance-lighter-window-updates.md),
[out of view](performance-skip-out-of-view.md),
[scripts](performance-faster-scripts.md), [Lot Streaming](performance-lot-streaming.md),
[Vulkan driver guard](performance-vulkan-driver-guard.md).
