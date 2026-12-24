# Presets: validation

[Presets](../features/presets.md) must preserve existing TOML settings, reject malformed packages and share a selected LUT without overwriting an unrelated file.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `tools/profile_package_test/` | Package parsing, CRC, paths, collisions, rollback and production import/export backend | See harness sources | Windows, TOML headers |
| `tools/developer_mode_check/` | Public build ignores Development and remains in normal mode; the part bits, Shadows included | See harness sources | Windows, C++20 |
| `tools/settings_migration_test/` | The one-time move to the new lighting defaults | `run.ps1` | MSVC x86 |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-23 | 5.0.0 working tree | `profile_package_test` | 4,062 checks passed, a preset's ZIP compressed again inside its folder included, also stored and beside another file | Wine |
| 2026-12-23 | 5.0.0 working tree | Settings file saved by the real code, one run each: good, with a typing mistake, held at the start, held while saving, its `.bak` held, read-only with a typing mistake | The player's file or its `.bak` is whole every time; a failed save waits 10 s | Wine |
| 2026-12-23 | 5.0.0 working tree | Menu drawn with a shader's settings open while another thread saves, 45 s, two runs | 22,864 saves, no crash; without the lock most runs crashed | Wine |
| 2026-12-23 | 5.0.0 working tree | Two presets applied by their keys in turn while another thread saves, menu closed, 25 s, two runs | 34,434 presets applied, 8,455 saves, no crash; with the lock in the menu's frame alone it crashed | Wine |
| 2026-12-22 | Menu refinement (branch, before release) | `profile_package_test` | 4,055 checks passed | clang x86 under Wine |
| 2026-11-05 | `1f76e83` with the 3.0.0 working tree | `settings_migration_test` | 30 passed; `ApexLightingDefaults::Apply` on 75 real tomls of older versions | MSVC x86 |
| 2026-10-09 | 7ddaa214 (release source) | Production package/backend fixture | 3,869 checks passed | Windows files |
| 2026-10-09 | 7ddaa214 | Public developer-mode fixture | Passed | Win32 public |

## In-game test plan

1. Save, apply and import a TOML preset. Expected: only selected categories change.
2. Export a preset with a LUT and import its ZIP on a separate folder setup. Expected: the same LUT is selected, with no manual extraction.
3. Export over an existing final filename and cancel its overwrite confirmation. Expected: the destination stays intact.
4. Assign a shortcut to a personal and a built-in preset, then press each with the menu closed. Expected: the preset applies, a note confirms it and Undo restores the previous settings.
5. Try a combination already used by another preset or by the menu, and a bare letter such as P. Expected: both are refused and the previous keys stay.
6. Type the combination in an Apex text field and in the cheat console. Expected: no preset is applied.
7. Import a ReShade `.ini`, a lighting mod `.package` and a ZIP with both. Expected: the page says what each changes before anything is saved; *Add and apply* shows it in the game and Undo restores the setup.
8. Apply a preset, change one of its settings and choose *Undo*, then *Save changes*. Expected: the first restores the preset's values, the second keeps the new one in the preset.
9. Save a preset, change *Reach* and *Detail* on World > Shadows, then open Presets. Expected: *What you changed* names both rows. Choose *Apply* on the preset's row: the shadows return to the saved ones at once, and *Undo* in the notice brings the new ones back. A preset saved before Shadows were a part leaves them alone.

## Confirmed in game

The test-build gameplay check was completed before release preparation. No detailed scenario-by-scenario confirmation was recorded.

## Open checks

- Native dialog overwrite confirmation and ZIP transfer on a separate computer.
- Extended preset switching and all language layouts.
- Preset shortcuts (2.12.2): steps 4 to 6 in game.
- Import of ReShade presets, lighting mods and ZIPs with several files: steps 7 and 8 in game.
- The look shared by the three built-in presets (3.0.0), on a fresh install: not seen in game.

Release provenance: the combined code was independently reviewed at `7ddaa214a6678cdbc0c9554082c779ffc485fa13`. Subsequent documentation-only edits do not change these code paths. The published release tag records the final source commit.
