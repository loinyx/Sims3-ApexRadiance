# Presets

Presets save a chosen set of Apex settings so it can be applied again or shared. The page lists personal presets first, followed by the built-in Apex presets: Performance, Balanced (a balance of looks and speed; not the code defaults, which each row's Reset restores) and Quality. The Performance part carries fifteen switches of the Performance page ([which](performance/README.md#compatibility-and-interactions)) and the lamp lighting mode. The built-in Performance preset sets lamp updates to Classic (easier on the graphics card); Balanced and Quality set Instant (GPU). The menu shows them as a list with the chosen one beside it ([ui.md](../ui.md#presets)). Import also turns a ReShade preset or a lighting mod into a preset.

## Status

| | |
|---|---|
| Availability | Dedicated page and portable ZIP packages: 2.12.0; shortcuts: Released in 2.12.2 Applied chip: Released in 2.18.0. One look on all three built-in presets, which differ only in what is on and in quality levels: Released in 3.0.0. Capture (bit 9, opt-in) and Shaders (bit 10) parts, packs a look needs named and offered on import: Released in 4.0.0. Shadows (bit 12) part: In development (PR [#232](https://github.com/loinyx/Sims3-ApexRadiance/pull/232)). |
| Default | Current settings; importing does not automatically apply a preset |
| Menu | Presets (a workspace of its own on the rail) |
| Configuration | TOML files in `Apex Radiance\Profiles\`; LUTs in `Apex Radiance\LUTs\`; looks in `Apex Radiance\Looks\`; shortcuts in `[ui.profile_shortcuts]` |
| Source | `apex_config.cpp`, `apex_gui.cpp`, `hotkeys.cpp`, `key_combo.h`, `profile_package.h` |

## The problem

A preset referencing a local LUT cannot reproduce its look on another computer unless that LUT is also available. Separate files make sharing harder and can leave missing dependencies.

## How Apex Radiance solves it

Sharing packages the selected preset and its LUT in one ZIP when Color is included and a LUT is selected; a ReShade look from a file (the Shaders part, Image > Shaders) goes in the same way, as `Looks/<filename>`, with the player's own .fx files the look uses as `Shaders/...` when *My own shader files* is on; the preset names the shader packs the look needs, and importing it offers to download those that are missing. Otherwise, the preset can be shared as TOML. Import reads the ZIP directly; manual extraction is unnecessary. A conflicting LUT or look filename is resolved without overwriting a different existing file, and the imported preset references the chosen local filename.

## Settings

The Save, Share and Import pages select the source preset, name, icon and setting categories. Shortcuts and Capture (the Capture options, without the custom video folder and the file counter) are optional and start unchecked. Applying a preset changes only the selected categories. Each preset is a row; *Apply* on it applies the preset in one click (without Shortcuts, Capture and Developer), and the row opens its page, where *What changes* lists the values that differ from the setup and chooses categories.

A preset whose values match the current setup reads **In use**. The check runs at most twice a second while the page is drawn: it compares the preset's parts other than Shortcuts, Capture and Developer with `CaptureProfileState`, numbers within 1/100000, and for the preset applied last only the parts that were applied. Keys the current setup does not have (retired settings, ones the build leaves out) are skipped; the Color part is completed first with the defaults of the keys it lacks, because applying it sets those too (a built-in preset turns the filters off, and says so); when the last applied preset differs, the log names the first differing key once (`[Menu] Preset <name> differs from the current setup at <key>`). It is computed, not stored, so it stays right after a restart or a manual change. When the last applied preset no longer matches, it reads "In use, <n> changes by you" (n as *What you changed* names them); that memory lasts for the session. Another preset that matches takes its place only when it holds every part the last one applied: a preset of Color alone does not hide a change in Shadows. With none applied yet, the matching preset with the most parts is the one in use. Applying or saving only Shortcuts, Capture or Developer does not make a preset the last one applied, and a deleted one is forgotten: a later preset of the same name starts as never applied. While Turn off Apex or Compare holds effects off, the setup compared, saved and shared is the player's own, with them on. Applying a preset then turns Apex back on or ends Compare first, so the parts the preset does not hold keep their state and Undo goes back to that setup. The tables an apply replaces whole (`edits` of Atmosphere; `tweaks`, `defines` and `hair` of Shaders) also differ by keys the setup has and the preset does not.

Personal presets can be **updated** with the setup as it is now, after a confirmation in the bar at the bottom: the same parts, icon and shortcut with the current values. For a preset in use, *Save changes* writes only the parts that were applied; the ones left out keep what they held. **Rename** changes the name and icon and keeps the settings and the shortcut; a name in use is refused. A name is the file's name: letters of any script, digits, spaces, - and _, up to 64 bytes of UTF-8 (64 letters of English, 32 of Russian, 21 of Japanese). An older build does not list a preset whose name has other letters than A to Z or is longer than 32.

## Shortcuts

Each preset, personal or built-in, can have its own key combination. Its page has a Shortcut row, and right-clicking it in the list
offers Set/Change and Remove shortcut; a tag on its row shows the keys, shortened at a `+` with the full
combination on hover. The editor shows the keys as chips while they are held and records keys held together, such as Ctrl+A+S or F6, with optional
Ctrl/Shift/Alt. Letters, digits, Space and punctuation need Ctrl or Alt, because without them they also type into the
game's Sim, lot and save name fields; such combinations are refused in the editor and ignored when loaded. Alone, Enter, Tab, Space, Backspace, Delete and the arrows work the dialog and are not recorded. Save commits; Cancel, the close icon or Esc keep the previous keys. Keys used by another preset, the
menu, search, peek, hold-to-compare, an Apex action or the game's F10 are refused. None are assigned by default.

Pressing the keys applies the preset's parts, the same as Apply with every category it has, except Shortcuts,
Capture and Developer. It does not toggle: pressing again applies the same preset, and another preset's keys switch to it. The
usual Undo toast follows; with the menu closed, a pill at the top center shows the preset's icon and name, like the start note. Key-down events are
queued for the render thread, repeats do not apply again, and Apex text fields and the cheat console keep their
keys. The first key of a multiple-key combination may reach the game before the combination is
recognised.

The keys belong to the player, not the preset: they are saved in `ApexRadiance.toml` under `[ui.profile_shortcuts]`
(the preset's file name, or `#builtin<n>` for Apex presets, mapped to its Windows virtual-key codes) and never in
preset files, so exporting a preset does not share them. Deleting a preset removes its shortcut; Reset all clears
them with the other menu preferences, and its Undo restores them.

## Import

*Import* reads one file and shows what it changes before anything is saved (`ApexConfig::ReadProfileImport`). The kind is
told by the content or the extension:

| File | Becomes |
|---|---|
| Apex `.toml` or `.zip` | The preset with the parts and files it carries |
| ReShade preset (`.ini` with a `Techniques` line) | A preset with only the Shaders part. The file is stored in `Looks`; the packs its effects come from are read from the pack index (`Looks::NeededPacksOf`) and offered as a download |
| Lighting mod (`.package`) | A preset with only the Atmosphere part, converted as in [Import a lighting mod](sky-and-light.md#import-a-lighting-mod); what the conversion leaves out is listed |
| Atmosphere style (`.apexsky`) | A preset with only the Atmosphere part |
| A preset's ZIP compressed again | The same preset, also when all its files are inside one folder of the ZIP |
| Any other ZIP | The files above found in it; with several, *File in the ZIP* chooses which |

The day dial of a lighting mod under review is drawn from memory (`SkyLight::PreviewStyle`). *Already on your PC* lists the
lighting mods of the Mods folder (the scan of Atmosphere) and the ReShade presets beside the game's exe, in
`reshade-presets` and in `1. Shader Presets` (`Looks::FindReShadePresets`). The files are only read.

## Compatibility and interactions

Existing TOML presets, category bits and the `Profiles` and `LUTs` folders remain supported. A preset saved before the Shadows part has no `[patches.SunShadows]` table: applying it leaves Shadows as they are, and *Update with your setup now* keeps its parts; saving under the same name adds the part. A build without the part ignores the table. The built-in presets do not hold it. Keeping the disk folder named `Profiles` avoids moving or losing older presets; visible menu labels use Presets. Public builds hide and ignore Development, including when the imported file contains it. Developer builds retain the explicit activation confirmation.

A preset file put in `Profiles` by hand whose name has characters a preset name cannot have is renamed to the nearest name that
works (`Cinema (1).toml` becomes `Cinema 1.toml`), noted in the log, unless that name is taken. The stars of the Look list and the
looks waiting to be deleted belong to the install: a preset neither saves nor changes them.

## Limitations

A downloaded ZIP is read up to 64 MB, without entering archives inside it. A lighting mod inside a ZIP goes through a temporary file, removed after the read. RAR and 7z archives are not read. A ReShade preset keeps only the effects Apex can run ([looks.md](looks.md)). File and LUT size limits and archive validation reject malformed packages. Export fails if the selected LUT cannot be read. The native save dialog confirms the final filename; Apex does not silently append another extension afterwards.

## Technical reference

Packages contain `profile.toml`, at most one `LUTs/<filename>` entry, at most one `Looks/<filename>` entry, each the file its profile names, and up to 64 `Shaders/Shaders/<name>.fx|.fxh` and `Shaders/Textures/<image>` entries when the profile has a look (72 entries at most). The Shaders part is bit 10; a 3.3.0 development preset whose Color part carried `[patches.Looks]` (no `packs` key) applies it with Color or Shaders. Import checks entry names, sizes, duplicate entries and CRC before writing. Preset writes use exclusive temporary files followed by replacement. Imported LUT, look and shader file creation is exclusive, and a failed import rolls back the files it created.

## Rejected approaches

- Multiple LUT stages and separate dependency-sharing prompts are outside this flow; see [history](../history/2026-10-08-presets-sharing.md).

## See also

- [Validation](../validation/presets.md)
- [History](../history/2026-10-08-presets-sharing.md)
- [LUTs](picture-filters.md#luts)
