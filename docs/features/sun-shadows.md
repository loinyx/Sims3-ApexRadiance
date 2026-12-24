# Sun Shadows

Sun Shadows changes the game's own sun and moon shadows. They reach farther from the camera, the shadow map can be
larger and sharper, the edges can be softer, and trees keep their shadows in map view. The idea comes from
LazyDuchess's Shadow Extender. The code is Apex Radiance's own, written from the game's code.

## Status

| | |
|---|---|
| Availability | Released in 5.0.0 |
| Default | On |
| Menu | World > Shadows, with its switch on the title line (the same in every sky style). Three cards: *Reach and sharpness* (Reach, Detail, Softness), *Sun and moon* (Shadow length, Shadow darkness, Moon shadow darkness, Follow the moon, and while there is no moonlight the note "Moonlight is off: night shadows show only at dusk and dawn" with *Night*, which opens Atmosphere > Night with the Moonlight row pulsed) and *Trees, plants and hair* (Shadows on trees, Tree shadows on plants, Bush shadows, Hair shadows, Tree shadows in map view, then after a change of the last one "Shows the next time you open the map view"). A card's status is "Changed · <its rows>" (in the accent) while one of its rows is off its default, else empty; while off only the first card's says "Off · the game's own shadows" (the rows stay readable, greyed). Every row has an info tooltip. A switch whose game code was not found is greyed with "Not available on this game version" (its setting is kept). *Detail* lists 16384 only where the graphics card takes it; a setting that still asks for it (a preset from another PC) gets the amber description "Your graphics card stops at <n>, so <m> is used" and *Use <m>*. No hold eye. Each slider moved off its default shows a quiet grey tick there. In the page header, while a row is off its default, *Put back Shadows* (an undo icon; greyed while off) returns every row to its default and leaves the switch as it is (toast "Shadows put back to their defaults"); each row's Reset does the same for one row. Overview > Shadows opens the same page. The Sim fixes below are on the Lighting page (Game fixes > Sims, Overview > Sims) and Moonlight on Lighting > Lamps & balance |
| Configuration | `[patches.SunShadows]` in `ApexRadiance.toml` |
| Source | [`features/sun_shadows.cpp`](../../features/sun_shadows.cpp) |

## How it works

Steam 1.67.2 addresses are given below. On other builds each place is found by its byte pattern. If any pattern is
missing, the feature stays off and says why.

