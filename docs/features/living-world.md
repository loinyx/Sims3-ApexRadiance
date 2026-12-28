# Plants & Grass and Storms & Tornadoes

Plants & Grass gives trees, bushes, flowers and hedges real leaves and petals that stay in place when the camera turns, and
gives lawns blades of grass that sway in the breeze and lie down where Sims walk. Storms & Tornadoes adds what heavy rain
lacks: wind, water in the low spots, flying leaves, broken branches and, now and then, a tornado that tears out trees and
damages roofs until a cleanup crew has been.

## Status

| | |
|---|---|
| Availability | In development for 5.0.0 |
| Default | Off, both |
| Menu | World > Plants & Grass; World > Storms & Tornadoes |
| Configuration | `[patches.PlantsAndGrass]` and `[patches.StormsAndTornadoes]` in `ApexRadiance.toml` |
| Source | [`features/living_world.cpp`](../../features/living_world.cpp), [`features/living_world/`](../../features/living_world), [`patches/living_world_patch.cpp`](../../patches/living_world_patch.cpp), [`storm_script/`](../../storm_script) |
| Files | `ApexRadiance_Plants.bin` beside `ApexRadiance.asi`; optionally `LoneCorp_StormDamage.package` in the game's Mods folder |

## The problem

The game draws a plant as flat cards with a picture of leaves, and its vertex shaders turn each card to the camera. A tree
looks right in a still picture, but its leaves swing around as the camera moves and look like paper from above. Lawns are a
flat picture. Seasons brings heavy rain, yet nothing bends in it, and its puddles are round patches wherever they fall.

## How Apex Radiance solves it

1. As the game creates its textures, the first level of each is hashed. A hash found in `ApexRadiance_Plants.bin` marks a
   leaf picture that has a model.
2. A draw with that picture and a leaf shader is replaced: the leaf cards' places are read from the game's own vertex buffer,
   and twigs with modelled leaves grow there, in three levels of detail. The game's shader still lights them, so light,
   shadows, seasons and fog stay the game's.
3. A plant without a model keeps the game's cards, held still and in crossed layers.
4. The ground near the camera is drawn once from above into a small map of height, color and lawn. Blades of grass are drawn
   from it after the ground, in the lawn's own color. Roads, floors, foundations and beds stay free.
5. The strength of the game's own rain drives the storm: wind for plants, grass and rain, puddles from the ground's height map,
   leaves and branches.
6. A tornado comes with a share of heavy rains, one at a time: a siren, the funnel, trees torn out, shingles and siding off,
   debris on the ground. What it did is kept for each save in `Storm damage.txt` in the settings folder and drawn over the
   game's models; the game's own objects are not changed.
7. The storm script does what only the game can: Sims take cover and get a moodlet, lights flicker, the power fails, and the
   phone offers a cleanup crew that puts everything right. It reads the switches of this page through a small block of numbers.

## Settings

Plants & Grass:

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| 3D plants | `models` | bool | true | | Modelled leaves and flowers; off, the game's cards held still |
| Plant detail | `detail` | enum | 2 (High) | Low, Medium, High | Which levels of detail are used |
| Breeze | `breeze` | float | 1.0 | 0 to 3 | Sway of plants and grass in fair weather |
| Full detail distance | `fullDetailDistance` | float | 1.5 (100%) | 0.5 to 4 | How far away plants keep all their leaves |
| Leaf layers | `leafLayers` | int | 3 | 1 to 4 | Crossed cards of a plant without a model |
| 3D grass | `grass` | bool | true | | Blades on every lawn; puddles, branches and debris need it |
| Grass height | `grassHeight` | float | 1.0 | 0.3 to 2.5 | Height of the blades |
| Grass density | `grassDensity` | float | 1.0 | 0.1 to 1 | Share of the blades drawn |
| Shade in the grass | `grassShade` | bool | true | | Darker near the ground |
| Worn paths | `wornPaths` | bool | true | | Sims tread the grass down |
| Path recovery time | `pathTime` | float | 1.0 | 0.1 to 5 | How long trodden grass stays down |

