# Skip What's Out of View: validation

The feature is described in
[features/performance/skip-out-of-view.md](../features/performance/skip-out-of-view.md). It must:

- Leave every shadow in the picture as the game draws it, from any camera, with any size and reach of the shadow map.
- Leave out the water's reflection only when no water is in the picture.
- Keep what stands between a window and the sun or the moon for Window Sunlight.
- Give the game its own lists back after the pass, and its own calls back on Stop.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `tools/unseen_draws_test/` | The view pulled out towards the light against rays cast from random points of the view, for random cameras and suns: nothing whose shadow reaches the view is ever left out; how much is left out; the ways from windows to the light; wet and dry cells of the sea against the view | `run.ps1 -OutDir <folder>` | None |
| `tools/post_scene_test/` | The camera read from the game: it wins over old constants, and an unreadable, mirrored or inconsistent one falls back to the draws | `run.ps1 -OutDir <folder>` | Native D3D9 device |
| `tools/sun_rays_test/` | A window's first look at a shadow map that lacks its roof is made good in the next frame | See the harness README | Native D3D9 device |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-23 | 5.0.0 working tree | `unseen_draws_test` | 125,818 checks, 0 failures | None |
| 2026-12-23 | 5.0.0 working tree | `post_scene_test` | 86 checks passed | Native D3D9, hidden window |

Time in the game at 3840 x 2160 with the clock paused, before the feature and with it, one run each at the same six views of a home in
Sunset Valley (processor time a frame; the graphics card's own share of the reflection, 0.2 to 0.7 ms, goes as well):

| View | Shadow map | Objects drawn into it | Reflection | Saved a frame |
|---|---|---|---|---|
| Inside a room | 0.48 to 0.29 ms | 78 to 61 | 0.75 to 0 ms | 0.94 ms |
| The house | 0.86 to 0.65 ms | 219 to 167 | 0.67 to 0 ms | 0.88 ms |
| The street | 1.83 to 1.02 ms | 562 to 339 | 0.72 to 0 ms | 1.53 ms |
| The neighbourhood | 2.19 to 1.39 ms | 694 to 480 | 0.67 to 0 ms | 1.47 ms |
| Low, towards the horizon | 0.64 to 0.58 ms | 147 to 145 | 1.74 to 0 ms | 1.80 ms |
| The house at night | 1.05 to 0.83 ms | 235 to 222 | 0.68 to 0 ms | 0.90 ms |

A whole frame took 7.6 to 15.3 ms before and 6.1 to 10.4 ms with it. The two builds differ in more than this feature, so only the
times of the two passes are its own.

## In-game test plan

1. Load a lot by day, *Skip what's out of view* on. **Expected:** `[UnseenDraws] On` in the log, and after a minute how much was drawn.
2. Turn the camera all the way round a house with trees and a fence behind it, low and high. **Expected:** no shadow comes in or goes
   away at the picture's edge.
3. The same early in the morning and late in the day, when shadows are longest, and at night by the moon.
4. Look at the sea, a pond and a pool from close by, from far away and past a house. **Expected:** the reflection is there as soon as
   any water is in the picture.
5. Turn it off and on while looking at one place. **Expected:** the same picture.
6. With Window Sunlight on, look into a room with the window behind the camera and a tree or a roof before it. **Expected:** its
   shadow is in the patch.

## Confirmed in game

- 2026-12-23, development build: 13 views by day and by night, on and off, compared pixel by pixel: the same picture. A camera turning
  round the house with Window Sunlight on: no shadow or patch comes in late.

## Open checks

- A view with a pool or a pond: the reflection is kept there by the tests' rules, not yet seen in a picture.
- Map view, and worlds other than Sunset Valley.
