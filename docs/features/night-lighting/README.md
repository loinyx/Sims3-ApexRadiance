# Night Lighting

Night Lighting (menu name **Night Lights**) rebuilds The Sims 3's lamp light while the game draws. Street-lamp light no
longer stops in a straight line at lot borders, lamps on lots light the world grass and roads around them, and walls,
floors, every story of a house, objects, fences, foliage, roofs, ponds and snow all receive the light of nearby lamps.
The light on the ground is smooth instead of blocky, and it follows lamps that are placed, moved, recoloured or switched
in Build mode and at dusk. By day, lamps that the game keeps lit add a subdued glow instead of their full night strength.

## Status

| | |
|---|---|
| Availability | Released (standalone since 0.1.0). Daylight composition, day/night phase updates, lot UV alignment and squared terrain lamp scales: Released in 2.6.0. Light detail, walls blocking lamp light outdoors, lamp switches in one frame, weather variants of the lot and terrain passes, and idavidveiga's daytime bloom fixes: Released in 2.7.0. Lamp lighting (Instant (GPU) with real-time outdoor lamps and quick outdoor lamp edits; Classic with lamp drags and floors shown together), outdoor and indoor light through openings, doors block light, walls shade lamp light near the ground, buildings block lamp light on trees and objects, shadow softness and smooth light maps: Released in 2.13.0. Light through stairwells, stairs on the directional maps, light through arches and doorways, foliage lit per vertex with crown shade on lot ground, and moonlight scaled at its reader: Released in 2.14.0. Moon at least 20 degrees high, Build mode keeping the season's sun times and smooth dusk: Released in 2.15.1. No moonlight by default, *Indoor light adds to the ground*, closed gates and fence gaps in the lot shade, trees kept on the normal light rig, windows at the size of their panes: Released in 2.15.3. Gable sampling, elevated trim gain, measured pillar blockers, per-lamp floor shadows on instanced structures, snowy lot edge blending and Restart lighting: Released in 2.15.4. Winter terrain layout recognition, foliage dusk synchronisation and reduced repeated work: Released in 2.15.6. Released in 2.18.0: the Lighting page in four tabs (Overview, Outside, Inside & floors, Game fixes), grouped cards and one Ground light slider. Released in 3.1.2: a fix's pixel shader constants set as one register run, and only the wall mask's sampler states that differ. |
| Default | On (`enabledByDefault = true`; the feature metadata keeps `experimental = true`) |
| Menu | Lighting page (parts Lamps & balance, Outside, Inside & floors, Game fixes); World > Water & Snow page (Lamp glow, Water reflections, Snow); developer options under Developer > Lighting |
| Configuration | `[patches.NightTerrainRelight]` in `ApexRadiance.toml` |
| Game build | Steam 1.67.2 (`supportedVersions = VERSION_STEAM`); every patch site is byte-checked. Other builds resolve addresses by signature, see [engine/game-versions.md](../../engine/game-versions.md) |
| Source | [`patches/night_terrain_relight_patch.cpp`](../../../patches/night_terrain_relight_patch.cpp), [`features/lot_light_bridge.cpp`](../../../features/lot_light_bridge.cpp) and the modules listed under *Module map* |

Older names in notes and code: "Night Remake", "Iluminacao melhorada", "Lot Edge Lighting" (a dev-only predecessor,
`patches/lot_edge_lighting_patch.cpp`, never shipped).

## The problem

The game lights the night through several unrelated paths, measured with Light Probe captures (Ctrl+Shift+F7):

| Surface | Where its lamp light comes from in the stock game | Defect |
|---|---|---|
| World grass (terrain chunks) | Per-chunk 256x256 DXT5 light map ("StaticTerrainLightmap"), baked by `FUN_00C292B0` from world lights only | Blocky 1 texel/m circles, RGB565 colour specks, cut at 256 m chunk borders (bake defect), lot lamps absent |
| Lot grass | CPU room solve of room 0 (`FUN_006be020`), 1/d^2 from the lamp head, drawn by a modulate2x light pass | Street lamps arrive very faint: straight cut at the lot border |
| Roads, sidewalks | Their own copy of the chunk light map, without the lamps | Dark roads next to lit grass |
| Walls, floors | Per-story room light maps (atlas per level) | Only the lamps of that story: cut at the floor line; walls much dimmer than objects |
| Objects, fences, foliage | Per-object "rig": sun + 3 strongest lamps at the object centre | Many objects get nothing (flag, cut-off 0.1, vertex-light slots empty); moon shadow removes lamp light; modular pieces differ |
| Roofs, lake water | No lamp term at all | Black roofs and ponds at night |
| Snow variants | Separate shaders (snow lot pass, snow on floors, fence tops, stair tops) | Each misses lamp light in its own way |

The game also never rebuilds the terrain light when lamps switch on at dusk, so a save loaded by day keeps a
"lamps off" ground until something else forces a rebuild. Background: [engine/terrain-and-light-bake.md](../../engine/terrain-and-light-bake.md),
[engine/room-light-maps.md](../../engine/room-light-maps.md), [engine/light-objects-and-rigs.md](../../engine/light-objects-and-rigs.md).

## How Apex Radiance solves it

Night Lighting fixes each path where the game computes it, with two kinds of change:

- **Game-code patches** (byte-checked) for the terrain bake, light gathering and rebuild triggers: lot lamps enter the
  world terrain bake, the terrain is rebuilt at dusk and after lamp edits, and lamps are shared between stories.
- **D3D9 draw interception** that swaps in patched copies of the game's own shaders (pattern-patched bytecode or small
  HLSL replacements) for one draw, binds extra textures and constants, draws, and restores the device state.

The common data source is the terrain light: the game's chunk light maps are smoothed and copied into one **world light
atlas** that any surface knowing its world position can sample. Each sub-part below uses it or its own fix.

### Sub-parts

| Part | One line | Page |
|---|---|---|
| Lot light pass | Lot grass draws `max(lot map, terrain light)`, with a 3 m soft edge, so street-lamp light has no cut at lot borders | [lot-light-pass.md](lot-light-pass.md) |
| World atlas and smoothed maps | Chunk light maps upscaled 4x and cleaned of DXT noise; one world atlas for every consumer; daytime terrain composition | [world-atlas-and-smoothed-maps.md](world-atlas-and-smoothed-maps.md) |
| Terrain relight | Lot lamps in the terrain bake with their cones, dusk and daylight rebuilds, local per-lamp relights and paced sweeps; a dragged lamp's ground light drawn on the GPU | [terrain-relight.md](terrain-relight.md) |
| World lamp response | Edits of world-owned street lamps reach the terrain and native object rigs | [world-lamp-response.md](world-lamp-response.md) |
| Level light share | Outdoor and indoor lamps light every story, with the game's wall test | [level-light-share.md](level-light-share.md) |
| Real-time outdoor lamps (Lamp lighting: Instant) | The active lot's outdoor lamps drawn on the GPU into every story's outside maps, with shadows | [rt-outdoor-lamps.md](rt-outdoor-lamps.md) |
| Quick outdoor lamp edits (with Instant) | Room 0 of every story brought up to date from each lamp's kept part | [outdoor-lamp-delta.md](outdoor-lamp-delta.md) |
| Room lamp probe (developer) | Each room solve's lamp light compared with the law the GPU would draw it with, before indoor lamps move to the GPU | [gpu-room-lamps-probe.md](gpu-room-lamps-probe.md) |
| GPU room lamps (Lamp lighting: Instant, Steam 1.67.2) | Each room solve of the active lot kept and its lamps drawn on the GPU, so an indoor lamp edit shows with no wait for the solve | [gpu-room-lamps.md](gpu-room-lamps.md) |
| Lamp drags | The room solves a dragged lamp causes kept to its own rooms; the rest sent once it stops, spread over frames | [lamp-drags.md](lamp-drags.md) |
| Walls | Exterior walls get a configurable lamp gain, also by day | [walls.md](walls.md) |
| Floors | Outdoor floors read the world atlas | [floors.md](floors.md) |
| Roads | Roads and sidewalks read the smoothed terrain light | [roads.md](roads.md) |
| Snow | Snowy lot pass, floors, sills, stair tops and fence tops get lamp light | [snow.md](snow.md) |
| Objects and rigs | Per-pixel lamps on outdoor objects, bake-matched falloff, rig boosts | [objects-and-rigs.md](objects-and-rigs.md) |
| Smooth light maps | Room lamp light without texel steps, bands or rings | [room-map-smoothing.md](room-map-smoothing.md) |
| Fences | Fences, railings and stairs read the ground light | [fences.md](fences.md) |
| Foliage | Bushes and trees keep lamp light in moon shadow | [foliage.md](foliage.md) |
| Roofs | Roofs and roof snow receive lamp light | [roofs.md](roofs.md) |
| Water | Ponds glow and reflect lamps | [water.md](water.md), [../reflections.md](../reflections.md) |
| Lamp colour | Stock pink lamps re-coloured towards warm white | [lamp-colour.md](lamp-colour.md) |
| Unlit rooms | Rooms at Night: the background light of rooms with lamps off | [unlit-rooms.md](unlit-rooms.md) |
| Light through stairwells | Lamps light the walls above a stairwell with a soft edge; bounce light and partial adaptation for rooms lit from another story | [stairwells.md](stairwells.md) |
| Stairs on the directional maps | Stairs and objects against walls take no light from behind the wall, the floor's colour and the light of the story above at their top | [stairs.md](stairs.md) |
| Light through arches and doorways | No colour step on an arch's line; soft cone edges that keep the opening's shape; light through openings independent of the camera | [arches.md](arches.md) |
| Every-Story Ground Light | Separate patch `SplitLevelGroundLight`: lamps on any story light the ground | [level-light-share.md](level-light-share.md) |