Storms & Tornadoes:

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Storm wind | `stormWind` | float | 1.0 | 0 to 2 | How hard a storm bends plants and slants the rain |
| Real puddles | `puddles` | bool | true | | Water in the ground's low spots in place of the game's round patches |
| Flying leaves | `flyingLeaves` | float | 1.0 | 0 to 3 | Leaves blown past |
| Broken branches | `brokenBranches` | float | 1.0 | 0 to 3 | How often a gust breaks one off |
| Storm volume | `volume` | float | 1.0 | 0 to 1 | Trees, siren and tornado |
| Branches stay | `branchMinutes` | float | 1.0 | 0.5 to 30 | Real minutes after the rain |
| Tornadoes | `tornadoes` | bool | true | | Whether one can come |
| Chance of a tornado | `tornadoChance` | float | 1 | 0 to 100 | Percent of heavy rains |
| Tornado wind | `tornadoWind` | float | 1.0 | 0 to 2 | How hard plants and grass bend while it passes |
| Tornado size | `tornadoSize` | float | 1.0 | 0.5 to 2 | Width of the funnel and its dust |
| Tornado speed | `tornadoSpeed` | float | 7 (100%) | 3 to 14 | Metres a second over the ground |
| Flying debris | `flyingDebris` | float | 1.0 | 0 to 2 | Boards, shingles and leaves in the funnel |
| Siren before it lands | `sirenSeconds` | float | 22 | 5 to 60 | Real seconds of warning |
| Days between tornadoes | `daysBetween` | int | 7 | 0 to 56 | Days of the game |
| Falling trees | `fallingTrees` | bool | true | | A tornado tears trees out |
| Damaged houses | `houseDamage` | bool | true | | Shingles and siding come off |
| Debris on the ground | `litter` | float | 1.0 | 0 to 2 | What a tornado leaves behind |
| Sims react to tornadoes | `simsReact` | bool | true | | Storm script: shelter and moodlets |
| Lightning flickers the lights | `lightningFlicker` | bool | true | | Storm script: lights and TVs, at times a short power cut |
| Tornadoes cut the power | `powerCut` | bool | true | | Storm script: until the cleanup or some hours later |
| Cleanup crew price | `crewCost` | int | 1500 | 0 to 10000 | Storm script: what the household pays |
| Clear air in rain | `clearRain` | bool | true | | Storm script: rain and hail bring no fog |
| Camera shake | `cameraShake` | bool | true | | Storm script: when a tree strikes the ground |

Three rows are actions and save nothing: *Next tornado* (Call a tornado) brings one with the next heavy rain, *Storm damage*
(Repair all) puts everything right at once, and *Storm script* (Add to the game) writes the package to the Mods folder. A copy
that is already there is brought up to date as the game starts.

## Compatibility and interactions

- Storms & Tornadoes needs the Seasons expansion, Plants & Grass and, for what lies on the ground, *3D grass*. The page says so.
- A plant is recognised only by its picture. Expansions, store content and worlds the player does not have are never looked
  for, and a model is read from the file when its plant is first drawn.
- Custom content plants have no models here and keep the game's cards, held still.
- The stand-alone mod `TS3Plants3D.asi` does the same work; while it is loaded, Plants & Grass does not start and says why.
- Hooks register before every other feature, so what reads draws sees the replaced ones.

## Limitations

- Off by default: neither feature has been tried inside Apex Radiance in the game yet, and the cost on a large lot is not
  measured. *Plant detail*, *Grass density* and *Full detail distance* lower it.
- A lower texture detail in the game's options may change the level that is hashed, so plants may not be recognised.
  Unverified.
- Models use up to a few hundred MB of address space in a dense world. Unverified inside Apex Radiance.
- Torn roofs and fallen trees are a picture: routing, footprints and the save do not know them.
- The storm script's own messages and moodlets are in English only.

## Technical reference

- `ApexRadiance_Plants.bin` is written by [`tools/living_world_pack/pack.py`](../../tools/living_world_pack/pack.py): models,
  pictures, sounds and the script package in separately compressed blocks. The game's files are not in it; the pictures were
  drawn for this feature in the colors of the game's own. Pictures of custom content plants are left out with `--leave-out`.
- The feature's own shaders are in [`features/living_world/shaders/`](../../features/living_world/shaders); the `*_sh.h` files
  beside them are their compiled form. Copies of the game's leaf shaders are made in memory from what the game loads.
- `ExtraHooks::SetBufferMade` reports new vertex buffers, so what was read from a freed one is forgotten.
- Sounds are played with `waveOut` in two voices.
- The storm script is compiled against the game's own assemblies; see [`storm_script/README.md`](../../storm_script/README.md).

## Rejected approaches

- Only holding the cards still: the plants look flat from the side.
- More layers of the game's cards: fuller, but still paper from above.
- Broken windows and appliances: they cost the household more than they add.

Details in [history](../history/living-world.md).

## See also

- [Validation](../validation/living-world.md)
- [History](../history/living-world.md)
