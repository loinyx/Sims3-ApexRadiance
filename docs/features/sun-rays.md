# Sun Rays

Sunlight through windows and glass doors lands on floors, objects and Sims as clear patches that show the window's
panes, in the sun's own colour, following the sun through the day. The game's own soft window glow is replaced by the
patches. In development: the build draws the patch of every glass pane and stops it at the lot's walls, roofs and floors (phase 3), and
this page also describes the planned behaviour.

## Status

| | |
|---|---|
| Availability | In development (phase 3: windows blocked by walls, roofs and floors; furniture and Sims do not block yet) |
| Default | Off |
| Menu | WORLD > Sun Rays ([ui.md](../ui.md)) |
| Configuration | `[patches.SunRays]` in `ApexRadiance.toml` |
| Source | [`patches/sun_rays_patch.cpp`](../../patches/sun_rays_patch.cpp) |

## The problem

By day the game lights a room through a window with a soft glow that has no shape: no pane bars, no patch on the floor,
no shadow of a chair or a Sim inside it. A window under a roof's shadow glows as brightly as one in full sun, because the
glow comes from window light objects (types 7 and 8, [light-objects-and-rigs.md](../engine/light-objects-and-rigs.md)) that
follow the sky and not the sun's path into the house. The game's sun shadow map has no holes at windows, so it cannot show
where the sun enters.

## How Apex Radiance solves it

Planned design (unverified items are marked in the proposal below):

1. **Openings from the glass.** The game gives every glass pane of a door, window or curtain wall a rectangular window
   light (type 7) with the pane's size and axes ([level-light-share.md](night-lighting/level-light-share.md), glass doors).
   Apex reads them with the lot's occluders (`LevelLightShare::ExportLotProxy`, `RtLampProxy::GlassPane`), so the patch takes the
   shape of whatever glass is built, curtain walls included, and the two faces' lights of one pane give one quad
   ([`features/sun_windows.h`](../../features/sun_windows.h)). A lot with no sized pane uses the openings of the story grids
   ([`features/wall_openings.h`](../../features/wall_openings.h)) instead; the setting `source` chooses. No draw-call guessing.
2. **Walls, roofs and floors.** The occluder lot's triangles are drawn once as depth from the sun into a 2048 x 2048 map
   ([`features/sun_map.h`](../../features/sun_map.h), tested offline); the shader compares each pixel's distance along the sun ray
   with that map. The map is drawn again only when the sun or the lot changes.
   Roofs and overhangs also use the game's own sun shadow map: the pass reads its texture (the square depth texture of at least 2048 bound at sampler 5) and its world matrix (the shadow-receiving draws' vertex constants c0 to c2) from the frame's draws, and samples it at seven points along the sun's path behind each opening. Any blocked point cuts the patch. It follows the same setting as the walls. Unverified in game on Apex.

3. **Furniture and Sims.** A small sun-view depth map of casters only, so objects and Sims shade the patch.
4. **Drawing.** A post-scene effect that reconstructs the floor position from the shared depth and adds the sun's colour
   through the opening's pane layout.
5. **Glow.** Scale the window light objects' contribution at the source; a screen-space darkening is the fallback.

