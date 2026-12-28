# Window Sunlight: validation

The feature is described in [features/sun-rays.md](../features/sun-rays.md). It must:

- Be off by default, and off leave the picture, the lot reads and the room solves as they are without it.
- Install and uninstall leaving no hook, shader, texture or depth request behind.
- Draw a patch only where the ray from a surface toward the sun crosses a pane's rectangle, in front of the pane and within the
  reach, with the same result on the CPU reference as in the shader.
- Keep a place's light whatever the camera does, on both sides of the window's wall, and show no steps or lines in its soft edges.
- Put back every device state it touches, and release every default-pool resource before a device reset.
- Draw nothing without a readable scene depth, in a menu or while a world loads.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/sun_windows_test`](../../tools/sun_windows_test/sun_windows_test.cpp) | Pane and wall-opening quads, the two-face merge, skylights left out, rigid lot matrices, the shader's packed form against the reference, the screen boxes of a beam and of a glow from 20,000 cameras each, a window's shadow picture, and how the glow gets round walls and through a door | `g++ -std=c++20 -D__forceinline="inline" -I features -I framework tools/sun_windows_test/sun_windows_test.cpp` | None |
| [`tools/sun_rays_test`](../../tools/sun_rays_test/README.md) | The pass itself in a room with furniture, a plant and a Sim: the same places from five cameras and from a moving one, a Sim's shadow as it walks, the vertex shaders read from their code, the device's state before and after, a device reset, the pass's time. Windows, doors, arches, curtains and blinds against the ray through the opening, with what shares their square, with the wall cut away, from near and from far, sold, swapped or put up from afar; the moon; the first frames after a night | `run.ps1` | Native D3D9 device |
| [`tools/post_scene_test`](../../tools/post_scene_test/README.md) | The post-scene chain with the camera search the feature asks for | See the harness README | Native D3D9 device |
| [`tools/outdoor_delta_test`](../../tools/outdoor_delta_test/check.cpp) | The lot geometry the feature shares with the lamps | `run.ps1` | None |
| [`tools/menu_check`](../../tools/menu_check/README.md) | The page in every language group, width and theme, and what its notes offer | `python3 tools/menu_check/run.py --page window-sunlight` | Wine |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-25 | 5.0.0 working tree (a window moved in Build mode) | `sun_rays_test`, also with `SUN_RAYS_NIGHT=1` | 54 scenes, 606 checks, 0 failed, both ways. New: `moved` (a window moved by one and two squares, held off the walls, sold in the hand, bought, two squares wide) | Native D3D9 |
| 2026-12-25 | 5.0.0 working tree (a window moved in Build mode) | `sun_windows_test`; `lighting_restart_test`; `roofed_openings_test` | OK, all checks, with moved windows and bays; 115 checks passed, with the lot read once after a drag; 1788 checks, 0 failures | None |
| 2026-12-25 | 5.0.0 working tree, before the lamps and rooms waited for the drag to stop | `tools/ingame_runner` with `-Profiler Frames`, a window dragged for 12 s | A frame of the drag took 10.8 ms on average (36.3 ms before the change, 6.1 ms without Apex), with 66 frames over 25 ms. The waiting is not measured in the game yet | Native D3D9 |
| 2026-12-24 | 5.0.0 working tree (bays, covered porches, basements, one light a window) | `sun_rays_test`, also with `SUN_RAYS_NIGHT=1` | 53 scenes, 578 checks, 0 failed, both ways. New: `bay` (its glass, seat and curtains), `porch` (no walls, half walls, whole walls), `cellar` (inner walls and the lamps down there) and, in `upstairs`, the light down the stairs to a cellar. With the porch rule, the basements or a bay's second plane taken out, that scene fails | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree (bays, covered porches, basements, one light a window) | `sun_windows_test`; `lighting_restart_test` | OK, all checks, with porches and galleries; 90 checks passed, with when the basement is read again | None |
| 2026-12-24 | 5.0.0 working tree | `outdoor_delta_test` | 329 checks, 1 failure, the one named below | None |
| 2026-12-24 | 5.0.0 working tree (brightness of the patches) | `tools/ingame_runner`, the same five views at *Sunlight brightness* 1.4, 2.0 and 2.8 | On wood at 09:00 the patch is 2.6, 3.3 and 3.8 times the floor beside it; sun and shade on the drive outside are 3.1 times apart, hence the default 1.8. At 2.0 and up the sun on a white rug clips | In game, 3840 x 2160 |
| 2026-12-24 | 5.0.0 working tree (dust as motes) | `sun_rays_test`, also with `SUN_RAYS_NIGHT=1` | 172 checks, 0 failed, both ways, 15 of them the new scene `dust`. The other scenes run with the dust at 0: a mote before the floor would count as light on it | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree (furniture under Night Lighting, windows read several times, stairs, dark grass) | `sun_rays_test`, also with `SUN_RAYS_NIGHT=1` | 157 checks, 0 failed, both ways. The new scenes `claimed`, `copies`, `inset`, `faces`, `walker`, `models`, `stairwell` and `grass` fail with the code before these changes. All effects on: 0.138 ms a frame | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree (floors above, windows from afar) | `sun_rays_test` | 115 checks, 0 failed, with an arch upstairs that starts at the floor, on lots at 400 heights, a window drawn with its near and its far model, and flowers before the house that reach through its wall. The code before these changes fails each of the three scenes | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree (floors above, windows from afar) | `tools/ingame_runner`, a player's cameras at 00:20 with the lamps off | The kitchen window's light keeps its bars and arch with the camera 20 m above the floor, and two strips of light on the floor away from any window are gone. The patch lies where the window's glass, moved along the moon's direction, meets the floor | In game, 3840 x 2160 |
| 2026-12-24 | 5.0.0 working tree (lamp light outside) | `sun_rays_test` | 107 checks, 0 failed, with the lamps' light outside a window, a post in it, and the change between the moon's and the lamps' light | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree (lamp light outside) | `sun_windows_test`; `outdoor_delta_test` | All checks passed; 329 checks, 1 failure that the commit before these changes has as well (`blocker table: occlude from the rows`) | None |
| 2026-12-24 | 5.0.0 working tree (lamp light outside) | `tools/ingame_runner`, a house with all lamps on at 22:00, three cameras | 0.68 to 0.85 ms of GPU and 0.10 to 0.16 ms of CPU a frame; 1.09 to 1.42 ms of GPU before the light was kept to where it can reach | In game, 3840 x 2160 |
| 2026-12-23 | 5.0.0 working tree | `sun_windows_test` | OK, all checks | None |
| 2026-12-24 | 5.0.0 working tree | `tools/ingame_runner/jobs/sunwin-f-frame-times.json` with `-AB -Profiler Frames` | Off, on, on, off: 159.2, 160.6, 161.4 and 162.0 fps, 95 % of the frames under 7.7, 7.6, 7.4 and 6.9 ms. Both sit at the screen's 165 Hz, and other programs took 12 % of the computer, so this only shows that no frame got long. The effect's own time: 0.16 to 0.25 ms of GPU, 0.04 to 0.07 ms of CPU a frame | In game, 3840 x 2160 |
| 2026-12-24 | 5.0.0 working tree | `sun_rays_test` | 102 checks, 0 failed, with the moon, a window beside a table from near and from afar, and a lot changed while its window is out of sight | Native D3D9, hidden window |
| 2026-12-24 | 5.0.0 working tree | `post_scene_test` | 86 checks passed | Native D3D9 |
| 2026-12-23 | 5.0.0 working tree | `sun_rays_test` | 94 checks, 0 failed. Places of the floor whose light differs by over 0.1 between cameras: 2 of 496, 14 of 495 with the pass before it. With the camera moving, 18 changes over 0.1 against 100 | Native D3D9, hidden window |
| 2026-12-23 | 5.0.0 working tree | `post_scene_test` | 73 checks passed | Wine D3D9 |
| 2026-12-23 | 5.0.0 working tree | `outdoor_delta_test` | 302 checks, 0 failures | None |
| 2026-12-23 | 5.0.0 working tree | `world_lamp_test` | 58,249 checks, 0 failures | None |

## In-game test plan

1. With the feature off, load a lot by day. **Expected:** the same picture as without it; no `[SunRays]` line in the log.
2. Turn it on with Lighting on and *Lamp updates* on Instant (GPU). **Expected:** `[SunRays] Installed`, then the number of glass
   panes read; patches with the windows' bars on the floor, moving with the sun.
3. Put a chair and a Sim in a patch. **Expected:** both take the light and cast a shadow in it, with their
   own shape. Turn and zoom the camera all the way round, also from outside: the patches and shadows stay as they are.
4. Build a roof or a wall in the sun's way. **Expected:** the patch leaves with it, without a relit room.
5. Raise *Light shafts*, then *Soft glow*. **Expected:** shafts end on the floor; two close windows share one glow without a seam.
   Then *Dust amount*, *Dust speed* and *Dust fineness* (Advanced), each from end to end, close to a window and from afar, also with *Light shafts*
   at 0%. **Expected:** motes only where the sun comes in, none behind furniture or a Sim, each at its place in the room while the camera
   moves; none at an amount of 0%, still at a speed of 0%.
6. Let the sun set. **Expected:** the patches fade out; with *Moonlight through windows* above 0% pale patches come in where no
   lamp is lit, with *Lamp light outside* above 0% the light of lit rooms falls on the ground outside every one of their windows.
   Closed curtains, walls, floors and fences stop it, and no light shows in a closed foundation.
7. Lower *Game's window light* and let go. **Expected:** the rooms are lit again once, darker by day; Reset puts them back.
8. Change the resolution, switch to another window and back, and load another save. **Expected:** the patches come back, no error
   in the log.
9. Turn it off. **Expected:** the picture and the rooms return to what they were.
10. Compare the frame rate with it on and off on a large lot, by day with *Light shafts* at 25%, looking at the house and away
    from it. **Expected:** close to no cost with no window in view.
11. Look at the brightest parts of a sunlit picture with it on and off. **Expected:** the same bloom outside the patches.

## Confirmed in game

On the 5.0.0 working tree, 2026-12-23 and 24, Steam 1.67.2, 3840 x 2160, one large house in Sunset Valley, with the jobs
`tools/ingame_runner/jobs/sunwin-*.json`:

- Patches with the bars of each window, at the same place from every side as the camera turns round, by day.
- Build mode's day and night buttons: the light is there, or gone, in the first picture after the button.
- Rooms lit from the first picture when the camera comes back to a lot and when the story changes.
- Moonlight: patches on the floor below windows that face the moon, none under eaves that hide it. In a room two stories high they come
  from the upper story's windows as well.
- No patch in the foundation or on the inside of a wall that is cut away.
- By night, with the lamps on: their light on the deck, the plants and the ground outside the windows, none in the closed foundation, and
  no moonlight in a lit room. A lamp's new color, and lamps turned off and on, show outside as well.
- A window dragged along a wall in Build mode, played by the maintainer on 2026-12-28: the light goes with it, with none left in its old place.

## Open checks

- A window dragged in Build mode since the lamps and rooms wait for it to stop: the frame times, a bay that is dragged, and the lamps' light through the old and the new place after it is set down.
- Bay windows, windows onto a covered porch, basement windows and the light down a basement's stairs: tested offline only, the test save has none.
- *Soft glow* with the game's bloom on: the game draws it only when *Turn off bloom* is off in Apex Launcher.
- Other houses, apartments and worlds, windows and curtains from the Store and from custom content, seasons and weather.
- The shadows of furniture, curtains, plants and stairs in the patches with Night Lighting on, and the light on grass in a room without a floor.
- A Sim walking through a patch, step 8 and step 11 of the test plan.
- A lit rim about 1.5 cm wide stays on top of a wall that is cut away.
- The brightness of the patches: the first version also raised the game's bloom over the whole picture, and 120% was chosen with it.
- The sky object's fields (`sky+0x6B0`, and that it is the moon's direction at night).
- That a window light's rectangle is the glass on every window of the game and its expansions.
- That a lamp in the next room never counts as in front of a window.
- The insides of the houses around the active lot, seen through their windows, without the game's sunbeam.
- The spread, stretch and tint of the glow, and how far it reaches into the next room.
