# Sun Rays: validation

The feature is described in [features/sun-rays.md](../features/sun-rays.md). In phase 2 it must:

- Register as an experimental feature, off by default, with its settings under `[patches.SunRays]`.
- Install and uninstall leaving no hook, shader or depth request behind.
- Draw a patch only where the ray from a surface toward the sun crosses a glass pane's rectangle, in front of the pane, within
  `reach`, with the same result on the CPU reference as in the shader.
- Draw nothing at night, in the map view's frozen frames or with no readable scene depth.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/sun_windows_test`](../../tools/sun_windows_test/sun_windows_test.cpp) | Pane and wall-opening quads, the two-face merge, skylights left out, rigid lot matrices, the shader's packed form against the reference | `g++ -std=c++20 -D__forceinline="inline" -I features -I framework tools/sun_windows_test/sun_windows_test.cpp` | None |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-13 | branch feature/sun-rays | `sun_windows_test` | OK, all checks | None (CPU) |
| 2026-12-13 | branch feature/sun-rays | Game build | Not built: the authoring environment has no MSVC | None |

## In-game test plan

1. Set `enabled = true` under `[patches.SunRays]`, load a lot by day. **Expected:** the log shows `[SunRays] Installed`, then
   `N glass panes and M wall openings read`, then a sun line (direction, colour, night level).
2. Look at a window from inside around noon. **Expected:** a bright patch, in the sun's colour, on the floor behind it,
   moving with the sun; none at night.
3. Compare `source` = Glass panes with Wall openings on a curtain wall and on a glass door. **Expected:** the patch follows the glass.
4. Switch Window light on and move its softness, stretch and warmth sliders, with two windows close together. **Expected:** the glow spreads further along the sun's path with stretch, turns golden with warmth, and where two glows meet they blend into one shape without a brighter seam. Not yet checked in game.
5. Turn the feature off. **Expected:** the picture returns to the game's own, no log error.

## Confirmed in game

- Nothing yet.

## Open checks

- The sun fields (`sky+0x6B0` and `+0x800`) and whether the sun direction is in world space, as the pass assumes.
- Whether the type 7 light's rectangle is the glass.
- The phase 2 code has not been compiled. A build with Visual Studio 2022 and the checks in
  [CONTRIBUTING.md](../../CONTRIBUTING.md) are the first step.
