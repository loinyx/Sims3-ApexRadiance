# ReShade comparison

Every technique of the downloaded shader packs, run on the same picture by ReShade itself and by Looks, compared pixel
by pixel. It answers "does this .fx give the same picture in Apex Radiance as in ReShade" with a measurement instead of
a sample.

- `rs_harness.cpp`: a plain Direct3D 9 program that shows one picture every frame (1280x720 by default). ReShade's
  `d3d9.dll` (ReShade32.dll from the ReShade installer, unchanged) beside it runs the preset at Present; after the last
  Present the back buffer (D3DSWAPEFFECT_COPY keeps it) is written as raw BGRA. Its window is far outside the desktop.
  ReShade's start banner is gone after 5 s (`TutorialProgress=4`), so the run lasts 7 s.
- `looks_fx_check --render <preset.ini> <in.bgra> <out.bgra> [frames]` (`tools/looks_fx_check`): the same preset as the
  game runs it (Looks' preset parser, its definitions, the catalog's compile, its values, a built-in port through the
  runner), 30 frames on the same picture, the last one written.
- `run_compare.py <work> [--pack <name>]... [--jobs 3]`: for every technique (found by `technique Name` in each `.fx`),
  a preset naming it alone with the `.fx` defaults, both renderers, then the difference. Each pack runs alone with the
  standard effects' `.fxh` headers beside it, the same on both sides. A case that differs runs through ReShade once more:
  an effect with random or timed values differs from itself, and that difference is the yardstick. Writes
  `cases\<pack>\<file_technique>\` (both pictures, the logs, a side-by-side `side.jpg` of ReShade | Apex | difference x8)
  and `results.csv`.

- `run_presets.py <work> [--looks <folder>] [--random N] [--seed S] [--jobs 3] [--rs rs2]`: whole presets, the same way:
  every `.ini` of a Looks folder (read only) and N random ones, each 3 to 5 techniques that were `same` alone and not
  timed, from several packs, every parameter at a random value in its range (from `looks_fx_check --describe` of each
  pack, in `<work>\describe\<pack>.json`). Each preset gets a folder with only the packs it names and one copy of each
  file it names (the best ranked pack's). Writes `pcases\<preset>\` and `presets.csv`.

`<work>` holds `rs\` (`rs_harness.exe`, `d3d9.dll`, `ReShade.ini`), `build\looks_fx_check.exe`,
`apexroot\Shaders\Packs\<pack>\` (a copy of the packs: Looks' scan skips junctions) and `input.bgra`. ReShade.ini:
`EffectSearchPaths` and `TextureSearchPaths` are set per pack by the script; `PreprocessorDefinitions` gives
`RESHADE_DEPTH_INPUT_IS_REVERSED=1` (ReShade's default), so ReShade's empty depth (raw 0) reads far once linearized, as
Looks' empty depth (raw 1.0, compiled with `RESHADE_DEPTH_INPUT_IS_REVERSED=0` for this game's depth) does.

Verdicts: `same` (at most 2 levels apart on every pixel), `same (no change)` (neither changes the picture), `same as
ReShade varies` (within ReShade's own run-to-run difference), `time-dependent`, `close`, `differs`, `Apex fails` /
`ReShade fails` (did not run), `not a technique here` (a name inside an `#if` block that is off).

Not covered: depth effects with a real scene depth (both get an empty one), temporal effects beyond 30 frames, and anything the game itself adds
(Looks' World-only run point and the game's colour curve).
