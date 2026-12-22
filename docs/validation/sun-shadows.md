# Sun Shadows: validation

The feature is described in [features/sun-shadows.md](../features/sun-shadows.md). It must:

- Change nothing while off (the default), and give the game's shadow exactly at Softness 0 % and Darkness 100 %.
- Hold the daylight at least 12° up at dawn and dusk, and fade sun and moon through the day/night switch without a pop.
- With Shadow length at 100 % write nothing; above it, divide the light's height tangent and leave the moon alone.
- Rewrite only the game's shadow receivers it recognises, with valid bytecode on native D3D9 and DXVK.
- Pick tree casters for Tree shadows on plants that stay stable while the camera moves.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| `tools/low_sun_test/` | The low-sun floor, Shadow length and the twilight handover math; the wall edge widening | `run.ps1` | MSVC x86 |
| `tools/shadow_receivers_test/` | Soft edges over every shadow receiver of the game's shader package (`features/shader_patches.cpp`) | `run.ps1 -Precomp <Shaders_Win32.precomp>` | MSVC x86, the game's shader package |
| `tools/tree_casters_test/` | Tree shadows on plants' caster pick and its 30-pass hold (`features/tree_casters.h`) | `run.ps1` | MSVC x86 |
| `tools/foliage_vertex_test/` | Foliage moon shadow on the moon's share | `run.ps1 -Shader <VS_9A10A3A8.bin> [-Trunk ...] [-Precomp ...]` | Native D3D9, captured foliage shaders |
| `tools/ingame_runner/jobs/sun-shadows.json` | Off, default and maximum, the same paused daytime views photographed | In-game runner | The game, the test save |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-08 | `faedecbd` (`release/5.0.0`) | `tools/low_sun_test` | 48,082 checks, 0 failed | CPU |
| 2026-12-08 | `faedecbd` | `tools/shadow_receivers_test` on the installed Steam 1.67.2 package | 4,301 checks, 0 failed | Native D3D9 compiler |
| 2026-12-08 | `faedecbd` | `tools/tree_casters_test` | 12 checks, 0 failed | CPU |
| 2026-12-08 | `faedecbd` | `tools/foliage_vertex_test` | Not run: no captured foliage vertex shader on the machine | — |

## In-game test plan

On the automated test save only, with nobody playing; the in-game runner job `sun-shadows` covers steps 1 and 2.

1. Sun Shadows off. **Expected:** no `[SunShadows] On` line; shadows are the game's.
2. On with the defaults, then Reach Very far, Detail 8192, Softness 100 %. **Expected:** `[SunShadows] On (` and the soft
   edge rewrite lines; no acne or blocky edges near the camera.
3. Shadow length 200 % and 300 % at noon and near 12°. **Expected:** longer ground shadows, no peter-panning.
4. Let the clock run through 05:00 and 19:00. **Expected:** no pop; one flip log line per edge.
5. Bush shadows, Shadows on trees and Tree shadows on plants on, panning and zooming. **Expected:** no shadow popping;
   the log counts the trees handed to the pass.
6. Turn off Apex. **Expected:** the Sim shader rewrites and the soft edges go back to the game's.

## Confirmed in game

- None yet on the release commit; no in-game results were recorded for the release build.

## Open checks

Everything in the feature page's [Not verified](../features/sun-shadows.md#not-verified) list, in particular Shadow
length, Tree shadows on plants, Bush shadows, Shadows on trees, Follow the moon, the day/night handover, Body hair fix
and the eye catch light, Natural Sim lighting, the GPU cost of the soft edges and other game editions.
