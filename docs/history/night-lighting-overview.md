# Night Lighting: history

Chronological record of investigations and design decisions that concern Night Lighting as a whole. Newest entries at
the bottom. The current behaviour is described in [features/night-lighting/README.md](../features/night-lighting/README.md).
Sub-part histories: [lot light pass](night-lighting-lot-light-pass.md),
[world atlas](night-lighting-world-atlas-and-smoothed-maps.md), [terrain relight](night-lighting-terrain-relight.md),
[world lamp response](night-lighting-world-lamp-response.md).

### 2026-09-25: robustness review of the draw hooks

**Context:** review of the combined build's lighting code.

**Finding:** item 6: reinstalling on the message-loop thread crashed (textures released while the render thread drew
them). Item 3: `Uninstall` called `DirtyAllRigs` off the render thread. Item 5: `PatchLeafShadow` emitted an `lrp` with
two constant sources, which DXVK accepts and native D3D9 refuses. Shader caches keyed by pointer without AddRef gave
stale classes when addresses were reused. Any menu change used to switch off `automaticoAoAnoitecer` while
`luzDoLoteNaGrama` was off (fixed 25/09). The hooks gained exception catching (`HookFailed`, log "Excecao dentro
do gancho de desenho ..."), `g_stateUnknown` and a mutex in `UpdateHooks`.

**Outcome:** `DeferredReinstall` on the render thread, rig dirtying deferred to `OnPresent`, all patches follow native
D3D9 rules, `g_pinned` AddRefs every classified shader. Kept.

### 2026-09-27: standalone baseline at the split

**Context:** the standalone's Night Lighting started from v0.1.0 (commit b84d5f1), not from the combined build's
`combined-final`.

**Finding:** everything after v0.1.0 was absent at first and was re-added one change at a time after a test, fences
first: the story gate 0xC294D9 and the relight reconciliation / local relight (v0.1.0 had fixed triggers), the
bake-matched per-pixel law `W = 0.4 x range` with `SelectPixelLamps`, the rule `max(rig + vertex lights, per-pixel,
ground)`, the ground facing factor `sat(N.y + 1)` with strength `max(1, forcaNosObjetos)`, per-pixel lamps on fences,
shader pre-creation at `CreatePixelShader` / `CreateVertexShader` (`PrecreatePs/Vs`, foliage VS pool, `OwnCreate*`,
`CodeBytes`), the batched shader log (`FlushShaderLog`) and English status and log strings. v0.1.0 had no HDR code.
Unchanged since v0.1.0 at the split: lot pass, smoothed maps and atlas, walls, floors, roads, snow, level light share,
lamp colour, CPU rig boost, foliage, roofs, water. The feature was then marked experimental and off by default.

**Outcome:** re-add order recorded in [changes-since-0.1.0.md](changes-since-0.1.0.md). The combined build's HDR lamp
gain (`HdrOutput::LampGain()` multiplied into several constants, `DrawLampGainOnly`) is not part of the standalone
([removed-features.md](../removed-features.md)).

### 2026-09-28: start-up shader compilation

**Context:** the combined build compiled each HLSL replacement when the game created the matching shader
(`PrecreatePs`), usually during loading, so DXVK did not compile it in the frame an object first appeared.

**Finding:** the first lot pass, lamp, roof or water still ran `D3DCompile` on the render thread in the standalone.

**Outcome:** the five replacements of `lot_light_bridge.cpp` and the eight smoothing shaders are compiled at start-up
on a background thread (`framework/shader_cache.h`). Kept.

### 2026-09-29: draw-handler CPU cost (research\perf2\apexcost\report.md P3 to P9)

**Context:** same pixels, less CPU per replaced draw.

**Finding:** each handler's own state calls re-entered Apex's own hook chains, where only the bridge's own tracking
(which skips them) and the profiler's counts looked at them. Six maps were looked up per draw for vertex shader
facts. The lamp refresh re-read the enumeration several times and rebuilt a std::map.

**Outcome:** `CallOriginal*` wrappers, `SamplerBind`, one `VsInfo` per shader, memoized `SelectLamps`, a single
`ReadEnumeratedLamps`, sorted reused vectors, `RecordWorldChunk` returning its entry, kept chunk order in the smoothing.
Written, not measured in game.

### 2026-09-29: night darkness and lamp range studied

**Context:** a "night darkness" control and a "light range" control were considered next to the 1.5.0 brightness
sliders.

**Finding:** night darkness has no single engine value. The ambient comes from the exterior diffuse probe cube and
`terrainLightProbeMap`, both built from the AmbientDome curves (sky +0x760 / +0x770, written every frame by
0x00C14860); whether the asynchronous probe capture follows a scaled dome is unverified (lightMgr+0xB0 state machine). A
post-process night filter would also dim lamp light. Lamp range +0x130 is a brightness weight on 1/d^2, not a radius,
read by the bake, the room solve, the rigs and the mod's own kernels; the only consistent change is scaling +0x130 on
the light objects, recomputing the rect (vfunc+0x50), a full rebuild and every room re-solved.

**Outcome:** neither control implemented. Measure with F7 captures first if revisited.

### 2026-09-30: furniture dark after floor switches

**Context:** study of F6 015204, F7 087 / 091 / 092 and F8 01:51.

**Finding:** the indoor object path (`DrawIndoorObject` + `PatchIndoorBasis`) read the 64x64 directional basis maps
with the room light map's uv and texel = uv x basis size. The room light map covers the lot's power-of-two size at
4 texels/m (lot CF2DEA20: 128 x 256 = 32 x 64 m, VS uv rows c15 / c16 with |xz| = 1/32, 1/64); the basis maps always
cover 64 x 64 m. So x was read at twice the object's position, outside the house plan (alpha 0): basis light 0, and
since the path replaced the rig diffuse and zeroed the vertex lights, only the ambient cube was left (091: 0.051 grey;
087: pixel 0.012 with the red lamp at 1.79 in rig slot 0). Offline, 4 of 12 captured vs_3_0 give TEXCOORD0.xy from two
dp4 (c15 / c16, one c195 / c196); 091's VS gives (32, 64, 1/64, 1/64). It followed floor switches because
`RoomMapPadding` released a light map's set after 600 frames (about 3 s) without a draw, so a floor out of view lost it
and its furniture alternated between the game's shader (lit) and the Apex path (dark). The verifiers added: with the
lamps off the basis maps are about 0 (they hold lamp light only), and the path replaced the rig diffuse, which for
furniture carries the moon and fill slots with the Rooms at Night fill, so it stayed darker than the game's shader.
`max(rig, basis)` was tried and rejected: it brought the per-object lamp back (see [unlit-rooms](../features/night-lighting/unlit-rooms.md)).

**Outcome:** `IndoorBasisScale`, sets kept while the game holds the maps (checked every 300 frames), the 30-frame look
per (+X basis map, shader), and the diffuse = unlit-room rig lights + basis x strength. `PatchIndoorBasis` valid on
every captured PS it matches. Not tested in game.

### 2026-10-04: lighting styles scoped to the Lighting page (PR #2)

**Context:** the styles also changed the water glow (`brilhoNaAgua`), which lives on the Water & Snow page.

**Finding:** a style applied from the Lighting page silently changed a setting on another page.

**Outcome:** styles hold nine values (water removed: Subtle 0.27, Soft 0.3, Natural 0.4 dropped); the tiles became
choice rows with a *Custom* row; *Undo choice* shows only when available. Kept.

### 2026-10-04: menu hierarchy and Rooms at Night ranges (PR #2)

**Context:** menu reorganisation.

**Finding:** Ground split into a behaviour card and a *Ground intensity* card, dusk timing under *Updates*; Objects
split into *Objects*, *Doors, counters and fences* and *Indoor objects*; Stories moved the seam and all-floor switches
under *Floor detail*. Rooms at Night brightness range became 10 to 80% (was 0 to 100%) and the blue tint default 0%
(was 20%). The exterior wall switch now means "wall lamp light by day and night" rather than "gain 1 when off".

**Outcome:** current settings table in the feature page. Other bindings, defaults and dependencies unchanged.

### 2026-10-20: outdoor lamps by real daylight (researched, not implemented)

**Context:** outdoor lamps follow one value, the game's night level (`lightMgr+0xF0`), so they ignore weather.

**Finding:** the night level depends only on the clock and changes in steps of 0.2. The game also keeps a weather-aware
manmade light level (`lightMgr+0xF4`, `ManmadeLightIntensity` per sky type) and the sun's direction (`sky+0x6B0`). A
proposal estimated outdoor illuminance from the sun's height and the weather, mapped 400 lx to 3 lx onto a lamp level
with hysteresis, and kept the game's night level for the moonlight and lamp switching.

**Outcome:** not implemented. Several offsets are unverified at runtime, and on a stormy day walls and ground could lose
lamp light (the game's daytime lamp constant is 0). A first phase that only logs the sky state exists in development
builds (`daylight_log`, `features/daylight_probe.cpp`); it changes no light.

### 2026-10-22: the draw hook's patched shader answers and its cost by fix

**Context:** commits `0dba5de` and `6592518`. A draw asks one to three per-shader patch caches (`PatchedFor`) and the
room map UV map, thousands of times a frame, for the shader the game has set again; the Frame Profiler gives the hooks'
total cost but not which fix spends it.

**Outcome:** `PatchedFor` answers from a 32-entry front table keyed by cache and pixel shader, and `RoomMapConsts`
keeps the last vertex shader's entry; both are exact because the maps only grow while the hooks run, and `Shutdown`
moves the generation they carry. Development builds time one draw in 16 and log the cost by claim source every 10 s,
with the driver time of the game draws the fixes make kept apart
([diagnostics](../features/night-lighting/README.md#diagnostics)). No measurement recorded yet
([validation](../validation/night-lighting-overview.md)).

### 2026-10-22: last answers per Night Lighting draw

**Context:** commits `99b99fb`, `c827d18` and `bb640cb`. The game draws a story's objects and floors with the same
shaders, maps and lot matrix one after the other, and each draw looked them up again (hash finds, texture references,
level descriptions, the lot list walk) and counted its status with locked adds.

**Outcome:** the wall gain's constant register, `HoldRig`'s rig snapshot, `RoomMapPadding`'s shader entry and note,
`FindFloorLot` and `FindLotAt` keep their last answer while their inputs and generations are unchanged; the room map
reads and the indoor objects' basis scale share the per-frame map size memo; bound maps used as keys are read without a
reference; the render-thread counters count without a locked add and the native wall scale is stored relaxed then
release. The draw cost timing flag now ends with its scope when a fix throws. Answers are unchanged by design; not yet
checked in game ([validation](../validation/night-lighting-overview.md)).

### 2026-10-23: gable references and architectural light continuity

**Context:** adjacent roof cells and trim pieces use different geometry and shader families.

**Finding:** gable samples and UVs need the same drawn-foot reference. Elevated instanced trim kept an unoccluded ground pool and a different direct-lamp gain from loose architectural pieces. Short pillars also retained full-story blockers.

**Outcome:** keep one gable reference, use measured short tops, suppress elevated ground pools, align elevated architectural gain, and project verified emitter floor tiles per lamp. Release-build gameplay and general performance remain unverified.


### Measured wall columns, winter edges and restart completion

**Finding:** clipped facade/gable cells can map the same world point to different horizontal light samples despite a
shared vertical base. Snow and melting-snow lot draws also lacked the dry pass's visibility-arrival event and edge
blend. Restart completion could confuse terminal native-map fallback with pending uploads or relights.

**Outcome:** compatible native UV/geometry anchors align outdoor wall columns, winter passes share the dry-lot edge
transition and arrival notification, and restart completion distinguishes native fallback from recoverable work.
Unknown wall anchors and winter shaders remain native; gameplay and general performance still require separate
validation. Scene draw-state scheduling is recorded in [performance history](performance-scene-node-budget.md).

### 2026-11-11: a fix's pixel constants as one register run

**Context:** commit `98980e41`. About 1000 replaced draws a frame each read, set and restored their pixel shader
constants one call at a time.

**Outcome:** `PsConstRun` reads the run of registers that covers a fix's constants once, sets it once and restores it
once, writing the registers in between back as read (indoor furniture, outdoor objects, fences and stairs);
`WallMaskBind` sets and restores only the sampler states that differ; furniture reuses the vertex-light rows its rig hold
read in the same draw. The registers, values and their order relative to each draw are unchanged by design; not measured
on its own ([validation](../validation/night-lighting-overview.md#open-checks)).

### 2026-12-26: the first draw with a new shader copy

**Context:** a stack sampler on the game and on the bridge's server (DXVK 3.1.1), for every frame of 25 ms and more in 24
minutes of Bridgeport at normal, fast and fastest speed.

**Finding:** 9 of the 17 frames of 50 ms and more were the first draw with a copy `PatchedFor` had made in the same frame
(objects, fences, walls, floors). The driver compiles it on a thread of its own from its creation on, and the draw waits
for the result. A later session has the copy in the driver's cache.

**Outcome:** a copy this PC never made before is drawn with after half a second; until then the game's shader draws.
Half a second, because the outdoor object copies took 250 ms: with a first draft of 200 ms their first draw still waited
40 to 50 ms, and 180 other new copies of that run did not. Holding back every copy in every session was not needed.
The run after it had one long frame left of this kind, 122 ms, from a new vertex copy: those wait as well now, and an
object's vertex copy is asked for before its pixel copy, so that both compile during the same half second.