Phases: skeleton (done); plain windows (tested in game); walls, roofs and floors (written, not yet run); glow removal; caster map; muntins,
round windows, presets.

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Brightness | `intensity` | float | 1.2 | 0 to 6 | Patch brightness. The patch colour follows the sun's height: orange near the horizon, gold at mid height, near white high up |
| Reach (Advanced) | `reach` | float | 6 | 1 to 20 m | How far behind a window the patch can land. A cap on the patch's length; the wall test does the rest |
| Window shapes (Advanced) | `source` | enum | Glass panes | Glass panes, Wall openings | Where the window shapes come from |
| Window glow | `windowGlow` | float | 1.0 | 0 to 1 | The share of the game's own soft window light (window light types 7 and 8) the room solves keep; changing it relights the rooms |
| Walls block the sun | `blockByWalls` | bool | true | | The lot's walls, roofs and floors stop the sun |
| Edge softness | `softEdge` | float | 0.05 | 0.01 to 0.3 m | Softness of the patch's border |
| Patch length | `patchLength` | float | 0 | 0 to 100% | Lowers the sun's angle toward the horizon so its patches reach further across the floor; 0 is the real angle. Daytime sun only: the moon keeps its own angle |
| Light shafts | `godrays` | bool | false | | A glow in the air along the sun's path from each window to its patch |
| Light shaft strength | `godraysStrength` | float | 0.25 | 0 to 1 | From very faint to nearly solid |
| Dust amount, Dust speed, Dust size, Sway amount, Sway speed | `shaftDustAmount`, `shaftDustSpeed`, `shaftDustSize`, `shaftSwayAmount`, `shaftSwaySpeed` | float | 0.8 / 1 / 1.6 / 1 / 1 | amount 0 to 1; speed 0 to 4; size 0.4 to 4; sway 0 to 4 | In the Light shafts card, under Light shaft strength: how much drifting dust thickens and thins the shafts, how fast and how fine it is, and how far and how fast the shafts wander at random; sway amount 0 keeps them still |
| Window light | `windowLight` | bool | false | | A soft glow round the sun's patches, and the moon's patches at night |
| Window light strength | `windowLightStrength` | float | 0.5 | 0 to 1 | How strong the glow round the sun's patches is |
| Window light softness | `windowLightSoftness` | float | 0.5 | 0 to 1 | Tight round each patch to wide and soft (the glow's spread across the floor, about 0.5 to 2 m) |
| Window light stretch | `windowLightStretch` | float | 1.5 | 1 to 4 | How far the glow stretches along the sun's path across the floor; 1 is round |
| Window light warmth | `windowLightWarmth` | float | 0.6 | 0 to 1 | How golden the glow is: the glow alone takes a warm tint, the patches keep the sun's colour; the moon's glow stays cool |
| Moonlight patches | `moonlightIn` | float | 0.5 | 0 to 1 | The moon's patches through the windows at night, in the shape of the panes |
| Lamp light outside | `lampLight` | bool | false | | A lit room throws its windows' shapes onto the ground and walls outside at night |
| Lamp light strength | `lampLightStrength` | float | 0.5 | 0 to 1 | How bright that light is |

## Compatibility and interactions

- Shares the story grids and light blockers of [Night Lighting](night-lighting/README.md); acts by day only.
- Runs in the post-scene chain with [Ambient Occlusion](ambient-occlusion.md) and [Depth Blur](depth-blur.md); its order
  relative to them is not decided.

## Limitations

- No furniture or Sims test yet, and the game's own window glow stays under the patch.
- The wall test uses the occluder lot's walls, roofs and floors only; ground outside the lot's mesh is always in the sun.
- Window bars come from each window's own mesh once the game has drawn it (see Window bars below). A window not drawn yet since the lot loaded and a window whose mesh is not recognised get a plain patch. A glass door (read from its draw through the camera's inverse) takes the glass area of its mesh only, not the frame and the solid panel under it, and the panes in that area: its patch and its lamp light start at the glass, so there is a gap under the door (the door's box was read whole, 2.65 m high down to the floor, before).
- Round windows (type 8) and skylights are not drawn from panes; a lot with only those uses the wall openings.
- Up to 40 openings are drawn (the shader must stay under the ps_3_0 constant limit); the nearest are not preferred, so a lot with more shows the first 40 read.

## Technical reference

Post-scene effect `PostScene::kSunRays` (15, after Ambient Occlusion); one ps_3_0 shader through `ShaderCache`, blend
`dst x patch + dst`, then the same patch added once more at 12 % so a dark floor shows it too; `RtOutdoorLamps::ProxyLot` gives the lot. The sun direction is the one the game's scene shaders light with (pixel c1 of the passes that set c0 as the sun colour, kept only with a bearing within about 6 degrees of the sky's); the sky object's field (`sky+0x6B0`, sign made upward) gives the bearing and is the fallback. On one test lot at one moment the sky field read 16 degrees of height and the shaders 46 degrees at the same bearing, which moved every patch too far from its window. Unverified and to be captured before code depends on them: the light colour (`sky+0x800`); that a type 7 window light's rectangle is the glass and not a larger daylight patch; the shader pair of the game's window glow draw; whether the window glass texture's alpha carries the pane
layout; whether the glow can be scaled at the window light objects; the cost of drawing casters on a large lot.

## Furniture, Sims, glass doors and blinds

Ported from the TS3Rays mod; all of it is unverified in game on Apex.

