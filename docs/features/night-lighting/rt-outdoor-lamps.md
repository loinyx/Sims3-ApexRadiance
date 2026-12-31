# Real-time outdoor lamps

The outdoor lamps of the active lot are drawn into its stories' outdoor light maps on the graphics card, with the
shadows of the lot's walls, roofs and floor slabs. Moving, recolouring, dimming, switching, adding or removing such a lamp
changes its light on the outside walls, outdoor floors and lot grass of every story in the next frame, instead of after
room 0 of each story is solved again. The light keeps the bake's law: the same falloff, cones, reach and brightness.

It is the *Instant (GPU)* mode of Performance > Lamp lighting, the default. With Lamp lighting on Classic, or on a device
that cannot run it, none of it runs.

## Status

| | |
|---|---|
| Availability | Released in 2.13.0 (Performance > Lamp lighting > Instant (GPU)). Repeated game writes relit at most every 0.5 s and lamps on the ground drawn from 40 cm: Released in 2.15.1. Baked lamp records without padding (the frame rate of 2.15.1 while moving the camera): Released in 2.15.2. Shaders from the shader cache: Released in 2.15.3. Light past 1 on the lot ground, outdoor floors and outside walls (the outdoor scale): Released in 2.16.0. Kept solves that account for every light: Released in 2.16.1. Released in 2.18.0: a lamp drawn on every story at once, floor maps smaller than their solve relit, walls relit first, each lamp counted once on floors. Released in 2.18.2: the active lot's lamp posts drawn on the four lots next to it. Released in 2.18.3: no lots next to it while the active lot has no lamp post. Released in 3.0.0: the shadow search walks the rim of the ball's cone, the penumbra at door jambs is whole, a street-class lamp's cap carries its street factor, and lamps follow the sun at dawn and dusk. Released in 3.1.2: a big lot's floor mask lamp sums computed on a worker thread, the lots next to it gathered urgently only when they leave the set or after a lamp edit, the lot just left solved urgently only after a GPU lamp edit there, an active-lot switch no longer opening a lamp edit. Released in 3.1.3: an active lot still preparing its maps holds through a pan. |
| Default | On (Lamp lighting: Instant (GPU); a saved `lampLightingMode` keeps its choice) |
| Menu | System > Performance > Lamp lighting > Lamp updates: Instant (GPU) |
| Configuration | `lampLightingMode = "instant"` under `[patches.NightTerrainRelight]` in `ApexRadiance.toml` |
| Source | [`features/rt_outdoor_lamps.cpp`](../../../features/rt_outdoor_lamps.cpp) (the maps, the swap, the edits), [`features/rt_lamp_gpu.cpp`](../../../features/rt_lamp_gpu.cpp) and [`shaders/rt_lamps_hlsl.h`](../../../shaders/rt_lamps_hlsl.h) (shadow maps, relight), [`features/rt_lamp_proxy.h`](../../../features/rt_lamp_proxy.h) (occluders), [`features/rt_lamp_model.h`](../../../features/rt_lamp_model.h) (law and bake split), [`features/outdoor_delta.cpp`](../../../features/outdoor_delta.cpp) (`ExportRoom0`) |

## The problem

Outdoor lamp light on walls, floors and lot grass comes only from room 0's light maps, which the CPU solves texel by
texel, one story at a time ([engine/room-light-maps.md](../../engine/room-light-maps.md)). A lamp edit waits for each
story's room 0 to reach its solve: on a house with several stories the upper floors follow the lamp late.

## How Apex Radiance solves it

The bake is kept, and the lamps the graphics card draws are taken out of it exactly:

