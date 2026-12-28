# Apex Radiance documentation

Apex Radiance is a native mod for The Sims 3 (Steam 1.67.2, `TS3W.exe`, and EA app 1.69.47, `TS3.exe`; 32-bit), loaded by Ultimate ASI Loader as
`ApexRadiance.asi`. It hooks Direct3D 9 and patches game code in memory to rebuild night lighting, add image effects
(ambient occlusion, edge smoothing, depth blur, colour grading and stackable filters) and remove stutters. It can run beside an unmodified
Sims3SettingsSetter.

Settings, logs and captures live in `Documents\Electronic Arts\The Sims 3\Apex Radiance\`.

## How these documents are organised

Every feature has up to three pages, following the [documentation standard](DOCUMENTATION-STANDARD.md):

| Folder | Content |
|---|---|
| [`features/`](features/) | What the feature does, the problem in the game, how the mod solves it, settings, limitations, technical reference |
| [`validation/`](validation/) | Test harnesses, latest results, in-game test plan, open checks |
| [`history/`](history/) | Dated investigations, rejected approaches, superseded designs |
| [`engine/`](engine/) | Reverse engineering of `TS3W.exe` |
| [`releases/`](releases/README.md) | Release notes per version |

When a document and the code disagree, the code is correct and the document must be fixed. Game addresses are for
Steam 1.67.2 (image base 0x00400000) unless stated otherwise.

## Getting started

Developer-mode memory captures (Released in 2.14.0, off by default) are described in [Memory analysis](features/memory-analysis.md).
Per-lot loading events (Released in 2.14.0, developer mode only) are described in [Lot loading analysis](features/lot-load-analysis.md).

| Document | Covers |
|---|---|
| [architecture.md](architecture.md) | Loading, D3D9 hooks, hook registry, post-scene chain, INTZ depth share, patch system, configuration, logger, threads |
| [workflow.md](workflow.md) | Build (the ASI and [Apex Launcher](workflow.md#apex-launcher)), install, testing harnesses, diagnosis with captures, release process, repository skills |
| [ui.md](ui.md) | The Violet menu: pages, cards, widgets, shortcuts, presets, notices, languages |
| [features/launcher/](features/launcher/README.md), [launcher-design.md](launcher-design.md) | Apex Launcher, the separate Windows program: its screens, data files, elevation and updates; its design system |
| [DOCUMENTATION-STANDARD.md](DOCUMENTATION-STANDARD.md) | How to write and update these documents ([templates](templates/)) |

## Features

### Lighting

| Feature | Status |
|---|---|
| [Night Lighting](features/night-lighting/README.md): lamps that really light the world at night | Released; Released in 2.15.6: winter terrain layout recognition, foliage dusk synchronisation and less repeated lighting work; Released in 2.16.0: lamp light past 1 outdoors, outdoor light through openings balanced, room light map edges at walls, wall lamps lighting their wall; Released in 2.16.1: kept solves that account for every light; Released in 2.17.1: a lamp's light stays in its own room on floors and objects, no street light inside the house; Released in 2.18.0: live lamp edits drawn on the GPU on every story and the ground, every weather floor and wet road variant, light through mesh fences and fence openings, a single Ground light; Released in 3.1.2: a fix's pixel shader constants set as one register run |
| [Lot light pass](features/night-lighting/lot-light-pass.md): lot and street lamps on lot grass | Released; Released in 2.13.0: lamp shade on lot ground (walls shade lamp light near the ground); Released in 2.13.1: the shade past the lot (world grass, roads), garden walls and fences, smooth ground shade with Instant; Released in 2.15.3: a shade that takes only the light of the lamps a wall blocks, closed gates and fence gaps, snowy lots shaded, indoor light added to the ground; Released in 2.18.3: a wall's shade continuous past the lot's edge; Released in 2.18.4: lamp shade on lot ground built on the GPU, a dragged lamp's wall shadows every frame; Released in 3.1.2: fence groups kept by their pieces, the fence grid once a frame |
| [World atlas and smoothed maps](features/night-lighting/world-atlas-and-smoothed-maps.md): smooth terrain light maps | Released; Released in 2.18.3: one light map per chunk on every terrain variant, sidewalks steady as the camera moves |
| [Terrain relight](features/night-lighting/terrain-relight.md): rebuilding terrain lighting at dusk and after edits | Released; Released in 3.1.2: a lot leaving Detailed View keeps its lamps on the ground at night (the LOD hold, Steam 1.67.2) |
| [World lamp response](features/night-lighting/world-lamp-response.md): terrain and rigs follow lamp edits | Released in 2.5.6 |
| [Every-story light](features/night-lighting/level-light-share.md): lamps on any floor light the ground and the rooms they reach; walls and balcony floors block lamp light outdoors | Released (walls blocking light outdoors: 2.7.0); Released in 2.12.1: update corrections; Released in 2.12.3: balcony and upper floors block lamps below them; Released in 2.13.0: light through openings, doors block light, ground lamp shade, shadow softness; Released in 2.14.0: the lamp's own walls through floor openings, hard wall tops, floor-level sills, steady indoor light; Released in 2.15.3: *Indoor light adds to the ground*, real window sizes with the wall's depth and glass, ceiling lamps of the story below kept out of the closed rooms above; Released in 2.15.5: missing outdoor lighting queue entries restored; Released in 2.17.1: a room's own lamps tested against its walls in the directional maps; Released in 2.18.2: lamp posts light the lots around them; Released in 3.1.1: fast New Game lot pictures, borrowed lamps that lit nothing skipped; Released in 3.1.2: other lots' outdoor rooms urgent only after a lamp edit, an active-lot switch no lamp edit |
| [Light through stairwells](features/night-lighting/stairwells.md): lamps light the walls above a stairwell with a soft edge; bounce light and partial adaptation upstairs | Released in 2.14.0 |
| [Stairs on the directional maps](features/night-lighting/stairs.md): stairs take no light through walls, the floor's colour and the light of the floor above | Released in 2.14.0 |
| [Light through arches and doorways](features/night-lighting/arches.md): no colour step at arches, soft cone edges, indoor light independent of the camera | Released in 2.14.0; Released in 2.15.3: cheaper floor draws; Released in 3.0.0: furniture shadows, tone, glass and bounce through arches |
| [Real-time outdoor lamps](features/night-lighting/rt-outdoor-lamps.md) (Lamp lighting: Instant (GPU), the default): the active lot's outdoor lamps drawn on the graphics card with shadows | Released in 2.13.0; Released in 2.14.0: lamps not yet listed on a floor still reach it; Released in 2.15.3: shaders from the shader cache; Released in 2.18.2: the active lot's lamp posts drawn on the four lots next to it; Released in 2.18.3: no lots next to it while the active lot has no lamp post; Released in 3.1.2: a big lot's floor mask lamp sums on a worker thread, no false lamp edits between lots, the active lot held while the camera moves |
| [GPU room lamps](features/night-lighting/gpu-room-lamps.md) (Lamp lighting: Instant (GPU), Steam 1.67.2 and EA app 1.69.47): indoor lamps drawn on the graphics card, with furniture, table leg and stair shadows | Released in 3.0.0 |
| [Quick outdoor lamp edits](features/night-lighting/outdoor-lamp-delta.md): every story's outside updated from each lamp's kept part, with Instant | Released in 2.13.0; Released in 2.18.2: base-only kept solves of the lots next to the active one |
| [Lamp drags](features/night-lighting/lamp-drags.md): room solves of a dragged lamp kept to its rooms; in Classic, relit after the release | Released in 2.13.0 |
| [Smooth light maps](features/night-lighting/room-map-smoothing.md): room lamp light without blocks, bands or rings | Released in 2.13.0; Released in 2.16.3: no dark squares beside bright texels |
| [Rooms at Night](features/night-lighting/unlit-rooms.md): ambient light and tint of unlit rooms | Released; Released in 2.13.0: *Background light* and *Lamp light* groups |
| [Walls](features/night-lighting/walls.md), [Floors](features/night-lighting/floors.md), [Roofs](features/night-lighting/roofs.md), [Roads](features/night-lighting/roads.md) | Released; Realistic lamp reach on walls: Released in 2.12.3; Released in 2.13.0: ground lamp shade on story-0 floors, soft edges by the lamp's size; Released in 2.15.3: gables and eaves lit from their drawn foot |
| [Objects and rigs](features/night-lighting/objects-and-rigs.md), [Fences](features/night-lighting/fences.md), [Foliage](features/night-lighting/foliage.md) | Released; Objects and Fences corrections: Released in 2.12.1; the walls' lamp law and the height gate on objects, fences and windows: Released in 2.12.3; Released in 2.13.0: buildings block lamp light on trees and objects, disabled lamps, foliage by day, colonnades on foundations, arcade columns and upper-story railing tops fixed; Released in 2.13.1: realistic lamp reach on trees and bushes; Released in 2.14.0: foliage lit per vertex and crown shade on lot ground; Released in 2.15.3: trees off the underground light rig, lamp hue kept, fences and gates at the ground's lamp scale, area lights lit on the side they face; Released in 2.18.2: stair tops take the ground shade at every height; Released in 3.1.2: each stair and fence piece lit from its own place, no flicker as the camera moves |
| [Daytime bloom and wall bloom fixes](features/night-lighting/day-bloom-fixes.md): the game's daylight look and bloom kept (idavidveiga) | Released in 2.7.0 |
| Light detail (Lighting option, in [Night Lighting](features/night-lighting/README.md#settings)): sharper lamp light on walls and floors | Experimental (released in 2.7.0) |
| [Atmosphere](features/sky-and-light.md) (World > Atmosphere): the sky, sun and daylight of the Ethereal Glow or Director's Cut style (Director's Cut with its own lamps), with no package installed | Released in 5.0.0; Game (nothing written) by default |
| [Sun Shadows](features/sun-shadows.md) (World > Shadows): farther, sharper and softer sun and moon shadows, night shadows that follow the moon, hair shadows, tree shadows on plants and in map view; the Sim fixes (Body hair fix, eye catch light, Natural Sim lighting) | Released in 5.0.0; Sun Shadows off by default, Body hair fix and the eye catch light on |
| [Plants & Grass and Storms & Tornadoes](features/living-world.md) (World): plants with real leaves, blades of grass on lawns, and heavy rain with wind, puddles and a rare tornado | In development for 5.0.0; off by default |
| [Window Sunlight](features/sun-rays.md) (World > Window Sunlight): sunlight through windows and glass doors on floors, walls, furniture and Sims, with light shafts, moonlight and lamp light outside | In development for 5.0.0, Experimental; off by default |

### Image

| Feature | Status |
|---|---|
| [Ambient Occlusion](features/ambient-occlusion.md): contact shade where surfaces meet | Released in 2.1.0; simplified controls in 2.11.1; one colour copy shared with the other screen passes in 2.15.3; Also in map view with Sims3SettingsSetter in 4.3.8 |
| [Sim Occlusion](features/sim-occlusion.md): separate shade controls for Sims and hair | Released in 2.6.0 |
| [Reflections](features/reflections.md): water reflections and lamp glow | Released |
| [Picture filters](features/picture-filters.md): colour and image controls, 25 stackable filters, LUT files | Released (Filters tab: 2.7.0) |
| [Edge Smoothing](features/edge-smoothing.md): SMAA and FXAA | Released; Released in 3.0.0: sharpening skips flat areas |
| [Depth Blur](features/depth-blur.md): depth of field | Released |
| [Banding Fix](features/banding-fix.md): dither against colour banding | Experimental (released in 2.2.0); Released in 2.16.0: High-precision scene on by default, redesigned card; Released in 3.2.3: frames without a 3D scene drawn straight into the back buffer |
| [Looks](features/looks.md): runs a ReShade or GShade preset (.ini) inside Apex, 17 shaders built in plus the player's own .fx files and the packs of ReShade's official list, downloaded on a click; its own page, Image > Shaders (tabs Look and Installed shaders) | Released in 4.0.0, Experimental |
| [Screenshots and video](features/screenshots-and-video.md): screenshots and MP4 or MKV videos with Apex's effects up to 4K, its own workspace, Capture (pages Screenshots and Video) | Released in 4.0.0; 4K: Released in 4.0.13 |

### Performance

| Feature | Status |
|---|---|
| [Performance](features/performance/README.md): nineteen switches against stutters (file lookups, lot lighting, texture and cache compression, object lookups, scene scheduling, memory, scripts, unseen shadows and reflections) | Released; Released in 2.13.0: the Lamp lighting card (Instant (GPU) or Classic) and cheaper D3D9 dispatch; Released in 2.15.3: paced room solving, faster object lookups and file lists, an earlier start, cheaper Night Lighting draws; Released in 3.1.2: loading lots keep 3/15 of the game's lighting time while the camera moves |
| [Faster room lighting](features/performance/room-light-queue.md) with *Lamp edits all at once* (was *Lamp switches all at once*): the lamp's own story at once, the other stories together in a single frame | Released (lamp switches all at once: Experimental, 2.7.0); Released in 2.12.3: every lamp edit, own story first; Released in 2.13.0: Classic shows all floors together; Released in 2.14.0: automatic lamps first, step budget after loads; Released in 2.17.0: a lamp edit relights only its own lot |
| [Skip what's out of view](features/performance/skip-out-of-view.md): shadows and water reflections that cannot show in the picture are not drawn | In development (5.0.0) |
| [Room to save](features/performance/room-to-save.md), [Lighter window updates](features/performance/lighter-window-updates.md), [Faster scripts](features/performance/faster-scripts.md) | Experimental (released in 2.7.0); Room to save: Released in 2.14.0: earlier buffer release and compatibility with sims3-modernization; Released in 2.17.0: one-time question card |
| [Faster memory handling](features/performance/fast-memory.md): allocator spin and background release | Released in 2.4.0; Released in 2.14.0: allocator trim and top-down large blocks |
| [Lot Streaming](features/performance/lot-streaming.md): lot detail farther away, stable detailed lots, a pause in map view (idavidveiga), off by default | Experimental (released in 2.7.0); Released in 2.16.2: shared lot build time, detailed-lot hysteresis; Released in 3.1.2: detailed lots ranked at half their distance; Removed in 3.1.2: Smooth lot streaming, Spread lot objects while loading, Maximum detailed lots ([removed features](removed-features.md#lot-streaming-parts)) |
| [Display](features/display.md): window mode, resolution, frame-rate limiter (Game > Display) | Released in 3.1.0; Released in 3.1.1: resolution through the game's own change on every build, the game's fullscreen as Borderless under the bridge; Released in 3.1.2: Turn off G-SYNC; removed in 3.2.3 |
| [RTX Remix bridge](features/rtx-remix-bridge.md): the renderer (DXVK) in its own 64-bit process, about 600 to 800 MB more free memory in the game | Released in 3.0.0 (separate download); its `dxvk.conf` fix for exclusive fullscreen published again after 3.0.0; Released in 3.1.0: install guide, uncompressed-textures card, Fullscreen as Borderless under the bridge; Released in 3.1.1: bridge patches 0011 to 0013, bridge logs in captures, its own Nexus file; Released in 3.1.2: no forced 16x anisotropic filtering; Released in 3.2.2: Turbo Simulation Engine no longer freezes the game at start under the bridge; Released in 4.0.8: no crash at start with Turbo |
| [Delegate signature fix](features/delegate-signature-fix.md): no simulator-thread crash when a script callback without arguments runs (always on) | Released in 3.1.1 |
| [Save name fix](features/save-name-fix.md): a save opened from the launcher or the restart host keeps its name, so Save As shows (always on) | Released in 4.1.1 |
| [Bone index guard](features/bone-index-guard.md): no crash when a Sim part names a bone it does not have (always on) | Released in 3.1.3 |
| [Floor draw guard](features/floor-draw-guard.md): no crash when the game draws a lot floor it has just rebuilt (always on) | Released in 4.3.9 |
| [Floor shadow height](features/floor-shadow-height.md): no floor loses its sunlight for a frame (always on) | Unreleased (5.0.0) |
| [Find location guard](features/find-location-guard.md): no crash when the game looks for a spot for an object it cannot find (always on) | Released in 5.0.0 |
| [Sky clock guard](features/sky-clock-guard.md): no night at midday after wall or floor edits in Build mode (always on) | Released in 5.0.0 |

### Reports and diagnostics

| Feature | Status |
|---|---|
| [Report a problem](features/bug-reports.md): sessions, captures and notes for bug reports | Released in 2.5.0; one named session from the launcher to the crash report, and Detailed log: Released in 4.3.0; the script methods on the crashing thread in the crash report: Released in 4.3.5 |
| [Developer mode](features/developer-mode.md): optional diagnostic tools in the unified build | Released in 2.5.5 |
| [Frame Profiler](features/frame-profiler.md): per-service and per-hook timing, hitches | Developer mode; since 3.1.2: measurement presets and a per-frame timeline |
| [Light Probe](features/dev-tools/light-probe.md), [Light Diag](features/dev-tools/light-diag.md), [Recorder](features/dev-tools/recorder.md) | Released (player captures) |
| [Frame Capture](features/dev-tools/frame-capture.md), [Census](features/dev-tools/census.md) (with the exterior surface capture, 2.12.3), [Tester tab](features/dev-tools/tester.md) (since 2.13.0), [Read-back benchmark](features/dev-tools/readback-bench.md) | Developer mode |

### Installation

| Feature | Status |
|---|---|
| [Apex Launcher](features/launcher/README.md) (Apex Radiance Setup up to 1.2.x): an optional Windows program that installs, updates, checks, repairs and removes Apex Radiance and the mods it works with, and starts the game with its mods, saves and pictures. Pages: [Home and Play](features/launcher/home-and-play.md), [Components, install and update](features/installer.md), [Game settings](features/launcher/game-settings.md), [Mods](features/launcher/mods.md), [Mod tools](features/launcher/mod-tools.md), [Load order and conflicts](features/launcher/load-order-and-conflicts.md), [Saves and backups](features/launcher/saves-and-backups.md), [Gallery](features/launcher/gallery.md), [Health](features/launcher/health.md), [Settings and What's new](features/launcher/settings.md), [Languages](features/launcher/languages.md), [Uninstall](features/launcher/uninstall.md), [Data folders and files](features/launcher/data-and-files.md), [Elevation](features/launcher/elevation.md), [Self-update](features/launcher/self-update.md), [design system](launcher-design.md) | Released in 3.1.1 (Setup); Released in 4.1.0: Apex Launcher 2.0, with Home and Play, Health, Mods, Saves, a Gallery and What's new; Released in 4.1.1: Apex Launcher 2.3, with Game settings, adding files, profiles, merges edited in one go, save cleaning and backups; Released in 4.1.2: Apex Launcher 2.3.1, a Load order page, a health card on Home and scrapbook frames drawn anew; Released in 4.1.3: Apex Launcher 2.3.2, Game caches in Saves, Sims3Packs added as mods and its colour theme in the menu; Released in 4.1.4: Apex Launcher 2.3.3, an update button beside Play, the EA app version started without the Sims 3 launcher and safe fixes offered before Play; Released in 4.1.5: Apex Launcher 2.3.4, Home's crash note can be closed; Released in 4.1.6: Apex Launcher 2.3.5, saves opened on the EA app version run normally; Released in 4.1.7: Apex Launcher 2.3.6, its own update on Home's update button; Released in 4.1.8: Apex Launcher 2.3.7, names what is still open; Released in 4.1.9: Apex Launcher 2.3.8, worlds without administrator and mods' per-save data in backups; Released in 4.2.0: Apex Launcher 2.4.0, a save's own experience, one Backups folder and merges in two steps; Released in 4.2.1: Apex Launcher 2.4.1, merge originals kept right in the merge's folder; Released in 4.2.2: worlds on the EA app version no longer open in edit-in-game mode from Apex Launcher's start; Released in 4.2.3: Apex Launcher 2.4.2, a merge's details with Add mods in the footer and a list that scrolls; Released in 4.3.0: Apex Launcher 2.5.0, Report a problem sent from the launcher and followed in Health; Released in 4.3.5: Apex Launcher 2.5.4, never a mod loaded twice, the mods inventory in Send logs and saves kept safe; Released in 4.3.6: Apex Launcher 2.5.5, duplicate script warnings only for real conflicts and its packages never installed twice; Released in 4.3.7: Apex Launcher 2.5.15, screens that follow changes made outside, a merge in parts that splits script mods too, and a start sketch; Released in 4.3.8: Apex Launcher 2.5.16, Open this save again offers the updates |

### Removed

| Feature | Notes |
|---|---|
| [Display fluency](features/display-fluency.md), [Presentation](features/presentation.md), [Lot Map Probe](features/dev-tools/lot-map-probe.md) | Never published or combined-build only |
| HDR output, Native HDR, Smooth Streaming, Script GC Scheduler, Service Frame Budget, earlier AO | See [removed-features.md](removed-features.md) |
| Smooth lot streaming, Spread lot objects while loading, the threshold-12 switch, Maximum detailed lots | Removed in 3.1.2; see [removed-features.md](removed-features.md#lot-streaming-parts) |

## Engine reference (TS3W.exe)

| Document | Covers |
|---|---|
| [main-loop-and-services.md](engine/main-loop-and-services.md) | Main loop, services, jobs, resources, thread model |
| [lot-loading-and-streaming.md](engine/lot-loading-and-streaming.md) | Lot loading, LOD, world streaming, loaded-world gate |
| [terrain-and-light-bake.md](engine/terrain-and-light-bake.md) | Terrain chunks and the light bake |
| [room-light-maps.md](engine/room-light-maps.md) | Room light maps and the lot light solve |
| [light-objects-and-rigs.md](engine/light-objects-and-rigs.md) | Light objects, light manager, object rigs |
| [shaders.md](engine/shaders.md) | Shader packages, families, constants, shader identification |
| [camera-and-map-view.md](engine/camera-and-map-view.md) | Camera, projection, map view |
| [mono-gc.md](engine/mono-gc.md) | Mono and Boehm GC, simulation thread |
| [timers-and-sleeps.md](engine/timers-and-sleeps.md) | Clock, sleeps, frame limiter |
| [game-versions.md](engine/game-versions.md) | Game builds and the runtime signature table |

## History

Project-wide history: [architecture](history/architecture.md), [workflow](history/workflow.md), [UI](history/ui.md),
[lighting changes since 0.1.0](history/changes-since-0.1.0.md). Feature history is linked from each feature page.

## Primary sources

- The code in this repository; the frozen combined build (`combined-final`, commit 45e36e2) for explicitly historical
  sections.
- Private research notes (not published): a chronological lighting notebook (later entries supersede earlier ones),
  the per-pixel lighting plan ("PASSO3"), the night-lighting roadmap and the standalone split plan. Pages cite them
  only as background; every fact used by the code is restated in these docs.
- Static reverse engineering of `TS3W.exe`: a Ghidra decompile and disassembly kept with the private research notes.

## Presets and recovery

- [Presets](features/presets.md): saved settings, portable ZIP packages with a LUT and keyboard shortcuts (Released in 2.12.2) and the Applied chip (Released in 2.18.0); Capture and Shaders parts, a Shaders part whose ZIP can carry the player's own .fx files and names the shader packs its look needs (Released in 4.0.0).
- [Graphics recovery](features/graphics-recovery.md): restart image-effect resources without resetting settings.
- [Steam Deck and Proton](features/steam-deck.md): Proton, Steam Deck and DXVK detection, built-in shaders, installing on Linux.
- [Release notes](releases/README.md): every published version.

- [Public memory budget experiment](features/memory-budget.md)