- **Furniture and Sims shadows.** `features/object_shadows.h` draws the scene's objects a second time into a 2048 x 2048 depth map seen from the sun (a box 20 m wide and 40 m deep around the point the camera looks at). The vertex shaders it takes are the ones TS3Rays listed; the draw's clip matrix is replaced by one that maps the object into the map. The window glass is left out. The patch shader compares each point's depth in that map with a 3 x 3 soft edge. The map is made from the same frame's draws and used by the pass in that frame.
- **The glow stops at a floor or wall on the way to its window.** The glow is not shaded by the roof, but a pixel whose sun-map depth shows a wall or floor well before the window's plane on its path to the sun gets none of that window's glow, so a floor laid over an open gap keeps the glow out of the story below. The same test runs where the window's own patch would lie at that height, so the glow beside the floor's shadow is stopped too, with a soft edge.
- **Furniture from the camera's depth picture.** A small pass of its own, before the patch pass, walks each pixel's path to the sun in the camera's depth picture: eight points, two each at 0.15 to 0.3, 0.6 to 0.9, 1.25 to 1.6 and 2.0 to 2.5 m along it, written into the four channels of a picture that the patch shader reads once. A point is shaded when the surface the camera sees at its place on the screen is nearer the camera than the point by 6 cm to 80 cm. The patch shader counts only the points a quarter metre or more short of the pixel's window, so plants outside do not shade it. The game's own sun map was tried first and rejected: it holds the whole interior as shaded by the walls and roof, so every point inside the room is blocked. This picture sees only what the camera sees, and thin things are caught less. The What blocks view paints a furniture shadow by how many of the four distances were blocked: one blue, two cyan, three yellow, four white. Further effects get a pass of their own the same way, so the patch shader does not grow.
- **Sims.** The same draws of the three skinned vertex shaders go into a screen-sized mask, tested against the scene's depth. The shader lights a Sim with a flat share of the sun and does not shade a Sim by its own body.
- **Glass doors.** A draw of the door vertex shader with the glass pixel shader gives a plain patch from the door's box (thin, 1.5 to 3.2 m tall, at least 0.5 m wide, starting near the floor). The door's world position comes from its clip matrix and the camera's inverse.
- **Blinds.** The 230-triangle blind mesh of the window shader is read as a flat piece; the part of a window's picture it covers is closed, so a blind stops the patch where it hangs.
- **Roofs and overhangs.** Also from the game's own sun shadow map, see above.

The log says what was found: `[ObjectShadows]` lines, `[WindowBars] a draw of the window vertex shader with pixel shader id` and `a glass door read` / `a blind read`.

## Light shafts

By night the shafts follow the moon's patches in the moon's cool colour (0.6 of the patches' brightness, by the Moonlight patches slider). A separate full-screen pass (its own pixel shader, so a compile failure leaves the patches alone) draws the beam between each window and its patch. Per pixel it rebuilds the view ray from the depth, clips it against each opening's beam analytically, takes twelve jittered samples with the window's bars picture, and adds a glow scaled by the ray's length inside the beam and a forward-scattering phase. It uses the same blocking as the patches: the game's roof shadow map at the window, and the wall and roof map along the beam. One quad per opening covers the beam's screen box. The sun's view of the lot leaves out the ceiling of a story over a room that is open to the story above (no floor placed over it, or a floor removed), as the lamps' build does, so a window above an open floor lights the story below. A beam ends where the camera's depth picture meets a surface, so it lands on a floor and falls through an open one; the windows of a storey the game is hiding (any window higher than the highest one drawn lately, which is remembered for 15 s when a camera angle draws none) give no shaft, so they do not show in the room below; a window on a wall the game cuts away at some angle keeps its shaft. The glow is added (one, one), so it never darkens. Unverified in game. The haze is thickened and thinned by soft blobs of noise (about 0.6 m across, up to 80 %) that drift through the beam (about 0.2 m a second), like dust in the air; the dust is stirred, so its drift meanders at random; the beam's sides also wander at random along its length and in time (smooth noise, not a regular back and forth, with its own seed for each opening, up to about 0.2 m across and 0.04 m up, growing with the distance from the window; the Sway sliders set how far and how fast); it is a fixed look, not a setting.

## Window light

By day it is a glow round the sun's patches, worked out in the patch pass itself: per opening, one soft round blob of bounce light centred on each patch (in the window's plane a Gaussian whose width is 0.4 of the opening's longer side plus half the softness setting's 0.4 to 2.4 m, with its tail cut to nothing; not an outline that follows the patch's shape, which read as a frame; fading with the distance the light has travelled) is added to the patch's brightness at a share, and is never weakened over a patch (a weaker spot reads as a box or a line across the room). The roof's shadow at the middle of the opening dims the glow only a little (down to 85 %), so the room's scattered light has no cut line across it. The glow is never weakened over a patch, and the sun's view of the walls does not shade it. Furniture and Sims shade it only where a patch lies, so their shadows show in the patch; elsewhere it is scattered light, and the shadows of wall and door frames there showed as a line across the room. Only surfaces on the room side of the opening get it. Nothing is drawn round the glass by day.

At night the same patch pass is drawn with the moon, in the direction of the sky object's field (the game's own night light is a fixed direction almost straight overhead all night (checked in a log at two hours of the night), so it would put every patch flat against its wall; that the sky object's field is the moon at those hours is unverified, the log line "moon patches" gives both directions) and without the roof check (the game's shadow map is made for another light): the game lights the world with it the way it does with the sun (its direction, a colour and a shadow map; docs/engine/shaders.md: `c0` is the sun / moon colour, `s5` the sun / moon shadow map), and the direction the pass reads at night is the moon's (a test lot, 0.67 h after sunset: height 13 degrees, bearing the opposite of the sun's at dusk; unverified beyond that). The light is a dim cool blue scaled by the Moonlight patches setting, it comes in once the sun's patches are down to the last tenth of their fade, and the patches take the same walls, roofs and furniture blocking and the same glow round them. There is no night glow at the glass: a first version put a soft light round every window (warm outside, cool inside), which could not tell a lit room from a dark one and looked wrong. Unverified in game.

