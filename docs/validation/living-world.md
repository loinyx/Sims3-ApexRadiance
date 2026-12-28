# Plants & Grass and Storms: validation

The features are described in [features/living-world.md](../features/living-world.md). They must:

- Be off by default, and off leave the picture and the game's shaders as they are without them.
- Replace only plants whose picture is in `ApexRadiance_Plants.bin`; hold the others still.
- Put back every device state they touch, and release what a device reset takes away.
- Bring at most one tornado at a time, and keep what it damaged with the save it happened in.
- Work without the storm script, and say what is missing.

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| [`tools/living_world_pack`](../../tools/living_world_pack/pack.py) | Every block of the pack unpacks to its source, by size and CRC-32 | `python3 tools/living_world_pack/pack.py --check resources/ApexRadiance_Plants.bin` | None |
| [`tools/menu_check`](../../tools/menu_check/README.md) | Both pages in every language group, width and theme, and what their notes offer | `python3 tools/menu_check/run.py --page plants`, `--page storms` | Wine |

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-27 | 5.0.0 working tree | `pack.py --check` | 520 blocks; every file equal to its source | None |
| 2026-12-27 | 5.0.0 working tree | `menu_check`, both pages | 54 drawings and their states, 0 findings | Wine |
| 2026-12-27 | 5.0.0 working tree | `tools/i18n_check` | OK, 4452 texts in every language | Wine |
| 2026-12-27 | 5.0.0 working tree | Captured lot drawn again with this module and with TS3Plants3D 8.3, two views of a lawn with plants | Every pixel equal | Wine D3D9 |
| 2026-12-27 | 5.0.0 working tree | The same lot in a storm, and with a tornado called | Rain, bent grass, puddles and leaves drawn; the funnel and its dust drawn after the siren | Wine D3D9 |

## In-game test plan

1. With both features off, load a lot with trees. **Expected:** the same picture as without them; no `[LivingWorld]` line after
   the start.
2. Turn on Plants & Grass and turn the camera around a tree, a hedge and a flower bed. **Expected:** leaves stay in place; no
   plant disappears near or far.
3. Look at a lawn beside a road, a foundation and a pond. **Expected:** blades only on grass, in its color.
4. Compare the frame rate on and off on a large lot, near and in map view.
5. Lower the game's texture detail and restart. **Expected:** plants still have their models.
6. Turn on Storms in heavy rain. **Expected:** plants bend, puddles fill the low spots, leaves fly.
7. Press *Call a tornado* and wait for heavy rain. **Expected:** a siren, one funnel, fallen trees and torn roofs; after a save
   and a load they are still there; *Repair all* clears them.
8. Add the storm script and restart the game. **Expected:** *Working in your game*; Sims take cover, the power fails, the phone
   offers the crew at the chosen price, and each switch stops its part.
9. Change the resolution, switch to another window and back, and load another save. **Expected:** everything comes back.
10. Turn both off. **Expected:** the game's own picture.

## Confirmed in game

- Nothing inside Apex Radiance yet. The models, grass, storm and script were used in the game as the stand-alone mod
  TS3Plants3D 8.3; power cuts were not confirmed there either.

## Open checks

- The whole in-game test plan, on Steam 1.67.2 and EA app 1.69.47.
- Cost in GPU and CPU time, and address space, on a large lot.
- Recognition of plants with a lowered texture detail.
- Together with Night Lighting, Sun Shadows, Window Sunlight and Ambient Occlusion, which read the same draws.