- **Reach.** The shadow camera (`0x00723970`) covers a square around the view, with side
  (d + 2) × lerp(2, 0.8, sat((d + 2 − 30) / 170)), where d is the camera's distance (`0x007237C0`). Nothing outside
  that square gets a shadow. Apex multiplies the far end (`0x0115B8C4`) by 2 (Far) or 3 (Very far) and the near end
  (`0x0115B8C0`) by a quarter of that gain (1.25 / 1.5). Close and mid zoom then keep a square near the ground the camera
  sees (at the game's x1 the fit already matches the view), with 1.5 to 2.25 times the texel density of scaling both
  ends; far zoom reaches as far as before. Raise Detail together with Reach.
  The same law also sizes the rain and snow cover map (its fit at `0x006EC010`, which can run on a job thread beside the
  sun's). The law's two reads (`fld` at +0xB and +0x17) jump to Apex, which returns the scaled pair only on the thread
  inside the sun's fit (`0x006EBEAB`, marked by its thread id), so rain and snow under eaves keep the game's detail. If
  those reads cannot be redirected, the globals themselves are written and the cover map widens with the shadow.
- **Detail.** The shadow map object (`0x0115B3C4`) uses the size at `[obj+14h]` when it is non-zero. When it is zero,
  the size comes from the game's ShadowMapSize option. Apex writes that field. Then, on the render thread before a
  Present, it rebuilds the render targets through the game's own edge-smoothing rebuild (`0x006E31E0`). If the card
  refuses a size, the game halves it, and the log shows the size actually used. 16384 is asked only when the card
  reports textures that large (`D3DCAPS9.MaxTextureWidth`); otherwise Apex asks 8192.
- **Softness and darkness.** The game reads its shadow map with hardware-filtered fetches (`texldp` from `s5`). Most
  shaders take 1 fetch, the rest 4, 5, 7 or 16, a few texels apart, so edges stay sharp. When the game creates a ps_3_0
  shader, Apex rewrites each fetch:
  - It reads several points on a 12-point Vogel disc that turns per pixel (interleaved gradient noise of `vPos`). A
    shader's fetches share the disc between them: 12 points for 1 fetch, 3 each for 4 or 5, 2 for 7, 1 for 16.
  - It mixes the result with the pixel's 2×2 quad neighbours (`dsx` / `dsy`), so no fixed copies of the shadow show.
  - Each point is compared at the depth the receiver's own plane has there (its slope from `dsx` / `dsy` of the shadow
    coordinate, never deeper than the pixel), so a wide disc does not shade a sunlit deck, roof or Sim with itself. The
    form with the shader's own depth test (586 shaders, the game's shadow path on some cards) does not have this yet.
  - Shadow darkness then lerps the result toward 1. At night Moon shadow darkness takes over, blended from the day's by the
    sky's smooth night (`sky+0x780`, mapped as the game's light setter snaps it), so dusk has no step.
  - The rewritten code is valid D3D9 bytecode (`D3DAssemble` accepts all 1,789): no `sge`, one constant register per
    instruction, `sincos` into another register. The quad share is gated by `c222.w`, which is 0 at radius 0, so
    Softness 0% and Shadow darkness 100% give the game's shadow exactly.
  - Outside walls get the ground's edge width. The disc is flat in the shadow map, so the ground at a low sun sees it
    stretched by 1 / sin(sun height), and terrain adds the game's own kernel (4 or 7 fetches about a texel apart),
    while a sun-facing wall takes one fetch and no stretch: walls looked hard next to soft ground. In the 9 ps_3_0
    ExteriorWalls shaders (1114 to 1131, and the outdoor-scale copies made from them; found as the shaders with one
    fetch and exactly one `dp3` of an input with a runtime constant, `v2 · c1`), the disc is scaled per pixel by
    f = min(max(sat(N·L) / max(L.y, 0.1), 1) × g, cap) (9 instructions). Both come from the radius r actually used
    (map-view floor and texel cap included; `soft_disc.h` WallWiden): cap = `c222.x` = clamp(12 texels / r, 1, 3) and
    g = `c222.y` = min(max(2, (r + 1 texel) / r), cap): walls get about twice the ground's edge, standing in for the
    game's kernel and baked tree shadow the ground has. At 12 texels a pixel's 12 taps and its quad's mean of three (36
    turned taps) stay about 3.5 texels apart, so no grain; past 6 texels the factor shrinks and from 12 the wall keeps the
    ground's disc (about 30% and 60% Softness at 8192 with a 230 m square). The old cap left the floor out, so wherever
    the floor set r (Reach far, a square of about 230 m) walls got f = 1. At radius 0, g and cap are 1: the game's wall.
    The settings log line gives `side <m> m, walls x<g>` (the square's side and g at a high sun). The angle's
    (2π, −π) moved from `c222.xy` into the shader's own `def` (with a second `def` for (1, 0.1) in walls), so no other
    shader changed (checked by emulation against the previous rewrite, and on the copies `PatchWallScale` makes).
  - Terrain meets the faded shadow with its baked sun visibility (light-map alpha): `min(baked, lerp(edge, 1, shadow))`.
    Apex finds that `min` by tracing the shadow's lanes forward from the fetches and darkens the baked operand too,
    `lerp(1, baked, darkness)` (173 shaders). Beyond the shadow square, as in map view, only that term is left.
  - Lamps lift the shadow at night, as the game's roads already do (`add_sat(shadow, 0.3 × lum(lamp map))`). Apex finds
    `mad rD.xyz, rA.c, c0, rL` where `rA.c = mul(shadow, N·L)` and `rL` carries no shadow (the lamps), and has the `mad`
    read `sat(shadow + dp3(rL, c222.z)) × N·L` instead; an operand the `mul` overwrites is kept in a spare lane just
    before it. `c222.z` is 0.3 × the sky's smooth night, so by day the shader gives the game's values. 168 shaders:
    terrain, the lot grass pass (Apex's replacement, all four variants) and outdoor floors with their snow edges, so a
    lamp pool fades a moon shadow on grass, road and patio alike. Lamp light itself is never touched (checked by
    emulation with the moon colour at 0, and with every texture black the lift is 0). A few terrain variants whose
    operands are overwritten before the `mad` (rain, some low LOD) keep the game's form.
  - The game's shadow misses two specular terms, and Apex adds it (2 instructions, in a lane the rewrite never writes,
    `B.w`). Roads and terrain add a sun/moon glint, `pow(...) × c0`, that no shadow touches, so dry and wet road glints
    showed inside tree and house shadows. In the 31 road and terrain shaders where this was checked (dry and wet roads,
    `staticterrain`, `terrainLightFog`; listed by id, since walls, roofs and floors match the same pattern unstudied),
    Apex keeps the diffuse's shadow factor (the replicate operand that meets `c0`'s term, followed back through its
    `× N·L`) right after its last write and multiplies the glint by it, or, in the wet-road form
    `mad rD.xyz, rP.c, c0, rX`, has the `mad` read it times `rP.c`. The glint then follows exactly
    what the diffuse gets: edge fade, Shadow darkness, Moon shadow darkness and the lamp lift. Lit pixels keep the game's values
    (checked by emulation with the shadow map at 1). Horse coats keep the game's specular: its green and blue lanes are
    the rig's lamps, and lamp light is never darkened.

  The disc and the weights are constants (`c208` to `c222`) that Apex sets at every `BeginScene` (a device Reset zeroes
  them). The radius is in metres on the
  ground: Softness 100% is 0.2 m, at most 10 texels of the map (counted on one of 2048 when it is larger) times the Reach near-end saving (k / near). In map
  view the square is about 280 m, so the radius has a floor of 0.0025 of the square (about 2 screen pixels). Apex reads the shadow square's side from the sun's
  call of the game's fit (`0x006EBEAB` → `0x00723BE0`, and `0x00723B70` inside it).

  No game pixel shader reads a constant above `c32`. Other features that read a shader back (`GetFunction`) get the
  game's own code. Apex keeps it by the shader's address, next to the code the device holds for that shader, and answers
  with it only while the device still holds the same code, because the device gives a freed shader's address to a new one,
  and never while the device makes the shader (`D3D9Hooks::CreatingPixelShader`). The RTX Remix bridge asks a new shader
  for its size inside `CreatePixelShader`. Until 5.0.0-beta.4 it was told the freed shader's size, so after Lighting was
  turned off and on it sent the renderer cut shaders, or read past a shader's end. Their copies go through the same rewrite: those made with the device's `CreatePixelShader` through
  the hook, and Banding Fix's dithered copies and Ambient Occlusion's Sim masks through
  `D3D9Hooks::RewritePixelShaderCode`. If a driver refuses a rewritten shader, the game's own shader is created instead.
  The game makes some shaders before Apex's hooks are in (the hooks go in at the first frame), among them outside walls.
  Each of those that reads `s5` gets the same rewrite at its first bind: a rewritten copy is made once and bound in its
  place from then on (`D3D9Hooks` `firstBind`; its `GetFunction` gives the game's code, so the other features classify
  it as the game's shader). That costs one driver compile the first time each one is drawn. Lot Light Bridge logs once
  per outside wall shader whether it has soft edges.

  - Shaders that compare depth by hand (a plain `texld` of `s5`, then `add rA.c, rD.x, -z` and
    `cmp rB.c, rA.c, 1, 0`; the game's shadow mode 1, chosen at start-up on some AMD and Mac setups, and the 9 ExteriorWalls
    shaders 1132 to 1140 with their outdoor-scale copies) get the same disc: each point repeats the game's own test, and
    the mean of the 0/1 results replaces the `cmp`. The fetch and the `add` are taken only when nothing else reads them,
    so Softness 0% and Shadow darkness 100% still give the game's shadow bit for bit (emulated on all 586).

  1,789 of the game's shaders are rewritten (595 by their own depth test). ps_2 shaders (trees and bushes, road
  drains, outdoor floor ceilings, the ps_2_0 outside walls) and the hand-compare forms that average 4 or 7 fetches
  themselves (roofs, StiltedFoundation, some phong and terrain) keep the game's edge. A minute after the world is
  first drawn the log says how many shadow receivers were rewritten and how many were left, by reason, counting each
  of the game's shaders once (Apex's own copies and the game's re-creations are not counted), and how many shaders
  made before the hooks read `s5` and were rewritten at their first bind.
  `tools/shadow_receivers_test` runs the real rewrite on every shader of `Shaders_Win32.precomp` and checks that each
  rewritten one assembles, with the Banding Fix's dither on top too, and that every ExteriorWall shader and its
  outdoor-scale copy is rewritten. Trees and bushes at night take Shadow darkness and Moon shadow darkness on their moon shadow,
  which falls on the moon's share of their light only ([foliage.md](night-lighting/foliage.md)). The choice to rewrite
  is made when the game creates its first shader. If the feature is turned on later, the next BeginScene uploads the
  disc constants and then starts a new shader generation (`D3D9Hooks::NewPixelShaderGeneration`): every shader made without the rewrite goes through the first-bind
  rewrite (`AtFirstBind`) at its next `SetPixelShader`, at most 16 new shaders a frame, so the soft edge spreads over a
  few frames instead of a hitch, and Softness, Shadow darkness and Moon shadow darkness work without a restart. Shaders not yet redone
  draw the game's (or their earlier copy) until their turn; Apex's own copies are left, the features that copy shaders
  copy the new ones in turn. Turning it off again keeps the rewrite (0% and 100% are the game's shadow). With the switch
  on from the start nothing changes: no generation, the same shaders. The development log says how many shaders a
  generation redid.
- **Low sun (twilight shadows).** From 05:00 to 19:00 (the day branch, with the usual sunrise and sunset; the weather
  manager can move them) the sky (`0x00C14860`) builds its light as normalize(x, max(y × `sky+0x9B4`, `sky+0x9B8`), z).
  While the sun is down or just up, that holds the light about 0.7° above the horizon, so the direct light on the ground
  is about 1% of the ambient and early morning and late afternoon have no shadows. Both branches (day, and night with or
  without Follow the moon) jump to `0x00C15103` after writing `sky+0x7F0`. Apex takes that instruction (found by its
  bytes, one match) and, every frame, raises the light to at least 12° with the same azimuth and w:
  (x cos F / h, sin F, z cos F / h). SetSun then copies it to the light manager (`+0x140`, `+0x160`) as before. The raise
  is weighted by the game's light colour (`sky+0x800`): full from a luminance of 0.05, none at 0. Inside the handover's
  fade below it is at least 1 − E (whole at the flip), so outside the fade it is the same as without the handover. Day above 12° and the moon Night Lighting holds at
  20° at full night are left as they are. Night Lighting's moon height works from the game's own vector, not the raised one.
  It is part of Sun Shadows (no menu row): off with Sun Shadows or Turn off Apex, the game's bytes go back. Everything
  that reads the light manager's direction follows it, not only the shadow: the lit side of objects and Sims outdoors,
  the terrain, and the sun glints on water, roads and the sky are lit from 12° instead of 0.7°. The light's colour is the
  game's, so sunlit ground gets only what N·L at 12° adds (about +0.05 at dusk). The object rigs may keep the direction they were
  gathered with until their next refresh. The shadow fit and its depth bias are the game's; 12° is a height the game's
  own sun passes every afternoon, so it adds no shadow acne the game does not show then, only for longer. Shadows stay at
  12° length (about 4.7 × height) for the last part of the dusk and the first of the dawn instead of growing longer.
  The log says, once per world and then at most once per game hour while the game's light is under 12°,
  `[SunShadows] Low sun (05:24): light 0.7 -> 12.0 deg, game colour lum 0.207 (floor x1.00)`.
- **Shadow length.** The sky's light height comes from SkyCommon's `HorizonLightSkewFactor` k (`sky+0x9B4`, read
  once, at `0x00C14F2E`) and `HorizonLightMinimum` m (`sky+0x9B8`): y' = max(k × y, m), then normalize. The drawn sun and
  moon never use it. In 16 of the 21 worlds m is 1, so y' is 1 all day and k does nothing: the light stays between 45°
  at the day's edges and about 71° at noon, which is why the game's shadows are short. A mod that raises k from 0.5 to 1
  makes shadows shorter, not longer; its long shadows come from lowering m. Apex writes neither value. On the day branch
  only, at `0x00C15103` before the 12° floor, it divides the light's height tangent by the Shadow length s:
  (x / n, y / s / n, z / n, w) with n = sqrt(x² + z² + (y / s)²), so ground shadows are s times the game's (or the mod's)
  for any world, azimuth and w kept. The floor then runs on the result, so where its weight is 1 (the game's colour
  luminance from 0.05, or the handover's fade) the light never goes under 12° (shadows at most about 4.7 × height);
  dimmer twilight can sit lower, as the game's own does. At 100% nothing is written. The moon, Follow the moon and Moon
  height are untouched. It changes the light direction, not only the shadow: at 200% on a vanilla noon (71° to 55°)
  sunlit ground gets about 13% less direct light and walls facing the sun more. Longer shadows can leave the shadow
  square, so tall casters near the edge of Reach may be cut. Night Lighting's moon height keeps the game's vector.
  `tools/low_sun_test` checks it: 45° at 200% gives 26.565°, 20° at 300% gives 6.9° and then the floor's 12°.
- **Day/night handover.** The sky's branch test (`0x00C15062`) is day when dawn <= hour <= dusk, with dawn =
  `sky+0x974` (Seasons' sunrise, 0 without) + `0x9C4` − `0x9D0` and dusk = `0x990` + `0x9D0` + `0x9C0` + `0x978`
  (sunset), 05:00 and 19:00 without Seasons. At that edge the light's azimuth turns round (139° or 180°, or 12° to 14.3°
  with Follow the moon), Shadow darkness swaps with Moon shadow darkness and the moon's colour and height start, all in one frame: the
  dawn pop was the moon colour surviving the 05:00 flip as bright streaks across the ground. At `0x00C15103` Apex reads
  the exact hour the test used (`[esp+1Ch]`) and the branch it took (xmm0 holds `sky+0x6B0` on the day branch,
  `sky+0x6C0` on the night one), and the edges every frame, so a season's longer or shorter day moves everything with it.
  From that it builds one envelope E (`low_sun.h` Hand): 1 except within 15 game minutes of an edge, smooth down to
  exactly 0 within 0.02 h (about a minute) of it. The light colour `sky+0x800` is multiplied by E on both sides, and the
  moon colour's and moon height's weights (Night Lighting) and the Shadow darkness / Moon shadow darkness mix all follow the same E, so
  the direction, the darkness and the moon flip where the light is 0. Full day and full night are byte for byte the
  same as without it (E = 1, the mix exactly 0 or 1, the floor weighted by the colour). The cost is a deliberate dip of about 6 game minutes around each
  edge, under 1% of contrast: with one shadow map the only other choice is a visible swing. When the hour or the edges
  are odd (the game's stale-hour path, a day or night under 33 minutes, a value that is not a number), the handover stands down
  for that frame and the game's flip is used, as before. It also stands down while the light manager renders a capture
  (household photo, thumbnail): `0x00C15E00` sets `sky+0x884` to the capture's hour and `0x00C14860` builds the colour
  from it, but the branch test still reads the live clock, so the capture keeps its full colour and the flip log is not
  touched (`sky+0x884` > 0 is the game's own test, `0x00C11992`; `0x00C15E40` puts it back to −1). A clock read of 00:00 at
  midday (Build mode wall and floor edits) no longer reaches the branch: the [sky clock guard](sky-clock-guard.md)
  keeps the hour before it. The log says, once per edge crossing,
  `[SunShadows] Day/night flip (hh:mm): light <elevation> deg az <azimuth> -> <elevation> deg az <azimuth>, game colour
  lum <x> at the edge, <y> at fade start, night level <z>, edges <dawn> / <dusk>` (the edges show a season's shift; the
  two colours are the facts the fade was set without). The developer switch `twilight_handover` (on) turns it off for an A/B.
  `tools/low_sun_test` checks the floor and the handover offline: summer, winter, no Seasons, edges at midnight, odd
  values, full day and night unchanged, and the floor weight (the colour's at E = 1, whole at E = 0).
  It also checks the wall widening for Reach game / far / very far, sides 40 to 300 m and Softness 0 to 1.
- **Follow the moon.** At night the game writes the shadow and dominant light direction (`sky+0x7F0`) as the stepped sun
  with only x negated (`0x00C150C1`). Apex jumps over that branch: it rebuilds the stepped sun's horizontal part from the
  game's vector, takes its point reflection (the drawn moon) with the moon's own height, held at the game's minimum
  (`sky+0x9B8`), and resumes at `0x00C150FC`. The moonlit side of objects turns with it (the same vector feeds
  ExteriorLightData). Off, or with the moon under the horizon, the game's branch runs.
- **Night needs moonlight.** The shadow only takes away the sun or moon colour (`ExteriorLightData`); lamp light is
  added after it in every rewritten shader. Night Lighting scales that colour by its moonlight (`luar`), which is 0 by
  default, so at full night Moon shadow darkness and Follow the moon show nothing and only dusk and dawn have moon shadows. The
  game's own colour (`sky+0x800`, weather colour curve 6, written every frame at `0x00C14B28`) is only a dim blue at full
  night in vanilla clear weather ((35,35,100..120)/255) and 0 with some lighting mods, so scaling it alone did little. While `luar` is above 0, Apex raises the night part of
  that colour to at least a cool moon colour (0.15, 0.18, 0.26; luminance about 0.18, by the smooth night level, so day
  is untouched) before the game scales it: at full night the moon light is `luar` x that colour (about 0.18 at 100 %,
  0.35 at 200 %). Exterior Sims, objects, roofs and terrain take it too; lamps do not change. Moonlight is Night
  Lighting's own row (Atmosphere > Night, in the *Moonlight and night color* card); while Night Lights runs with it at 0
  the Shadows card shows a note and *Night*, which opens the Night page and highlights the Moonlight row. The `[Daylight]` log line shows the colour (`sun/moon light lum`)
  and what reaches the shaders (`applied lum`, `sky+0x810`).
- **Hair shadows.** The CAS builder clears the hair drawables' "casts shadow" bit (`0x005C9747`) and no SimHair material
  variant has the shadow-technique flag (`variant+0x18 & 0x400`, read at `0x006F4B67`). Apex retargets the shadow pass's
  bit test (`0x006F673C`) so the drawables of the patched variants pass, and gives the opaque SimHair variants (not the
  blended fringe clone) the alpha-tested caster the game has for fading Sims (simskin SimShadow, keys 24624 / 24640),
  falling back to hair's own solid SimShadow. Sims already loaded change at the next frame.
- **Body hair fix.** simskin builds bare skin procedurally and shows the composited diffuse (body hair, tattoos,
  freckles) only where it differs enough: m = sat(sat(D - 0.1) * 10 + 4 * alpha), D = dp3(1, |skin - diffuse|). Faint
  overlays under D = 0.1 vanish and 0.1 to 0.2 shows a hard step. At creation Apex finds the chain by its code (a dp3 with
  an `_abs` source, add_sat with a def of -0.1, then a mul or mad by a def of 10) and writes a dead zone of 0.01 and a
  slope of 40 into those two def values (full overlay at D = 0.035). All 120 simskin pixel shaders of the precomp have it;
  a def value another instruction also reads leaves the shader as the game's. The lighting is untouched: only which
  albedo texel shows changes. The idea comes from LazyDuchess's ShaderTweaks; the values and code are Apex Radiance's own.
- **Eye catch light.** simeyes (ps_2_0, 8 shaders) scales its catch-light glint by (diffuse alpha + material - 0.75)
  with no clamp: an eye texture with alpha 0 gets a dark spot instead of a glint. Apex adds max(x, 0.25) after that add
  (one ALU, its 0.25 in a def of a free register). 0.25 is the game's value at alpha 1, so the usual eye is unchanged.
- **Natural Sim lighting** (off by default). Sims do not take the colour around them the way walls and furniture do:
  - Outdoors, every Sim skin pixel shader pulls its ambient cube 50% towards its luma (0.21, 0.69, 0.12) before the base
    and rim terms, while hair and objects use it in full colour. Apex replaces that 0.5 with 0.25, by the chain's code
    (the luma dp3, the `mad` that subtracts the weighted cube, the `mad` by a def of 0.5), in a new def.
  - Skin reflections read the specular cube and keep only its alpha. Apex multiplies that alpha by the cube's hue,
    min(rgb / max(luma, 0.01), 2), so reflections take the sky's or room's colour without getting brighter on average.
  - Indoors, room-mode Sim skin is drawn with the Rooms at Night cube-tint copy, its ambient cube taking the hue of the
    room's ambient (room `+0x110`, luma 1, each channel at most x1.5), by day too. With Rooms at Night on, its fill,
    [NoLight] lights and ambient cube also follow Brightness and Blue tint like the furniture beside them (with the switch
    off, Sims are drawn as in 4.3); in dark rooms Rooms at Night's own retint wins.
  - Only Sim skin shaders, found by their skin-tint, subsurface-wrap or interior fill-wrap def, are changed: 484 pixel
    shaders of the precomp take at least one of the two edits (`D3DAssemble` accepts all of them). Shaders with flow
    control (the hand-compared shadow variants) are left as the game's.
- Body hair fix and the two shader parts of Natural Sim lighting are decided at the first pixel shader made once the
  settings are loaded (Sim shaders are made at load; the shadow-map shaders made before then take the rewrite at their
  next bind), so switching them needs a restart (the card says so). The indoor hue follows
  the switch at once. Their switches are Night Lighting's settings (`bodyHair`, `naturalSims` in
  `[patches.NightTerrainRelight]`, Lighting > Game fixes > Sims and Lighting > Lamps & balance > Sims): this file's shader hook
  runs them whether Sun Shadows is on or not. Turn off Apex (and All effects, while Night Lights stays off) turns both off
  too, so the next start makes the game's Sim shaders. The indoor hue is drawn by Night Lighting's lot light bridge, so it needs
  Night Lights.
- **Map view.** For the default MapViewShadowMode 1, the map view's caster mask (`0x009638B0`) leaves out one group:
  0x7BFFF000 instead of 0x7FFFF000. Apex writes the full mask. The change shows the next time the map view opens.
- **Tree shadows on plants** (on by default). The sun shadow pass (`0x006EC0C0`) draws trees through the SpeedTree
  renderer's own list: the getter `0x00712BD0`, then the renderer's vtable+8 (`0x007135B0`) on the pass's drawlist
  +0x120 (the bit-0x10 bucket; 8-byte entries pointing at a gather record {drawable, sub-item}). A tree draws its shadow
  geometry for sub-item 0 only, and the game leaves shrub and cover models out (`+0x537`, set from the model's type:
  large 0, small 1, shrub 2, cover 3). Apex takes the getter's call (`0x006EC4EC`) and hands the pass a stand-in that
  draws the game's list, then the trees `TreeCasters::Select` (`features/tree_casters.h`) picks, each with `+0x537` = 0
  and none the shadow list holds at sub-item 0: the shadow list's trees it holds only at another sub-item (the sun's
  gather culls by position, so these hold still while the camera moves), the camera drawlist's sub-item-0 trees
  (`[manager+0x10]` + 0x120, gathered earlier in the same frame by `0x006F1B00` and drawn by the game after this pass),
  and for 30 passes after either, a tree still in one of the two lists at any sub-item. Before, the camera list alone
  chose them, so a tree whose camera LOD changed or that left the view dropped its shadow for a frame, worst with long
  Shadow length shadows. A tree that leaves the view keeps its shadow only while the sun list holds it (the first rule
  then adds it); one the camera holds at another sub-item for more than 30 passes drops then. Each added tree is drawn from Apex's own record {drawable, 0} (the list draw `0x007135B0` reads
  only the record: the drawable and the sub-item for its vtable+0x18; the game rebuilds its records every frame).
  Bushes and plants that read the shadow map then get the shadow of the trees above them. The first pass after the
  switch is turned on logs how many full-detail trees the game's list held and how many Apex added from each source;
  development builds repeat it every 30 s with the range of trees added. `tools/tree_casters_test` checks the
  selection offline. Off, the pass gets the game's renderer and draws exactly the game's list.
- **Bush shadows** (on by default). In the SpeedTree draw's slot 6 the game skips shrub and cover models in the shadow
  pass only (ctx flag 8, `0x00710BFD`): `cmp [esi+0x537], dl` / `jne 0x00711F8B` at `0x00710C01`; `+0x537` is set from the
  model's type (`[[drawable+0x4B0]+0x17C]` 2 or 3, `0x007121FC`). Those models also never build the baked projected
  shadow (`0x0070E5F5`), so an `s5` bush shadow cannot double one on the terrain. At start Apex writes only that jne's
  4-byte target (`0x00710C09`, threads suspended, once) to a stub. Off, the stub repeats the game's compare and jumps to
  the game's target. On, a shrub (type 2) goes on to the game's shadow geometry (`0x00710C0D`, the LOD block +0x320),
  drawn with the tree set's alpha-tested casters (shadowbranch, shadowleafcard, shadowleafmesh: the same shaders for every
  tree type); cover (type 3) stays skipped. Shrubs at billboard LOD draw nothing. A shrub's leaf cards face the light
  when they cast and the camera when they receive, so they do not line up (the large trees' own shadow needs 0.8 m on
  leaves for the same): while the switch is on, the pass draws the game's list with its shrubs last, under 0.3 m of
  `D3DRS_DEPTHBIAS` (in the map's depth units, from the light matrix's depth row) on top of the bias the device holds after
  the rest, and puts that back unless the shrubs' draw set its own. The bias waits for the light matrix's layout, which the
  lot light bridge learns from the first shadowed bush draw (with Bush shadows or Shadows on trees on); until then, or with
  the bridge's draw hook not running, the shrubs draw last with the game's bias. Only shrubs the game's sun gather holds
  cast; camera-list shrubs are not added. Stop and Turn off Apex write the game's target back. Half a minute into each
  world the log counts the shrub casts drawn and cover casts skipped, the shrubs and cover in the sun list and the
  camera's, and the first model addresses of each type.
