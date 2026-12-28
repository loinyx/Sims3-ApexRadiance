# Workflow: build, test, install, diagnose, release

This page is the operating manual for working on Apex Radiance: where things are, how to build and test the ASI and
Apex Launcher, how to install it on the test machine, how to read a problem report and how a version is released. The project rules in
[section 3](#3-project-rules) apply to every change. Framework internals are in [architecture.md](architecture.md).
The earlier combined-build process (Apex inside a fork of Sims3SettingsSetter) is kept in
[history/workflow.md](history/workflow.md).

## Paths

| What | Path |
|---|---|
| This repository | GitHub `loinyx/Sims3-ApexRadiance` |
| Game binaries (`TS3W.exe`, `Sims3LauncherW.exe`, ASIs, an optional DXVK `d3d9.dll`) | `<Game>\Bin\` (for example `...\The Sims 3\Game\Bin\`) |
| Game shaders (read-only reference) | `<Game>\Bin\Shaders_Win32.precomp` |
| Apex Radiance config, log and developer outputs | `%USERPROFILE%\Documents\Electronic Arts\The Sims 3\Apex Radiance\` |
| Official S3SS config and log | `...\The Sims 3\S3SS\` |
| Previous standalone (`S3SSApex.asi`), read once for migration | `...\The Sims 3\S3SS\Apex\` |
| MSBuild | `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe` |
| Apex Launcher source, tests, UI smoke harness | `installer/ApexSetup/`, `installer/ApexSetup.Core/`, `installer/ApexSetup.Tests/`, `installer/ui-smoke/` |
| Apex Launcher data and log (`ApexLauncher.log`) | `%LOCALAPPDATA%\Apex Launcher\` ([data folders and files](features/launcher/data-and-files.md)) |

**Reference setup:** The Sims 3 Steam 1.67.2 with Ultimate ASI Loader as `wininet.dll`, tested both on native
Direct3D 9 and on DXVK.

---

## 1. Build

**Toolchain:** Visual Studio 2022 Build Tools, toolset v143, C++20, Release|Win32, static CRT (`MultiThreaded`),
whole-program optimisation. Dependencies (Dear ImGui with the dx9 and win32 bindings, Microsoft Detours, toml++) come
from vcpkg, triplet `x86-windows-static`, already installed in `vcpkg_installed\`. Always pass
`/p:VcpkgEnableManifest=false` so MSBuild does not try to reinstall them. Libraries: `imgui.lib`, `detours.lib`,
`d3d9.lib`, `d3dcompiler.lib`, `dxguid.lib`, `psapi.lib` and `shell32.lib` (project), plus `ole32.lib`, `version.lib`
and `windowscodecs.lib` through `#pragma comment`.

**Command** (one binary, `Release\ApexRadiance.asi`):

```
"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe" ApexRadiance.sln /p:Configuration=Release /p:Platform=x86 /p:VcpkgEnableManifest=false
```

In PowerShell use the call operator: `& "C:\Program Files (x86)\...\MSBuild.exe" ...`.

- **Public release asset:** build with `/p:ApexFlavorDefines=APEX_NO_DEV_TOOLS`, a separate `Public` output and
  intermediate directory. Publish that `ApexRadiance.asi`; it leaves out developer tools and cannot enable developer
  mode (`build_flavor.h`). The normal `Release` build retains the maintainer's developer tools and stays local.
- **`ApexPublic` is a legacy no-op.** The active public-build switch is `ApexFlavorDefines=APEX_NO_DEV_TOOLS`.
- **Files on disk that are not in `ApexRadiance.vcxproj` are not built.** A new `.cpp` must be added to the project's
  `ClCompile` list.
- `tools/development/build.ps1` runs the build through `tools/development/build_runner.mjs`, which checks the expected
  artifact and keeps the recipe and full log under the ignored `outputs/build/`.

### Development switches (`[dev_build]`)

A development build (`/p:ApexStudyDefines=APEX_DEVELOPMENT_BUILD_FLAVOR`, which defines `kCompiled` in
[`features/dev_switches.h`](../features/dev_switches.h)) reads the `[dev_build]` table of `ApexRadiance.toml` once at
start-up (`DevSwitches::Load`) and logs every value. A missing key reads as on (except `restart_settle`, which reads as off); Save keeps the table because it
preserves tables it does not write. Each switch can be turned off to compare against the previous behaviour.

In every other build the accessors return `kShipped` (true) for the 32 switches that change the game or free memory, and false for the
4 diagnostics and `restart_settle` (not yet measured in game). A switch therefore never needs a menu option to ship; a shipped behaviour
follows the setting named on its page.

| Key | Public build | Effect | Page |
|---|---|---|---|
| `measurements` | Developer only | Address-space owners, game allocation categories and the memory CSVs | [memory-analysis.md](features/memory-analysis.md#development-flavour-measurements) |
| `daylight_log` | Developer only | Logs the sky state that sets outdoor darkness every 5 s and adds an F8 section; no lighting change | [light-diag.md](features/dev-tools/light-diag.md#file-sections) |
| `memory_owners` | Developer only | Apex's own memory by owner (`[ApexMemory]`, F8) | [memory-analysis.md](features/memory-analysis.md#development-flavour-measurements) |
| `restart_settle` | Developer only, off unless set to true | A room restarted again within 2 s is picked for its solve once its restarts stop for 300 ms (at most 1 s of hold); a lamp edit's rooms never wait; the maps a room ends with are the same | [room-light-queue.md](features/performance/room-light-queue.md#restart-settle-development-builds) |
| `active_lot_hold` | Shipped | While the camera moves, Real-time outdoor lamps keep the active lot until another has been the first lit at the high quality for 3 s or the camera has been still for 300 ms; logs each hold | [rt-outdoor-lamps.md](features/night-lighting/rt-outdoor-lamps.md#active-lot-switch-while-the-camera-moves) |
| `lamp_edit_lot_only` | Shipped | A lamp edit sends again the rooms near openings of the edited lamp's lot only, not of every lot; an edit whose lot is not known still sends every lot's |
| `room_solve_causes` | Developer only | Counts who sends rooms to the solve: invalidates by caller, finished solves by class and room, camera settled, stopped or moving (`[RoomSolveCauses]` every minute); no lighting change | [room-light-queue.md](features/performance/room-light-queue.md#measuring-who-sends-rooms-to-the-solve) |
| `release_debug_buffers` | Shipped | Gives back F7, F6 and F8 buffers once they are no longer needed | [memory-analysis.md](features/memory-analysis.md#development-flavour-measurements) |
| `left_lot_release` | Shipped | Gives back Quick outdoor lamp edits' kept parts of rooms no loaded lot holds (two 10 s sweeps in a row), Real-time outdoor lamps' CPU copy of the occluders once uploaded, and the mask texture of a lot not drawn for 2 minutes (made again at its next draw) | [performance/README.md](features/performance/README.md#the-switches) |
| `draw_reads_nowait` | Shipped | Buffer reads in draw hooks never wait for the GPU (three busy answers, then wait) | [lot-light-pass.md](features/night-lighting/lot-light-pass.md#lamp-shade-on-lot-ground-groundshadow) |
| `occlusion_relight` | Shipped | An unchanged mesh occlusion scene is not published again | [level-light-share.md](features/night-lighting/level-light-share.md#closed-floor-guards-directional-weights-and-the-retired-mesh-blockers) |
| `room_drain_budget` | Shipped | Extra room solves never start a step the budget cannot hold | [room-light-queue.md](features/performance/room-light-queue.md#automatic-lamps-first-and-the-step-budget) |
| `allocator_trim` | Shipped | The game allocator's own trim every 60 s and before saves | [fast-memory.md](features/performance/fast-memory.md#allocator-trim-and-top-down-large-blocks) |
| `allocator_top_down` | Shipped | The game allocator's large blocks from the top of the address space | [fast-memory.md](features/performance/fast-memory.md#allocator-trim-and-top-down-large-blocks) |
| `mono_cores_bottom` | Developer only, off unless set | The Mono sub-heap's cores stay bottom-up while the other large blocks go to the top | [fast-memory.md](features/performance/fast-memory.md#address-space-experiments-not-shipped) |
| `big_block_reuse` | Developer only, off unless set | Freed large blocks kept reserved and recommitted for the next block of their size | [fast-memory.md](features/performance/fast-memory.md#address-space-experiments-not-shipped) |
| `stream_arena` | Developer only, off unless set | Memory stream buffers from one 48 MB arena | [fast-memory.md](features/performance/fast-memory.md#address-space-experiments-not-shipped) |
| `stream_arena_grow`, `_scratch`, `_package`, `_assemble`, `_verify` | Developer only, off unless set (need `stream_arena`) | Faster growth of small streams and growth in place; the compressor's tables, the package writer's buffers and the block assembler's buffer from the arena; checks of freed and unwritten bytes (`_verify` = 0, 1 or 2) | [fast-memory.md](features/performance/fast-memory.md#address-space-experiments-not-shipped) |
| `draw_light_cache`, `lazy_shader_restore`, `draw_light_cache_check` | Developer only, off unless set | An outdoor object's lamp pick kept by draw; its patched shader pair left bound until a draw needs the game's; both checked against the computed path | [per-draw-light-cache.md](features/performance/per-draw-light-cache.md) |
| `foliage_vertex_lamps` | Shipped | Lamp light on instanced foliage per vertex | [foliage.md](features/night-lighting/foliage.md#per-vertex-lamps-and-crown-shade) |
| `canopy_ground_shadow` | Shipped | Tree and bush crowns as porous occluders on lot ground | [foliage.md](features/night-lighting/foliage.md#per-vertex-lamps-and-crown-shade) |
| `auto_light_priority` | Shipped | A lamp switched on automatically puts its own room first | [room-light-queue.md](features/performance/room-light-queue.md#automatic-lamps-first-and-the-step-budget) |
| `lamp_visibility_memo` | Shipped | A lamp's wall and slab test is kept while its inputs are unchanged | [level-light-share.md](features/night-lighting/level-light-share.md#cost) |
| `indoor_lamp_walls` | Shipped | A lamp taken through a floor opening is also stopped by the walls of its own story and of the receiving story | [stairwells.md](features/night-lighting/stairwells.md), [level-light-share.md](features/night-lighting/level-light-share.md) |
| `arch_ambient` | Shipped | A floor near an arch takes the neighbour's higher ambient, fading over 1.5 m | [arches.md](features/night-lighting/arches.md) |
| `basis_lamp_law` | Shipped | Every lamp's part of a directional map sample objects read follows the lamp law walls and floors take (no saturated rig colour near a lamp) | [level-light-share.md](features/night-lighting/level-light-share.md) |
| `basis_wall_filter` | Shipped | Directional maps read without blending across a wall (stairs, window parts, furniture's floor reads); floor maps' smooth read off the walls; a room's own lamps tested against its walls in the directional maps | [stairs.md](features/night-lighting/stairs.md) |
| `hard_wall_tops` | Shipped | A full wall under a ceiling has a hard top in the grid walk | [arches.md](features/night-lighting/arches.md) |
| `stair_height_light` | Shipped | A lamp of the story above lights the stairwell tiles from 1.5 m higher | [stairwells.md](features/night-lighting/stairwells.md) |
| `steady_indoor_light` | Shipped | Indoor light no longer tests the screen-collected meshes; one resend per lamp edit | [arches.md](features/night-lighting/arches.md) |
| `inner_norm_settle` | Shipped | Same-story imports use the receiving room's settled normalisation | [arches.md](features/night-lighting/arches.md) |
| `soft_opening_edges` | Shipped | A lamp cone through an arch or door spreads its edge over 0.3 m | [arches.md](features/night-lighting/arches.md) |
| `stair_room_fill` | Shipped | Stairs take their tile's room ambient as fill | [stairs.md](features/night-lighting/stairs.md) |
| `opening_bounce` | Shipped | A share of the other room's ambient through a stairwell opening | [stairwells.md](features/night-lighting/stairwells.md) |
| `stair_floor_tone` | Shipped | Stairs take the floor's tone curve | [stairs.md](features/night-lighting/stairs.md) |
| `stair_story_blend` | Shipped | Stairs blend with the story above by height | [stairs.md](features/night-lighting/stairs.md) |
| `no_opening_band` | Shipped | No band of the lower room's ambient beside a stairwell opening | [stairwells.md](features/night-lighting/stairwells.md) |
| `stairwell_bounce` | Shipped | Second bounce on the walls above and ceiling bounce onto the floor above | [stairwells.md](features/night-lighting/stairwells.md) |
| `borrowed_light_adapt` | Shipped | Partial adaptation (square root, at most x2) of rooms lit only from another story | [stairwells.md](features/night-lighting/stairwells.md) |
| `soft_slab_edges` | Shipped | Penumbra of a 0.25 m lamp disc at a floor opening's edge | [stairwells.md](features/night-lighting/stairwells.md) |
| `room_fill` | Shipped | Rooms lit only from another story take back their own reflected light | [stairwells.md](features/night-lighting/stairwells.md) |
| `lot_build_share` | Shipped | The load stages of every streaming lot share one build budget per frame | [lot-streaming.md](features/performance/lot-streaming.md#shared-lot-build-time) |
| `open_rooms_above` | Shipped | Room 0 of a story takes the lamps of the story below's double-height rooms (the upper half of their walls) | [level-light-share.md](features/night-lighting/level-light-share.md#double-height-rooms) |
| `cross_room_shadows` | Shipped | A lamp of another room is also tested against the furniture of rooms joined by an arch; a room's own lamps are unchanged | [arches.md](features/night-lighting/arches.md) |
| `tone_soft` | Shipped | Physical rooms take the tone curve without its step at mean 0.01 | [arches.md](features/night-lighting/arches.md) |
| `glass_share` | Shipped | Light through glass loses the window's pass per pane, after the soft cut | [arches.md](features/night-lighting/arches.md) |
| `room_bounce` | Shipped | A lit room's light through its arches, as a form factor of each opening | [arches.md](features/night-lighting/arches.md) |
| `chair_arm_caps` | Shipped | The GPU's copy of a box-type chair or sofa's blockers takes short arms and a level cap: no thin streak past the seat's shadow | [gpu-room-lamps.md](features/night-lighting/gpu-room-lamps.md) |
| `sphere_cut_fade` | Shipped | The game's record sphere ends a furniture band with a 0.12 m fade, not a step: no crisp round arc at a shadow's end | [gpu-room-lamps.md](features/night-lighting/gpu-room-lamps.md) |
| `live_object_tables` | Shipped | A dragged object's shadow follows it in every frame instead of waiting for the room's solve | [gpu-room-lamps.md](features/night-lighting/gpu-room-lamps.md) |
| `twilight_handover` | Shipped | Sun and moon light fade to 0 within 15 game minutes of the day/night flip, where direction, Darkness and moon swap; off, the game's one-frame flip | [sun-shadows.md](features/sun-shadows.md) |
| `lamp_shadow_probe` | Developer only, off unless set to true | Times the sun caster pass (`0x006EC0C0`) from its call in the frame and logs its object records and tree entries every 10 s (`[LampShadowProbe]`, Sun Shadows on); no change on screen | [sun-shadows.md](features/sun-shadows.md#lamp-mesh-shadows-planned) |
| `sun_lamp_level` | Shipped | Outdoor lamp light fades with the sun's height at dawn and dusk; off, it follows the sky's level, which snaps in half a second at dawn | [rt-outdoor-lamps.md](features/night-lighting/rt-outdoor-lamps.md) |


### Apex Launcher

Apex Launcher ([features/launcher/](features/launcher/README.md)) is a separate C# solution under `installer/`: the
WinUI 3 window (`ApexSetup`, assembly `ApexLauncher`), its logic (`ApexSetup.Core`) and the tests (`ApexSetup.Tests`).
It needs the .NET 8 SDK on Windows (x64); the Windows App SDK comes from NuGet on the first build. Run from the
repository root:

```
dotnet build installer/ApexSetup -c Release                              # build the window
dotnet run --project installer/ApexSetup.Tests -c Release                 # offline tests, no game, no network
dotnet publish installer/ApexSetup -c Release -o installer/publish        # one self-contained exe: installer/publish/ApexLauncher.exe
```

- Every change to the launcher raises `<Version>` in `installer/ApexSetup/ApexSetup.csproj` (patch for fixes and
  texts, minor for features): installed launchers update only to a higher version ([self-update](features/launcher/self-update.md)).
- Start a test copy with its own data and Documents folders so it never touches the player's launcher, mods or saves:
  `APEX_LAUNCHER_LOCALAPPDATA`, `APEX_SETUP_DOCUMENTS`, `APEX_LAUNCHER_PORTABLE=1`, and `APEX_SETUP_DRY_RUN=1` to write
  nothing to the game or the drivers ([test variables](features/launcher/data-and-files.md#technical-reference)).
- The UI smoke harness and the Mods harness drive the published exe through UI Automation; how to run them and their
  latest results are on the [validation page](validation/installer.md#automated-tests).
- New launcher texts go into every `installer/ApexSetup/Strings.<code>.cs` table ([languages](features/launcher/languages.md)).
- Look and layout follow the [design system](launcher-design.md); `DesignTests` checks its rules.

---

## 2. Install

Install only with the game closed.

1. **Close the game and the launcher.** Neither `TS3W.exe` nor `Sims3LauncherW.exe` may be running (the launcher also
   holds `d3d9.dll` and files in `Bin`). Check with `tasklist | findstr /i "TS3W Sims3Launcher"`. Never copy into `Bin`
   while either is open, and never end the game process without asking.
2. **Back up first.** Copy the installed `Bin\ApexRadiance.asi` (the first time, the old `Bin\S3SSApex.asi`) and the
   configuration into a backup folder outside the game.
3. Copy `Release\ApexRadiance.asi` into `<Game>\Bin\`.
4. **Exactly one copy of the mod in `Bin`.** Delete the old `S3SSApex.asi` (previous standalone and combined-build
   name). The official `Sims3SettingsSetter.asi` stays next to `ApexRadiance.asi`. A leftover `S3SSApex.asi` is
   detected: if it loaded first, Apex Radiance stays idle and only writes an error to its log; otherwise the old one
   stays idle and Apex Radiance shows a banner. The old combined build makes Apex Radiance keep its features off
   ([architecture.md, section 11](architecture.md#11-coexisting-with-official-s3ss)).
5. Settings are not in the `.asi`. They live in `Documents\Electronic Arts\The Sims 3\Apex Radiance\ApexRadiance.toml`.
   On the first start without it, Apex Radiance copies `...\S3SS\Apex\Apex.toml` (previous standalone) as it is, else
   migrates the Apex tables from `...\S3SS\S3SS.toml` (combined build), backing it up as `S3SS.toml.pre-split.bak`.
   Developer mode applies only from the next game start.
6. Write down what to test and what to look for, so the result can be recorded in the validation page.

---

## 3. Project rules

The rules for every change are in [AGENTS.md](../AGENTS.md) (evidence before patches, English source text and
translations, menu review, credits, what is never committed) and [PUBLIC-TEXT-POLICY.md](PUBLIC-TEXT-POLICY.md).
In addition:

- **Name:** visible text says "Apex Radiance" (full: "Apex Radiance for The Sims 3") through `APEX_PRODUCT_NAME` and
  `APEX_PRODUCT_TAGLINE` in `apex_version.h`; the file is `ApexRadiance.asi`. Internal identifiers keep "Apex"
  (namespaces, `ApexPatch`, `APEX_` macros, `apex_*` source files).
- **Scope:** HDR output, Native HDR, Smooth Streaming, Script GC Scheduler and Service Frame Budget stay removed
  ([removed-features.md](removed-features.md)). Ambient Occlusion is a standalone GTAO feature
  ([features/ambient-occlusion.md](features/ambient-occlusion.md)).
- **License:** the project is MIT licensed ([LICENSE](../LICENSE)). The framework was written from scratch after the
  design of sims3fiend's Sims3SettingsSetter, credited in the README and Settings > About; no upstream files are
  included.

---

## 4. Testing

Most Apex Radiance code patches a game that cannot run under a test framework. Offline harnesses in `tools/` cover what
can be checked without the game: shader patchers over the real shader package, production policies extracted from
the source, GPU readback of Apex's own HLSL, and codec equivalence against translations of the game's functions. Each
feature's validation page (`docs/validation/<feature>.md`) lists its harnesses, how to run them and the latest results.
Apex Launcher has its own C# tests and UI harnesses ([Apex Launcher](#apex-launcher), [validation](validation/installer.md)).

### Conventions

| Convention | Rule |
|---|---|
| Location | One folder per harness, `tools/<name>_test/` or `tools/<name>_check/`, with a `README.md` when it needs arguments or fixtures |
| Read-only | A harness never writes into the game folder, the capture folders or the repository. The [in-game runner](#in-game-runner) is the exception: it installs into the game and user folders for the length of a run and puts every file back. It prints to stdout. Compiler outputs and any scratch file go to an `-OutDir` / scratch directory (default under `%TEMP%`). Never write many files from a test executable: security software may flag it |
| Game closed | Harnesses do not attach to `TS3W.exe` and never install anything into the game. Run them with the game closed so the GPU and the shader package are not in use. The [in-game runner](#in-game-runner) is the exception, with its own safety rules |
| Runner | `run.ps1`, or `run_<topic>.ps1` for a sub-suite (for example `tools/terrain_lighting_test/run_queue_checks.ps1`). The runner compiles the harness with `cl.exe` and runs it, throwing on a compile error or a non-zero exit code |
| Compiler | MSVC x86 (`cl.exe`). Runners dot-source `tools/terrain_lighting_test/compiler_env.ps1` and call `Initialize-TerrainCompiler`, which finds Visual Studio with `vswhere`, runs `VsDevCmd.bat -arch=x86 -host_arch=x64` once and imports `PATH`, `INCLUDE`, `LIB` and `LIBPATH` (nested suites reuse an already initialised toolchain). Harnesses without a runner give their `cl` command in their README, to run from an x86 developer prompt |
| Production code | Harnesses compile the production source (`features/shader_patches.cpp`, policy headers) or extract the exact production function from it at run time. An extraction fails loudly when the source boundaries change, so the fixture never silently tests stale code |
| Baselines | Optional `-ReferenceSource`, `-Baseline` or `-SourcePath` arguments take a source snapshot of the parent commit, so old and new behaviour are compared on the same fixtures |
| GPU | GPU checks create a real Direct3D 9 HAL device on a small hidden window (16x16 or 64x64 back buffer) and read pixels back. By default this is native D3D9. To check the game's backend, place the game's DXVK `d3d9.dll` next to the test executable in the output folder (never the other way round); harnesses print the loaded `d3d9.dll` path and the adapter so the backend is recorded |
| Fixtures | Captured shaders (`PS_<hash>.bin`, `VS_<hash>.bin` from Light Probe captures) and `Shaders_Win32.precomp` are read from their original location and never copied into the repository |
| Result | Each executable prints `N checks, 0 failures` (or its own counters, such as `checks: N; failures: 0`) and returns a non-zero exit code on any failure. A missing fixture or an unavailable D3D9 device is a failure, not a skip |

### What a passing harness proves

A fixture proves that a code path behaves as specified on the inputs it constructs: a patcher accepts or refuses a
shader, a policy picks the right action, a shader renders the expected pixels, a codec is bit-identical to the game's.
It does **not** prove what the player sees in game, frame times, or behaviour on scenes, mods or drivers the fixture
does not model. Record a harness result in the validation page with its date, commit, harness, result and backend, and
keep in-game confirmation as a separate item.

### Suites

`tools/development/check.ps1 -Suite <name>` runs a group of harnesses that need no game files and throws on the first
failure; CI runs `Smoke` and `Lighting`.

| Suite | Runs |
|---|---|
| `Smoke` / `Full` | DXT and RefPack codecs, CAS triangle sort (`Full`: the long variants) |
| `Lighting` | `tools/stairwell_bounce_test/`, `tools/opening_bounce_test/`, `tools/arch_ambient_test/`, `tools/lighting_prepare_test/`, `tools/render_cost_test/`, `tools/lighting_restart_test/` (pure lighting helpers, no captures) |

### Harnesses

| Harness | Covers |
|---|---|
| `tools/ao_receiver_test/` | Sim receiver shader copies for Ambient Occlusion, composite rendering, extracted production replay order (`run_runtime_checks.ps1`) |
| `tools/arch_ambient_test/` | Room ambient through arches (`features/arch_ambient.h`, `run.ps1`) |
| `tools/basis_shadow_check/` | Stairs on the directional maps: wall mask, floor-map read, room fill, floor tone and story blend on the game's stair and object shaders (`run.ps1 -Precomp <Shaders_Win32.precomp> -Captures <folder>`, native D3D9) |
| `tools/canopy_test/` | Crowns as porous occluders (`features/foliage_canopy.h`, `run.ps1`) |
| `tools/tree_casters_test/` | Tree shadows on plants: which trees are added to the sun shadow pass, the hold and liveness (`features/tree_casters.h`, `run.ps1`) |
| `tools/basis_test/` | Smooth room light patches (`PatchBasisSmooth`, `PatchIndoorBasis`) on captured shaders, with disassembly |
| `tools/cas_sort_test/` | Fast CAS triangle sort against the translation of `0x005D1960` |
| `tools/developer_mode_check/` | Developer-mode persistence and profile handling (`prepare.py` builds the fixture) |
| `tools/foliage_vertex_test/` | Per-vertex foliage lamps on the captured foliage and trunk vertex shaders against a CPU reference (`run.ps1 -Shader <vs.bin> -Trunk <vs.bin>`, native D3D9) |
| `tools/game_alloc_categories_test/` | The development flavour's game allocation category tables under concurrency (`run.ps1`) |
| `tools/crt_math_test/` | CRT math replaced in hot code: `Pow2` against `std::ldexp` over every half value, `ApexMath::Hypot` against `std::hypot` over random pairs (`run.ps1`) |
| `tools/delegate_sig_fix_test/` | Delegate signature fix: the stub inside the game's check sequence (crash memory, `Object[]`, other parameter), the pattern and call target in TS3W.exe (`run.ps1 [-Exe <TS3W.exe>]`) |
| `tools/save_name_fix_test/` | Save name fix: the patch's offsets and branches, both patterns in the game's script assembly (`run.ps1 [-Dll <Sims3GameplaySystems.dll>]`) |
| `tools/bone_index_guard_test/` | Bone index guard: Apex's getter called as the game calls it (valid index, past the list, empty list, stack balance), the pattern in TS3W.exe (`run.ps1 [-Exe <TS3W.exe>]`) |
| `tools/lot_wait_test/` | Full lot budget during lot waits: the start and done hooks with stand-in originals (arguments, edx:eax result, stack balance), open and close by key, full table, switch off, the 120 s ceiling, both signatures in TS3W.exe (`run.ps1 [-Exe <TS3W.exe>]`) |
| `tools/dxt_test/` | Fast DXT1 / DXT5 encoder against the translation of `0x006152F0` / `0x006154B0` |
| `tools/second_device_probe/` | In game, never shipped: an ASI that makes and releases a throwaway Direct3D 9 device the way Turbo Simulation Engine does, before or after the game's first frame (Display, the RTX Remix bridge's second-device answer) |
| `tools/i18n_check/` | Translation tables: conflicts, missing languages, placeholder and `##id` mismatches; coverage and stale keys of the other languages; `i18n/keys.tsv` up to date (`tools/i18n_keys.pl` writes it) |
| `tools/liveness_prune_test/` | Pruning of per-story caches by live story managers (`features/liveness_prune.h`, `run.ps1`) |
| `tools/loading_gate_test/` | Loaded-world reader and the extracted start-notice and Depth Blur loading guards (`run.ps1`) |
| `tools/looks_rest_test/` | Looks: ReShade Effect Shader Toggler configurations (`features/looks_rest.cpp`): the .ini parser as REST reads it, CRC32, which techniques a group takes, render-target size matching; optionally lists a given .ini |
| `tools/looks_test/` | Looks: the preset loader (values, definitions, old `apex:` references) and the in-game licence texts against `LICENSES.md` |
| `tools/lot_streaming_test/` | Lot Streaming: the shared lot build time decision and a replay of recorded lot loads, the detailed-lot hysteresis model, the Steam bytes (`run.ps1 [-CsvDir <folder>] [-Exe <TS3W.exe>]`) |
| `tools/settings_migration_test/` | The one-time move to the new lighting defaults: old defaults move, choices stay, new values are the registered ones (`run.ps1`) |
| `tools/shader_refusals_test/` | Shaders that used to be refused, on hand-built bytecode: a vertex shader writing its own TEXCOORDk, the indoor diffuse chain in its two glossy shapes (`run.ps1`) |
| `tools/room_solve_causes_test/` | Room solve causes counters (camera state, callers, classes and rooms, full tables) and the restart settle rule (bursts, quiet, 1 s cap, table overflow) (`run.ps1`) |
| `tools/memory_owners_test/` | Apex memory by owner: `operator new` counts, container estimates, Direct3D resources on a real device (`run.ps1`, native D3D9 and DXVK) |
| `tools/mesh_occlusion_test/` | The mesh blockers' collector, BVH and replacement policy (`run.ps1 -OpaqueShader <ps.bin> -CutoutShader <ps.bin> -Standard` or `-Development`) |
| `tools/opening_bounce_test/` | Bounce light through floor openings (`features/opening_bounce.h`, `run.ps1`) |
| `tools/post_scene_test/` | Post-scene boundary and the camera read from the game, on a native D3D9 device |
| `tools/sun_windows_test/` | Window Sunlight's windows without the game: panes and openings, wall faces, outlines on the screen, the light of a room's lamps |
| `tools/shadow_receivers_test/` | Shadows' softness on every shadow receiver of the game's shader package (needs the installed package) |
| `tools/shadow_square_test/` | Shadows: the shadow square moves in whole texels, so the edges of shadows stay still while the camera moves |
| `tools/sun_rays_test/` | Window Sunlight (`patches/sun_rays_patch.cpp`): whole frames drawn on a native D3D9 device and compared with ray casting (`run.ps1`) |
| `tools/unseen_draws_test/` | Skip what's out of view: which shadow casters and which water a camera needs, against random rays (`features/unseen_math.h`, `run.ps1`) |
| `tools/refpack_test/` | Fast RefPack compressor against the game's decompressor and compressor |
| `tools/menu_check/` | The design of the real menu, page by page and after a click; the placeholders and conflicts of the translation tables (Linux, Wine) |
| `tools/report_check/` | Report a problem: capture storage, recorder, overlay clock and loading gate |
| `tools/room_ambient_test/` | Room updater policy and Rooms at Night recovery (`run.ps1`) |
| `tools/room_structure_test/` | Structural room edits (`run.ps1`) |
| `tools/room_map_smooth_check/` | Smooth light maps: the room-lit shader pattern over the precomp and captures, the copies (disassembly, native creation under the device's caps), the paired vertex shaders' uv scale, GPU pixels against a CPU B-spline with the wall band clamp, the dither offset (`run.ps1 -Precomp <Shaders_Win32.precomp> [-Captures <folder>]`) |
| `tools/roofed_openings_test/` | Outdoor and indoor light through openings: story grid walk, roofed rooms' doors, openings into roofed rooms, foundation sides (`run.ps1`) |
| `tools/sky_clock_guard_test/` | Sky clock guard: the kept hour, the hook as the game calls it, the seven clock reads in the game (`run.ps1 [-Exe <TS3W.exe>]`) |
| `tools/spatial_aa_check/` | Spatial SMAA compilation and rendering |
| `tools/stairwell_bounce_test/` | Second bounce through a stairwell opening, room fill, borrowed-light normalisation, slab edge penumbra (`features/stairwell_bounce.h`, `features/penumbra.h`, `run.ps1`) |
| `tools/temporal_check/` | Temporal jitter refusal and reprojection for Edge Smoothing |
| `tools/terrain_lighting_test/` | Terrain lighting policies, shader patches, sampler guard, queue, resources, lamp state, dispatch, world pool, indoor stories, lot UV, ground scale (`run.ps1` and `run_*.ps1`) |
| `tools/wall_indoor_check/` | Outside walls' and outdoor floors' indoor texels (`PatchWallScale`, `PatchBakedAtlasPs`): every ps_3_0 ExteriorWall shader, the outdoor floor copies and captured ps_3_0 shaders on a native device, unmarked pixels bit for bit as before, marked ones the map alone (`run.ps1 -Precomp <Shaders_Win32.precomp> [-Captures <folder>]`) |
| `tools/water_lamp_check/` | Water lamp shader equivalence and highlights |
| `tools/world_lamp_test/` | World lamp eligibility policy |

### In-game runner

[`tools/ingame_runner/`](../tools/ingame_runner/README.md) runs features in the real game, unattended: it installs a
built ASI and a test agent (a script mod), starts the game once per load with that load's `ApexRadiance.toml`, loads
a test save, drives the job's steps (speed, camera pan, saves, reloads), checks `ApexRadiance_LOG.txt` against the
job's expected and failure lines, records frame times when asked and restores every file it replaced. A feature is
compared as separate game starts in ABBA order. It is the one tool that starts the game; it refuses to run while the
game or the launcher is open, and after an interrupted run until `run.ps1 -Restore` put the player's files back. How
to run it, write a job and add a step is in its README; how a feature is triggered and compared is in
[METHODOLOGY.md](../tools/ingame_runner/METHODOLOGY.md). `tools/ingame_runner/selftest.ps1` checks it offline.

### Shader-patch changes

`Shaders_Win32.precomp` holds every game shader and is the coverage reference (for example the 58 ExteriorWall pixel
shaders in `wall_lamp_table.h`). Shader-patch changes are tested over every captured shader before a game test,
disassembling the result with `D3DDisassemble` ([features/dev-tools/census.md](features/dev-tools/census.md)).

---

## 5. Diagnosing a problem

Ask first exactly what was seen: where, time of day, season, which lot, a screenshot. Then:

1. **Log:** `Documents\Electronic Arts\The Sims 3\Apex Radiance\ApexRadiance_LOG.txt` (header "Apex Radiance Log";
   fallback `Game\Bin\ApexRadiance_LOG.txt`). It records the game build, the graphics card and driver, the mods and
   wrappers in `Game\Bin`, `Options.ini`, S3SS and old-build detection, the `[Config] Migration path:` line, every
   address and pattern found or missing (`[Addr]`), every hook attach and whether its target was already hooked
   (`[D3D]`), and shader patchers that found no expected pattern. Feature status lines are on each feature card and,
   in developer mode, on the Developer page. Each start moves the previous session's log to `ApexRadiance_LOG.old.txt`
   beside it (replacing the one before; not while another game process still writes the log). *Report a problem*
   copies only `ApexRadiance_LOG.txt`: after a restart, send `ApexRadiance_LOG.old.txt` too. Long room solves and the read-back callers have their own lines
   ([features/frame-profiler.md](features/frame-profiler.md#related-log-lines)).
2. **Crash:** `ApexRadiance_Crash.txt` and `ApexRadiance_Crash.dmp` in the same folder (exception, registers, modules,
   the features that were on).
3. **Report a problem** (menu page): saves the log, the settings, recordings and captures into a dated folder under
   `Captures\` ([features/bug-reports.md](features/bug-reports.md)).
4. **Light Probe** (developer mode): GPU capture of the draws covering the pixel under the cursor: shaders, constants,
   textures. Output `ApexRadiance_LightProbe.txt` and the `LightProbe\` folder; archived captures are named
   `LightProbe-<name>` / `LightProbe-mNN` in the notes. See [features/dev-tools/light-probe.md](features/dev-tools/light-probe.md).
5. **Light Diag** (developer mode): the light manager state, lamps, per-pixel lamp section and level-share decisions in
   `ApexRadiance_LightDiag.txt` (writer `features/light_diag.cpp`, not the untracked `patches/light_diag_patch.cpp`).
   See [features/dev-tools/light-diag.md](features/dev-tools/light-diag.md).
6. **Frame Capture** (developer mode): a draw-by-draw list of two consecutive frames (`kFramesPerCapture = 2`) in
   `ApexRadiance_FrameCapture.txt`. See [features/dev-tools/frame-capture.md](features/dev-tools/frame-capture.md).
7. **Census** (developer mode): `ApexRadiance_Censo.txt` and `Censo\`, which shader pairs are drawn and which have no
   correction, with a false-colour mode. See [features/dev-tools/census.md](features/dev-tools/census.md).
8. **Performance:** the Frame Profiler ([features/frame-profiler.md](features/frame-profiler.md)) with per-service and
   per-hook timing, sampling, and `ApexRadiance_Hitches.txt` for long frames.
9. Compare with the notes before theorising: most surfaces have a recorded capture and root cause
   ([features/night-lighting/README.md](features/night-lighting/README.md)).

Shortcuts for the developer tools follow the selected shortcut set (Settings > Shortcuts, `hotkeys.h`), always with
Ctrl+Shift: function keys F7 Light Probe, F8 Light Diag, F6 recording, F5 Frame Capture; letter keys V, B, X, F; number
row 4, 5, 6, 7. Older documents name Ctrl+Shift+F9 for Frame Capture, which is now Refresh in the function-key set. Older notes and history pages
quote the combined build's file names (`S3SS_LOG.txt`, `S3SS_LightProbe.txt`, `S3SS_Hitches.txt`, ...) in the S3SS
folder. The previous standalone wrote `Apex_*.txt` under `...\S3SS\Apex\` (left in place, not migrated).

---

## 6. Release

The review, documentation and publication steps are in [release-process.md](release-process.md).

Published versions are listed in [releases/README.md](releases/README.md).

---

## 7. Branches, pull requests and repository skills

Branch names, commit and pull request titles follow [CONTRIBUTING.md](../CONTRIBUTING.md#branches-commits-and-pull-requests)
and [PUBLIC-TEXT-POLICY.md](PUBLIC-TEXT-POLICY.md). Concurrent contributors use separate worktrees and branches; fetch
and inspect new remote commits before pushing and never force-push over someone else's work. Merging and releasing are
maintainer actions.

The [apex-menu](../.agents/skills/apex-menu/SKILL.md) skill (discovery copy in `.claude/skills/apex-menu`, kept
identical) covers menu changes. Two tools prove them, on a contributor's machine and in the "Menu design" check of every
pull request that touches the menu:

- `perl tools/menu_audit.pl .` reads the code: texts a language lacks, copy-guideline breaks, undocumented keys, settings
  missing from ResetDefaults, a hand-written save, load or Undo or a preset, rows that differ from their setting's
  default or range, repeated or missing icons, raw ImGui controls, colors and sizes outside the theme, and pages
  or features that one of the menu's lists lacks. Every finding fails; what is known is counted at the top of the script.
  `--self-test` proves that each check still finds its mistake in `tools/menu_check/audit_wrong.txt`. It is heuristic, so
  check runtime text and persistence by hand.
- `python3 tools/menu_check/run.py` draws every page of the real menu outside the game, and what opens after a click, and
  measures it ([README](../tools/menu_check/README.md)). The check keeps the report and three pictures of each page as the
  artifact `menu-check`.

## See also

- [architecture.md](architecture.md): framework internals.
- [releases/README.md](releases/README.md): published versions.
- [history/workflow.md](history/workflow.md): the combined-build build and release process.
- [DOCUMENTATION-STANDARD.md](DOCUMENTATION-STANDARD.md): how pages are written.
