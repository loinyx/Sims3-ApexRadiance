# Looks: validation

The feature is described in [features/looks.md](../features/looks.md). It must:

- Run the built-in shaders of the chosen look in the look's order, with its values, and leave the picture unchanged
  when the card is off, while the eye or the picture-compare key is held, and while comparing with the game.
- Keep the interface out of the look with *Interface without shaders*; never run a depth shader over the interface.
- Run once per game frame, also when the look is split around the scene boundary.
- Store the look as a `looks:`, `gshade:` or `apex:` reference, never an absolute path, and never write in GShade's
  folder; read an older `[patches.GShadeLooks]` and `presetPath` once.
- Refuse oversized or malformed preset files and bound every count read from a file or from the settings.
- Keep the edited values, switches and run order across restarts and undo; go back with *Put every value back* and
  *Back to the look's list*.
- Export a file look with a preset as `Looks/<file name>` and import it with the LUT rules (reuse, numbered name).
- Run the player's own .fx techniques from `Apex Radiance\Shaders\` like the built-in ports, compile them off the render
  thread, never crash on a file the compiler cannot handle, keep includes and textures inside that folder, list only
  what runs, and let a built-in port win over a file of the same name.
- Keep each built-in port within 1 level of its author's original compiled by ReShade's compiler.
- Go online only on Download, to GitHub hosts only; keep only .fx, .fxh and images from a pack, inside
  `Shaders\Packs\<pack>`; never change or remove a downloaded pack except on Update or Remove; fail cleanly (the rest
  of the queue goes on) for a pack gone, a rate limit or no connection.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `tools/looks_shaders_gen.py` | Every built-in port compiles for ps_3_0 with fxc; regenerates `reshade_shaders_hlsl.h` | `python -I tools/looks_shaders_gen.py` | fxc from the Windows SDK (or `FXC`) |