1. **The base.** [Quick outdoor lamp edits](outdoor-lamp-delta.md) keep each room 0's sum and each light's part of it per
   texel. The parts of the lamps the GPU draws leave the sum (`OutdoorDelta::ExportRoom0`): what remains is the texel
   without them. Window lights, the world's street lamps and other lots' lamps stay in it. The GPU draws a lot's bare
   bulbs, spots, shaded lamps and lot street lamps (types 3, 4, 5 and 11) listed in room 0 of their own lot. A lamp that
   is on and listed on one story is drawn on every story where it can be drawn: a new or picked-up lamp is listed at once
   only on its own story, and the other stories' room 0s gather it at their next solve, which a drag defers. A story
   whose lamp-edit delta was refused keeps its record as this base until its own solve ends
   ([outdoor-lamp-delta](outdoor-lamp-delta.md#limitations)).
   A solve is kept only when its lights' parts account for its sum: past 2 levels of light at a texel that no part holds,
   it is not kept and the room's edits take the game's solve. Light no part holds would stay in the base whatever the GPU
   draws: a courtyard kept a recoloured, then switched-off sconce's old colour until *Restart lighting*.
2. **The maps.** Each story's own room-0 maps of the class on screen (wall atlas, floor map; ceiling and object maps when
   they hold room-0 texels) get a copy in video memory. Every room-0 texel of the kept solve is relit over the game's map:
   `pack(base + Σ mult × fade(law × shadow))`, packed as the solve packs it (its hue kept past 1,
   [level-light-share](level-light-share.md#outdoor-texels-keep-their-hue)), with the floor mask's alpha and the class-2 wall blur. The law,
   cones and realistic reach are those of the room bake (`rt_lamp_model.h`, `lamp_reach.h`): the game's own cones for
   shaded lamps, the game's hard light cut and no map dither. `mult` is the lamp's count in the story's list (room 0's
   list can hold an outdoor lamp twice), except on floor maps, which count each lamp once, as the terrain bake does under
   the grass, sidewalks and roads beside them. A room's own map can be smaller than the class's working map the solve
   wrote ([engine/room-light-maps.md](../../engine/room-light-maps.md)): its texels are relit at their place and those
   past it fall outside the viewport. A larger own map is not relit, and a blurred wall atlas must have the exact size.
3. **Shadows.** `Shadow()` finds blockers by walking the rim of the ball's cone at depth steps of one ratio, so a far blocker
   is found as well as a near one, and a step counts only where the segment crosses a surface, so the penumbra stays whole at
   door jambs. The physical indoor passes share this function. The lot's occluders are read from its story grids on the light tree thread
   (`LevelLightShare::ExportLotProxy`): walls from 0.1 m below their foot to their top with their door and window holes,
   roofed quadrants at the ceiling (stopped at the floor of the story above), placed floors of upper stories as 0.2 m
   slabs. Each lamp gets a cube shadow map (6 × 256² faces). The shadow is the share of the lamp's 0.15 m ball the texel
   sees, from a blocker search and a walk along the rays to a disc of points on the ball. The surface on the centre ray is
   compared at the texel's own plane's depth only when it is that plane (the same distance from the lamp); another one counts
   as a blocker when it is nearer than the texel, and a texel such a surface stands right in front of (within the stretch the
   walk leaves out) gets none of the lamp. Before 4.0.4 a low lamp outside lit the floor up to 13 cm behind a solid wall: at a
   grazing angle the floor's plane along a shadow texel's centre lay past the wall (a red stripe along the inner foot of a
   house's front wall, 17/11 captures). A texel within the bias (about 3 cm, under the wall's own thickness) can still take
   it. `tools/rt_lamps_test` (`PenumbraCheck`) checks the floor 4 to 20 cm behind the wall.
4. **The swap.** Wherever the game binds one of these maps, the copy is bound instead (a `SetTexture` callback registered
   the first time Instant is chosen), so every draw that reads room 0's light gets the lamps without a shader patch.
5. **Edits.** The game's lamp entry update (`0x006C7CD6`, LampMarkFilter) asks whether the GPU draws the lamp on every
   story of a lot whose maps are all relit. If so, the edit marks no room and room 0 is not solved again; the rooms that
   take room 0's lamps (yards, rooms near openings) are sent once, 1.5 s after the story's last move (0.3 s after a value
   or a switch), with no urgency. The roofed rooms of that story and of the story above that saw a door of the edited lamp
   at their last gather (outdoor light through openings, `SameStoryRoofed`) go with them at a lamp edit's priority (tier
   1), as the changed-room walk sends them on Classic: such an edit marks no room, and before this the rooms behind a
   courtyard sconce's glass doors kept its old colour until something else solved them (a story change, for instance). The
   lamp's own object, which the game marks as an occluder at every drag step (`0x006C7939`), marks no room while the GPU
   draws the lamp. Every 2 s a GPU lamp that is on is checked against the room-0 lists of the stories that listed it and,
   once any story lists it, of every story where it can be drawn: a story whose list misses it at two checks in a row is
   sent to gather again, once. A lamp switched on takes the usual path (its stories gather it again), but it is drawn at
   once: a lit lamp of the lot's table (`OutdoorDelta::LotLamps`) that no room-0 list holds is drawn on every story where
   it is drawable, as a listed lamp's missing stories are. During a lamp edit a map whose own lamps changed goes past the
   2 ms CPU budget (within the GPU's), so a story with room 0 alone (a roof's half walls) follows a drag in the same frame.
   The GPU budget (`relight_budget.h`) takes a map's time as its units (points x lamps, the kept rooms and room 0's sharper floor when it draws them now)
   x its ms a unit as timed. The Cost line gives the planned, the maps' own and the whole GPU time of the timed frames, and a
   relight frame of 25 ms or more gets a line of its own. The time between the maps' own and the whole is of no map and its
   source is UNVERIFIED (work of another program or a wait between two submissions are candidates): the budget leaves it out.
   Room 0's floor at the sharper size (`hiRoom0`) reads nothing of the game's map: a relight for a game write or for another
   room keeps it while what room 0 is relit with (the map's signature without its kept rooms, and the rules) is the same.
6. **Drags.** While a lamp keeps changing (within 300 ms of its last change) its maps are relit at every move with a
   cheaper shadow estimate (`AccFastPS`), as the ground past the lot follows it
   ([terrain relight](terrain-relight.md#dragged-lamps-on-the-gpu)); no map is uploaded, and the floor mask's under-floor
   share is computed on a worker thread (the map keeps its last copy until it arrives). Once the lamp stays put every map
   is relit with the full estimate. Each frame starts maps only while its relight work stays under about 2 ms of CPU, and
   each round takes the maps without floor-mask texels (wall atlases, ceilings) first: every story's walls are relit in
   the same frame, so the seam between stories never shows two lamp positions, and the floors follow. When a lamp stays
   put between steps, the render thread updates the under-floor share from the changed lamps only (`UnderDelta`), four
   texels at a time (`RtLampModel::BakeStamp4`, SSE: `BakeStamp`'s single-precision operations in the same order, so each
   lane equals it bit for bit, and each texel's sums take the lamps in the same order). When the bake's signature changes
   with no lamp dragged, a map already shown also keeps its last copy and takes the worker's share (the same `FullUnder`
   sums), for up to 500 ms before the render thread computes it itself. A lot with more lamps
   than one GPU batch computes each masked texel's lamp sum (the floor mask's "all") on the CPU, on a worker thread
   (`AllJob`): it copies the lamps, the points and the threshold, and runs with the render thread's floating-point state
   (the x87 control word and MXCSR), so its values are the ones the render thread would compute. Meanwhile the map keeps
   what it shows (its last copy; before its first relight, the game's map) and is relit when they arrive. Lamps that keep
   changing for 2 s (`kAllWaitMs`), or a job that ends empty (no thread, an exception), leave the sums to the render
   thread, as before; during a drag no job starts and the last sums stay until the lamp is still. The sums are kept per
   map and computed again only when a lamp's law or multiplier, or the threshold, changes; a rebuild of the map with
   the same points keeps them, and the mask buffer is rewritten only then
   ([history](../../history/night-lighting-level-light-share.md#2026-11-11-floor-mask-sums-off-the-render-thread-and-false-lamp-edits)).
   A map the game writes again and again (its room solves, for instance while a lot stays loading) is relit for those
   writes at most every 0.5 s; a single write after a rest is relit at once (since 2.15.1; an F8 session: 105 writes in 10 s,
   each relight 45 ms of floor mask with 28 lamps, logged as "relights for repeated game writes moved later").
   On story 0's floor map, a lamp whose light stands less than 40 cm over the lot's ground (its base `+0xD4` taken into
   lot space) is drawn from 40 cm (since 2.15.1): a lamp lying on the lawn, its light 5 cm up, lit a tree above it and
   left the lawn dark, the law's light falling with its angle of incidence (F8 capture). Walls, ceilings, objects
   and trees keep its real place. The terrain bake stamps such a lamp from the same 40 cm (`BakePosStub`,
   [terrain relight](terrain-relight.md)), so the lot pass's max(lot map, atlas), the soft lot edge, snow (atlas x 4),
   Classic and the moments right after an edit, when the game's own map is drawn, light the lawn too. One rule:
   `TerrainBakeRule::StampHeight` (`features/terrain_bake_rule.h`), also in the stamp mirrors (`BakeStamp`,
   `UnderFloorShare`, `GroundShadow::Weight`), for lot lamps of the lamp classes only (`TerrainBakeRule::Liftable`; a
   lot's street-lamp class and the world's street lamps keep their height, as in the bake). Developer A/B: Lighting > Developer > *Lamps on the ground light the lawn
   from 40 cm* (both places; the terrain is rebuilt once).
   Under DXVK the floor mask buffer is written in two copies, alternately: each write fills the one the last draws did not
   read and then becomes the drawn one, since a lock of a buffer the GPU may still read waits there (native D3D9 copies
   a managed buffer at its lock, with one copy as before).
7. **Light past 1 (the outdoor scale).** A room-0 texel is packed with the sum's hue kept past 1: divided by its largest
   channel, so within a strong lamp's reach the ground and the walls were flat at the cut, and a room lit through a door
   or a window looked as bright as the yard beside it. Each relit copy gets a second A8R8G8B8 texture of its size, written
   by the compose draw as a second render target: `log2(largest channel) / 3` in 8 bits (1 to 8 times, 0.8 % a level),
   0 within 1 and on texels no sample writes. A wall atlas's texels go through a scratch map, their scale copied after them
   (the scale is not blurred). `RtOutdoorLamps::ScaleOf` gives the scale of a bound copy. The lot pass
   ([lot-light-pass](lot-light-pass.md)), the summer outdoor floors ([floors](floors.md)) and the ps_3_0 outside walls
   ([walls](walls.md)) multiply the copy's colour by `2^(3 r)`; every other draw reads the copy as before.
8. **Rebuilds.** A story's maps are built again only when its base changes (`OutdoorDelta` `BaseHash`). The export and
   the texel streams are prepared on a worker thread; the render thread uploads one map a frame, and the old copy stays
   bound meanwhile (more maps a frame with the camera still, up to 2 ms of uploads, relit a lot whose detail rose no
   sooner: refresh gaps median 0.06-0.08 s against 0.07 s, the wait being the game's room-0 solves). An upload that fails waits 1 s, 2 s ... 32 s; an export that fails waits 0.25 s ... 8 s.
9. **Kept parts.** The memory budget of Quick outdoor lamp edits never drops the active lot's room 0s
   (`OutdoorDelta::PinRooms`, 160 MB ceiling; their drawn lamps' parts kept as one sum per texel, the base this part reads).
   Past the ceiling a new solve of one is not kept and that story is no longer sent to its solve, so the stories do not
   evict one another in a loop ([outdoor-lamp-delta](outdoor-lamp-delta.md#limitations)). A story with no kept solve is sent
   to its solve at most three times in a row, then once a minute. A room 0 that came back from its solve dropped as *too
   large to keep* is not sent again: it stays too large at every solve, and a lot photographed for its New Game picture waits
   for every solve, so the loading screen would never end. Its maps stay the game's.
   A room whose kept solve the memory budget evicts at once keeps its count of sends; the count starts again only after
   the room has held a kept solve for 10 s, so a neighbour lot's room 0 is not sent to its solve in a loop.
10. **The lots next to it.** The active lot's lamp posts (type 11) are drawn on the room-0 maps of the four nearest lots
   whose box comes within 20 m of the active lot's, the way the active lot's own maps are relit, with the active lot's
   occluders. Those lots' gathers leave the posts out ([level light share](level-light-share.md#lamp-posts-of-other-lots)),
   and their kept solves hold only the base: the texels' sums with every light of the list, no light's part
   ([outdoor-lamp-delta](outdoor-lamp-delta.md)). A post counts as many times as the active lot lists it, once on a floor
   map. The set follows the lots' places, so a post moved changes nothing of it and the lots next door follow it in the
   same frame; it is empty while the active lot has no lamp post (nothing of it to draw there), so a camera moving between
   lots without posts does not make their rooms gather again. It is checked once a second, never while a lamp is
   dragged, and a lot that joins or leaves it gathers its outdoor rooms again (the posts left out or taken back). A lot
   leaving shows the game's maps at once, gathered without the posts, so its rooms go first in the queue (tier 2,
   gathered at once); a lot joining keeps the game's light until its relit copy shows the posts, so its rooms go at the
   game's pace. Within 1.5 s of a lamp edit both go as the edit's rooms; otherwise a leaver's rooms take quiet marks, first
   in the queue but no lamp edit (`LevelLightShare::RegatherOutdoorById`). As lamp-edit rooms of the played lot, those of
   every lot streaming in, and the new active lot's after a switch, opened lamp-edit windows of up to 8 s of room solves
   with no edit. Their outdoor floors over another story take the under-floor share from their own
   story's lamps of the bake, with the active lot's posts in the bake added as their gather took them before. A story the
   GPU cannot relight (a map refused, no kept solve after its three sends) takes the posts in its own gather again until
   the lot leaves the set.

### Lamps at dawn and dusk

Apex's lamp terms take `TerrainLightingPolicy::LampLevel`: the sky's smooth night, or the sun's part of the game's own lamp curve when that is
higher. The sky's level moves by frame time, so at dawn it fell from 1 to 0 in under 0.6 s and outdoor lamp light went to its daytime 3% at
once. The sun's part follows the clock from 13.9 to 2.3 degrees under the horizon. The level then moves at most its full range in 8 s of real
time (`LampLevelStep`), because the sky can still turn while the sun's part stands at 0.4. Switch: `sun_lamp_level`.

The moon-shadow shaders, the wet roads' sky and the terrain's daylight range keep the sky's own level (`SetSkyLevel`). By day nothing changes.
The object rigs and tree lamps still follow the light manager's steps, and the ground bake still turns at the old moment.

### Active lot switch while the camera moves

The active lot is the first lot lit at the high quality, kept while it stays among them. A pan across lot borders moves the
high quality from lot to lot, and each switch drops every relit map and sends the lots next to it to gather their outdoor
rooms again. Those sends, and this feature's own sends of a room 0 (the new lot's for its occluders, any lot's for a kept
solve), are quiet marks unless a lamp was edited in the last 1.5 s: first in the queue, but no lamp edit
([level light share](level-light-share.md#lamp-posts-of-other-lots)). As lamp-edit marks they opened lamp-edit windows
of room solves with no lamp edited (a 22 s pan: 12 switches, 10 windows of 3 to 16 ms of room solves a frame for 0.5 to
8 s). Without those windows the played lot's room 0 takes the lot-entry budget instead of the edit's, so each switch logs
when the new lot's first room-0 solve ends after it: `Active lot tracker X: story S room 0 solved N ms after the switch,
K quiet rooms still waiting` (with *Faster room lighting* on, which sees the solve ends).

With the switch `active_lot_hold` (shipped, unmeasured in game, see [Limitations](#limitations)), while the camera moves the lot already active stays so until another lot has been the first
lit at the high quality for 0.8 s (`kActiveLotHoldMs`; 3 s before its stories were put first, which kept the lot arrived at on
the game's dimmer light for the whole hold), or until the camera has been still for 300 ms
(`LotLightingMotion::SampleCameraMoving`). Meanwhile its maps are relit as before (nothing of the relight reads the high
quality), and Quick outdoor lamp edits keep the same lot (`OutdoorDelta::ActiveLot` follows `RtOutdoorLamps::ActiveTracker`
while Real-time outdoor lamps run, and reads a change of it at once). The lots next to it keep its lamp posts. The lot
waiting is not sent to its solve during the hold (an urgent solve on the lot played, which the switch makes again in full),
and once it shows a class (0 to 2) with no copy left the hold ends and the switch runs on the next frame; a room 0 that
shows no solve yet (class 4) has no map a copy stands in for, so the hold goes on. A lamp edit on the lot waiting takes the
game's solve. A lot the game no longer has switches at once. An active lot still preparing its maps (waiting for its occluders or kept solves) is held as well: a pan that let the next border switch at once chained the switches (4 in 750 ms in a recording, each new lot waiting 3 to 5 s for its maps, the game's maps shown on every lot meanwhile). Each hold is logged with its length (`Active lot switch held N ms while the camera moved`),
and a hold ended by the lot waiting with `Active lot hold ends: Lot X story S (the lot waiting) ...`.

At a switch the lot left keeps its room 0s' kept parts for 20 s (`kLeftLotGraceMs`, `OutdoorDelta::GraceRooms`): the
memory budget drops them only once they and the active lot's pass the pinned ceiling. A return within that time takes a
quick edit (`Outdoor lamp delta: ... (no re-solve)`) instead of a full solve of each story (3.3 s for one story in a
capture) only for the stories not solved again in between: the lot left is usually next to the new active one, and a
solve of its room 0 as such a lot keeps only the GPU's base, replacing the full record (`... solved in full (a lot next
to the active one keeps only the GPU's base)`). The grace does not stop that solve. The new lot's ground room 0 is solved first, for at most 1 s
([room light queue](../performance/room-light-queue.md#ground-first-after-an-active-lot-switch)).

A map with no texel of room 0 to relight, or none the prepare kept, is noted as having nothing to relight and is not
prepared again. Such a map once made an empty buffer, failed as "its texel buffer could not be made" and was prepared
again 1, 2, 4 ... 32 s later, the lot inactive during each prepare (the town square's story 1 at every arrival).

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Lamp lighting > Lamp updates: Instant (GPU) | `lampLightingMode` | string | `"instant"` | `"classic"`, `"instant"` | Instant draws the active lot's outdoor lamps on the GPU with real shadows and keeps the parts of Quick outdoor lamp edits on. Not selectable (a warning note; the lamps then work as Classic) on a device without shader model 3 or when the shaders cannot be made. A change relights the active lot once ([Performance](../performance/README.md#lamp-lighting-card)) |

The status line *Real-time outdoor lamps* (Developer > Lighting > Inspect lighting state) shows the maps relit, the lamps
handled, the shadow tiles rendered and the last relight times, or why the feature is inactive.

## Compatibility and interactions

- Needs Night Lighting's Outdoor light between floors (the room solve hooks) and the parts of
  [Quick outdoor lamp edits](outdoor-lamp-delta.md), which this option keeps on. Steam 1.67.2 only.
- Shader model 3 and floating-point render targets (A32B32G32R32F, G16R16F) are required. The light past 1 also needs two
  simultaneous render targets (`NumSimultaneousRTs` 2 or more); without them the maps are relit as before, cut at 1.
- Classic (or Instant unable to run): nothing of this or of Quick outdoor lamp edits runs, no texture is swapped and no SetTexture
  callback is registered; the solve hooks only test that the option is off.
- Turned off, or when the active lot changes, the copies are dropped, the game's maps are bound again and that lot's
  room 0s are solved again: at a lamp edit's priority only when the GPU took a lamp edit on that lot since the last drop
  (the game's maps lack it), else at the game's pace. While the camera moves, the change can wait
  ([active lot switch](#active-lot-switch-while-the-camera-moves)).

## Limitations

- The cause of the courtyard's stale light (2.16.0) is not confirmed, and the accounting check has not been seen to refuse
  a solve in game ([validation](../../validation/night-lighting-level-light-share.md)). If old light stays, *Restart
  lighting* clears it.
- On the lots next to the active one, only the active lot's lamp posts are drawn, and their own walls cast no shadow yet
  (the occluders are the active lot's).
- Only the active lot's lamps. Other lots, the world grass and roads (terrain bake) and the world's street lamps stay baked;
  while one of the active lot's lamps is dragged, its light on the ground past the lot is drawn on the GPU too
  ([terrain relight](terrain-relight.md#dragged-lamps-on-the-gpu)).
- The light past 1 shows on the lot ground, the summer outdoor floors and the ps_3_0 outside walls of the active lot. Classic,
  other lots, winter and snowy floors, the ps_2_x walls (lower shader settings) and objects keep the cut at 1.
- Rooms that take room 0's lamps (yards, rooms near openings) and their objects follow at the game's pace, through their
  own solve after the send above.
- On a lot with more lamps than one GPU batch, a floor map keeps its previous light after a lamp edit until the worker's
  lamp sums arrive (at most 2 s), and a map relit for the first time shows the game's map meanwhile.
- Objects, Sims and terrain do not cast shadows; roofs are flat at the wall top, as in the solve's own test.
- A lamp added or removed reaches the GPU set once the game gathers a story's room-0 light list again (a new lamp's own
  story does so at once; from then on it is drawn on every story).
- A map whose walls were blurred by the game's own blur is not relit, nor a room's own map larger than the solve's
  working map; the log says so, and that lot's edits take the game's solve.
- The lot geometry key counts wall tops that rose and floor edits of every lot together: such an edit on another lot
  rebuilds the active lot's occluders and solves its room 0s in full once.
- While `active_lot_hold` is on, Quick outdoor lamp edits take the same lot: `OutdoorDelta::ActiveLot` follows
  `RtOutdoorLamps::ActiveTracker` while it runs and any lot is lit at the high quality, so a room-0 solve of the lot
  waiting is kept as a lot next to the active one. Unverified in game.

## Technical reference

- **Map identity.** The unlock `0x0069E950(commit)` copies the class's working maps (`0x011D0460 + class × 16`) into the
  room's own set `[room+4] + class × 64 + 0xC` (index 0 floor, 1 ceiling, 2 objects, 3 walls); a wrapper's texture is
  `[wrapper+0x30]` while `[wrapper+0x2C] == 0` ([engine/room-light-maps.md](../../engine/room-light-maps.md)).
- **Self-measure.** Every 10 s while the option is on: the average and largest cost a frame on the render thread, the
  relights and why the maps were relit, and of a frame's cost the lots next to it and the relight loop.
- **Coverage.** Lamp edits mark no room on a story whose maps are all relit and that waits for nothing
  (`Cover::stories`, `StoryCovered`); the other stories' room 0s still go to the game's solve. Before, every story had to
  be covered: on arrival at the town square, the lamps the game switched off at once went through the game's room solves
  on every story (about 5 ms a frame for 6 s). The log says when the whole lot's coverage starts and stops
  (`Every story covered` / `Not every story covered (...)`). A lamp counts as covered on the stories it is drawn
  on, a story that draws it before its room 0 gathers it included. A lamp not drawn on a story where it can be drawn, or
  kept baked in a relit map's base, is not covered: its edit also goes to the game's solve. The consistency check reads
  the stories' real lists, so a story that draws a lamp it has not gathered is still sent to gather it.
- **Lots next to it.** `Slot::mgr` is 0 for the active lot's maps and the story manager for a neighbour's; the same
  per-story code (`serve` in `Frame`) builds both, a neighbour's texels placed in the active lot's space (`Job::space`),
  its story-0 ground marked by its own ground height. Each of its stories' lamps of the bake are read from its room-0 list
  (`NbBake`, by story manager; `FillBake` as for the active lot) when its kept solve or the active lot's lamps change, else
  once a second. A neighbour's maps share the one upload a
  frame after the active lot's, come after its maps in each pass of the relight order, take watch slots from the upper
  half, and never count for coverage or the restart (their jobs included; a finished job of a story no longer served is
  dropped). A story idle with no kept solve keeps its last copies only until its sends are spent, then gathers the posts
  again. A lot loaded again under the same id (a new tracker) leaves and joins the set.
  `LotLightBridge::LotsNear` around the active lot's box (`LotWorldBox`) picks the lots, nearest first, once a second;
  `LevelLightShare::SetGpuNeighbourLots` (with each lot's stories left to the CPU) and `OutdoorDelta::SetNeighbourLots`
  publish them. A kept solve of the other kind (base only on the active lot, full on a neighbour, after the active lot
  changed) counts as none until the story's next solve. The relight line ends with how many of its maps were a
  neighbour's.
- **Terrain stamps.** Each frame hands every lamp of the lot's room-0 lists, drawn on every story or not, to
  `TerrainStamps::Update` ([terrain relight](terrain-relight.md#dragged-lamps-on-the-gpu)); none when the frame stops
  before it reads the lists.
- **GPU passes**, in the `EndScene` pass before the overlay, with the device state saved: shadow atlas 1536 × 4096
  G16R16F with D24X8 depth, 16 lamps an atlas, near 0.005 m, far 64 m; the relight accumulates 16 lamps a draw into an
  A32B32G32R32F target at each texel, then composes and packs into the copy; the wall blur runs on the GPU with the
  game's integer rounding.
- **Shaders.** The 13 vertex and pixel shaders (`shaders/rt_lamps_hlsl.h`, `RtLampGpu::ShaderId`) are registered with
  Apex's shader cache with the same source, entries, targets and flags they always used, so their bytecode is unchanged.
  They are precompiled with every other Apex shader at start-up, off the render thread, and come from the disk cache or
  the copy built into the ASI ([shader precompile](../../architecture.md#44-shader-precompile)). The first frame the
  option runs, a worker takes the 13 bytecodes with `ShaderCache::Bytecode`; until they are ready the status says the
  shaders are being compiled, and a shader that failed to compile leaves the option inactive with the compiler's message.
- **Room bases and UV maps**: the two textures each relit map reads from (the room base and the UV map) are DEFAULT
  textures filled through a SYSTEMMEM texture that is released at once; they are released at a device reset and filled
  again from their sources on use. As MANAGED textures they kept a full copy in the game's 32-bit address space, and
  under the [RTX Remix bridge](../rtx-remix-bridge.md) that copy was freed after 2 s idle and fetched back, a wait, at
  the next lock. The pixels are the same.
- **Outdoor scale**: `Slot::scale` (DEFAULT render target, made with the copy, released with it and at a device reset),
  `Slot::scaled` (the last relight wrote it); `Engine::Compose(..., scale)` clears it to 0, binds it as target 1 for the
  texels' draw (`ComposePS` COLOR1) and, for a blurred atlas, binds scratch 3 there and copies it into `scale` before
  the blur; `kScaleLog2 = 3`.
- **Logs**: `[RtOutdoorLamps]` lines (inactive reasons once each, each story's map identity, each relight and each edit).
  A relight line gives its phases; the floor mask is split into the worker jobs started and taken, the share computed on
  the render thread, the buffer lock and the buffer fill.
- **Offline check**: `tools/rt_lamps_test/run.ps1` (shadows against a CPU reference on a Direct3D 9 device, the bake split,
  the wall blur, and `BakeStamp4` against `BakeStamp` lane by lane).

## See also

- [Quick outdoor lamp edits](outdoor-lamp-delta.md), [Level light share](level-light-share.md)
- [engine/room-light-maps.md](../../engine/room-light-maps.md)
- [History](../../history/night-lighting-level-light-share.md) (room-0 sends and relight stalls)