- **Shadows on trees** (on by default). The game's large-tree shaders (the `tree` set with TREETYPE 0: trunk, frond,
  leafcard and leafmesh) never read the shadow map: none of their pixel shaders samples `s5` in any shadow-map variant
  (only the snow layer does), and their vertex shaders write no shadow position. Shrubs, cover and bushes already read it
  and keep the game's shaders. Apex draws each large-tree draw with two copies:
  - vertex shader (`FoliageVertexLamps::PatchTreeShadowVs`, made from the shader bound at the draw, Apex's foliage copy or
    the game's): after the position, `oT5` = the light matrix x the camera-relative position (the eye folded into the
    matrix's w column, so the shader needs no camera constant), the depth minus a bias, faded to lit over the map's outer
    quarter as the game's shadowed shaders fade (`c250..c254`). The eye is the instances' origin the game binds for its
    own shadowed foliage (the `cE` of `add rA.xyz, rP, cE` before `dp4 oT5.z, rA, cK`, read at each bush draw earlier
    in the same frame and taken only within 3 m of the read eye), by day and night; otherwise the eye read from the
    camera with the foliage drift correction run on the tree draw's own instances (by day and night). The read eye
    lags that origin while the camera moves (0.3 to 1.7 m in a log);
  - pixel shader (`PatchTreeShadowPs`): four hardware-compared `texldp` of `s5` half a texel around `t5`, averaged; on
    bark (trunk, frond) only the sun term (`sat(t1.z) x c0`) is shadowed, lamps untouched; on leaves the vertex light
    `t2` is, and with Apex's foliage copy (sun weight in `oT2.w`) only its sun/moon share.

  The light matrix is the one the game binds as `WorldToLightSpaceMatrix` for its shadowed shaders: the renderer's
  parameter store (`[0x011D7530]`, found by pattern in the shadow pass) with the pass's handle `[manager+0x204]`
  (`0x006EC24E`). Its layout is checked once against the registers of a game's shadowed foliage draw (log: `rows` or
  `transposed`). Shadow darkness is the ground's (Shadow darkness / Moon shadow darkness); leaves take 3/4 of it (light through the crown).
  Bias: 5 cm on bark, 0.8 m on leaves (leaf cards are billboards, so the card that casts and the card that receives do
  not line up). There is no soft edge (ps_2_0), like the bushes. The frame's shadow map is the depth texture on `s5`
  of the draws that read it (bushes, roofs, the lot pass, water), used only in the frame it was seen in or the next one,
  with the filter the game had on it. Distant billboard trees and the `foliage`, `treebillboard` and `leavesTile` sets
  are not changed. Trees cast into the map only with *Tree shadows on plants*; with this switch alone they receive the
  shadows of houses and other casters. The log names each tree shader patched and, every 30 s, the draws with the shadow
  and why others kept the game's.

