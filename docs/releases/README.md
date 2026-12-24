# Release notes

One page per published version of Apex Radiance (`ApexRadiance.asi`, repository
[loinyx/Sims3-ApexRadiance](https://github.com/loinyx/Sims3-ApexRadiance/releases)). Each page reproduces the published
GitHub release text in a common layout. Unreleased work is described in the feature pages with the status
"In development"; it gets a page here only when it is published.

- [5.0.0](5.0.0.md): World > Atmosphere (Beta) with the Game, Ethereal Glow and Director's Cut styles, Sun Shadows with Shadow length, bush and tree shadows, Night color and Moonlight, Natural Sim lighting, What's new by series; no twilight shadow flicker, no night sky at midday in Build mode.
- [4.3.18](4.3.18.md): Apex Launcher 2.6.4 goes back from a beta to the stable version.
- [4.3.17](4.3.17.md): lot detail is ready for lots unloaded by a newer Sims 3 Modernization; bridge rewind slots.
- [4.3.16](4.3.16.md): Apex Launcher 2.6.1 lets you leave `.package` files out of Apex Launcher.
- [4.3.15](4.3.15.md): Apex Launcher 2.6.0 adds the beta channel, *Beta versions of Apex Radiance*.
- [4.3.14](4.3.14.md): Apex Launcher 2.5.20 merges a Sims 3 Modernization update's new settings into ts3native.ini and keeps the ones the player changed.
- [4.3.12](4.3.12.md): Apex Launcher 2.5.19 names the mods inside a merge that a conflict is about.
- [4.3.11](4.3.11.md): Apex Launcher 2.5.18 names a mod already inside another as the one to turn off, and offers Turn off only on it.
- [4.3.10](4.3.10.md): lot ground light carries on past the lot border when a shader-replacing mod ships its own lot light pass; Apex Launcher 2.5.17 counts Send logs captures by their zipped size and signs test kits with a new key; test kits carry the restart host and the RTX Remix bridge and ask before Play whether they worked.
- [4.3.9](4.3.9.md): a lot's floors no longer crash the game right after the game rebuilds them: the floor's draw list is cleared as its pieces are freed and a floor draws only pieces it still owns.
- [4.3.8](4.3.8.md): Ambient Occlusion shades the map view again when Sims3SettingsSetter wraps the game's map view check; Apex Launcher 2.5.16 offers the updates from Open this save again.
- [4.3.7](4.3.7.md): with the RTX Remix bridge, a lot's floor no longer crashes the game in Build mode; Apex Launcher 2.5.15 shows changes made outside on Mods, Saves and the Gallery by themselves and splits script mods in a merge in parts.
- [4.3.6](4.3.6.md): Apex Launcher 2.5.5 warns about a script mod installed twice only for a real conflict, never installs MonoPatcher's or Sims 3 Modernization's package a second time, and tells when Tiny UI Fix needs to run again.
- [4.3.5](4.3.5.md): crash reports name the script methods running when the game crashed, Send report lists the player's mods with the ones installed twice first, and Apex Launcher 2.5.4 never loads a mod twice and keeps saves and their backups safe in every case an audit found.
- [4.3.4](4.3.4.md): Shaders run `.fx` effects as ReShade 6.8.0 does on Direct3D 9, checked against ReShade over the 45 packs of its list; Apex Launcher 2.5.3 asks for a report description.
- [4.3.3](4.3.3.md): Shaders run the whole preset at the end of the frame as ReShade does when the interface is shaded, and the look stays on through Edit Town.
- [4.3.2](4.3.2.md): Apex Launcher 2.5.2: Give priority moves the mod you chose, waits for the check after each change and rechecks in a fraction of a second.
- [4.3.1](4.3.1.md): Apex Launcher 2.5.1, a Report a problem page with one report that fills itself, an optional video, and a Looks flicker fix.
- [4.3.0](4.3.0.md): Apex Launcher 2.5.0 sends Report a problem from the launcher, signed in once with Discord or GitHub, and follows each report in Health.
- [4.2.3](4.2.3.md): Apex Launcher 2.4.2, a merge's details with Add mods in the footer and a list of mods that scrolls.
- [4.2.2](4.2.2.md): the EA app version started from Apex Launcher no longer opens worlds in edit-in-game mode.
- [4.2.1](4.2.1.md): Apex Launcher 2.4.1 keeps a merge's originals right in its backup folder instead of folders inside folders.
- [4.2.0](4.2.0.md): Apex Launcher 2.4.0 with a save's own experience (mod profile, game options, graphics), every backup in one folder outside Mods and merges in two steps.
- [4.1.9](4.1.9.md): Apex Launcher 2.3.8 with eight pull requests by Rodney Pantonial: worlds without administrator, mods' per-save data in backups, the restart host's exact save, an instant camera turn and the out-of-process groundwork.
- [4.1.8](4.1.8.md): Apex Launcher 2.3.7 names what is still open when the game has to be closed; the EA app version's direct start also needs the wininet.dll loader.
- [4.1.7](4.1.7.md): Apex Launcher 2.3.6: its own update joins Home's update button instead of a dialog.
- [4.1.6](4.1.6.md): Apex Launcher 2.3.5 and Apex Radiance 4.1.6: a save opened on the EA app version no longer starts paused.
- [4.1.5](4.1.5.md): Apex Launcher 2.3.4: Home's note that the game closed on its own can be closed, and a game started by the test runner is no longer counted as the player's.
- [4.1.4](4.1.4.md): Apex Launcher 2.3.3 with an update button beside Play, the EA app version started without the Sims 3 launcher and Play asking before it fixes the game's files; the Shaders look list fixed in a narrow menu.
- [4.1.3](4.1.3.md): Apex Launcher 2.3.2 with Game caches in Saves, Sims3Packs added as mods and its colour theme in the menu, which had a design pass over every page; a crash with the RTX Remix bridge fixed.
- [4.1.2](4.1.2.md): Apex Launcher 2.3.1 with a Load order page, a health card on Home, scrapbook frames drawn anew and a fix for pictures that closed the launcher.
- [4.1.1](4.1.1.md): Apex Launcher 2.3 with a new look, Game settings, backups of saves, adding any file, and faster merges; deleting lamps in Buy mode no longer crashes.
- [4.1.0](4.1.0.md): Apex Radiance Setup becomes Apex Launcher, with Play, Health, Mods, Saves, a Gallery of pictures and videos, light and dark that follow Windows.
- [4.0.14](4.0.14.md): no rare freeze at the loading screen (lock order at start-up); Faster text lookups names the mod that keeps it off, in the log and in Setup.
- [4.0.13](4.0.13.md): Video up to 4K with NV12 made on the GPU and an even frame rate; Shaders: ReShade Effect Shader Toggler files and On Sims' hair; Faster text lookups; a frozen session explained at the next start.
- [4.0.12](4.0.12.md): Shaders: big looks in full under the RTX Remix bridge, loop shaders such as SlowSharp and MicrocontrastReducer run, an effect left out for memory starts again.
- [4.0.11](4.0.11.md): System > Display no longer crashes with Turbo Simulation Engine whenever its device comes; Turbo under the RTX Remix bridge also before the game's first frame.
- [4.0.10](4.0.10.md): opening System > Display no longer crashes the game when another mod made a device of its own.
- [4.0.9](4.0.9.md): screenshots and videos work when another mod sets a 10-bit screen (converted to 8-bit on the GPU).
- [4.0.8](4.0.8.md): no crash at start with Turbo Simulation Engine under the RTX Remix bridge (Turbo gets the device Apex draws on).
- [4.0.7](4.0.7.md): lamp light no longer past wall ends, beside walls or under roofed rooms; switched-on lamps and top-story half walls lit at once on every story; Fewer mouse picks when still, Frame deadline while moving, the shared room solve time and six Ambient Occlusion options on by default; RTX Remix bridge fixes and Setup 1.2.7, contributed by @rodneypantonial.
- [4.0.6](4.0.6.md): potted plants shade lamp light with soft balls baked from their mesh (87 game models, custom content baked at start), solid pots under the leaves.
- [4.0.5](4.0.5.md): Image > Shaders in two tabs, Look and Installed shaders; Add shaders in a modal that downloads a pack as one of its shaders is added; New look; Get more packs with a search; the Apex menu drawn at the frame's own EndScene; a steady header.
- [4.0.4](4.0.4.md): ReShade effects identical to ReShade 6.7.3 over the player's 12 packs (shared textures, mouse wheel, depth order); a look list with favourites, rename and delete; a trash button on shader rows; no crash switching off an added shader; true-size furniture shadows on by default; indoor light no longer through walls.
- [4.0.3](4.0.3.md): Apex Radiance Setup 1.2.6 turns on NVIDIA Smooth Motion or AMD Fluid Motion Frames with one switch and sets Apex's frame limit; a cleaner game list; Smooth Motion steps in the README.
- [4.0.2](4.0.2.md): lot grounds no longer turn dark as the camera moves, a smoother frame rate (mouse pick read-back, arch rows), no built-in profile picks Ultra Ambient Occlusion, WinterRoadsFix snowy lots and roads lit, no crash changing ADOF values.
- [4.0.1](4.0.1.md): Apex Radiance Setup 1.1.7 installs the RTX Remix bridge by default on a first install, with DXVK when the graphics card cannot run it; Setup and the in-game Recommended card recommend the bridge.
- [4.0.0](4.0.0.md): a Shaders page that runs ReShade and GShade looks inside Apex, with the player's own .fx files and ReShade's shader packs downloaded from the menu; a Capture page for screenshots and videos with Apex's effects, contributed by @ModestPixels; Capture and Shaders preset parts.
- [3.2.3](3.2.3.md): no solid blue frames on loading and save screens under the RTX Remix bridge; Display's Turn off G-SYNC removed.
- [3.2.2](3.2.2.md): no freeze at start with Turbo Simulation Engine under the RTX Remix bridge.
- [3.2.1](3.2.1.md): Apex Radiance Setup offers DXVK and the RTX Remix bridge only when the graphics driver can run them; developer mode keeps its per-session files in Diagnostics, newest 10 of each.
- [3.2.0](3.2.0.md): faster Instant (GPU) light on arriving at a lot, lamp edits and floor switches; median FPS 90 to 113 on the night route; no crash after deleting lamps; no black lot ground under the RTX Remix bridge.
- [3.1.6](3.1.6.md): two downloads, the installer and one manual-install zip with the RTX Remix bridge inside; the bridge no longer marked experimental.
- [3.1.5](3.1.5.md): Apex Radiance Setup installs Sims 3 Modernization on the EA app again and recognises a moved EA app game.
- [3.1.4](3.1.4.md): Apex Radiance Setup shows a newer Setup on its start page and updates itself.
- [3.1.3](3.1.3.md): fence and stair lighting without waiting for the graphics card (36 ms to 1.2 ms a frame zoomed out, 9.5 ms to 0.2 ms close up), an active lot that holds through a pan, objects near a lamp no longer over-lit, double-height rooms' upper walls no longer black, no crash from a broken custom part.
- [3.1.2](3.1.2.md): lots leaving full detail keep their lamp light on the ground, an active lot that no longer swaps while the camera moves, stairs that no longer flicker or show steps of light, a fence or stair draw at 7 to 11 us instead of 386 us, no forced 16x filtering under the RTX Remix bridge.
- [3.1.1](3.1.1.md): better compatibility with the RTX Remix bridge: no blinking parts and a steady sea reflection under the bridge, Display's Resolution changing the game's own resolution on every version, Apex Radiance Setup, no crash in the game's launcher, a crash fix contributed by @rodneypantonial.
- [3.1.0](3.1.0.md): a Display page with window modes and a frame-rate limit, a new Overview with the game's memory, a low memory note, an update card, fences dark behind walls.
- [3.0.0](3.0.0.md): indoor lights run on the GPU with Instant (GPU), table leg and stair shadows, steady table shadows in a drag, soft shadow ends, shadows and light continuous through arches, glass, a slow fade at dawn, lamp light through diagonal walls and real opening shapes, double-height rooms, new lighting defaults, 60 s recordings.
- [2.18.4](2.18.4.md): the walls' shade on the ground built on the GPU, a dragged lamp's shadows every frame with no flash at the let go, plant crowns no longer darkening a lamp beside them.
- [2.18.3](2.18.3.md): a hotfix: lamp light on sidewalks, lot-edge grass and lot ground no longer changes with the camera; objects light up without delay between lots; a wall's shadow continues past a lot's edge.
- [2.18.2](2.18.2.md): lamp posts light neighbouring lots, relit on the GPU with Instant; no light on stair tops from lamps behind a wall.
- [2.18.1](2.18.1.md): a hotfix: a removed fence takes its shadow at once, no light left by a lamp deleted after a drag, no step on rainy ground at dusk.
- [2.18.0](2.18.0.md): live lamp edits on the GPU with far less CPU work, a reorganized Lighting menu, one Ground light, light through mesh fences.
- [2.17.2](2.17.2.md): Sims 3 Modernization and Sims 3 Performance Patch in Compatibility, with an offer to turn off the options that freeze Sims.
- [2.17.1](2.17.1.md): a lamp's light stays in its own room on floors and objects, no street light inside the house.
- [2.17.0](2.17.0.md): a lamp edit relights only its own lot, a one-time Room to save question, a measured memory map.
- [2.16.3](2.16.3.md): a hotfix against dark squares on lit floors under furniture.
- [2.16.2](2.16.2.md): smoother lot streaming, lot visibility and throttle fixes, cheaper fence shadows.
- [2.16.1](2.16.1.md): a hotfix against old lamp light staying on the ground.
- [2.16.0](2.16.0.md): a high-precision scene against banding, outdoor lamps brightest where they stand and their light through openings.
- [2.15.6](2.15.6.md): continuous winter terrain light, dusk trees, further loading recovery and less repeated lighting work.
- [2.15.5](2.15.5.md): return to Edit Town after editing a lot.
- [2.15.4](2.15.4.md): continuous gable and snow-edge light, measured pillar shadows, lighting restart and safer scene updates.
- [2.15.3](2.15.3.md): indoor light on the lot ground, shadows that take only the light they block, closed gates, real window sizes, no white trees.
- [2.15.2](2.15.2.md): smooth camera moves at night again with Instant lamp lighting.
- [2.15.1](2.15.1.md): Edit Town lots no longer stuck on Processing, a higher moon with no stripes on roads, Build mode at the hour of live mode, lamps on the ground, smooth dusk, screenshots to any folder.
- [2.15.0](2.15.0.md): faster indoor light, furniture with its floor and room colour, less memory, Steam Deck support.
- [2.14.0](2.14.0.md): light through stairwells, stairs and arches, trees lit leaf by leaf, steady moonlight.
- [2.13.2](2.13.2.md): the latest lighting features on the EA app version 1.69.
- [2.13.1](2.13.1.md): wall and garden wall shadows past the lot, smoother ground light, trees lit by distance.
- [2.13.0](2.13.0.md): Instant lamp lighting and lamp light through doors, windows and arches.
- [2.12.3](2.12.3.md): realistic lamp reach, balconies blocking lamps below and faster lamp edits.
- [2.12.2](2.12.2.md): keyboard shortcuts for presets.
- [2.12.0](2.12.0.md): LUTs, presets and graphics improvements.
- [2.11.1](2.11.1.md): simplified Ambient Occlusion.

## Format

Every release page uses these sections, in this order. Omit a section that would be empty; never add other top-level
sections.

| Section | Contents |
|---|---|
| `# Apex Radiance <version>` | Title, followed by one line: publication date, Git tag (linked to the GitHub release) and asset |
| `## Highlights` | The release headline and any introduction, in the player's terms |
| `## New features` | New features, options or pages. One bullet each, with a bold lead naming the feature |
| `## Changes` | Changed behaviour, defaults, menu organisation, diagnostics |
| `## Fixes` | Bugs fixed |
| `## Known limitations` | What is not supported, still unverified or pending validation at publication |
| `## Upgrade notes` | Not used since 2.13.1 (install steps live on the download pages); kept only for a reset setting or a correction to the published text |

The pages of earlier versions reproduce the published GitHub release text, sorted into these sections. Write the
GitHub release body from the same sections; the Nexus changelog is derived from it. The release process (review,
tests, publication) is in [workflow.md](../workflow.md#6-release).

## Versions

| Version | Published | Headline |
|---|---|---|
| [3.1.2](3.1.2.md) | 2026-11-12 | Smoother camera, and lamp light that stays put around town |
| [3.1.1](3.1.1.md) | 2026-11-11 | Better compatibility with the RTX Remix bridge |
| [3.1.0](3.1.0.md) | 2026-11-10 | A steadier frame rate, a clearer Overview, and fences that stay dark behind walls |
| [2.18.2](2.18.2.md) | 2026-10-29 | Lamp posts light neighbouring lots, and a stair fix |
| [2.18.1](2.18.1.md) | 2026-10-29 | A hotfix for fences, dragged lamps and rainy dusks |
| [2.18.0](2.18.0.md) | 2026-10-29 | Live lamp edits with far less CPU work, and a reorganized menu |
| [2.17.0](2.17.0.md) | — | Lamp edits stay on their own lot |
| [2.16.3](2.16.3.md) | 2026-10-27 | No more dark squares on lit floors under furniture |
| [2.16.2](2.16.2.md) | 2026-10-27 | Smoother panning as the neighbourhood fills in |
| [2.15.6](2.15.6.md) | — | Continuous winter terrain light and less repeated lighting work |
| [2.15.5](2.15.5.md) | — | Return to Edit Town after editing a lot |
| [2.15.4](2.15.4.md) | 2026-10-24 | Continuous gable and snow-edge light, lighting restart and safe effect/fur updates |
| [2.15.3](2.15.3.md) | 2026-10-23 | Indoor light on the lot ground, ground shadows that take only the light they block, closed gates, real window sizes, no white trees and no light from the story below in closed rooms |
| [2.15.2](2.15.2.md) | 2026-10-22 | Smooth camera moves at night again with Instant lamp lighting |
| [2.15.1](2.15.1.md) | 2026-10-22 | Edit Town lots no longer stuck on Processing, a higher moon with no stripes on roads, Build mode at the hour of live mode, lamps on the ground light the lawn, smooth dusk, screenshots to any folder |
| [2.15.0](2.15.0.md) | 2026-10-21 | Faster indoor light, furniture with its floor and room colour, less memory, Steam Deck support |
| [2.14.0](2.14.0.md) | 2026-10-20 | Light through stairwells, stairs and arches, trees lit leaf by leaf, steady moonlight, memory and save fixes |
| [2.13.2](2.13.2.md) | 2026-10-15 | The latest lighting features on the EA app version of the game (1.69) |
| [2.13.1](2.13.1.md) | 2026-10-15 | Wall and garden wall shadows that continue past the lot, smoother lamp light on the ground, and trees lit by distance |
| [2.13.0](2.13.0.md) | 2026-10-14 | Instant lamp lighting on the graphics card, and lamp light through doors, windows and arches |
| [2.12.3](2.12.3.md) | 2026-10-13 | Outdoor lamp light that follows distance and buildings, and faster lamp edits |
| [2.12.2](2.12.2.md) | 2026-10-12 | Keyboard shortcuts for presets |
| [2.12.1](2.12.1.md) | 2026-10-12 | Outdoor lighting corrections |
| [2.12.0](2.12.0.md) | 2026-10-09 | LUTs, presets and graphics improvements |
| [2.11.1](2.11.1.md) | 2026-10-08 | Ambient Occlusion cleanup |
| [2.11.0](2.11.0.md) | 2026-10-07 | Color groups, optional filter shortcuts and hidden-interface effect timing |
| [2.10.1](2.10.1.md) | 2026-10-07 | Faster exterior lighting updates in Build/Buy |
| [2.10.0](2.10.0.md) | 2026-10-07 | Upper-floor and balcony lighting, doors and windows on foundations, smaller captures |
| [2.9.1](2.9.1.md) | 2026-10-07 | Sold lamps no longer leave stray wall light; softer walls and smoother edits |
| [2.9.0](2.9.0.md) | 2026-10-07 | 21 languages, steadier game, better lamp light |
| [2.8.2](2.8.2.md) | 2026-10-07 | What's new lists the last 8 versions with a scroll bar |
| [2.8.1](2.8.1.md) | 2026-10-07 | Doors keep their side's light; snow under rugs; Banding Fix defaults in every profile |
| [2.8.0](2.8.0.md) | 2026-10-07 | Light through doors and windows; lamp colours stay near lamps; sharp indoor light with High; wall lamps at the right height |
| [2.7.1](2.7.1.md) | 2026-10-06 | Filters, lighting and performance updates from 2.7.0, with the antivirus false positive fixed |
| [2.6.0](2.6.0.md) | 2026-10-05 | Sim Occlusion, a welcome screen and a cleaner menu |
| [2.5.6](2.5.6.md) | 2026-10-03 | Responsive World Lights and Rendering Optimizations |
| [2.5.5](2.5.5.md) | 2026-10-03 | Clearer lighting controls and simpler captures |
| [2.5.4](2.5.4.md) | 2026-10-02 | Hotfix: responsive lighting and continuous lot edges |
| [2.5.3](2.5.3.md) | 2026-10-02 | Faster lighting updates and a clearer Performance menu |
| [2.5.2](2.5.2.md) | 2026-10-01 | Pond reflections in any weather |
| [2.5.1](2.5.1.md) | 2026-10-01 | Capture notes with the menu closed |
| [2.5.0](2.5.0.md) | 2026-10-01 | Report a problem: captures, sessions and screenshots |
| [2.4.0](2.4.0.md) | 2026-10-01 | Smoother edges, texture sharpening and quicker street-lamp light |
| [2.3.0](2.3.0.md) | 2026-09-30 | Light between floors fixed, 3x faster cache compression, faster Sim building |
| [2.2.1](2.2.1.md) | 2026-09-30 | Banding Fix is now Experimental, with a 0-100% Strength and an optional Moving grain |
| [2.2.0](2.2.0.md) | 2026-09-30 | Banding Fix, and a lighter Ambient Occlusion with more qualities and map view |
| [2.1.0](2.1.0.md) | 2026-09-30 | Ambient Occlusion (experimental) and a start note on the first loading screen |
| [2.0.0](2.0.0.md) | 2026-09-30 | Indoor light between floors, Rooms at Night, faster room lighting, custom shortcuts and Extreme anti-aliasing |
| [1.5.1](1.5.1.md) | 2026-09-29 | Steadier night lighting and smooth light indoors |
| [1.5.0](1.5.0.md) | 2026-09-29 | More control over Night Lights: light styles, brightness per part, lamp colors and moonlight |
| [1.4.8](1.4.8.md) | 2026-09-29 | Color works with shader-replacing mods |
| [1.4.6](1.4.6.md) | 2026-09-29 | Color fix |
| [1.4.4](1.4.4.md) | 2026-09-29 | Better diagnostics for Color |
| [1.4.3](1.4.3.md) | 2026-09-29 | Reset all settings, and a friendlier search |
| [1.4.2](1.4.2.md) | 2026-09-29 | Spread new objects over frames is back (experimental) |
| [1.4.1](1.4.1.md) | 2026-09-29 | Menu languages and better profiles |
| [1.4.0](1.4.0.md) | 2026-09-29 | Even fewer stutters |
| [1.3.0](1.3.0.md) | 2026-09-29 | Smoother gameplay: fewer micro-stutters |
| [1.2.0](1.2.0.md) | 2026-09-29 | Support for other versions of the game (experimental) |
| [1.1.1](1.1.1.md) | 2026-09-28 | Night Lights: faster, cleaner, seamless |
| [1.1.0](1.1.0.md) | 2026-09-28 | Depth Blur, rebuilt |
| [1.0.0](1.0.0.md) | 2026-09-28 | First standalone release of Apex Radiance |

The changes first prepared as version 2.7.0 were included in 2.7.1; 2.7.0 was not published as a separate GitHub release.
Versions 1.4.5 and 1.4.7 were installed for local testing only and never published.

## Before Apex Radiance

The combined build (Apex inside a fork of Sims3SettingsSetter) was published from
`loinyx/Sims3SettingsSetter-Apex` as `nightremake-v0.1.0-alpha` and `apex-v0.2.0-alpha` (asset `S3SSApex.asi`).
Their contents are analysed in [history/changes-since-0.1.0.md](../history/changes-since-0.1.0.md).
