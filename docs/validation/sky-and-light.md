# Atmosphere: validation

The feature is described in [features/sky-and-light.md](../features/sky-and-light.md). It must:

- Write nothing with the default style, Game (the lamp recorder's pass-through hooks are the only code written).
- Give the built-in styles' curves and values bit for bit as the game would read them from their source packages,
  except the [deliberate deviations](../features/sky-and-light.md#deliberate-deviations).
- Put the game's sky, water, pictures and lamps back live when the page is switched off, Apex is turned off, Settings >
  Reset all runs or a preset's Atmosphere part says so.
- Read style files and imported packages as untrusted input, within the stated bounds.
- Never write `sky+0x9B8`, a released sky or a water list that is still loading.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `tools/sky_light_test/` | Look data alignment, counts, sorted finite times, slot math, samples, never-written fields; the curve evaluator over 0..24 h for every slot; `sky_style.cpp` (styles, edits, `Compile`, file parse and writer); `sky_style_import.cpp` (bounded package reads, and with the two source packages the import against the built-ins bit for bit) | `run.ps1 [-EtherealGlowPackage <path> -DirectorsCutPackage <path>]` | MSVC x86, the Visual Studio Installer folder on PATH; the packages for the import parity |
| `tools/settings_migration_test/` | The old `look` value loading as `style` in settings, presets and Undo | `run.ps1` | MSVC x86 |
| `tools/night_colour_test/` | Night color (`features/night_colour.h`) | `run.ps1` | MSVC x86 |
| `tools/sky_clock_guard_test/` | The sky's clock read ([sky-clock-guard.md](sky-clock-guard.md)) | `run.ps1 [-Exe <TS3W.exe>]` | MSVC x86 |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-24 | 5.0.0 working tree (sea one patch a frame, the rooms' light in a fade) | `tools/sky_light_test` | 230,218 checks, 0 failed, with the order and the bounds of the sea's patches; the import parity was skipped (source packages not on the machine) | CPU |
| 2026-12-24 | 5.0.0 working tree | `tools/ingame_runner` with `-Profiler Frames`, Atmosphere switched off and on twice in a large house in Sunset Valley, 6.9 ms a frame before it | Longest frame of the switch: 190 to 300 ms before these changes, 23 to 63 ms after. Frames of the fade: 14 to 16 ms on average before, 9 to 12 ms after. Within 30 s of entering a lot the fade still takes about 21 ms a frame: the rooms are being lit for the first time | In game, 3840 x 2160 |
| 2026-12-08 | `f4ee63b7` (`release/5.0.0`, after the Atmosphere redesign) | `tools/sky_light_test` | 230,113 checks, 0 failed; the import parity was skipped (source packages not on the machine) | CPU |
| 2026-12-08 | `f4ee63b7` | `perl tools/menu_audit.pl .` | No new findings; no settings key missing from docs/ | None |
| 2026-12-08 | `faedecbd` (`release/5.0.0`) | `tools/sky_light_test` | 230,072 checks, 0 failed; the import parity was skipped (source packages not on the machine) | CPU |
| 2026-12-08 | `faedecbd` | `tools/settings_migration_test` | 33 passed, 0 failed | CPU |
| 2026-12-08 | `faedecbd` | `tools/night_colour_test` | ok | CPU |
| 2026-12-08 | `faedecbd` | `perl tools/menu_audit.pl .`, `tools/i18n_keys.pl` | No new findings against the branch's previous audit; keys current | None |
| Earlier on the branch | Development builds | `tools/sky_light_test` with both source packages | Both packages give the built-ins bit for bit (see [Evidence](../features/sky-and-light.md#evidence)) | CPU |

## In-game test plan

On the automated test save only, with nobody playing:

1. Start with the defaults: Atmosphere on, style Game. **Expected:** the sky, water and lamps are the game's; the log
   has no write from the page.
2. Choose Ethereal Glow, then Director's Cut, in Live mode and while paused. **Expected:** the lighting fades over 5 s;
   no frame with two styles mixed beyond one; no crash; the Style card's status names the source and its line.
3. Hold the eye on the hub and on each drill-in page that has one. **Expected:** 0.25 s fade to the game's sky and back;
   no eye on Lamps and Shadows.
4. Each drill-in page: move each row, then *Put back <Page>* (the undo icon beside the eye). **Expected:** the change shows
   at the next sky update; the card status reads "Changed · <rows>" and goes back to no status; the undo icon leaves
   with the last change; a moved slider's grey tick sits where the style's value is.
5. The states of every page: Atmosphere off (the off line with *Turn on*; Night's first card and Shadows stay live), the
   main menu with no world ("Load a save to see your changes; they are kept"), Sun at night, Night and Lamps by day (the
   time-of-day lines), Seasons on and off (*Edit weather*, the Weather page, the studio's weather tabs, the hub's Weather row), a style
   whose grade differs by weather (*Mixed*), 400-unit rail, a 1000-unit-wide menu, 200 % text, German, Finnish and Greek.
   **Expected:** one state line at a time, nothing cut without its full text on hover or focus, no overlap.
6. Advanced on Sun, Sky & clouds, Fog and Night: pick a weather and a part, move each "…, as picked" row. **Expected:**
   only that weather and those hours change; the main row then shows *Mixed*; moving the main row sets them all again.
7. The Hour & weather studio from the hub and from the links on Sun, Sky & clouds, Water and Night: each part and
   weather tab, zoom by a moment's name and the wheel, *Whole day*, pan; pick, drag (hour and brightness, Esc puts it
   back), add (double-click, Insert, *+ Add a point*) and remove (×, Delete) points; type an hour in the list; a point's
   colour (Exact); *Put back the style* (Yes / No); the ⋯ (both copies, Make like Clear, both put backs); Ctrl+Z / Ctrl+Y
   and the toast's Undo. **Expected:** the sky follows at the next update; the list and the graph pick the same point;
   back returns to the page that opened it; each gesture is one undo step.
8. Water: Waves, Reflection blur, Ripples on the sea and a pond; the links to and from Water & Snow. **Expected:** next
   frame; lakes take WaterDepthFactor at the next load.
9. Director's Cut lamps: turn *Use the style's lamps* off and on in a lit neighbourhood at night. **Expected:** lamps
   placed again live, 16 a frame; the Style row's Reload save chip and the Lamps page's clock note only when that cannot
   be done. A settings file with old `[[lamp]]` edits: the leftover line and its *Put back*.
10. Shadows from the hub and from Overview: each group's rows, Detail on a card below 16384 with a 16384 preset (*Use
    8192*), Tree shadows in map view's clock note, Shadows' *Night* button. **Expected:** each row applies as
    [sun-shadows.md](../features/sun-shadows.md#settings) describes.
11. The Style card: *Save* / *Save as my style*, *Put back*, Export, Import a lighting package (the message slot while busy
    and after), a package put in Sky styles by hand (Found in Sky styles), rename and delete a style file with Undo, the
    still-in-Mods row.
12. Turn off Apex, Settings > Reset all, and a preset with an Atmosphere part. **Expected:** the game's sky, water,
    pictures and lamps come back live.
13. Keyboard: Tab and arrows through every page, Enter into a drill-in and Esc back (focus on the row it came from),
    Delete on a changed slider, the studio's graph and list keys.

## Confirmed in game

- On the 5.0.0 working tree, 2026-12-24, Steam 1.67.2, 3840 x 2160, Sunset Valley: Atmosphere switched off and on in play. The light fades
  over, the rooms follow, and no frame is held (the times are in the table above).
- The scripted in-game run prepared for this release (job `skylight-manual`) has no recorded results.

## Open checks

Everything in the feature page's [Not verified](../features/sky-and-light.md#not-verified) list, in particular:

- The hold eye, and one style changed for another, have not been looked at in game.
- Lamps placed again live, the Lamp light card, and saved single-lamp edits applied.
- The redesigned hub, drill-in pages and the Hour & weather studio (steps 4 to 7 and 13): not seen in game; offline
  renders only (`tools/atmosphere_snapshot`).
- Import of a package other than the two shipped sources; style files applied in a world.
- Other game editions (retail, EA app): the signature-scan addresses.
- Frame cost of the page and of the lamps' re-solves.