## Settings

| Menu label | TOML key | Type | Default | Values | Effect |
|---|---|---|---|---|---|
| Sun Shadows (card switch) | `enabled` | bool | on | | Turns the feature on |
| Reach | `reach` | enum | `far` | `game`, `far`, `veryFar` | Distance from the camera at which shadows still show (×1, ×2, ×3) |
| Shadow length | `shadowLength` | float | 100% | 100 to 300% | Sun shadows on flat ground are this many times the game's: the day light is held lower, as from a lower sun (never under the 12° twilight floor where it is whole). The moon is untouched; nothing changes at 100% |
| Detail | `mapSize` | enum | `game` | `game`, `2048`, `4096`, `8192`, `16384` | Shadow map size; the list shows the size the game's own option gives, 2048 by default. 8192 uses 256 MB of video memory, 16384 about 1 GB (8192 where the card does not take it) |
| Softness | `softness` | float | 50% | 0 to 100% | Edge width: 0% is the game's edge, 100% is 0.2 m on the ground (at most 10 texels of the map, counted on one of 2048 when it is larger). Live, also when Sun Shadows is turned on after the game made its shaders |
| Shadow darkness | `darkness` | float | 100% | 0 to 100% | How dark shadows are; 100% is the game's. Like Softness it works through the rewrite, live |
| Moon shadow darkness | `nightDarkness` | float | 100% | 0 to 100% | How dark moonlit shadows are; 100% is the game's. Needs moonlight: with Night Lighting's `luar` at 0 (its default) it shows only at dusk and dawn |
| Hair shadows | `hairShadows` | bool | on | | Sims' hair casts sun and moon shadows |
| Follow the moon | `followMoon` | bool | on | | Shadows at night point away from the moon in the sky (needs moonlight, as Moon shadow darkness) |
| Tree shadows in map view | `mapViewTrees` | bool | on | | Trees cast shadows in map view |
| Tree shadows on plants | `treeCasters` | bool | on | | Trees cast their shadows onto bushes and plants (trees the sun shadow pass holds only at low detail, and the camera's, are added to it) |
| Bush shadows | `bushCasters` | bool | on | | Bushes cast shadows in sunlight and moonlight, like trees (shrub models, SpeedTree type 2) |
| Shadows on trees | `treeReceive` | bool | on | | Trees and trunks receive sun and moon shadows (large trees; with Tree shadows on plants they also shade each other) |

The developer build shows the found parts, the shadow map's current size and the soft-edge counters (shaders
rewritten, left as the game's, baked shadows darkened, lifted by lamps, specular shadowed, walls widened, own depth
tests softened) and the body-hair masks and eye catch lights fixed under the card. Turn off Apex and the Compare
shortcut turn it off with the other effects. Presets carry the switch and every row in their own part, Shadows (bit 12,
found from the `SunShadows` table); a preset without that table, such as one saved before it or a built-in one, leaves
Shadows as they are.