## Settings

All keys live under `[patches.NightTerrainRelight]` together with `enabled`. They are registered in the
`NightTerrainRelightPatch` constructor with `RegisterBoolSetting` / `RegisterFloatSetting`; floats are clamped to their
range on load. The keys are the TOML names of saved configurations and are never renamed. Settings marked *developer*
are registered only when developer mode is on at startup (`kPublicBuild` false); otherwise they keep the default shown.
Menu labels without a page prefix are on the Lighting page; the water and snow rows are on the World > Water & Snow page.
*Individual options* means the setting has no card in the normal menu and is reachable only through Developer >
Lighting > "Individual options (for tests)" (developer mode) or the TOML file.

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Ground > Game fixes > Street lamps light lots | `luzDoPosteNaGramaDoLote` | bool | on | | Lot light pass and every draw handler after it ([lot-light-pass](lot-light-pass.md)) |
| Ground > Lot lamps light the street | `luzDoLoteNaGrama` | bool | on | | Outdoor lot lamps in the terrain bake ([terrain-relight](terrain-relight.md)) |
| Ground > Game fixes > Lamp colors stay near lamps | `reflexosNeutrosANoite` | bool | on | | At night the game's light probes (the sky light cube that outdoor floors, roofs, sims and glossy objects sample) lose the lamps' hue right after the game writes them (`features/probe_neutral.cpp`, hooks 0x006B4720 / 0x006B4B10): brightness kept, nothing by day. A coloured lamp tinted every outdoor floor and a far glossy rug before |
| Ground > Walls shade lamp light near the ground | `paredesSombreiamOChao` | bool | on | | Lot grass, paths, decks, curbs, stairs and low fences behind an outside wall keep no lamp light: the lot's ground lamp shade (`LotLightBridge`, `GroundShadow`), soft edges at wall ends and tops included; same wall copy as *Buildings block lamp light on trees and objects*. Developer > Tester: *Walls shade ground and curbs* and *Soft ground shade* are its sub-parts |
| (Developer) Lamp colour removal strength | `forcaReflexosNeutros` | float | 1 | 0..1 | How much of the hue leaves the night probe |
| Ground > Game fixes > Smooth ground light | `mapaDeLuzSuavizado` | bool | on | | Smoothed chunk maps and the world atlas ([world-atlas](world-atlas-and-smoothed-maps.md)) |
| Ground > Game fixes > Update at dusk | `automaticoAoAnoitecer` | bool | on | | Rebuild the terrain light at the settled day and night endpoints |
| Ground > Game fixes > Delay after dusk | `atrasoSegundos` | float | 2.0 s | 0.5 to 10 s | Wait before the endpoint rebuild (none while Build mode editing) |
| Outside > Brightness > Ground light | `luzNoChao` | float | 90% | 25 to 300% | Lamp light on every ground: terrain, roads, sidewalks, lot grass, floors and snow, all from the same terrain light (every lamp enters the terrain bake and the lot's own map at its full colour). 100% is the Soft balance of the four controls it replaced (`brilhoNoChao` x `forcaDasLampadasDoLote`, read from old configs); needs *Street lamps light lots* |
| Objects > Lamps light objects | `postesNosObjetos` | bool | on | | Rig lamp boost and moon-shadow fix ([objects-and-rigs](objects-and-rigs.md), [foliage](foliage.md)) |
| Objects > Brightness | `forcaNosObjetos` | float | 100% | 25 to 300% | Strength of the ground light floor on outdoor objects (*Doors and windows stay lit*) and of the rig lamp boost. With *Realistic lamp reach* (and *Doors and windows stay lit* and *Seamless light on pieces* on) the lamps on objects follow the walls' brightness x *Lamp light on objects* instead (`LotLightBridge::ObjectReachLawScale`, `ObjectLightBridge` `ReachLawRec`) |
| Objects > Game fixes > Light stairs, railings, columns | `lampadasEmTodosObjetos` | bool | on | | Objects the game leaves without lamp light; applies when a world loads ("Reload save" badge) |
| Objects > Buildings block lamp light on trees and objects | `paredesBloqueiamLuzNosObjetos` | bool | on | | Outdoor objects, windows and fences drop per-pixel lamps with an outside wall or, for a lamp below them, a placed floor of an upper story in between (a lamp seen past a slab's edge is dimmed), their ground light is scaled by the unblocked share, and trees, bushes and rig objects behind a building take no garden lamp ([level-light-share](level-light-share.md)); was *Stories > Buildings block light on objects*. Developer > Tester: *Buildings block light on trees and objects* is its rig sub-part |
| Objects > Game fixes > Doors and windows stay lit | `objetosDeForaComLuzDoChao` | bool | on | | Outdoor rig objects get at least the ground light (`RigTracker`); needs the ground light |
| Objects > Game fixes > Windows take outdoor light | `janelasLuzDeFora` | bool | on | | The outer side of room-lit windows takes the outdoor light; see [objects-and-rigs.md](objects-and-rigs.md) |
| Objects > Game fixes > Seamless light on pieces | `luzPorPixelNosObjetos` | bool | on | | Per-pixel world lamps on outdoor rig objects; needs the ground light |
| Objects > Game fixes > Lamp light on objects | `forcaLuzPorPixelNosObjetos` | float | 100% | 25 to 300% | Strength of those per-pixel lamps; with *Realistic lamp reach* a trim over the walls' brightness (75% = x1) |
| Objects > Game fixes > Fences and stairs catch light | `cercasComLuzDoChao` | bool | on | | Fences, railings, stairs and their snow read the atlas ([fences](fences.md), [snow](snow.md)); needs the ground light |
| Objects > Game fixes > Fence brightness | `forcaNasCercas` | float | 100% | 25 to 200% | Strength on fences, railings, stairs and their snow |
| Objects > Game fixes > Smooth indoor light | `bordasDosMapasDeLuz` | bool | on | | Indoor objects and stairs read the room's directional light maps smoothly (see *Smooth indoor light*) |
| Buildings > Lamps light walls | `paredesComLuz` | bool | on | | Exterior wall lamp gain by day and night; off keeps the native draw ([walls](walls.md)) |
| Buildings > Brightness (walls) | `forcaNasParedes` | float | 56% | 25 to 400% | Wall lamp RGB multiplier (`SetWallGain` clamps 0.25 to 8) |
| Lamps & balance > Lighting balance > Realistic lamp reach | `alcanceRealistaDasLampadas` | bool | on | | Lamp light on outside walls fades with distance like the ground ([walls](walls.md); relights rooms); outdoor objects, fences and windows then take the same law and the walls' scale, the two per-pixel sliders becoming trims over their 75% default ([objects](objects-and-rigs.md#realistic-reach-on-objects-fences-and-windows)) |
| Buildings > Lamps light roofs | `telhadosComLuz` | bool | on | | Roof lamp pass ([roofs](roofs.md)) |
| Buildings > Brightness (roofs) | `forcaNosTelhados` | float | 60% | 5 to 200% | Roof lamp strength |
| Buildings > Light detail > Detail | `detalheDaLuz` | enum | Game | Game, High | High doubles the game's lighting texels per metre on walls and floors (`features/light_detail.cpp`: texels per tile `0x00FF36AC` {1, 2, 4} -> {2, 4, 8}, wall atlases `0x00FF36DC` / `0x00FF36E8` doubled per LOD class). Written once at startup before any lot is lit, Steam 1.67.2 only, left alone when another mod changed those tables; a change takes effect after a restart. Rooms take about four times longer to solve and their maps use four times the memory |
| Rooms at night > Adjust the background light | `comodosEscurosSemLuz` | bool | on | | Rooms with lamps off keep the light set below ([unlit-rooms](unlit-rooms.md)) |
| Rooms at night > Brightness | `luzQueSobraNosComodos` | float | 20% | 10 to 80% | How much of the game's unlit-room light stays |
| Rooms at night > Blue tint | `azulNosComodos` | float | 0% | 0 to 100% | 0% neutral grey, 100% the game's blue; hidden while *Follow Night color* is on |
| Rooms at night > Follow Night color | `comodosSeguemCorDaNoite` | bool | off | | The rooms' tone comes from *Night color* instead of *Blue tint*; their Brightness stays their own ([unlit-rooms](unlit-rooms.md#rooms-follow-night-color)); off in the Performance, Balanced and Quality presets |
| Rooms at night > Outdoor light through openings | `luzDeForaPelasAberturas` | bool | on | | Roofed rooms (arcades, porches, rooms with doors or windows) take the outdoor lamps of their story that see one of their doors, windows or arches, lit only through those openings and under their roof; their objects too; a roofed room on a foundation also takes the garden lamps of the story below (Tester sub-part *Roofed rooms take lamps from the story below*) ([level-light-share](level-light-share.md)); needs *Outdoor light between floors* |
| Rooms at night > Indoor light through openings | `luzInternaPelasAberturas` | bool | on | | Lit rooms shine through their arches and windows onto the garden, the terraces, the outside walls and the objects outside, and into a roofed room next door, only through those openings; one opening only ([level-light-share](level-light-share.md)) |
| Rooms at night > Indoor light adds to the ground | `luzInternaSomaNoChao` | bool | on | | The light lit rooms send through their openings onto the lot ground (lot pass and snowy lots; not the outdoor floors) adds to the outdoor lamps' light there instead of the brighter of the two, and the outside walls' shade of the outdoor lamps leaves it whole (story 0's room-0 floor texels keep its luminance in their alpha, [level-light-share](level-light-share.md#indoor-light-on-the-ground)); needs *Indoor light through openings* and *Walls block light outdoors*; a change relights every room |
| Rooms at night > Doors block light | `portasBloqueiamLuz` | bool | on | | Doors and gates count as closed for lamp light (the game keeps them closed except while they open); arches, windows and doors with glass let it through. Applies to *Light through doors and windows* and both *light through openings* options; a change lights again only the stories with doors ([level-light-share](level-light-share.md)) |
| Rooms at night > Light bounces between rooms | `luzRefletidaEntreComodos` | bool | on | | The light a lit room sends through its arches into the rooms joined to it (physical rooms; [arches.md](arches.md)) |
| Rooms at night > Shadow softness | `suavidadeDasSombras` | float | 0.15 (15 cm) | 0.02 .. 0.5 | A lamp's size in metres: light through an opening, past a wall's end or top and a balcony's edge keeps a sharp edge next to it and a softer one farther behind; at least 1.5 texels on the lighting maps ([level-light-share](level-light-share.md)); Tester sub-part *Soft edges from the lamp's size* |
| Rooms at night > Game fixes > Smooth light maps | `mapasDosComodosSuaves` | bool | on | | Room light maps read as a B-spline, their texels dithered and lamps faded at the light cut; relights every room when changed ([room-map-smoothing](room-map-smoothing.md)); the three parts are Tester sub-parts only |
| Floors > Outdoor light between floors | `luzExternaEntreAndares` | bool | on | | Outdoor lamps light every story ([level-light-share](level-light-share.md)) |
| Floors > Indoor light between floors | `luzInternaEntreAndares` | bool | on | | Indoor lamps through stairwells and open floors; needs the switch above |
| Floors > Walls block light outdoors | `paredesBloqueiamLuzNosPisos` | bool | on | | Outdoor floors (decks, yards without a roof) lose the ground light blocked by walls; relights every room when changed |
| Floors > Light through doors and windows | `luzRealistaPorAberturas` | bool | on (`kRealisticOpeningsDefault`) | | Walled yards, light wells and decks without a roof take their story's outdoor lamps only through doors, windows and arches or over lower walls ([level-light-share](level-light-share.md)); needs *Walls block light outdoors* |
| Floors > Game fixes > Wall lamps at the right height | `paredesExternasNaAlturaDesenhada` | bool | on | | Two vanilla bugs fixed (`features/level_light_share.cpp`). 1: the game's wall setup FUN_006ab280 takes an indoor face's light base from the floor tile (+0x78) but an outdoor face's from story x 3.0 (0x006AB32C): on a house on a foundation outside walls were lit 2 m off; base = foundation + 3 (story - 1) (`OutdoorWallBase` / `IndoorWallBase`). 2: every wall is lit over 3 m (0x006ABE08) but its light block is drawn from the drawn foot to the drawn top (light-UV writer 0x00C38530 can only shorten it): walls running up to the roof showed the light stretched, higher the higher the lamp; the UV writer's calls (0x00C387B5 / 0x00C387CC) note each drawn cell's height and the samples spread over it (`WallUvHook`, `StretchTallWall`); walls drawn after their solve relight their room once. Walls are set up when a lot is built: reload the lot after switching it |
| Floors > Game fixes > Seamless walls between floors | `paredesSemEmendaEntreAndares` | bool | on | | Walls lit at the heights the game draws their light; needs outdoor light between floors |
| Floors > Game fixes > Every floor in full detail | `todosOsAndaresEmDetalhe` | bool | on | | Every floor of the active lot solved in full detail |
| Performance > Lamp lighting > Lamp updates | `lampLightingMode` | string | `"instant"` | `"classic"`, `"instant"` | Instant: [Real-time outdoor lamps](rt-outdoor-lamps.md) on the parts of [Quick outdoor lamp edits](outdoor-lamp-delta.md); Classic: every room solved by the game, a dragged lamp's rooms once after the release ([lamp-drags](lamp-drags.md)) and an edit's stories shown together. 3.0.0 moves a saved Classic to Instant once (`[meta] lighting_defaults` 2); a later choice is kept and a file without the key starts on Instant. Instant on a device that cannot run it shows a warning and works as Classic |
| Developer > Compare lighting paths > Check quick lamp edits | `outdoorLampDeltaCheck` | bool | off | | Developer only, with Instant: each room 0 a delta brought up to date is solved in full again and compared ([outdoor-lamp-delta](outdoor-lamp-delta.md)) |
| Developer > Compare lighting paths > Compare indoor lamps with GPU | (not saved) | bool | off | | Developer only, with Instant, off at each start: each solve of the active lot's rooms other than room 0 is compared with the GPU's lamp law and logged ([gpu-room-lamps-probe](gpu-room-lamps-probe.md)) |
| Developer > Compare lighting paths > Keep indoor lamps for GPU | `gpuRoomLamps` | bool | on | | The switch is developer only; players always have it with Instant: each solve of the active lot's rooms other than room 0 is kept for the GPU (base and each lot lamp's share per texel, 192 MB budget); with the probe on, recomposed and compared ([gpu-room-lamps](gpu-room-lamps.md)) |
| Game fixes > Sims > Body hair fix | `bodyHair` | bool | on | | Sim skin shows faint body hair and skin details; eyes keep their catch light ([sun-shadows](../sun-shadows.md#how-it-works)). Decided at the first pixel shader made after the settings load: a change needs a restart (the card says so). Works while Night Lights and Sun Shadows are off, so the card is never greyed. A `[patches.SunShadows]` key until 5.0.0, moved here once on load |
| Game fixes > Sims > Smooth lamp light on Sims | `simSmoothLight` | bool | on | | A lamp's light on a Sim grows from nothing as the Sim walks up to it, instead of popping on at the game's luminance cut (0.1; 0.01 on rigs with +8 set). On a Sim's rig (tagged from any Sim skin pixel shader draw, kept 10 s) a lamp record under the cut and over 1/255 is kept, its colour x luminance / cut, so it meets the game's value at the cut, and its rank luminance is cut + 1e-4 x luminance so full slots still keep the brighter lamp (`RigCut::SmoothUnderCut`, checked in `tools/roofed_openings_test`). Not the lamps through openings (their own law) nor the floor test's zeroed lamps. Not on room-mode rigs with +8 clear (indoor Sims): their dark-room test (FUN_006bb3e0) sums the kept records' luminance and would weaken the [NoLight] fill, so they keep the game's cut. Needs Night Lights, *Lamps light objects* (the lamp hooks) and *Doors and windows stay lit* (the rig tags); the card shows a note while one is off. Not covered: the weakest of 4..7 lamps dropped and the room switch at doorways |
| Lamps & balance > Sims > Natural Sim lighting | `naturalSims` | bool | off | | Sims take more of the colour around them ([sun-shadows](../sun-shadows.md#how-it-works)). The skin shader parts need a restart and work without Night Lights; the indoor room hue needs Night Lights (the card notes it while it is off). Never greyed. A `[patches.SunShadows]` key until 5.0.0, moved here once on load |
| Water & Snow > Lamp Glow (card switch) | `lagosRefletemLampadas` | bool | on | | Pond lamp pass ([water](water.md)) |
| Water & Snow > Lamp Glow > Glow brightness | `brilhoNaAgua` | float | 40% | 10 to 40% | Lamp glow and sparkles on ponds |
| Water & Snow > Water Reflections > Reflection brightness | `reflexoNoLago` | float | 100% | 0 to 300% (slider from 5%) | Shore reflection; needs Depth Blur ([../reflections.md](../reflections.md)) |
| Water & Snow > Snow > Sidewalk visibility | `calcadaComNevePisada` | float | 50% | 0 to 100% | Sidewalk concrete showing through trodden snow; needs *Street lamps light lots* ([roads](roads.md)) |
| Individual options | `luzDasLampadasNatural` | float | 0.25 | 0 to 1 | Stock lamp colour: 0 pink (game), 1 warm white; applied on release ([lamp-colour](lamp-colour.md)) |
| Individual options | `corPropriaNoLote` | bool | on | | Lot lamps get their own colour |
| Individual options | `corDasLampadasDoLote` | float | 0 | 0 to 1 | That lot lamp colour |
| Atmosphere > Night > Moonlight and night color > Moonlight (a developer-mode Individual option until 4.3.x) | `luar` | float | 0 (1.0 until 2.15.1, 0.277 in 2.15.1 and 2.15.2) | 0 to 2 (0 to 200%) | Moonlight at night (see *Brightness controls*); a row of the Night page since 5.0.0, global for every sky style (not part of a balance choice; no lighting refresh). At 0 the Shadows page notes that night shadows show only at dusk and dawn, with *Set moonlight* opening Atmosphere > Night at the Moonlight row; 0 in the Performance, Balanced and Quality presets too (1.817 until 2.15.1, 0.277 in 2.15.1 and 2.15.2); saved profiles keep the value they hold |
| Atmosphere > Night > Moonlight and night color > Night color (Lighting > Overview until 5.0.0) | `corDaNoite` | float | 1 | 0 to 1 (0 to 100%) | How blue the night is outdoors: 1 is the game's colours bit for bit, 0 grey at the same brightness (see *Night color* below); right under Moonlight, no lighting refresh; also the rooms' tone while Rooms at Night's *Follow Night color* is on; 1 in the Performance, Balanced and Quality presets, like Moonlight's 0 |
| Individual options | `postesAcesosNoCalculo` | bool | on | | Street lamps count as lit in lot light solves (0x6BE18C); reinstall |
| Individual options | `qualidadeAltaEmTodosOsLotes` | bool | off | | Experimental: every lot at the active lot's quality; reinstall; lots loaded afterwards |
| Individual options | `gramaDoLoteUsaLuzDoLote` | bool | on | | Lot pass keeps "no terrain lightmap" (0xC7F87D), so lot grass keeps the lot's own light after a terrain rebuild; reinstall |
| Individual options | `recalcularLotesAoAnoitecer` | bool | on | | Re-solve room 0 of every lot after the dusk rebuild |
| Developer > Water highlights | `waterSpecularFilter` | bool | on | | Stabilise lamp sparkles on water (A/B) |
| Developer > Water highlights | `waterPreserveLampColors` | bool | on | | Preserve bright lamp colours on water (A/B) |
| Developer: Soft lot edges (A/B) | `bordaSuaveLote` | bool | on | | Developer only; off = plain max of lot and ground light |
| Developer: Smooth the ground light maps on the GPU (A/B) | `mapaDeLuzSuavizadoNaGpu` | bool | on | | Developer only; off = CPU worker path |
| Developer: Relight only nearby terrain | `relightNearbyChunks` | bool | off | | Developer only; automatic lamp changes also take the local relight |
| Developer: Paced terrain sweep | `relightPacedSweep` | bool | on | | Developer only (registration); the default is active in normal mode too |
| (no menu row) | `fastLotPictures` | bool | on | | TOML only: lots lit only for their picture skip light sharing ([level-light-share.md](level-light-share.md), Fast lot pictures) |

Notes:

- **Lighting balance** (Lighting > Lamps & balance): *Subtle*, *Soft*, *Natural* and *Custom* set six brightness values at
  once. Water, moonlight, lamp
  colours and room background light are not part of a style. *Custom* is shown selected when the values match no
  style. The toast's *Undo* restores the previous values. The same card holds *Realistic lamp reach* (`kStyles` and
  `DrawLightingBalance` in `night_terrain_relight_patch.cpp`).

  | Style | Ground | Objects | Pieces | Fences | Walls | Roofs |
  |---|---|---|---|---|---|---|
  | Subtle | 0.81 | 0.675 | 0.675 | 0.675 | 0.27 | 0.405 |
  | Soft | 1.0 | 0.75 | 0.75 | 0.75 | 0.30 | 0.45 |
  | Natural (defaults) | 0.8966 | 1.0 | 1.0 | 1.0 | 0.56 | 0.6 |

- **Dependencies** (`BeginNeeds`): `groundLight = g_bridge && g_smoothMaps` gates the Objects > Game fixes options
  from *Doors and windows stay lit* to *Fence brightness* (they read the world atlas, which exists only with both on; a button turns both on). Ground and road
  brightness and *Sidewalk visibility* need *Street lamps light lots*. Street and lot lamp brightness need the bake stub
  (`g_bakeGainInstalled`). Strength sliders are hidden while their switch is off.
- **Live vs reinstall.** Every menu edit goes through `Edit()`: `ApplyLive` installs or removes the parts that follow
  their switch (`LotLightBridge::SetEnabled`, `ObjectLightBridge::Install/Uninstall`, `LevelLightShare::Install/Uninstall`,
  `RigTracker::Install/Uninstall`), the configuration is saved and an automatic lighting refresh runs 1 s after the last
  change (`RequestAutoRefresh`). When only *Street lamps light lots* changed and outdoor light through openings into
  roofed rooms is on, that option's opening balance has already relit every room, so the refresh leaves the rooms alone
  (terrain, lots and object rigs still refresh) and walls change light once. Rooms at Night's *Brightness* and *Blue
  tint* sliders bypass `Edit()` ([unlit-rooms.md](unlit-rooms.md#settings)). `Update()` schedules a reinstall only when `postesAcesosNoCalculo`,
  `qualidadeAltaEmTodosOsLotes` or `gramaDoLoteUsaLuzDoLote` changed (they change code bytes), or when `luzDoLoteNaGrama`
  is on but its code could not be installed. `ReinstallNow` runs on the render thread through `DeferredReinstall`
  (`RenderCallbacks::endSceneBeforeOverlay`) and keeps the world state and ground light maps
  (`LotLightBridge::Shutdown(true)`). Profiles, looks and undo apply through `ApplyTableLive` the same way.
- There is no reset button for Night Lighting, its pages or its cards (including water).

### Refresh controls

| Where | Control | Action |
|---|---|---|
| Lighting > Lamps & balance, Refresh lighting card (also Developer > Lighting) | Refresh terrain / Refresh lots / Refresh lights | Arm a terrain rebuild (`g_kickRequested`); queue room 0 of every loaded lot story; `NightLighting::RefreshAll`: terrain, lots, every room and the object rigs |
| Buildings > Rooms at night | Refresh lights (with its shortcut chip) | `RefreshAll("button")` |
| Hotkey | Refresh lights | Same as above |
| Lighting > Lamps & balance, Refresh lighting card | Restart lighting | Discard temporary terrain/lot maps, rebuild loaded stories in batches and refresh object rigs, keeping settings |

Restart lighting waits for queued room, terrain and GPU work and for object refresh requests to be dispatched.
Repeated clicks are coalesced; leaving the world interrupts the operation. A completed native solve whose GPU data
cannot be retained uses the native maps and reports a partial outcome. Upload, export and relight retries remain
pending even when another story has reached that fallback. Completion is not a guarantee that every visual issue
has been corrected.

### Status lines

| Where | Source | Values |
|---|---|---|
| Developer > Lighting > Inspect lighting state | `g_status` (`OnPresent`) | "Waiting for the game to load a world", "World loading: ...", "World loaded: rebuilding ...", "Rebuild pending: the game only rebuilds the terrain at night (or in Build mode)" (stale wording, see [terrain-relight.md](terrain-relight.md)), "Rebuild in N frames", "Night: ok", "Day: ok" |
| Surface and provider state | `LightDiag::Status`, `LotLightBridge::Status`, `LotEdgeStatus`, `ObjectLightBridge::Status`, `ObjectStatus`, `WallStatus`, `GroundBrightnessStatus`, `RoomMapPadding::Status`, `IndoorSmoothStatus`, terrain bake gains and moonlight, `RoofStatus`, `WaterStatus`, `LightmapSmooth::Status` and `CompareStatus`, `LampColourStatus`, `LevelLightShare::Status`, `UnlitRooms::Status` | One line each |
| Rebuild events and terrain tests | `RenderDeveloperUI` | Last event, night level and countdowns +0x38/+0x3C, terrain armed / rebuilt, world load, lamp changes, lamp change decisions, chunk re-render notices, local relight and sweep counters, `ChunkRelight::Status`, lot relights, "Street lamps counted as lit", lot-lamp arms / baked / off |

## Compatibility and interactions

- **Every-Story Ground Light** (`SplitLevelGroundLight`, Lighting > Inside & floors > Floors > "Upper floors light the ground") zeroes
  `GetLotID` (0x006BC020) for the terrain bake so lot lamps on any story enter it. When the official Sims3SettingsSetter
  already applies its Split-Level Lighting Fix, the row shows on and locked. Inferred from the decompile of
  `FUN_00C292B0` (`re/out/fn_00c292b0.c` line 114: `GetLotID() == 0 || light+0xD0 == 0`): with lot id 0 every lamp the
  visitor accepts passes the bake's lot/story test, including basement lot lamps, which the lamp tracking does not model.
- **Depth Blur**: the lake pass reads its INTZ depth and marks its own pass as internal; Water Reflections need Depth
  Blur ([water](water.md)).
- **Picture filters, Edge Smoothing, Ambient Occlusion**: post-scene effects, no interaction with the draw hooks.
- **D3D9 hook order**: the bridge's draw hooks return Skip after drawing, which ends the hook chain for that draw. The
  handlers' own state calls go straight to the device below Apex's detours (`D3D9Hooks::CallOriginal*`); the replaced
  draw itself is re-issued through the device, so the Frame Profiler, Light Probe, Frame Capture and post-scene trigger
  counts see it.
- **Compare with the game** (shortcut) turns Night Lighting off together with the post-scene effects.
- **Hardware**: pixel shader 3.0 for the replacements; the GPU smoothing path needs float render targets and falls back
  to the CPU path otherwise.

## Limitations

- Ground light (atlas) has no height and no wall occlusion, and the terrain stamp itself has no wall occlusion
  (inferred), so `max(lot, terrain)` can show street-lamp light through lot walls.
- Paths still drawn only by the game: multi-pass world terrain light passes other than the exact captured summer pair
  (PS 756 B / `EC3141AB`, VS 656 B / `5882F972`); the winter lot light pass with VS 436BB272/1348 (needs the exact `kSnowLotVs`); TerrainLow distant terrain;
  Sims.
- Walls get a gain, not per-pixel lamps; per-pixel lamps on walls and floors are not implemented.
- Lamp colour, lot lamp colour and moonlight have no card in the normal menu.
- There is no single control for night darkness or lamp range (see the history).
- The daytime lamp response is visual tuning, not a physical model.

## Technical reference

Winter terrain layout recognition, foliage dusk synchronisation, per-key loading recovery and reduced repeated
lighting work avoid stale map identities and redundant calculations. See [lot light pass](lot-light-pass.md), [foliage](foliage.md),
[light between stories](level-light-share.md) and [arches](arches.md). Unknown terrain layouts retain their fallback.


### Module map

| File | Role |
|---|---|
| [`patches/night_terrain_relight_patch.cpp`](../../../patches/night_terrain_relight_patch.cpp) | The patch class, all settings, the menu pieces (`DrawGroundCard`, `DrawObjectsCard`, `DrawBuildingsCard`, `DrawRoomsCard`, `DrawStoriesCard`, `DrawWaterCard`, `DrawSnowCard`, `DrawLightingBalance`, `DrawRefreshCard`, `RenderDeveloperUI`), terrain bake patches, dusk and daylight rebuilds, lamp change decisions, Present driver, `APEX_REGISTER_FEATURE` (`displayName = "Night Lights"`, category Graphics, `gameCodeGroup = "NightLights"`) |
| [`features/lot_light_bridge.cpp`](../../../features/lot_light_bridge.cpp) | D3D9 draw interception: classification, dispatch, every `Draw*` handler, HLSL replacements (`kReplacementHlsl`, `kObjectRigHlsl`), lamp enumeration and selection (`g_allLamps`, `SelectLamps`, `SelectPixelLamps`), lamp tracking and bake snapshots, census and false colour, `DescribeDraw` for F7 |
| [`features/shader_patches.cpp`](../../../features/shader_patches.cpp) | Pure functions on D3D9 bytecode: recognisers (`IsRoadVs`, `IsFloorVs`, `IsSnowFloorVs`, `IsSnowCoverVs`, `IsSnowReliefVs`, `IsInstancedStructureVs`) and patchers (`PatchRoad`, `PatchFloor`, `PatchSnowFloor`, `PatchBakedAtlasPs`, `PatchSnowCover`, `PatchSnowRelief`, `PatchInstancedLamps`, `PatchObjectLampVs/Ps`, `PatchFoliageVs`, `PatchLeafShadow`, `PatchBasisSmooth`, `PatchIndoorBasis`, `PatchTerrainNativeAlpha`, `PatchTerrainDaylightRange`), `LightMapScaleConst`, `CodeBytes`. Testable offline |
| [`features/terrain_lighting_policy.h`](../../../features/terrain_lighting_policy.h) | Day/night lamp scales (`LampDay`, `SurfaceLampGain`, `WallLampScale`, `LampScale`, `LotPass`, `SolveLampDay`), day-edit deferral, phase cycle |
| [`features/lightmap_smooth.cpp`](../../../features/lightmap_smooth.cpp) | Smoothed 1024x1024 chunk light maps and the world light atlas |
| [`features/terrain_chunk_relight.cpp`](../../../features/terrain_chunk_relight.cpp) | Local terrain relight and paced sweep (`ChunkRelight`) |
| [`features/world_lamp_policy.h`](../../../features/world_lamp_policy.h) | World-owned lamp eligibility and priority edits |
| [`features/level_light_share.cpp`](../../../features/level_light_share.cpp) | Lamps shared across stories, cross-story wall test |
| [`features/object_light_bridge.cpp`](../../../features/object_light_bridge.cpp) | Rig lamp boost for all light classes, lamp colour, stairs/railings rig flag, fenced-area gather, rig refresh |
| [`features/rig_tracker.cpp`](../../../features/rig_tracker.cpp) | Which rig (mode 0/1/2, centre) lit the current draw |
| [`features/room_map_padding.cpp`](../../../features/room_map_padding.cpp) | Remembers the directional basis maps of each room light map (smooth indoor light) |
| [`features/unlit_rooms.cpp`](../../../features/unlit_rooms.cpp) | Rooms at Night |
| [`features/arch_ambient.h`](../../../features/arch_ambient.h) | Room ambient through arches ([arches.md](arches.md)) |
| [`features/opening_bounce.h`](../../../features/opening_bounce.h), [`features/stairwell_bounce.h`](../../../features/stairwell_bounce.h), [`features/penumbra.h`](../../../features/penumbra.h) | Shared ambient, bounce light, adaptation and slab penumbra around stairwells ([stairwells.md](stairwells.md)) |
| [`features/liveness_prune.h`](../../../features/liveness_prune.h) | Drops per-story caches of story managers that no longer exist ([level-light-share.md](level-light-share.md#cost)) |
| [`features/foliage_vertex_lamps.h`](../../../features/foliage_vertex_lamps.h), [`features/foliage_canopy.h`](../../../features/foliage_canopy.h) | Per-vertex lamps on foliage and crowns as porous occluders ([foliage.md](foliage.md)) |
| [`features/daylight_probe.cpp`](../../../features/daylight_probe.cpp) | Developer flavour only: logs the sky state that sets outdoor darkness; changes no light |
| [`shaders/shader_ids.h`](../../../shaders/shader_ids.h) | Size + FNV-1a of the exact-match game shaders (never the bytecode) |
| [`shaders/wall_lamp_table.h`](../../../shaders/wall_lamp_table.h) | 58 ExteriorWall PS: size, FNV-1a, lamp constant K |
| [`shaders/floor_atlas_table.h`](../../../shaders/floor_atlas_table.h) | 261 ExteriorFloors PS accepted by `PatchBakedAtlasPs` |
| `shaders/roof_ps.hlsl`, `roof_snow_lamps_ps.hlsl`, `water_lamps_ps.hlsl`, `lightmap_smooth_ps.hlsl` (+ `_hlsl.h`) | HLSL sources embedded as generated headers |
| `features/light_probe.cpp`, `features/light_diag.cpp` | Dev tools F7 / F8 ([../dev-tools/light-probe.md](../dev-tools/light-probe.md), [../dev-tools/light-diag.md](../dev-tools/light-diag.md)) |
| `framework/render_callbacks.h` | `endSceneBeforeOverlay` (deferred reinstall) and `preReset` (`LightmapSmooth::OnPreReset`) |
| `framework/shader_cache.h` | Start-up background compile of the HLSL replacements ([architecture](../../architecture.md#44-shader-precompile)) |
| `framework/d3d9_extra_hooks.h`, `features/depth_share.h` | Raw depth-stencil get/set and the INTZ depth used by the lake pass |
| `build_flavor.h` | `kPublicBuild` (runtime: true while developer mode is off) |

### Per frame (Present, render thread = the game's main thread)

The patch registers one Present callback (`D3D9Hooks::RegisterPresent("NightTerrainRelight", ..., Priority::Last)`):

1. once: logs `[NightTerrainRelight] Shader limits: PS 3.0 N instruction slots, VS 3.0 M, PS version X` (D3DCAPS9);
2. `OnPresent()` of the patch: `LightDiag::OnPresent`, `Recorder::OnPresent`, world detection, load / dusk / daylight
   rebuilds, lamp change decisions, arriving lots, `ChunkRelight::OnPresent`, lot relight, moonlight, status
   ([terrain-relight.md](terrain-relight.md));
3. developer mode: `LightProbe::OnPresent` (Ctrl+Shift+F7);
4. `ObjectLightBridge::SetStrength/SetAllObjects/OnPresent`, `LevelLightShare::OnPresent`;
5. `LotLightBridge::SetNightLevel(lightMgr+0xF0)`, `SetRoofFix`, `SetWaterFix`, `LotLightBridge::OnPresent` (shader log
   flush; every 20 frames, or earlier on request, the light enumeration `FUN_006ACF70` that feeds the lamp lists);
6. `LightmapSmooth::SetEnabled`, the remaining setters (`SetSidewalkClear`, `SetLampTint`, `SetFenceGroundLight`,
   `SetWallGain(g_wallStrength, g_walls)`, `SetObjectPixelLamps(g_objPixel && RigTracker::IsInstalled(), ...)`,
   `SetObjectPixelLights`), `LightmapSmooth::SetGpuPreferred`, then `LightmapSmooth::OnPresent(device)`.

### Per draw (`lot_light_bridge.cpp`)

`LotLightBridge::UpdateHooks` registers `SetPixelShader`, `SetVertexShader`, `DrawIndexedPrimitive`, `DrawPrimitive`
and (Priority::Last) `CreatePixelShader` / `CreateVertexShader` hooks named `LotLightBridge` whenever the bridge, the
object fix, the roof fix, the water fix or the wall gain (`g_wallEnabled`) is on.

**Classification**, cached per shader pointer; every classified shader is AddRef'd into `g_pinned` until `Shutdown`
(pointer reuse would give a new shader an old class).

- Pixel shader (`ClassifyPsCode`, `PsClass`): exact size + FNV-1a from `shader_ids.h` (`LotLight` 568 B, `ObjectRig`
  600, `Roof` 1136, `Lake` 1344, `LotLightSnow` 1852, `RoofSnow` 4992, `WorldMultiLight` 756 / `EC3141AB`,
  `WorldCompact` 1296 / `73376C6A`), then `WallGain` (58-entry table), `FloorAtlas` (261-entry table), then
  `WorldCandidate` = any PS that declares a sampler s6 or higher, else `Other`.
- Vertex shader (`ClassifyVs`, one `VsInfo` per shader): exact `kRoofVs` = 1, `kLakeVs` = 2, `kSnowLotVs` = 3,
  `kFloorVs` = 5, plus flags `worldMultiLight` (`kWorldMultiLightVs` 656 / `5882F972`), `worldCompact`
  (`kWorldCompactVs` 744 / `34E1F1B7`) and `contractedLotUv` (`kLotLightVs` 680 / `0C8CC5E8`); then by pattern, in this
  order: `IsRoadVs` = 4, `IsInstancedStructureVs` = 7, `IsSnowCoverVs` = 8, `IsSnowReliefVs` = 9, `IsFloorVs` = 5,
  `PatchFoliageVs` = 6, `PatchObjectLampVs` = 10, `IsSnowFloorVs` = 11 (last on purpose), else 0.

**Dispatch** (`OnDrawInnerCore`, first match wins; a handler returns Skip after drawing, or Continue so the game draws
unchanged):

| Order | Condition | Handler | Page |
|---|---|---|---|
| 0 | VS class 6 and object fix on | patched foliage VS bound around everything below | [foliage](foliage.md) |
| 1 | PS reads room basis maps, not fence / snow relief / rig object | `DrawBasisSmooth` (smooth indoor light) | this page |
| 2 | PS `ObjectRig` | `DrawObjectRig` (moon-shadow-free HLSL, c3.x = night) | [foliage](foliage.md) |
| 3 | PS `Roof` | `DrawRoof` | [roofs](roofs.md) |
| 4 | PS `RoofSnow` and VS not class 9 | `DrawRoofSnow` (additive pass) | [roofs](roofs.md) |
| 5 | PS `Lake` | `DrawLake` (additive pass) | [water](water.md) |
| 6 | VS class 6 | `DrawLeafShadow` | [foliage](foliage.md) |
| 7 | PS `WallGain` | `DrawWallGain` | [walls](walls.md) |
| - | bridge off (`luzDoPosteNaGramaDoLote` false) | stop here | |
| 8 | VS class 4 | `DrawRoad` | [roads](roads.md) |
| 9 | VS class 5 | `DrawFloor` | [floors](floors.md), [snow](snow.md) |
| 10 | PS `FloorAtlas` and VS not class 11 | `DrawFloorAtlas` | [floors](floors.md) |
| 11 | VS class 7 | `DrawInstanced` | [fences](fences.md) |
| 12 | VS class 8 | `DrawSnowCover` | [snow](snow.md) |
| 13 | VS class 9 | `DrawSnowRelief` | [snow](snow.md) |
| 14 | VS class 10 | `DrawIndoorObject`, then `DrawObjectLamp` (falls through otherwise) | [objects-and-rigs](objects-and-rigs.md) |
| 15 | PS `LotLightSnow` | `DrawLotSnow` | [snow](snow.md), [lot-light-pass](lot-light-pass.md) |
| 16 | PS `WorldCandidate`, `WorldMultiLight` (with its VS) or `WorldCompact` (with its VS) | `RecordWorldChunk` + world terrain draw; if not a chunk and VS class 11: `DrawSnowFloor` | [world-atlas](world-atlas-and-smoothed-maps.md), [snow](snow.md) |
| 17 | PS not `LotLight` | VS class 11: `DrawSnowFloor`; else game | [snow](snow.md) |
| 18 | PS `LotLight` | the lot light pass replacement | [lot-light-pass](lot-light-pass.md) |

- **Own draws** set `g_inOwnCall` so the hooks ignore the mod's own calls; shaders the module creates go through
  `OwnCreatePs/OwnCreateVs` (thread-local `t_ownCreate`) so the create hooks do not classify them.
- **Pre-compilation**: the five HLSL replacements of `lot_light_bridge.cpp` (lot pass ps_3_0, object rig ps_2_0, roofs,
  lake water, snowy roofs) and the eight smoothing shaders of `lightmap_smooth.cpp` are compiled at start-up on a
  background thread (`framework/shader_cache.h`); the draw hooks only create the objects from the bytecode. Foliage VS
  copies are pooled (`g_vsPool`, max 64). Pattern patches stay lazy (made at first draw) because which patch applies
  depends on the VS a shader is drawn with.
- **Robustness**: hooks catch C++ exceptions (`HookFailed` switches everything off until restart);
  `g_stateUnknown` reads the bound VS/PS from the device at the first draw after the hooks register; `UpdateHooks` holds
  a mutex; `Shutdown` clears every fix flag before `SetEnabled(false)` so hooks are unregistered before shaders are
  released.
- **CPU cost per replaced draw**: the handlers' own `SetPixelShader` / `SetVertexShader` / `SetTexture` /
  `Set*ShaderConstantF` use the wrappers `SetPs` / `SetVs` / `SetTex` / `SetPsConst` / `SetVsConst` over
  `D3D9Hooks::CallOriginal*`; `SetSamplerState` / `SetRenderState` are plain device calls. `SamplerBind` sets and
  restores only the sampler states and texture that differ, `WallMaskBind` only the sampler states that differ. The fixes that set several pixel
  shader constants for one draw (indoor furniture, outdoor objects, fences and stairs) read, set and restore them as one
  run of registers (`PsConstRun`, at most 40 rows): the registers between them are written back as read, so the device
  holds the same values as with one call per constant. Furniture takes the vertex-light rows its rig hold read or set in
  the same draw (`RigHeld::vsNow`) instead of reading them again. `TrackPs` / `TrackVs` do nothing when the game sets the same
  shader again. `SelectLamps` results are memoized per (x, z, maxScore) bit pattern in a 512-entry direct-mapped table
  (`g_lampMemo`) until the lamp list changes. `RecordWorldChunk` hands back the chunk's `g_chunks` entry. The lamp
  refresh appears in the Frame Profiler as "Lamp refresh (mod)".
- **Patched shader answers:** a draw asks one to three of the per-shader patch caches (`PatchedFor`), thousands of
  times a frame, for the shader the game has set again. `PatchedFor` first looks in a 32-entry front table
  (`g_patchedFront`, render thread) keyed by the cache and the current pixel shader, and `RoomMapConsts` keeps the last
  vertex shader's room map UV entry (`g_roomUvVs`). Both are exact: the caches only grow while the hooks run (an
  `unordered_map` keeps its elements' addresses), and `Shutdown`, which empties them, moves the generation
  (`g_patchedGen`) both entries carry.
- **Last answers per draw:** the wall gain keeps the last wall shader's constant register (`g_wallConst`, same
  generation); `HoldRig` keeps the last part's rig snapshot (the parts of one object share their rig's key; valid while
  no entry left the map, `g_rigSnapsGen`); `RoomMapPadding` keeps the last shader's entry and the last (map, shader)
  note (reset by its clears); `FindFloorLot` and `FindLotAt` answer again from their last call while the inputs have
  the same bits and the lot list was not written since (`g_lotRectsGen`, moved at every write and world change). The
  room map reads and the indoor objects' basis scale share the per-frame map size memo (`MapSizeThisFrame`, one level
  description per bound map and frame). Bound maps used only as keys are read with `D3D9Hooks::BoundTexture`, without
  a reference. The claimed draws' status counters count with a plain load and store (`ApexUtil::CountOne`; render
  thread only), and the walls' native lamp scale and its tick are stored relaxed then release (read acquire,
  `NativeWallFresh`) instead of with a locked exchange per wall draw.

### Daylight policy (`terrain_lighting_policy.h`)

At night level n (lightMgr+0xF0, 0 day to 1 night) and a configured gain g. Since 2.12.3 every outdoor lamp term follows
one daytime curve, `LampDay(n) = 0.03 + 0.97 smoothstep(0, 1, n)` (exactly 1 at n >= 1, `kLampDayFloor` = 0.03 by day):
a lamp left on by day lights every outdoor surface at 3% of its night strength. Full-night values are unchanged bit for bit.

**Smooth dusk (2.15.1).** The light manager's level moves in steps of 0.2: its setter `0x006ADD60` takes a new level
only when it moved 0.2 and snaps to 1 over 0.8 and to 0 under 0.2 (`0x00F9D514` = 0.8, `0x00FAA20C` = 0.2), so these
terms jumped five times at dusk. The level n of Apex's own lamp terms is now the sky's smooth night `sky+0x780.x` (the
"ShaderDayNightParameters" the game's shaders read), mapped as `clamp((x - 0.2) / 0.6, 0, 1)`: continuous, and 1 or 0
exactly where the setter snaps (`NightLevel::Read`, `features/night_level.h`). What follows the game's own lights keeps
`+0xF0`: the room-rig re-gather, the room solves' daytime factor and the rigs' reach law (`ObjectReachLawScale`, which
re-gathers every rig when its scale moves: about 70 times a dusk on the smooth level, five on the steps). Without the Build mode redirect of the sun times
(`night_terrain_relight_patch.cpp` `SunTimesHook`) the level is `+0xF0` as before. Developer A/B: *Smooth dusk*. Every
lighting snapshot (F8) starts with a day and night line: clock, sun height, smooth night and the sun times it was
measured against, the weather set, the light manager's levels, Apex's level and the Build mode gate, with a warning
when the sky counts day with the sun 20 degrees under the horizon (or night 10 degrees over it) or the light manager's
level is far from the sky's ([room light maps](../../engine/room-light-maps.md#night-level-lightmgr0xf0)). The clock
these read is held by the [sky clock guard](../sky-clock-guard.md) when the game's read gives 00:00 at midday (Build
mode wall and floor edits).

| Function | Formula | Used by |
|---|---|---|
| `NightWeighted(g)` (lot_light_bridge.cpp) | `1 + (g - 1) n` | Ground, road and lot-map gains at night |
| `LampDay(n)` | `0.03 + 0.97 n^2 (3 - 2n)`, 1 at n >= 1 | Every outdoor lamp term below; roof, snowy roof and water lamp strength (c52.x); roads and outdoor floors (x the game's own factor x gain); the kept rig of an outdoor object that places no per-pixel lamp (PS c5..c7, VS vertex light colours) |
| `SurfaceLampGain(n, g)` | `g LampDay(n)`, `g` at n >= 1 | Fences and stairs, snow on objects, per-pixel object and window lamps, ground atlas on objects |
| `WallLampScale(K, n, g)` | `g LampDay(n)`, at n >= 1 exactly `K g` | Exterior wall cK.x |
| `LampScale(K, n, g, squared)` | `g LampDay(n)` (squared: its square root); at n = 1 exactly `K w` or `K sqrt(w)`, `w = 1 + (g - 1) n` | World terrain and snowy lot lamp constants ([world-atlas](world-atlas-and-smoothed-maps.md)) |
| `LotPass(n, g, lot)` | before n = 1: c3.x = `g LampDay(n)`, c31.x = the lot map's night gain; at n = 1 the previous constants | Lot light pass ([lot-light-pass](lot-light-pass.md)) |
| `SolveLampDay(n)` | 0.03 by day, 1 at night, `LampDay(n)` at twilight | Outdoor lamps in the solves of roofed rooms ([level-light-share](level-light-share.md)) |

Native solar and sky constants are never raised.

### Brightness controls

- **Ground light** (live; `luzNoChao`, applied as 0.6 x the slider, the Soft balance): for one draw, the game's lamp scale constant of a light-map term is
  scaled: the terrain chunk PS (`TerrainLampConst` via `ShaderPatches::LightMapScaleConst`, c7 in the captured single
  pass chunks, c3 squared in the summer multi-pass, a squared c4.x in the recognised winter multi-pass layout; -1 = that
  shader keeps the game's brightness), the lot pass c3.x, the snowy lot pass c4.x, the floors' `FloorPatch.scaleConst`
  and the roads' `RoadPatch.scaleConst`. Only while *Street lamps light lots* is on. It replaces the four controls of
  earlier versions (ground, roads and sidewalks, street lamps, lot lamps); a configuration, profile or look saved with
  them is migrated to ground x lot lamps / 0.6 (`MigrateGround`).
- **Bake colour** (on the ground): `BakeColourStub` replaces `movaps xmm0,[edi+0F0h]` (`0F 28 87 F0 00 00 00`) at
  0x00C2950F in the terrain bake: the colour copied to the bake's shader parameter is multiplied by `g_bakeStreetMul`
  (lot id +0xC0/+0xC4 = 0) or `g_bakeLotMul`, both 1: every lamp enters the bake and the lot's own map (lot pass c31.x)
  at its full colour, so the ground has the same light on both sides of a lot border. Lamp objects, rigs, room solves
  and the lamp tracking keep the real colour. Objects, walls and roofs use their own sliders.
- **Lamp colour, own colour for lot lamps**: the colour thunks record every stock-pink light (pink + written colour); on
  release `RetintLamps` rewrites those that still hold the written colour through `FUN_006bc3e0` (+0xF0 / +0xE0), then
  the rigs regather, one terrain update and one lot re-solve (room 0). Street lamp = class 0xB with lot id 0. Interiors
  re-solve when the game next solves them. Stock lamps are pruned every 30 s. See [lamp-colour.md](lamp-colour.md).
- **Moonlight**: the game multiplies the sun / moon colour by the "Sunlight Scale" float at 0x011D0918 before SetSun
  (ExteriorLightData, read by 88 techniques including Sims). Its only reader, `FUN_00c11ad0`, loads it with
  `mov ecx,011D0918h; call <mov eax,ecx; ret>; movss xmm0,[eax]` at 0x00C11B01. Apex points that call (0x00C11B06) at
  its own getter, which returns the game's value x `lerp(1, luar, night level)`; the variable itself is never written.
  That colour (`sky+0x800`, weather colour curve 6) is a dim blue at full night in vanilla clear weather
  ((35,35,100..120)/255, Sky_ClearLight.ini) and 0 only with some lighting mods; `luar` 0 scales it to nothing. The same
  getter (5.0.0), while `luar` is above 0, raises it to at least a moon colour (0.15, 0.18, 0.26) x the smooth night
  level, with Atmosphere's Night warmth and Light tint on it, and puts the game's colour back when `luar` returns to 0 or on uninstall. With no redirect there is no moon colour.
- **Night color** (5.0.0, `corDaNoite`): every weather colour curve is read through one call, 0x00C175F1 in the curve
  getter `FUN_00C175E0` (pattern `D9 01 8B 44 24 08 56 8B 74 24 08 51 D9 1C 24 50 56 E8 ?? ?? ?? ?? 8B C6 5E C2 08 00`,
  one hit; old target `FUN_00C170A0`, checked by its first 12 bytes, ret 0Ch). Its 19 callers are the sky update
  (0x00C14860: sky+0x6D0..0x800), the window lights (curve 3) and the water's moon glint (curves 10 and 9). Once the
  slider leaves 100 %, that call goes to `NightCurve`, which calls the game's evaluator and then, for curves 1..8 and 10
  only (moon halo, sky, horizon, sun / moon, ambient top and bottom, sea moon glint; not the sun, water colour or fog
  distance), pulls bluish colours toward their own luma (`features/night_colour.h`: blue's lead over red and green, a
  smooth ramp to 10 %, so warm and grey colours are never touched, nothing steps and the sea glint (132,132,155) goes
  fully grey at 0 %; negative or NaN colours are left alone). On the lights (curves 6, 7, 8, 10) Atmosphere's Night
  warmth and Light tint are lifted off for the pull and put back after it (`NeutralUnderTint`), so they keep their colour at 0 %. The clouds read their `ColorWRT*` curves through
  `FUN_00C17140` instead (thiscall(out, colour 0..4, layer), ret 0Ch), from five calls in the cloud update loop
  (0x00A51207, 0x00A5121D, 0x00A51232, 0x00A51248, 0x00A5125E); with the curve call, all five go to `NightCloud`, which
  applies the same pull. Each site must be a call to `FUN_00C17140` and its first 15 bytes must match, else none is
  touched (logged once either way). The pull is
  `(1 - corDaNoite) x w`, where w is the night share of the twilight handover or the smooth night level (sky+0x780), kept
  while the light manager captures a probe (sky+0x884 > 0 is that capture's hour, so reflections and probe ambient
  lose the blue too) and 0 unless Night Lighting's sunlight scale getter refreshed
  it within the last second. The Apex moon colour goes through the same pull. Turning Night Lights off, Turn off Apex
  and Stop give the game's bytes back (only where the call is still ours); with the pattern missing it logs once and
  stays off. The light keeps its luminance, but lit surfaces do not all keep theirs: at 0 % lawns look a little brighter
  (about +30 % under the ambient dome) and blue objects darker (about -40 %). Still blue: cool lamps (LITE colours never
  pass through the sky curves) and the water's own colour (curve 9, left as the game's on purpose); the light probes and
  terrain map follow when the game next bakes them. `tools/night_colour_test`
  checks the math offline.
- **Moon height** (2.15.1): the game's light direction (`0x00C14F2E..0x00C150F5`, every frame) is the sun's
  with its height scaled by `[obj+0x9B4]` and held at a minimum `[obj+0x9B8]` (`y = max(y k, min)`, then normalised); at
  night the sun is below the horizon, so the moon (the same direction, x mirrored) stands at `atan(min / horizontal part)`:
  0.7 degrees after dusk (min 0.0122), a few degrees later. At that height every bump of a road's normal map and every road
  piece's slight tilt switched the moon on or off and curbs cast shadows tens of metres long (F7 and F8 captures: dark
  bands on roads 40 % under the snow beside them, moonlight x1.82). At full night (night level 0.9 to 1 brings it in) the
  sun scale getter, called by `FUN_00C11AD0` with ESI = that object, raises the minimum so the moon stands at least 20
  degrees high (`min = r tan H`, r = the direction's horizontal part); its horizontal direction still turns as the game
  moves it. By day and through dusk the game's minimum is put back, and on uninstall. A fade of the moon's light below
  6 degrees was tried first and removed: with the game's moon that low all night it turned the moon off for the whole night.
  Developer: Lighting > Developer > *Moon height at night* (A/B) and *Least moon height (degrees)*, 5 to 60, 20.
  A blend that starts from the current value, or another mod's "Sunlight brightness", is therefore scaled once and
  never stacks. When the bytes differ (another game build), the value is written every frame as before, and a value
  written by another mod becomes the new base. Rigs copy the sun colour when they gather, so they are refreshed on
  slider release. Things in moon shadow do not change: this is the moon, not the night ambient.

### Smooth indoor light (`bordasDosMapasDeLuz`)

Instanced objects and stairs read the four directional room light maps with a bicubic filter averaged over the house
(alpha) texels only (`ShaderPatches::PatchBasisSmooth`, `DrawBasisSmooth`). Indoor rig objects (rig mode 0,
`DrawIndoorObject` + `PatchIndoorBasis`) get those maps per pixel instead of the lamps of their per-object rig diffuse:
the diffuse becomes the rig's unlit-room lights (lamps zeroed, `diffuseConst`) + basis x strength, vertex lights zeroed.
The basis maps are read at their own scale: `IndoorBasisScale` sets the size constant's .xy to
`coverage_m x basis texels / 64`, the coverage taken from the VS constants that build the uv
(`ShaderPatches::UvRowConsts`, the light-map uv semantic recorded by `PatchIndoorBasis`), else room light map size / 4.
Only 64x64 basis maps (the only size captured) use it. The room light map covers the lot's power-of-two size at
4 texels/m; the basis maps always cover 64 x 64 m (game basis VS: uv = lot half-metres x 1/128). `RoomMapPadding` keeps
the directional maps of each room light map while the game holds both (reference count checked every 300 frames); the
30-frame look is per (+X basis map, shader). When an indoor object's bound room light map has no known set (a
`BasisFor` miss on a room-map-like texture), the next two frames look once per frame, so after the missing draw itself (on
the game's shader) a kept solve's new map reaches Apex's indoor-object shader within 2 frames instead of up to 30 (11-40-32 recording: furniture going
path A -> B -> A on lot load). A map that keeps missing (a lot without directional maps) re-arms the looks at most every
30 frames. The game's textures are never written. Details of the room maps:
[engine/room-light-maps.md](../../engine/room-light-maps.md).

### Game-code side

| Module | What it changes | Page |
|---|---|---|
| night_terrain_relight_patch.cpp | Terrain bake visitor 0xC29626, arm sites 0x6B6516 / 0x6B60D3 / 0x6B6618, chunk render call 0xC8504C, bake colour 0xC2950F, sunlight scale 0x011D0918; experimental 0x6BE18C, 0xADB66B / 0xADB884, 0xC7F87D | [terrain-relight](terrain-relight.md), [lot-light-pass](lot-light-pass.md) |
| split_level_ground_light_patch.cpp | `GetLotID` 0x006BC020 zeroed; gather call 0x006B635D kept vanilla | [level-light-share](level-light-share.md) |
| level_light_share.cpp | Room-0 gather 0x6C5816 / 0x6C7094, cascade jcc 0x6C73B1, solve-point calls, light vfunc+0x4C of the 9 classes | [level-light-share](level-light-share.md) |
| object_light_bridge.cpp | Light-colour vfunc+0x10 of the light classes, rig brightness cap read 0x6B9418, rig constructor calls in `FUN_006f7880`, room gather thunk 0x6BBE70, lamp colour 0x6B0BDE + creation sites | [objects-and-rigs](objects-and-rigs.md), [lamp-colour](lamp-colour.md) |
| rig_tracker.cpp | Binder call 0x6F68C5, Detours on `FUN_006f6250` and `FUN_006cf920` | [objects-and-rigs](objects-and-rigs.md) |

### Game addresses owned by the patch file

| Address | What | Verification |
|---|---|---|
| 0x006E97B0 | Root getter `A1 <imm32> 85 C0 75 01 C3 8B 80 C0 01 00 00`; imm32 = address of the root pointer (0x011D1860); lightMgr = *(root+0x1C0) | Bytes compared with imm32 masked; Fail "Light manager code differs at 0x6E97B0" |
| lightMgr+0xF0 | Night level (0 day to 1 night); "night" = > 0.99, "day" = < 0.01 | Read every frame |
| lightMgr+0x104 | Light cells; +0x38 / +0x3C countdowns | Read every frame |
| 0x00C29626 | Terrain bake light visitor (in 0xC29620, vtable 0x010768A0) | `8B 07 8B 50 20 8B F1 8B CF FF D2` |
| 0x006B6516, 0x006B60D3, 0x006B6618 | Light register / remove / move-toggle arm tests | `8B 17 8B 42 20 8B CF FF D0` |
| 0x00C8504C | Chunk texture render call in the terrain sweep | 15 bytes at 0x00C85047 |
| 0x00C2950F | Bake colour copy (`BakeColourStub`) | `0F 28 87 F0 00 00 00` |
| 0x00C294F7 | Bake position copy (`BakePosStub`, low lamps from 40 cm; colour site - 0x18) | `0F 28 00 0F 29 86 10 01 00 00` |
| 0x011D0918 | Sunlight scale float | Reader at 0x00C11B01 `B9 18 09 1D 01 E8`; its call at 0x00C11B06 must reach `8B C1 C3` (`mov eax,ecx; ret`) to be redirected |
| 0x006C7160 | Room queue `FUN_006c7160` thiscall(treeLevel, roomId) | `83 EC 2C 53 55 56 33 DB 8B F1` (Fail otherwise) |
| 0x006BE18C | Street lamp colour in the lot solve (experimental) | `0F 28 86 E0 00 00 00` |
| 0x00ADB66B, 0x00ADB884 | Lot quality byte (experimental) | `C6 44 24 0C 00` -> `... 01`. The feature's technical-details text names 0xADB66F / 0xADB888 (the immediate byte); the patched instruction starts 4 bytes earlier |
| 0x00C7F87D | Lot pass terrain lightmap bind (experimental) | 8 bytes + 16 bytes context + 9 bytes at 0xC7F8B7 |
| 0x006ACF70 | Light enumeration (`EnumerateLights`) | `E8 2B 36 00 00 8B 4C 24 04 51 68 40 CF 6A 00` |

### Shader patch conventions

Common to all pattern patches (`shader_patches.cpp` header): extra sampler = highest declared sampler + 1, temporary =
highest temp + 1, new constant = highest constant + 1 (refused if >= 224 or no room); a patch fails and leaves the
shader alone when its pattern is absent; world position comes either from the VS constants c8/c10 (world matrix rows,
`.w` = translation) or from a TEXCOORD the game already writes. Every patch follows native D3D9 validation rules, not
only DXVK's.

### Diagnostics

- `ApexRadiance_LOG.txt`: `[NightTerrainRelight] Installed (...)`, `[LotLightBridge] Active` (lot pass created) or
  `Failed: ...`, and one line per shader at its first draw: `[LotLightBridge] <kind>: shader <address> patched`, `refused by D3D`
  or `does not have the expected pattern` (with its `PS_<hash>`, the same across sessions).
- Developer mode: `ShadersRecusados\<fix>_PS_<hash>.bin` holds every shader a pattern patch refused (max 300 per session).
- Ctrl+Shift+F7 over a pixel: `ApexRadiance_LightProbe.txt` lists the draws covering it; the `mod:` line
  (`LotLightBridge::DescribeDraw`) says whether the mod redrew it and with which class.
- Ctrl+Shift+F8: `ApexRadiance_LightDiag.txt` (all lights, lots, stories, rooms, the "LUZ POR PIXEL" section).
- Development builds, draw cost by fix: one draw hook call in 16 is timed with the performance counter (`DrawCostSampled`;
  not while false colour, a census, the lighting bloom census or the exterior capture runs), and every 10 s the log gets
  `[LotLightBridge] Draw cost by fix over N frames (1 draw in 16 timed, the fixes' own time): X ms a frame in all, Y ms
  a frame in the driver for the game draws the fixes made; <fix>: N draws a frame, U us each, Z ms a frame; ...`. A row
  is the claim source the fix marked (`ClaimSource`: `IndoorBasisSmooth`, `FoliageVertex`, `WorldTerrainLight`, ...),
  `several fixes` when a draw marked more than one, `left to the game` when none; the ten costliest rows are listed.
  The fence and stair draw is split into its parts (the group noted for the ground shade, its positions read, the lamp
  pick, the per-piece runs with their draws), followed by how many times the fence grid and its gaps were built and the
  group count since the last line.
  The driver time of the game's own draw a fix issues (`UpdateHooks`' draw calls) is measured apart and taken out of
  the fix's time; the timed flag ends with the draw's scope, also when a fix throws (the hook's catch then makes the
  draw). The Frame Profiler's *D3D hooks (mod)* gives the total of every module's hooks
  ([frame-profiler.md](../frame-profiler.md#d3d9-counters-and-mod-hook-time)).
- Developer > Lighting: "False colour: magenta = gets lamp light but no fix claimed it" and the census
  (`ApexRadiance_Censo.txt`, [../dev-tools/census.md](../dev-tools/census.md)).

## Rejected approaches

- Reinstalling on the message-loop thread: crashed (textures released while drawn).
- Calling `DirtyAllRigs` off the render thread from `Uninstall`.
- Shader caches keyed by pointer without AddRef: stale classes after address reuse.
- An `lrp` with two constant sources: accepted by DXVK, refused by native D3D9.
- Reading 64x64 basis maps with the room light map's uv: furniture dark after floor switches.
- `max(rig, basis)` for indoor objects: brought the per-object lamp back.
- A single night-darkness control and a lamp range control: no consistent engine value; not implemented.
- Writing the moonlight factor into the Sunlight Scale variable: game blends started from the scaled value, and the
  night came out about 35% brighter, varying between loads.

Details in [history](../../history/night-lighting-overview.md).

## See also

- [Validation](../../validation/night-lighting-overview.md)
- [History](../../history/night-lighting-overview.md)
- [Architecture: hooks, registry priorities, shader precompile](../../architecture.md)
- [changes-since-0.1.0.md](../../history/changes-since-0.1.0.md), [removed-features.md](../../removed-features.md)
- Engine: [terrain-and-light-bake](../../engine/terrain-and-light-bake.md), [room-light-maps](../../engine/room-light-maps.md),
  [light-objects-and-rigs](../../engine/light-objects-and-rigs.md), [shaders](../../engine/shaders.md)
