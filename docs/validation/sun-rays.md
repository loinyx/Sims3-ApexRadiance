# Window Sunlight: validation

The feature is described in [features/sun-rays.md](../features/sun-rays.md). It must:

- Be off by default, and off leave the picture, the lot reads and the room solves as they are without it.
- Install and uninstall leaving no hook, shader, texture or depth request behind.
- Draw a patch only where the ray from a surface toward the sun crosses a pane's rectangle, in front of the pane and within the
  reach, with the same result on the CPU reference as in the shader.
- Put back every device state it touches, and release every default-pool resource before a device reset.
- Draw nothing without a readable scene depth, in a menu or while a world loads.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/sun_windows_test`](../../tools/sun_windows_test/sun_windows_test.cpp) | Pane and wall-opening quads, the two-face merge, skylights left out, rigid lot matrices, the shader's packed form against the reference, and the screen box of a beam from 20,000 cameras | `g++ -std=c++20 -D__forceinline="inline" -I features -I framework tools/sun_windows_test/sun_windows_test.cpp` | None |
| [`tools/post_scene_test`](../../tools/post_scene_test/README.md) | The post-scene chain with the camera search the feature asks for | See the harness README | Native D3D9 device |
| [`tools/outdoor_delta_test`](../../tools/outdoor_delta_test/check.cpp) | The lot geometry the feature shares with the lamps | `run.ps1` | None |
| [`tools/menu_check`](../../tools/menu_check/README.md) | The page in every language group, width and theme, and what its notes offer | `python3 tools/menu_check/run.py --page window-sunlight` | Wine |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-23 | 5.0.0 working tree | `sun_windows_test` | OK, all checks | None |
| 2026-12-23 | 5.0.0 working tree | `post_scene_test` | 66 checks passed | Wine D3D9 |
| 2026-12-23 | 5.0.0 working tree | `outdoor_delta_test` | 302 checks, 0 failures | None |
| 2026-12-23 | 5.0.0 working tree | `world_lamp_test` | 58,249 checks, 0 failures | None |

`tools/rt_lamps_test` compiles its shaders with the DirectX compiler and was not run for this change.

## In-game test plan

1. With the feature off, load a lot by day. **Expected:** the same picture as without it; no `[SunRays]` line in the log.
2. Turn it on with Lighting on and *Lamp updates* on Instant (GPU). **Expected:** `[SunRays] Installed`, then the number of glass
   panes read; patches with the windows' bars on the floor, moving with the sun.
3. Put a chair and a Sim in a patch. **Expected:** both take the light and cast a shadow in it.
4. Build a roof or a wall in the sun's way. **Expected:** the patch leaves with it, without a relit room.
5. Raise *Light shafts*, then *Soft glow*. **Expected:** shafts end on the floor; two close windows share one glow without a seam.
6. Let the sun set. **Expected:** the patches fade out; with *Moonlight through windows* above 0% pale patches come in where no
   lamp is lit, with *Lamp light outside* above 0% lit windows shine on the ground.
7. Lower *Game's window light* and let go. **Expected:** the rooms are lit again once, darker by day; Reset puts them back.
8. Change the resolution, switch to another window and back, and load another save. **Expected:** the patches come back, no error
   in the log.
9. Turn it off. **Expected:** the picture and the rooms return to what they were.
10. Compare the frame rate with it on and off on a large lot, by day with *Light shafts* at 25%, looking at the house and away
    from it. **Expected:** close to no cost with no window in view.
11. Look at the brightest parts of a sunlit picture with it on and off. **Expected:** the same bloom outside the patches.

## Confirmed in game

- The patches of plain windows, on a development build of the feature before this version. Nothing yet on 5.0.0.

## Open checks

- Everything in the test plan on this version.
- The brightness of the patches: the first version also raised the game's bloom over the whole picture, and 120% was chosen with it.
- The sky object's fields (`sky+0x6B0`, and that it is the moon's direction at night).
- That a window light's rectangle is the glass on every window of the game and its expansions.
- That a lamp in the next room never counts as in front of a window.
- The spread, stretch and tint of the glow, and how far it reaches into the next room.