## Lamp mesh shadows (planned)

Lamp shadows from real meshes (one garden lamp first, M1) will replay the game's caster pass from the lamp. That needs
the M0 numbers first: development builds with `lamp_shadow_probe = true` in `[dev_build]` time the sun caster pass
(0x006EC0C0, from its call in the frame 0x006F3F90) and log its object records and tree entries every 10 s
(`[LampShadowProbe]`, Sun Shadows on). It changes nothing on screen.

## Not verified

- Shadow length was seen in game at 100 to 300% on one lot (the shadows grow as set). Not looked for: acne and peter-panning near
  the 12° floor with Reach far, and how often long shadows leave the shadow square. The light's w = 0 comes from the disassembly only.
- Bit 0x04000000 of the caster mask has not been confirmed to be trees in game (the SpeedTree drawable's constructor
  sets flags 0x04000008, so it is very likely).
- Tree shadows on plants adds nothing on the one lot it was measured on (Sunset Valley, five hours, eight views): the game's
  own shadow list held the trees that matter at full detail and none at its shadow detail, and the 2 to 28 trees added from
  the camera's list drew no pixel into the map (an occlusion query round them) for 2 to 14 us a pass. Turning the switch over changed
  no pixel of the picture. A world where the sun's list holds trees at low detail has not been found yet.
