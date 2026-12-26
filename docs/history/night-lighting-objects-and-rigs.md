# Objects and rigs: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current behaviour is
described in [features/night-lighting/objects-and-rigs.md](../features/night-lighting/objects-and-rigs.md). Raw sources:
The lighting notebook (private notes) sections 3, 4, 5, "Porta escura" and "Counters".

### 2026-09-24: rig cap times strength

**Context:** note 1b. The rig cap was raised to 3x the game's cap times *Brightness*.

**Finding:** objects glued to a lamp head blew out.

**Outcome:** reverted; the cap is `cap x max(1, strength)`, the game's cap unless the strength is raised.

### 2026-09-25: rig boost for every light class

**Context:** captures m32-m41: fences, bushes and props next to a street lamp got about 30% of the ground light. Boosting
only the street-lamp class left lot lamps of other classes at about 0.1 or nothing on objects (m38/m40/m41).

**Outcome:** `ClassColour<I>` on the `vfunc+0x10` slot of all 9 light classes, restricted to outdoor lamps of type 3..6
for non-street classes.

### 2026-09-25: RigCtorForce does not fix fences and stairs

**Context:** stairs and railings outside had zero rig lamp constants (m03); `RigCtorForce` was added to set the
"accepts dynamic lights" bit at rig construction.

**Finding:** correction recorded later: the SceneModel constructor `FUN_006f5b40` already sets the model bit; the game
clears it only for terrain, roads, roofs, ceiling, sea, lot skirt and objects whose script asks. The dark fences and stairs
come from the vertex-light slots ([fences history](night-lighting-fences.md)).

**Outcome:** `RigCtorForce` kept for deliberately closed objects only.

### 2026-09-25: class-10 dispatch starved roofs and snow

**Context:** roofs and snow drawn with a vertex shader that also classifies as an object VS lost their lamp
light.

**Finding:** the class-10 branch returned early even when the object patch did not apply.

**Outcome:** the object branch falls through to the remaining branches when it declines. A review the same day also
introduced AddRef pinning of every classified shader until shutdown, so a freed address cannot inherit a stale class,
and moved the uninstall refresh to the render thread.

### 2026-09-25: doors, windows and counters confirmed

**Context:** doors and windows darker than the lit wall beside them (m52, m56); modular counter pieces with colour steps
(m55, "Counters vs Phong"; the interior Counters technique reads the room light map, so it is continuous).

**Outcome:** the ground-light patch on outdoor Counters/Phong objects. Confirmed in game; upper-story windows
picking up ground light judged acceptable, so no height correction was added.

### 2026-09-25: accepted and refused object shaders

**Context:** refused shaders dumped to `S3SS\ShadersRecusados` and examined with scratch `test5.cpp`.

**Outcome:** generalising the recogniser accepted `PS_298DF5B8`, `PS_298DFD88` (no COLOR0), `PS_2D03FF80` and
`PS_2D041628` (4-light specular). HD objects with their own per-pixel lamps need nothing; `2BE88B48`, `2E279A20` and
`2E255A58` stay vanilla; `PS_2A74E378` belongs to the wall family.

### 2026-09-25: per-pixel lamps (v5.6)

**Context:** per-pixel world lamps were added to the object patch, with the rig zeroed during the draw so
the per-pixel term replaced it.

**Finding:** during development:

- TEXCOORD7 collided with Counters' sink/stove cut-out UV and Phong's projective coordinate; TEXCOORD8 is used by none of
  the 2139 shaders and became the fixed index.
- Treating POSITION1..3 as instancing refused 176 Phong morph-target VS; POSITIONn with NORMALn is now accepted.
- Subtracting vC in the PS to remove the vertex lights also removed the Phong ambient term `mad oC0.xyz, vNormal.w, cAmb,
  r`; the vertex-light base is found in the VS instead.

**Outcome:** v5.6 coverage: VS 588/588, PS Counters 136/184, PS Phong 426/444, 0 invalid. This is the form in the
standalone v0.1.0 baseline (b84d5f1) and in the current code.

### Date not recorded: standalone split (v0.1.0 baseline)

**Context:** the standalone took the CPU part (`object_light_bridge.cpp`: 9-class boost, cap, `RigCtorForce`, fenced
yards), `RigTracker::CurrentMode` and the per-pixel patch in its v5.6 form: `SelectLamps(x, z, 40 m)` nearest by
distance minus radius, kernel `sat(N.l) x sat(1 - d²/R²)²` with `R = clamp(1.2 sqrt(range), 2, 25)`, rig zeroed,
`rD = max(rD + Q x s, ground)`, ground facing `0.5 + 0.5 N.y`, ground strength *Brightness* alone.