| `tools/looks_fx_check` | The player's .fx: real compile path on a folder of packs, per technique OK or the reason; with `--run` each runnable technique created and run on a Direct3D 9 device; `--catalog` the background scan, preset lookup, built-in priority, missing / refused files; the About licence text | see its README | MSVC, a Direct3D 9 device for `--run`, a folder of packs |
| `tools/looks_fx_check --compare` | Each built-in port against its author's original compiled by the real path, on four pictures and four value sets: max and mean channel difference | see its README | MSVC, a Direct3D 9 device, the originals |
| `tools/looks_fx_check --packs` | Downloaded packs: not compiled before they are wanted, browsing keeps none compiled, counted per pack from the check cache; memory | see its README | MSVC, a scratch folder with `Shaders\Packs\` |
| `tools/looks_fx_check --state` | Device state the passes change is all put back by hand; state block and Strength 0 costs | see its README | MSVC, a Direct3D 9 device |
| `tools/looks_fx_check --cache` | Compile cache: same bytecode as without it, compiled again after a `.fx`, `.fxh` or size change | see its README | MSVC, a scratch folder of packs |
| `tools/looks_fx_check --hashes` | Pictures of two builds (`--compare`, `--run`) the same to the level | see its README | MSVC, a Direct3D 9 device |
| `tools/looks_packs_test` | Pack downloads: allowed hosts, HTTP failures, unpacking (layout, caps, unsafe paths), the list joined with the index and the downloaded folders, the queue with simulated answers (gone, busy, offline, a failed update, Stop the rest), which pack has a missing file; `--real` one real download | see its README | MSVC; network only with `--real` |
| `tools/looks_packs_index.py` | Regenerates `features/looks_packs_index.h` from ReShade's list and GitHub | `python -I tools/looks_packs_index.py` | `gh` signed in |
| `tools/looks_test` | Preset loader, old `apex:` references; licence texts | see its README | MSVC |
| `tools/profile_package_test` | Look ZIP export and import: exact bytes, reuse, numbered name, original kept, mismatched reference refused, built-in looks need no file; Capture part kept or dropped | see its README | MSVC, toml++ |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-04 | 8ba3e58d (public build) | In-game runner, ReShade 6.8.0 (its d3d9.dll, Looks off) against Looks (ReShade's preset empty) on a paused night view of ApexTest-Town, interface shaded: faeriesims_afterglow (meu) with 3 minutes for ReShade to compile its 514 effects, and each of its techniques alone | the look the same tone (median 50 against 49, 5th percentile 23 against 21; the camera had moved, so no pixel difference); each technique alone 3.8 to 4.7 levels apart, as ReShade against itself. With 1 minute ReShade was still compiling and showed the picture without most of the look | ReShade d3d9 and Apex, RTX Remix bridge build, 3840x2160 |
| 2026-12-04 | 85a11937 (public build) | The same runner on heartthrob, Loinyx Preset and Vanilla Enhancer, two ReShade runs of heartthrob for the noise | mean 4.6, 3.8 and 4.5 levels apart (13.8%, 10.4% and 12.5% of pixels over 8), against 5.0 (15.7%) between two ReShade runs; faeriesims_afterglow could not be compared: ReShade's run crashed the game twice while compiling (in ReShade's d3d9.dll, then the NVIDIA driver; Looks off) | ReShade d3d9 and Apex, RTX Remix bridge build, 3840x2160 |
| 2026-12-04 | 8ba3e58d | `looks_fx_check --render`: a technique annotated `enabled = true` listed after the one it follows, and not listed; the float, `.cube` and `framecount` cases against the saved ReShade pictures; the afterglow look in one runner call against its techniques one by one, at 1280x720 and 3840x2160 on a game picture | listed: run in the look's order (0.25 from the expected, 31.9 the other way); not listed: before the file's first technique; the saved cases the same to the level; one call and one by one the same | Direct3D 9 HAL |
| 2026-12-04 | 34ced4db (public build) | In-game runner `looks-edit-modes` (heartthrob, interface shaded, ApexTest-Town: Edit Town, Build Mode from Edit Town, a rotation, back to live) and `smoke` (5 minutes on ApexTest-Town) | both pass; the look drew its 8 shaders throughout, no errors in the log | RTX Remix bridge, 3840x2160 |
| 2026-12-04 | 9e38661a | `tools/reshade_compare/run_presets.py`: 60 more random presets (seed 11) | 56 the same, 2 within ReShade's own variation; DisplayDepth's live preview differs only through the empty-depth value (the same with *Reversed* flipped); one preset 3 levels apart on 1 pixel of 921,600 | ReShade 6.8.0 vs Looks, 1280x720 |
| 2026-12-04 | 078ac696 | `run_presets.py`: the player's 6 looks (Loinyx Preset, Vanilla Enhancer, faeriesims_afterglow and its copy, heartthrob) and 60 random presets of 3 to 5 techniques from several packs, every parameter at a random value in its range | all 6 looks the same (heartthrob within ReShade's own variation); 57 random the same, 6 within ReShade's variation; CRT-Royale with interlacing on 16.7 levels apart: `framecount` started at 1 (fixed in 9e38661a, then the same); DisplayDepth's live preview through the empty depth | ReShade 6.8.0 vs Looks, 1280x720 |
| 2026-12-04 | 0650ec1d | Float images and `.cube`: CubeLUT1D with a curved 33-entry 1D LUT, and R32F, RG32F and RGBA32F textures from a PNG with alpha at three sizes, against ReShade | the same to the level (before: 125.6 and 31.1 levels apart) | ReShade 6.8.0 vs Looks |
| 2026-12-04 | b5f36531 | `looks_fx_check --describe` over the 45 packs (4 at a time), compile time against the build before 0650ec1d | 869 s to 678 s (498 s before each probe failure was confirmed by the real compile), the same techniques and parameters in every pack; BFBFX 168 s to 56 s, UniqFX 94 s to 46 s | offline |
| 2026-12-04 | d5826045 | The 19 timer, frame-count and random cases of that comparison again, with every changing source (timer, frametime, framecount, random, pingpong, date) set to the same fixed value in a copy of their packs | 18 the same (17 to the level, AdaptiveTonemapper within 1); MeshWarp3D 0.9 levels apart, and the same to within 1 with an empty depth of 0: it reads raw depth, and Looks' empty depth is 1.0 where ReShade's is 0 (Smart_Sharp likewise) | Direct3D 9 HAL, no depth |
| 2026-12-04 | d5826045 | `tools/reshade_compare` on the 45 packs of ReShade's official list (597 techniques, 578 real), each alone with its defaults, ReShade 6.8.0 vs Looks on the same picture, as many frames | 497 the same, 57 run in neither (D3D9: compute, bitwise, register limits), 4 run in Looks only; 20 differ only through the timer, frame count or random values (ReShade differs from itself on most). Fixed on the way: includes going up a folder (CRT-Royale), uncompressed DDS images (The Anagrama Collection), a pass sampling its own target (mdapt), a pack file named like a built-in port (RSRetroArch Technicolor) | Direct3D 9 HAL, no depth |
| 2026-12-03 | ac97646a | `tools/reshade_compare`: 223 techniques of 13 packs, each alone with its defaults, ReShade 6.8.0 (its own d3d9.dll) and Looks on the same 1280x720 picture, as many frames | 210 the same (144 within 2 levels, 55 neither changes the picture, 11 within ReShade's own run-to-run difference); 5 fail in both (integer bitwise operators, an output not fully written); MotionFocus runs in Looks only (ReShade on D3D9 runs out of registers); Smart_Sharp reads raw depth and the empty depth differs (0 in ReShade, 1.0 in Looks); MeshWarp3D 0.9 levels apart; RetroTV and FilmGrain random, beyond ReShade's own difference. Before these fixes: 161 the same | Direct3D 9 HAL, no depth |
| 2026-12-03 | 57eb9ac6 (with a temporary per-frame trace) | In-game runner `looks-edit-modes`, the same steps, after the end-of-frame order fix | 16,567 frames, every one "shaded the whole frame" with the copy kept | RTX Remix bridge, 3840x2160 |
| 2026-12-03 | cca3735e (with a temporary per-frame trace) | In-game runner `looks-edit-modes` (heartthrob, *Interface without shaders* off, ApexTest-Town): Edit Town, Build Mode on the home lot from Edit Town, back, one rotation, Build Mode again, back, live mode | 13,736 frames, every one ended "shaded the whole frame" with the unshaded copy kept; none skipped, none without the look, none shaded twice | RTX Remix bridge, 3840x2160 |
| 2026-12-03 | cca3735e | In-game runner, heartthrob on a paused day view of ApexTest-Town, *Interface without shaders* off, against ReShade 5.1 (two ReShade launches for the noise) | mean abs diff 4.54 levels and 13.7% of pixels over 8, against 4.63 and 13.8% between two ReShade runs | ReShade d3d9 and Apex, no bridge |
| 2026-12-03 | cca3735e | In-game runner, the same look recorded at 4 fps | 295 frames, 0 flash frames, steady brightness | RTX Remix bridge |
| 2026-12-03 | cca3735e | `looks_fx_check --state`; `--run` at 3840x2160 on a 514-file ReShade Shaders folder | 0 problems; 472 of 500 techniques run on Direct3D 9, 468 ran, 4 failed (missing texture files, one refused by the driver) | Direct3D 9 HAL |
| 2026-11-20 | 0a0a4e25 (release/4.0.13) | In-game runner, Comic.fx in CAS at On Sims' hair 0% | no outline lines inside the hairstyle (before the 1/16 coverage rule: streaks along faint strands) | RTX Remix bridge (#126 build) |
| 2026-11-20 | release/4.0.12 | `looks_fx_check --run` on SlowSharp (GShade, NiceGuy, gposingway) and Hybred's MicrocontrastReducer | 4 of 4 compile and run; the three that failed with `cannot unroll` take the level-0 last resort | Direct3D 9 HAL |
| 2026-11-20 | release/4.0.12 | `looks_fx_check` on 199 pack files, 4.0.11 against this branch | every row the same | None |
| 2026-11-20 | 4.0.11 (published) | In-game runner, a look of SSDO (GloomAO), MXAO, Flair, MicrocontrastReducer, SlowSharp (NiceGuy) at 3840x2160 | MXAO and Flair left out by the 384 MB cap, the loop shaders `cannot unroll` | RTX Remix bridge |
| 2026-11-20 | release/4.0.12 | The same look | all five drew, no memory warning | RTX Remix bridge |
| 2026-11-20 | release/4.0.12 | The same look | the loop shaders drew; MXAO and Flair left out by the 384 MB cap as before, one warning each in 4 minutes of retries | Native Direct3D 9 |
| 2026-11-14 | PR branch | `looks_shaders_gen.py` | 17 shaders, every entry point compiles | None |
| 2026-11-14 | PR branch | `profile_package_test` (check) | 3880 checks, 0 failures | None |
| 2026-11-14 | PR branch | `looks_fx_check --run` on six packs (131 .fx) | 146 of 148 techniques compile and run on a D3D9 device, 0 failures | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --run --catalog` on safety files and the packs | 9 unsafe files refused; 14 catalog checks, 0 failures | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_test` | 394 checks, 0 failures | None |
| 2026-11-14 | PR branch | `looks_fx_check --compare` (17 ports, 16 runs each, 1920x1080) | every port within 1 level (max 1, mean at most 0.003); Levels with black = white point reported, not counted | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --run` on the 17 originals | 17 of 17 run | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --run --catalog` (dh_anime, dh_ahoh, Vibrance) | 15 catalog checks, 0 failures | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --packs` (Ptho-FX, standard effects, a test pack) | 8 checks, 0 failures | None |
| 2026-11-14 | PR branch | `looks_fx_check --state` (17 ports, 24 user techniques) | 0 changed states not put back by hand | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --cache` (131 .fx) | 131 the same with and without the cache; invalidation 6 of 6 | None |
| 2026-11-14 | PR branch | `looks_fx_check --compare/--run --hashes`, before and after the performance pass | 272 + 146 pictures, the same hashes | Direct3D 9 HAL |
| 2026-11-14 | PR branch | `looks_fx_check --packs` (six packs, three runs) | 17 checks, 0 failures; no pack effect kept | None |
| 2026-11-14 | PR branch | `looks_packs_test --real` | 54 checks, 0 failures; Ptho-FX downloaded through WinHTTP | Network (one pack) |
| 2026-11-14 | 6756d30f | `shaders_menu_test` (Shaders and Capture pages) | 924 cases, 0 layout findings, 0 missing translations | None |
| 2026-11-18 | 9158fce5 | `shaders_menu_test` (24 states at 343, 400 and 900 units, 100% and 200% text, 21 languages; the three modals on 800x600 to 3840x2160 at 100%, 150% and 200%) | 3024 page cases and 945 modal cases, 0 layout findings, 0 missing translations; every modal inside the screen without scrolling | None |
| 2026-11-18 | 9158fce5 | In-game runner, `looks-world-only` with the game UI kept in the F8 screenshot and the look `Vanilla Enhancer (TS3) Hiddencowplant) - Gameplay 2.0` (night save, one start each) | 2 of 2 loads pass; switch off draws "at the end of frame", switch on "before the interface"; the HUD differs by 10 to 20 levels between the two, the world by about 2 | RTX Remix bridge, 3840x2160 |
| 2026-11-14 | 6756d30f | In-game runner `looks-off-on` (Cinematic, night save, ABBA, 8.8 min each) | off 44.4 / 43.8 fps, on 45.0 / 44.3; p99 54.9 / 56.0 ms off, 54.4 / 55.8 on; largest free block after the pan 604 / 632 MB off, 689 / 736 on | RTX Remix bridge (tester's game) |
| 2026-11-14 | 6756d30f | In-game runner `looks-builtin` (five looks) | 5 of 5 load, draw and log no Looks warning (Vivid on a second start: the first froze on the main menu before the world, no Looks line after start-up); largest free block 1398-1485 MB | RTX Remix bridge (tester's game) |

## In-game test plan

The in-game runner covers the start-up part without a person: `looks-off-on` (Shaders off against on with
`apex:Cinematic`, frame times and the largest free block, ABBA) and `looks-builtin` (each built-in look loads with every
shader built in and draws, no `[Looks]` warning or error). Run them with the 4.0.0 queue
([tools/ingame_runner/README.md](../../tools/ingame_runner/README.md#shaders-and-capture-jobs)); how a look looks stays a
manual check below.

1. Image > Color > Shaders, switch on, pick a look from GShade's folder. **Expected:** the status shows its name and
   shader count; the look shows on the scene and on menus.
2. *Interface without shaders* on. **Expected:** the HUD and menus keep their own look; the whole world has the look
   (no squares at the top left) and looks the same as with the switch off (not lighter, brighter or less saturated),
   also after a loading screen or a frame without the game's bloom, and the log shows the look running "before the
   interface, under the game's colour curve".
3. Hold the card's eye, then B over the menu. **Expected:** the game without the look while held.
4. Compare with the game (its shortcut). **Expected:** the look is off with the other effects and comes back.
5. Open a shader, move a slider, restart the game. **Expected:** the changed dot and value are kept; *Put back the
   look's values* restores the .ini value.
6. *Save as a new look…*. **Expected:** Looks\<name>.ini is written and selected under My looks.
7. *Import a preset…* twice with the same file, then with a different file of the same name. **Expected:** the same
   file is reused, then "<name>-1" is created.
8. Turn on a LUT. **Expected:** the note under the card; *Turn off the LUT* turns it off and can be undone.
9. Window at 400 units and text size 200%. **Expected:** rows wrap, nothing is cut off.
10. Ctrl+Shift+L. **Expected:** the look turns off and on, as the card switch does.
11. Put a pack (for example AlucardDH's `Shaders\` and `Textures\`) in `Apex Radiance\Shaders\`, turn Looks on.
    **Expected:** the Shader library card shows "Checking your shaders…", then the count; the game keeps its frame rate
    while it compiles.
12. *Add shaders*, group *Your shaders*, add a technique. **Expected:** it runs, its row shows the .fx file name, its
    sliders change it; the setting survives a restart.
13. Choose a look that names a technique of a file you do not have. **Expected:** "<n> missing" in the subtitle, the
    block "<n> can't run here" under the list with the row "<file>.fx · Not in your Shaders folder" and *Add .fx
    files…*; that button with the file, or *Check again* after copying it, makes it run ("All shaders found").
14. A look with `DH_AhOh@dh_ahoh.fx`. **Expected:** the row "dh_ahoh.fx · Doesn't run in The Sims 3" with no action;
    the game does not crash.
15. A depth effect from the folder (for example DisplayDepth). **Expected:** it runs on the world only, never over the
    interface, with the same depth as the built-in ports.
16. Change the game's resolution, and Alt+Tab out and back in full screen. **Expected:** user effects pause while the
    folder compiles for the new size, then run; no corruption after the device Reset.
17. Developer build, *Live counters*. **Expected:** the GPU memory includes the user effects; the reasons of the files
    that do not run are listed.
18. Installed shaders > Get more packs: *Download* on two packs. **Expected:** ReShade's standard effects download
    first, then the two, one at a time with their percentage in their rows and the download bar; the game keeps
    playing; each moves to Installed packs with "<x> of <y> run here", and its shaders appear in *Add shaders* under its
    name.
19. *Stop the rest* during a download. **Expected:** the current and the waiting packs stop; nothing half-written stays
    in `Shaders\Packs`.
20. Import a preset that uses a pack you do not have (for example one with MXAO). **Expected:** the note card with
    *Download <pack>*; the page stays on the Look tab, the block's row shows "Waiting", then "Downloading <n>%" with a
    spinner; after the download the shaders run without *Check again*.
24. A GShade preset with `MXAO@MXAO 4.0.2 EX.fx` and qUINT not downloaded. **Expected:** the row names qUINT with
    *Download*; after it, MXAO runs from `qUINT_mxao.fx` with the values of the preset's `[MXAO 4.0.2 EX.fx]` section;
    *Export* names qUINT as the pack the preset needs.
25. A look whose `PreprocessorDefinitions` sets a name that the .fx also `#define`s, with packs checking in the
    background. **Expected:** the file compiles once; the log shows no new compile of it at each scan.