- Bush shadows has not been seen in game: whether the sun gather holds shrubs at all (the log line says), whether
  garden bushes and hedges are type 2 or cover (type 3), the look (leaf-shaped, no acne or shimmer on the bush itself in
  wind), map view, and its GPU cost. The 0.3 m shrub bias is sized from the leaf-card width, not seen: whether it ends
  the speckle, whether the ground shadow at the foot of a shrub shrinks, whether the caster shaders write their
  own depth, and whether the game's tree draw sets `D3DRS_DEPTHBIAS` itself (the bias would then not apply), and how
  soon the light matrix's layout is learned with Shadows on trees off.
- Shadows on trees has not been seen in game: the store's matrix layout (the log says `rows` or `transposed` after the
  first shadowed bush draw; rows are assumed before), the leaf bias against crowns speckling themselves, and its cost (four
  shadow fetches per tree pixel, as the bushes, and a shader and constant swap per tree draw). With no shadowed bush
  drawn earlier in the frame, the drift correction needs places learned while the camera was still; until then (or
  where it finds none) the shadow on trees may shift while the camera moves. The 30 s log line says how many tree
  draws took the game's origin (and how far it was from the read eye) and how many the drift correction.
- At Very far with a small map, shadow acne or blocky edges may appear.
- The extra fetches have a GPU cost that has not been measured yet.
- EA (non-Steam) builds have not been tested.
- Hair shadows: the hair's Composite_UVScale / UVOffset under the borrowed caster (they decide whether the cut-out
  follows the strands), the runtime variant key layout, and DXVK with that technique on the hair vertex declaration.
