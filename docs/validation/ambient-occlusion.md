# Ambient Occlusion: validation

The feature is described in [features/ambient-occlusion.md](../features/ambient-occlusion.md). It must:

- Produce identical output for a still camera (no temporal noise).
- Leave flat, unoccluded surfaces unshaded and keep bright or lamp-lit pixels close to their original colour.
- Fall back to the unmodified image when a device feature is unsupported.

Sim Occlusion has its own page: [validation/sim-occlusion.md](sim-occlusion.md).

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/post_scene_test`](../../tools/post_scene_test/README.md) | Post-scene chain: order, once per frame, hidden-UI fallback, depth mismatch and recovery, reset | See the harness README | None |
| [`tools/ao_options_check`](../../tools/ao_options_check/README.md) | Every GtaoPS variant and option pass within 512 slots and accepted by native D3D9; each Ambient Occlusion option against the default pass on a synthetic depth buffer (count switches, contact shade, block-edge steps, still-camera flicker and trails); GPU time at 4K | `tools/ao_options_check/run.ps1` | Native D3D9 |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-28 | this branch | `tools/ao_options_check` | 130 checks passed: 20 GtaoPS variants (default 435 to 437 slots, options 356 to 372); the default and the all-options variant of every Quality at 15 and 40 m, 2560x1600, against the shader before the march's arithmetic was shortened: at most 0.25 of a level apart, 0.0006 on average | Native D3D9, laptop RTX 4070 |
| 2026-12-28 | this branch, on 5.0.0-beta.4 | In game, paused view, old and new shader in turn, clock held at 1500 MHz, 2560x1600 | All AO passes: Low 2.58 to 2.35 ms, High 3.94 to 3.46 ms, Ultra 5.47 to 4.75 ms, each arm at least twice within 0.03 ms. Finished frames of the two shaders differ no more than two frames of the same shader | RTX Remix bridge, laptop RTX 4070 |
| 2026-11-17 | this branch | `tools/ao_options_check` | 127 checks passed: 20 GtaoPS variants (default 505 to 507 slots, options 350 to 367) and the options' six other passes within 512 slots and accepted; steady direction count: 0 switches within the band against 14; edge-aware smoothing: 0.14 to 0.19 of a level from the default, contact shade 100 to 104%; fewer directions in the open: 67 to 78% of the blocks at half the count, within 0.01 of a level, no step at block edges; refine while the camera is still (Low): 0.08 of a level from Ultra against 0.15, no trail after 1 frame, 0.05% of the pixels flicker by more than 1 level | Native D3D9, laptop RTX 30-series |
| 2026-11-17 | 79acc72 | `tools/ao_options_check` | 82 checks passed: 20 GtaoPS variants within 512 slots (default 505 to 507, options 348 to 369) and accepted; zoom option equal to the default up close, 0.12 to 0.13 of a level apart at 80 and 150 m, floor roughness unchanged; smooth flat surfaces: open-floor stray shade down about a third, 96 to 97% of the contact shade kept | Native D3D9, laptop RTX 30-series |
| 2026-10-08 | 28eb532 | Retained full-resolution AO shader equivalence and native device creation | 41 checks passed; stripped instructions identical to the previous modes with temporal and thin-object detail disabled | Native D3D9 |
| 2026-10-04 | PR #2 | Post-scene chain | 12 passed | None |
| 2026-09-30 | 2.1.0 | GPU shader against the CPU reference (`gpucheck.cpp`, four saved frames) | Raw AO within 0.08 to 0.11 of 255 levels, composite within 0.06 to 0.09; repeat run bit-identical | Native D3D9 |

## In-game test plan

1. Indoor room at night with furniture against walls. **Expected:** contact shade under and behind furniture, walls and
   floors away from objects unshaded, lamp-lit areas keep their colour.
2. Still camera for ten seconds. **Expected:** no flicker or crawling dots.
3. Outdoor scene with trees in wind. **Expected:** no twinkling on leaves.
4. Map view with *Also in map view* on and off. **Expected:** houses and trees shaded when on, no shade when off.
5. Change resolution and alt-tab. **Expected:** the effect recovers on the next frame.

## Confirmed in game

- 2.1.0: scene GTAO accepted in game for release.

## Open checks

- GPU cost at 4K in game (DXVK).
- Foliage in wind, water, thin railings and daytime scenes (the reference frames were night scenes).
- Scene-boundary detection: the Picture colour-difference UI heuristic and frames with an early depth-off draw still
  need controlled gameplay captures. The post-scene tests establish ordering, not visual equivalence.

### Local full-resolution-only candidate, 2026-10-07

Half resolution and the unreleased reconstruction candidate were removed. The local native D3D9
fixture passed 65 checks: the six retained non-GTAO entrypoints and all ten GTAO quality/thickness variants compile to
bytecode identical to the pre-reconstruction full-resolution baseline and create successfully on the native device.
Existing full-resolution uniforms retain pixel size 1 and base pyramid level 0. Runtime/preset reduction keys,
upsample shader registration and extra full-size upsample resources are removed. Old files must retain unrelated values
and cannot reactivate the removed path. Gameplay and native/DXVK timing remain required; no residual F10 fix is claimed.

### AO option removal validation

The public Win32 Release build at 28eb532 compiled without warnings. Translation checks cover all 21 menu languages (1932 keys); the newest in-game changelog entry and version are 2.11.1. The existing unread indicator compares against that newest entry and marks it read when opened. No gameplay or Proton/DXVK parity is established by these checks. Removing previously enabled temporal blending or thin-object detail intentionally changes that AO result.