21. A downloaded pack's ⋯: *Update*, then *Remove*. **Expected:** the pack is replaced, then gone from the card and from
    *Add shaders*.
22. No network (cable out), *Download*. **Expected:** "No connection to GitHub", the note "No connection; the list may
    be out of date"; the menu does not freeze.
23. Window at 343 units (the default) and text size 200%, both tabs and the Add shaders modal at 720p. **Expected:**
    rows and footers wrap; nothing is cut off without its full text on hover; the modal's Import .fx… and Done stay on
    screen.
26. *Add shaders*, then *Add* on a shader of a pack not on this PC, then two more shaders. **Expected:** the modal stays
    open; the pack's group shows "Downloading <n>%"; the shaders wait in the look as missing rows and run once the pack
    is here; *Done* closes the modal.
27. Look list > *New look*: Start empty, then again with Copy this look while the look has unsaved changes.
    **Expected:** the first writes an empty look and chooses it ("No shaders yet: use Add shaders to build this look");
    the second asks to save or discard first; Discard then Copy this look copies the look as saved.
28. Installed shaders > Get more packs: search for an author. **Expected:** only that author's packs; "No pack matches"
    for a word nothing matches; the menu search does not list the card.
29. Open the menu in live mode and move the camera around mirrors, Sims' portraits and reflections for a minute; watch
    the header while the frame rate changes. **Expected:** the menu never blinks off; the search field and the
    Night/Day pill do not move.