- Follow the moon and Moon shadow darkness have not been seen in game; the baked-term darkness in map view neither.
- The lamp lift on terrain, lot grass and outdoor floors has not been seen in game (emulation and `D3DAssemble` only).
- The shadowed road/terrain glints have not been seen in game (emulation and `D3DAssemble` only).
- The moon shadow on the moon's share of foliage light has not been seen in game (D3D9 accepts all 120 vertex and 48
  pixel shader copies).
- Body hair fix and the eye catch-light floor have not been seen in game (`D3DAssemble` of all 128 shaders only);
  whether composite rounding above D = 0.035 swaps some bare skin for the composited texture is not known.
- Natural Sim lighting has not been seen in game (`D3DAssemble` only): how far skin moves towards the sky's blue or
  sunset colour, and whether a strongly coloured room probe (not the grey CAS cube) is tinted twice indoors.
- The interior Sim rig retint (Rooms at Night, only with Natural Sim lighting on) has not been seen in game; no capture yet holds a Sim draw.
- The day/night handover has not been seen in game. Unmeasured: the dawn colour curve, the game's colour right at the
  edge (the flip line's `at the edge`; if it is well above 0 the fade takes more of the last twilight light than the ~3%
  modelled), whether object rigs cache the colour or direction between refreshes, and foliage (ps_2_0, whose shadow also
  multiplies lamps) swapping darkness inside the zero band.