**Outcome:** the combined build's later changes (next entry) were not ported; they were to return one at a time after
in-game tests.

### 2026-09-28: dark gate and the bake-matched law (combined build)

**Context:** LightProbe `probe3_cerca` / `probe4_portao`: with per-pixel lamps replacing the rig, a gate 9 to 26 m from 8
lamps was darker than vanilla. *Brightness* had been lowered to 0.38 to tame objects next to lamps, which left the gate
with 0.19x the ground light while the fence beside it got all of it.

**Finding:**

- Zeroing the rig made objects far from lamps darker than the game.
- The kernel `sat(1 - d²/R²)²` with `R = 1.2 sqrt(range)` (11.8 m for a street lamp) is 0 beyond R, and gave 13% of the
  nearest lamp at 9.4 m, while the atlas still shows the lamp there.
- Fitted on the light atlas around a street-lamp pair (range 97 at 1.7 m and range 40 at 3.7 m), the ground follows
  `2 x w x cos / d²` with `w = 0.2 x range x intensity` (the bake's per-light value, `0xC29526..0xC29533`), with the same
  factor (1.7 to 2.4) from 5 to 16 m.
- probe6: the facing factor `0.5 + 0.5 N.y` gave an upright gate half of what the fence beside it got.

**Outcome (combined build only):** `W = 0.4 x range` with the intensity in the colour and the per-lamp cap 1 (the atlas'
own saturation next to a lamp): `Q = sum colour x min(1, W x sat(N.l) / d²)`; an upright face turned to a lamp gets the
cosine the ground lacks (a fence 10 m from a lamp 3 m up: about 3x the ground value). `SelectPixelLamps(x, z)` scored lamps
by `W / (dx² + dz² + 1)`, dropped scores below 0.002 and kept the best 8 (a street lamp at 15 m beats a small lamp at 6 m).
The rig was kept, with the rule `rD += max(Q x s - Rg [- vC], 0)` then `max(rD, G)`, where `Rg = c5 sat(N.c1) + c6 sat(N.c2)
+ c7 sat(N.c3)`: `max(sun + max(rig + vC, Q x s), ground)`. Facing `sat(N.y + 1)`; ground strength `max(1, Brightness)`.
None of this is in the standalone.

### 2026-09-29: lamp enumeration

**Outcome:** `ReadEnumeratedLamps` (light enumeration `FUN_006acf70`) replaced `UpdateLampList` as the source of the lamp
list ([roofs](../features/night-lighting/roofs.md) holds the `SelectLamps` memo).

### 2026-09-30: facing factor tried again

**Context:** F7 captures 120-121: an upright object got half the ground light of the fence of the same material beside
it.

**Outcome:** `sat(N.y + 1)` was brought back (installed build 81934361) and undone the same morning after in-game
testing; `0.5 + 0.5 N.y` stays.

### 2026-10-01: test008, paintings inheriting furniture floor shadows

**Context:** session 20-37-31: a wall painting darkened when a chair was placed below it. The four directional maps were
byte-identical, while the floor-map texel near its origin changed from RGB 30 to 1; the indoor object's `min(basis, 2 x
floor map)` transferred this floor-height shadow to the painting.

**Outcome:** test008 omits the cap only while `LevelLightShare` reports its validated `BasisLightHook` installed and
indoor sharing ready; otherwise the original cap remains. Separate cached variants preserve the fallback. This does not
make object occlusion height-aware: the maps remain 2D and removing the cap may expose directional-map limitations near
walls. Packaged in 2.5.3 in both build flavours (since unified); the earlier release candidate was kept as a reference.

### 2026-10-04: daytime lamp response

**Context:** the furniture F7 of the 11:13 session identified the instanced-structure atlas path, not the CPU rig boost,
as the source of a bright daytime lamp term.

**Outcome:** `DrawObjectLamp` uses `TerrainLightingPolicy::SurfaceLampGain` for the ground-map and per-pixel strengths,
and the same policy reaches `DrawInstanced` and snow on objects. The full-day value was first `0.25 x min(strength, 1)`;
in-game testing found it too bright, and it became `0.08 x min(strength, 1)`, fading to the exact configured strength
at full night. Lower strengths are never raised; sunlight, ambient, lamp RGB, falloff and saved settings are unchanged; the
CPU rig boost has no day factor. GPU fixtures verify the object, wall and instanced paths under controlled inputs.

### Date not recorded: two-constant instructions

**Finding:** `PatchLeafShadow` / bicubic-setup style instructions reading two constant registers are accepted by DXVK
but invalid on native D3D9.

**Outcome:** every object patch instruction reads one constant register; `1 - d²/R²` takes two instructions.

### Combined build: HDR lamp gain

The combined build also multiplied the ground strength and the per-pixel lamp strength by `HdrOutput::LampGain()`. That
path does not exist in the standalone ([removed features](../removed-features.md)).

### 2.5.6: world-owned lamp edits

World-owned type-11 lamp edits reconcile terrain and native object rigs; see
[world lamp response](../features/night-lighting/world-lamp-response.md).

### 2026-10-05: walls block lamp light on outdoor objects

**Context:** commit `5fe54b4`. Objects in a yard without a roof behind a wall still took the wall lamp outside (an F7
capture on a telescope showed Apex's per-pixel object lamps; the game's own rig held that lamp too).

**Outcome:** a blocked lamp leaves the object's per-pixel list and the ground light is scaled by the unblocked share
(`LevelLightShare::WallBlocks`, switch *Walls block light on objects*, on). Released in 2.7.0.

### 2026-10-06: furniture during a lamp switch; full daylight

**Context:** commits `f967cb5` and `6427d96`. At a switch the furniture of the lamp's room changed before the room's
walls; and by day the per-pixel and rig replacements still drew though they add nothing.

**Outcome:** a room-mode part is drawn with its rig's lights from before the switch until its room's solve ends; in full
daylight (night level 0.01 or less) the per-pixel pass is not drawn either, like the moon-shadow and leaf-shadow passes
(from idavidveiga's day/night isolation fixes; the fork's day fade of the object boost was not kept). Released in 2.7.0.

### 2026-10-12: spatial lighting and generation update preparation

**Context:** outdoor walls update between stories; fences and gates use different lighting compositions.

**Finding:** shared fence-group lamp brightness and directionless ground light on vertical object faces can obscure spatial lamp response. Deferred wall refresh requests can already be covered by a newer generation.

**Outcome:** retain spatial fence lighting with native fallback, per-pixel object cones, vertical ground-light isolation and generation-aware wall refresh. Offline CPU/GPU exploration remains research rather than a shipped companion DLL. Final release identity and gameplay coverage are recorded in the validation page.

### 2026-10-14: a column inside an arcade drew black

**Context:** F7 capture: a column object 4 m behind an arch from a two-headed garden post drew (0, 0, 0) while the floor
around it and the columns outside were lit. Its rig's note: the post taken through the room's openings with share 1.00,
"under the cut".

**Finding:** the record of a lamp through an opening is the per-pixel lamps' law at the rig's centre (the walls' scale
0.3), which the outdoor objects take with no cut; the rig test `FUN_006bb270` drops a record whose luminance is under
`[0x01158D60]` = 0.1 (`[0x01158D64]` = 0.01 for a rig with `+8` set; read from `TS3W.exe`). The light reaching the column was
under 0.1, so the lamp left its rig. Not a wall, grid or foundation issue: the share through the arch was 1.

**Outcome:** a record whose law gives at least one 8-bit level is raised to the cut and kept, last in the rank, with its
own colour (`rig_cut.h`, `KeepOverCut`). Offline: with the 12/10 garden post the game dropped the lamp from 4.25 m while
its light stayed visible to 8.75 m; kept now (`tools/roofed_openings_test`). Developer Tester switch *Lamps through arches
on indoor objects*. Not yet checked in game.

### 2026-10-22: area lights light only the side they face

**Context:** commit `b863bce`. A lot's white area light at ground height lit a whole tree crown at full strength
([foliage history](night-lighting-foliage.md)).

**Finding:** `ReadLamp` accepts every outdoor light, area lights (types 9 and 10) included, and gave them no cone, so
they lit all round, while the game lights only the side the area faces ([engine](../engine/light-objects-and-rigs.md)).

**Outcome:** an area light's cone is its third axis `+0x180` normalised with offset 0 and no spill: `sat(l . axis)`,
the game's facing with the area's centre as its nearest point. Objects, fences and foliage evaluate it; roofs and water
take their rows without cones, as for spots. Not yet checked in game.

### 2026-10-27: no outdoor light on counters along the outside wall

F7 17-31-11 (night, rain): the top of a kitchen counter against an outside wall showed a lit wedge (screen 0.157, 0.137,
0.090) in a dark kitchen. Its draw went through the window pass (`DrawWindowOutdoor`: a room-rig object with a
basis-reading shader), which weighs the outdoor terms by `sat(1 - plan alpha)` read 0.75 m along the normal. The counter
top faces up, so it read the plan at its own position; the plan is one texel a metre, its edge on the outside wall, and
its bilinear read fell from 1 to 0.5 over the last half metre inside, giving that strip up to half the light of street
lamps 20 to 40 m away. The patch now sets `w = 0` where the plan alpha is over 0.5; outside the plan `w` is unchanged.
Checked on the captured window copy (`PS_62D454D8`): with the two instructions added after its plan weight, the shader
disassembles (`add r15.x, r15.w, -c17.x`, `cmp r15.w, r15.x, r15.w, c17.w`) and Direct3D 9 creates it.

### 2026-10-27: a neighbour room's lamp on a counter through the wall

F7 19-25-57: with the outdoor light gone, the back half metre of the same counter took the red of the room on the other
side of the wall (counter at 0.45 m from the wall; the room's directional maps hold the red room's light in the texel
beyond). The window pass draws the counter with the game's bilinear reads of those maps, which blend that texel in; the
stairs' copies already move their reads off the walls with the story's wall mask (`basis_wall_filter`, shipped). The
window copy now takes the same uv block on its 4 reads, without the bicubic (`BasisSmoothOptions::smooth = false`, its
temps at `T .. T + 4` so a copy that already uses 16 fits). Offline on the captured window copy (`PS_2EBEA1F8`): patched,
16 texture reads instead of 11 (the mask, and the beyond texel of each read in a wall's thickness), the plan read
untouched, created by Direct3D 9; `tools/basis_shadow_check` 262 checks, 0 failures. Not yet checked in game.

### 2026-10-27: the lamp of the next room on objects, at its source

**Context:** after the window copy's reads were moved off the walls, three F7 captures still showed the next room's
light: with the wall between a bedroom and the kitchen opened, every object of the kitchen took the bedroom's red lamp
(F7 20-02-46: the counter at (0.137, 0.012, 0.012) with the walls copy drawing it); a green strip a few centimetres wide on
the counter top's back edge with the wall closed (F7 20-03-29); green on a door frame facing the hall (F7 20-03-24).

**Finding:** three paths. (1) The directional maps themselves: the counter's tile held the red lamp's light (41 against
149 in the bedroom, falling off across the kitchen), written by the room's own solve: opened, the two rooms are one, and
`FUN_006a09f0` adds every lamp of the room's list with no wall test (Apex's `BasisLightHook` tested only the lamps it
imports). (2) The window copy also reads the floor light map through the uv's zw ("texld r1, v0.zwzw, s2"), bilinear at
4 texels a metre across the wall line: the green strip. (3) The door frame is drawn by the game's shader (rig lamps all
grey) with the floor map read for upward faces ("texld r2, v1, s2" times the normal's y) on the wall's line.

**Outcome:** (1) `OwnLampPass`: the room's own-story lamps tested against the story's walls in the directional solve,
as the floor solve does. (2) and (3) `PatchRoomMapReadWalls` on the window copy's zw read and on the furniture path's
floor reads. Offline: the three captured copies patched and created by Direct3D 9; `tools/room_map_smooth_check` 1674
checks, 0 failures (the object read: +0 green through a wall, was +49; the doorway the game's read within 0 LSB);
`tools/basis_shadow_check` 262 checks, 0 failures. Not yet checked in game.

### 2026-11-05: refused shaders

**Context:** the logs listed refused shaders by address only, so they could not be tied to saved files.

**Findings:** in the Scene dither, "could not carry the position" came from a vertex shader writing the free TEXCOORDk itself, a dead write.
13 of 25 refused indoor shaders had their diffuse chain interleaved or used `dp3_sat`. The rest have nothing to hook: 168 outdoor objects, 12
vertex-lit indoor shaders, 13 moon shadows with no fade, the terrain daylight patch pinned to one shader, and 8 window shaders not studied.

**Outcome:** both shapes are accepted and the refusal line carries the `PS_<hash>`. Adding ground light to the outdoor families is a new look,
so it waits for a capture. How many of the remaining shaders are drawn in play is unknown: the earlier log lines have no hashes.

### 2026-12-26: a cheaper read of the lamp list

**Context:** the same sampling run. Every 20 frames the lamp list is read again, on the thread that draws.

**Finding:** this one read took 3 ms on average and up to 6 ms in a large world and was in 43% of the frames of 25 ms and more.
Most of it was waiting for memory, since the lights lie all over the heap; the rest was a hash map made again at each read to see
which lamps were switched, and the keys of the trees' lamp list, hashed byte by byte with a 64-bit multiply that is a call in
this build, up to five times for each lamp.

**Outcome:** the light a few places on is prefetched, the last state of a lamp is found by the order of the enumeration (a map is
made only when that changed), and each lamp's key is worked out once, by whole words with small multiplies. The lists, the lamp
switches counted and the instances picked again are the same.