## Lamps and the moon

Which windows have a lit room behind them comes from the lot's registered lights (`OutdoorDelta::LotLamps`, the mod's own snapshot, read twice a second) and `RtOutdoorLamps::OwnLotLaw`, which gives a lamp's world position and its colour, 0 while it is off. An indoor lamp that is on, within 4.5 m of a window's centre, no more than 3 m above or below it and not in its plane, makes that window lit, and the side it stands on is the room's side. Weaker with distance. Unverified in game: that the snapshot is filled whenever Sun Rays runs (it is made for the physical indoor lamps), that `law.colour` is 0 for a lamp that is off, and that a lamp behind a wall (the next room) does not count as in front of a window; the log says how many lit indoor lamps were found whenever that number changes.

- **The moon's patches** skip a lit window (its row is moved far behind every pixel in the shader's constants), so a room with a lamp on gets no moonlight patch.
- **Lamp light outside** draws, for each lit window, the patch pass once more with a light thrown straight out of the window (the window's horizontal normal toward the outside) and 25 degrees down, added to the picture in the colour of the lamps that light it (each lit lamp's colour with its largest channel taken as 1, averaged by how near the lamp stands). It is the same every frame: the lamps' light does not move. The sun's map, the game's roof shadow map and the furniture maps are all the sun's, so nothing blocks it: the patch lands on whatever the beam meets within 8 m, narrowing to a fine point as it goes out (the pane picture shrinks with it) and fading out with the distance from the window (to the power 1.5) with soft edges, and it only comes out of an outside window (a roofed room on one side only, the side the lamps are on): an opening between two rooms would put the light into the next room. It carries the window's own pane picture (the row's slot is handed to the shader in c189.z). Like the moon's patches it comes in once the sun's patches are nearly gone. Unverified in game.

## Morning fade

The night level flips off within seconds, so the patches come in over the same game hours as the evening ramp: the rise of the fade is limited per game hour, and a load or a jump of the clock takes the value as it is.

## Window bars

`features/window_bars.h` hooks the draws of the window vertex shader (id c3f2eb1c, the id a standalone window mod found on Steam
1.67.2; unverified here, so the log says when it is seen). A draw into the scene (not the square shadow map, not a small
preview target) gives the model-to-world matrix (vertex constants c12 to c14). The mesh is read once: its vertices are four
16-bit integers (x y z w, position xyz / w) and `features/window_mask.h` rasterises its triangles seen from the front into a
64 x 128 picture, finds the glass area (the columns and rows mostly open) and resamples the bars over it. The window's glass
rectangle in the world is the box mapped through the matrix, cropped to the glass area. `SunRaysPatch` puts these windows
first among the rows and drops the lot rows they cover; every other lot row stays as a plain patch. Each row's picture is a
slot of one 512 x 640 texture the shader samples. The ids, the size limits (a window is a thin plate with its sill 0.3 to 1.6
m up) and the open-share limits are the standalone mod's and are unverified here.
Not done: glass doors (skinned, their matrix is in c188 to c191), a flipped model (the picture assumes the model's width axis
runs the same way as the glass row's), blinds (their mesh has 230 triangles and is skipped).

The glow of every opening is blended by a soft maximum (`log(1 + sum(exp(6 h) - 1)) / 6`): one window's glow comes out as it is and two close
windows flow together, the middle gaining a little and not doubling. The glow is round on the floor (worked out from the ray's crossing of the opening, level with the pixel); it is not tested against the sun's view of the walls, because a room under a roof lies in the sun's shadow everywhere but in the patch. Unverified in game: the spread, stretch and tint values, and how far the glow leaks into the next room.

## Rejected approaches

- A port of the standalone mod's mid-frame draw injection and private depth replay: Apex has the shared depth, camera
  and post-scene chain, and the story grids give the openings exactly.

## See also

- [Validation](../validation/sun-rays.md)


The Advanced section has a Check view row (`debug` in the TOML): Patch, Window shapes, World grid, Window columns, and What blocks paint the patch or the window shapes in place of the sun light, to find out why something looks wrong.