- The low sun has not been seen in game. Its numbers come from the dusk curve (light colour 0.31 by game hour 18.37); the dawn
  colour has not been measured. If the game's colour is about 0 from 05:00 to 06:30, the floor does nothing there (the log
  line's `game colour lum` says so) and the morning needs a colour fix instead. Also unchecked: shadow acne at 12° on
  flat ground and roofs with Softness, the glint positions, whether object rigs lag behind the terrain, whether the
  azimuth flip shows where the colour is above 0 near 05:00 or 19:00, and long late-afternoon shadows (sun at 15° to 20°)
  being cut by the fit, which is a separate cause.
- The hand-compare softening (walls 1132 to 1140 and the rest) has not been seen in game; which ExteriorWalls variant the
  game draws on a lot is not known (the log line's depth-test count says whether any is made).
- The wider wall edge has not been seen in game (emulation and `D3DAssemble` only). Unchecked: shadow acne (grey speckle)
  on lit walls at a low sun, most likely with the held 12° twilight sun, where f reaches the cap; that `c1` holds the
  normalised world direction toward the shadow's light at run time (with Follow the moon off the moon in `c1` may not
  be the map's light, which only changes the blur width, bounded by the cap); and that edges running along the sun's
  direction, which the ground does not stretch, look softer on walls than on the ground.
- The Reach near-end law's coverage comes from a model of the fit (96 to 100% of the visible ground at full strength).

## See also

- [Validation](../validation/sun-shadows.md)
- [History](../history/sun-shadows.md)