## Confirmed in game

- Nothing yet.

## Open checks

- faeriesims_afterglow (meu) without its ADOF: one in-game Looks run came out lighter and with a violet cast (median
  57, where the same look on a game picture offline gives 50 and the full look in game 49); the repeat recorded no
  frames (the display had gone to sleep). Each technique alone and the full look matched ReShade.
- Every step of the in-game test plan.
- *Interface without shaders* (step 2): where each mode draws and the HUD taking the look with the switch off are
  checked by the runner (Latest results); switching it while the game runs is checked only by the maintainer's eye.
- The Shaders page of 4.0.5 (steps 23 and 26 to 29): checked offline by `shaders_menu_test`; never opened in game
  before the release. The menu's blink (step 29): the cause, an off-screen EndScene before the frame's own, is a
  hypothesis; the runner's run with the menu open logged no such EndScene, and the maintainer saw no blink after it.
- The in-game runner's Looks jobs (`looks-off-on`, `looks-builtin`, `looks-world-only`) name `apex:Cinematic`, a
  built-in look no longer shipped: they fail with "no look chosen" until they name a look of the tester's.
- The missing shaders' rows (steps 13, 14, 20) and the renamed-file lookup (step 24) are checked only by the offline
  harnesses (`looks_packs_test`, `shaders_menu_test`), not in game.
- The player's .fx effects have run only offline on a separate Direct3D 9 device, never in the game: the look of each
  effect, its cost per frame, depth through DepthShare, the state restore around it (and with the RTX Remix bridge),
  the menu layout at 400 units and 200% text, and the scan's effect on frame pacing are unverified.
- Shader packs: only one real download was made (Ptho-FX, from an offline tool); the menu, a large pack, the memory
  that compiled packs keep in the game, and behaviour behind a proxy are unverified.
