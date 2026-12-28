# Window Sunlight

By day the sun shines in through windows, glass doors and arches: bright patches with the exact shape of the opening land on
floors, walls, furniture and Sims, in the light of the chosen Atmosphere style, and move as the day goes by. Clouds, rain and the season change them
as they change the light outside. Light shafts and dust in the air, a soft glow, moonlight and
the light of lit rooms on the ground outside are options.

## Status

| | |
|---|---|
| Availability | In development for 5.0.0, Experimental |
| Default | Off |
| Menu | World > Window Sunlight ([ui.md](../ui.md)) |
| Configuration | `[patches.SunRays]` in `ApexRadiance.toml` |
| Source | [`patches/sun_rays_patch.cpp`](../../patches/sun_rays_patch.cpp), [`features/sun_rays.h`](../../features/sun_rays.h) |

## The problem

By day the game lights a room through a window with window light objects (types 7 and 8,
[light-objects-and-rigs.md](../engine/light-objects-and-rigs.md)). Each gives two lights: the sky's, soft and strongest near the
window, and a sunbeam of its own, blurred over a metre and a half. That beam is a bright spot without a shape: no pane bars, no
shadow of a chair or a Sim, and nothing outside stops it. The game's sun shadow map has no holes at windows, so it cannot show where the sun
enters.

## How Apex Radiance solves it

1. **Openings.** The game gives every pane of a window, door or curtain wall a rectangular window light with the pane's size and
   axes. They are read with the lot's walls (`LevelLightShare::ExportLotProxy`) and become quads in the world
   ([`features/sun_windows.h`](../../features/sun_windows.h)). A lot without any sized pane uses the openings of its story grids.
2. **Glass and bars.** The game draws glass with vertex shaders no other material uses, so a window or a door is told by its glass,
   whether it comes from the game, the Store or custom content. Everything drawn at the same place is one object: what its frame and
   its bars cover of the glass is left out of the light, and so is what the depth of its frame takes from light at a slant. An object without glass that stands in an opening of the walls, such as an
   arch, lets the light through the gap its own meshes leave ([`features/window_bars.h`](../../features/window_bars.h),
   [`features/window_mask.h`](../../features/window_mask.h)). Each model is read once, when the game first draws it.
3. **What stops the sun.** Every window has its own small shadow picture: what the sun sees through that opening. The lot's walls,
   roofs and floors go into it, then the curtains, furniture, plants and Sims standing in its light, each with its own mesh, cut-out leaves
   and pose ([`features/object_shadows.h`](../../features/object_shadows.h), [`features/object_vs.h`](../../features/object_vs.h)).
   It is drawn from the window, not from the camera, so the light stays as it is while the camera moves. What stands outside comes
   from the game's own sun shadow map, read along the sun's path from the glass and kept in a second picture.
4. **Drawing.** After the scene and before the interface, each pixel's place in the world is rebuilt from the shared depth. Its
   ray toward the sun is tested against each window that can reach it, all windows go into one picture with fine steps, and the
   scene is multiplied by one plus that light, so textures and colours keep their detail. A shadow is sharp where the object
   touches the floor and softer farther away. The glow follows the room: it ends at the walls and goes on through a doorway
   ([`features/window_reach.h`](../../features/window_reach.h)).
5. **One light, not two.** The game's own sunbeam goes while the sunlight is drawn: under the drawn patch it was a second, blurred one round the
   first. What a real patch gives back to the room stays: the game's sky light through that window grows by 0.35 of the sun on
   the glass ([`features/window_light.h`](../../features/window_light.h)), so the room stays lit without a second spot. A room the
   sun shone into is also no longer darkened as a whole: the game lowered it until its beam fitted the light map
   ([room-light-maps.md](../engine/room-light-maps.md)).
6. **Night.** The moon does the same as the sun, in rooms without a lit lamp: from its own place in the sky, through the same panes and
   past the same walls, eaves, furniture and Sims. A room whose lamps are on takes no moonlight. It sends its own light out instead,
   by every window it has: from where its lamps hang, through the same panes, and past the walls, floors, fences, curtains and Sims on
   its way. It grows weaker and softer with the distance, as a lamp's light does.

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Sunlight brightness | `intensity` | float | 1.8 | 0 to 2.8 | Brightness of the patches; 1 is the light the style gives the sun at that hour and in that weather |
| Sunlight length | `patchLength` | float | 0.436 | 0 to 0.65 | Lowers the sun's angle so the patches reach further across the floor; 0 is the real angle. The moon keeps its own |
| Moonlight through windows | `moonlight` | float | 0.2 | 0 to 0.4 | The moon's patches in rooms without a lit lamp; 0 is off |
| Lamp light outside | `lampsOutside` | float | 0.49 | 0 to 0.74 | The light of a room's lamps that leaves by its windows and lands outside; 0 is off, 0.49 the lamps' own strength |
| Light shafts | `lightShafts` | float | 0.07 | 0 to 0.14 | Light in the air from each window to its patch; 0 is off |
| Soft glow | `softGlow` | float | 0.15 | 0 to 0.3 | A glow around the patches; 0 is off |
| Sunlight softness (Advanced) | `softEdge` | float | 0.036 | 0.01 to 0.1 m | Softness of the patches' edges |
| Sunlight reach (Advanced) | `reach` | float | 6 | 1 to 10 m | How far from its window a patch can land |
| Game's window light (Advanced) | `windowGlow` | float | 1 | 0 to 1 | The share of the game's own window light the rooms keep. The rooms are worked out again once the value rests |
| Walls block the sun (Advanced) | `blockByWalls` | bool | true |  | Walls, roofs, floors, furniture and Sims stop the sun |
| Dust amount (Advanced) | `dustAmount` | float | 0.345 | 0 to 0.52 | How many motes of dust float in the light, and how uneven the shafts' haze is; 0 is none |
| Dust speed (Advanced) | `dustSpeed` | float | 0.35 | 0 to 0.7 | How fast the dust drifts; 0 is still |
| Dust fineness (Advanced) | `dustFineness` | float | 0.4 | 0.2 to 1.2 | From a few larger motes to many tiny ones |
| Sway amount (Advanced) | `swayAmount` | float | 0 | 0 to 1 | How far the shafts wander; 0 keeps them still |
| Sway speed (Advanced) | `swaySpeed` | float | 0.5 | 0 to 1 | How fast they wander |
| Glow width (Advanced) | `glowSoftness` | float | 0.25 | 0 to 0.5 | From tight around a patch to wide |
| Glow stretch (Advanced) | `glowStretch` | float | 1.3 | 1 to 2 | How long the glow gets along the sun's path; 1 is round |
| Glow warmth (Advanced) | `glowWarmth` | float | 0.2 | 0 to 0.4 | From the sun's own colour to gold. The moon's glow stays cool |

The page has three cards: *By day*, *At night*, and *Light shafts and glow*. The fine tuning is in the Advanced of the first and the last.
In the menu 100% is the default; a slider that is off by default shows 100% at its end. The ranges stop near the defaults, at half
as much again to twice as much, because past that an effect takes over the room. A value past them in a saved file or a preset is
brought back to the end of the range.

The settings travel in the Lighting part of a preset. *Light shafts*, *Soft glow* and the dust also take the moon's light. The night
settings work with *Sunlight brightness* at 0%. The dust does not need *Light shafts*: motes in the sun are seen in clear air too, so at 0%
of the shafts they float without a haze, and *Dust amount* at 0% is what takes them away.

## Compatibility and interactions

- Needs [Lighting](night-lighting/README.md) with *Lamp updates* on Instant (GPU): the openings and the walls come from the lot
  geometry it keeps for lamp shadows. The page says what is missing and offers the switch.
- Needs the scene's depth, so the game's own Edge Smoothing must be off.
- Runs after [Ambient Occlusion](ambient-occlusion.md) and before [Edge Smoothing](edge-smoothing.md) and
  [Depth Blur](depth-blur.md) (`PostScene::kSunRays`).
- Off, no hook is registered, the lot is read as before and the rooms keep the game's window light, its sunbeam with it.
- The game's sunbeam goes by the share of the sunlight that is drawn (*Sunlight brightness* at 0% keeps all of it). It is part of the
  rooms' light maps, so a change of it is worked out again room by room. When nothing can be drawn for ten seconds (no scene depth, or
  *Lamp updates* not on Instant), the rooms get it back, or they would have no sunlight at all.

## Limitations

- 64 windows at most in one picture: those whose light the camera can see first, by night those of lit rooms among them, then the nearest, and last
  those of stories the game is hiding. The walls that stop the sun are the active lot's
  only, so a window of a house next door that takes a place has none.
- 256 windows are remembered. The active lot's own go before those of the houses around it.
- 1500 pieces that can cast a shadow are remembered, and 500 steps and posts of stairs and railings beside them. Past that, what was drawn longest ago goes first, but nothing that hangs at a window.
- A window whose mesh has not been drawn yet, or cannot be read, gives a plain patch without bars, the size of the wall's opening.
- A window whose far model comes without its glass keeps the shape read from the near one, once that was seen.
- The rooms of every house lose the game's own sunbeam, not only those of the active lot, whose walls and windows are read. Their sky light
  grows as in any other room; a window there gives a patch once the game has drawn its glass.
- Skylights give no light of their own.
- A curtain or a blind that is drawn as solid cloth stops the light where it hangs; one drawn as see-through cloth lets all of it in.
- Ground outside the lot's own walls and floors counts as sunlit; the shadows of trees do not reach the patches.
- All lamps of a room, and those seen from the window through an arch, count as one light in the middle of them. So a window gives one shape
  outside, softer the farther apart the lamps are, not one for each lamp.
- *Lamp light outside* is followed for 11 m, over the active lot and the ground round it.
- An object casts its shadow once the game has drawn it; one that has not been in view since the lot loaded has none.
- A window on a hidden story that has never been in view sends no light down a stairwell until it has been.
- In a room with no light at all the patches lie on nearly black surfaces and can look flat.
- The shader pairs, sizes and sky fields it reads are known for the Steam 1.67.2 game only.

## Technical reference

**Passes.** All `ps_3_0`. One outline per window (`SunWindows::Outline`), round the part of the screen its light can reach, writes the patch and
the glow into a half-float picture of the screen's size. The glow ends where the window's room does, so its outline is cut to that room and to
one storey's height; how much of the sun gets to each window is worked out once a frame, one pixel for each. One more pass reads a copy of the scene and writes `scene x (1 + light)` plus a share of
the light itself, so a dark floor shows it: `40/255 x (5 x brightness)^0.8` of it, at most 50/255, in the surface's own colour (0.85 of it).
A share in one grey laid a milky veil over grass and wood. It grows nearly as fast as the brightness because of what comes after: the game
brightens the dark tones of the finished picture (`x * 1.4 / (x + 0.4)`), so grass that looks middling is nearly black here, and a share as
large on its dark blades as on its light ones turned it into one flat green. Over 0.62 the sum
grows ever slower towards 0.94, so a pale floor or a white rug in the sun keeps its pattern and never turns to plain white.

Under a dark surface (below 0.10 in full, none from 0.18) the share is that of the place, the mean of the places round the pixel that are as
dark, as deep and much the same colour, times how much lighter or darker than those the pixel is. Where the place is black for want of light,
with nothing bright near it either, the share is up to 84/255 in the surface's own hue, or the patch would end where the room's light
does. Hue and brightness are read off the places round the pixel there: one pixel of nearly black grass is a step or two of 8 bits, green or
grey by chance, and gave the light a grain. The moon's
light is added instead, blended. Light shafts are drawn at a third of the size, 16 samples a pixel inside the beam, and spread over the scene
with a filter that keeps to the edges of the depth. A grain below one step of the 8-bit scene hides what steps are left. All
device state the passes touch is saved and put back (`SavedState`). The passes write colour only: the scene's alpha is the game's
bloom mask ([shaders.md](../engine/shaders.md)).

**Dust.** Every mote is a small triangle of its own, drawn at the full size over the picture, one draw a window (`DrawDust`). Its place
comes from two chances in a buffer that never changes: the motes are dealt out straight in from the opening, at most 640 in a cubic metre,
and across it by chance. The vertex shader puts them in the window's beam, so none is spent on air without light, and one that drifts or
leans out of the beam at a side comes in at the other, where the light has not begun. Slow currents of air carry them, the same for motes
that hang together, each has a small way of its own, and each turns and glints now and then. The air is thicker with them in some places than
in others, and those places drift; most motes are barely there and about one in ten is bright. As many specks spread evenly, or all as
bright, are snow. A mote is lit by what the shafts read (`Open`: the window's bars, its shadow and its roof picture,
with the shafts' sway, over a few cm), brighter toward the light, fainter before a bright sky and, because the game's curve above lifts
what is added to black 3.5 times, before the dark too, out of focus close to the camera, and faded
out at 24 m. It is never drawn smaller than the pixels can hold still (1.55 pixels at 1080p, 1.75 at 2160p), fainter instead. *Dust amount*
and *Dust fineness* choose how many of the same motes show, so moving a slider adds or takes away some and leaves the others where they
are; more dust is a little brighter too. By day the haze of the shafts is a little warmer than the sun, whose light is nearly white at noon, it
thins out in the last 3 m before the camera, and it is seen well against the light and hardly with it: a haze as thick from every side
was a grey film over the floor. It is a little uneven with the dust, in wisps of a few tens of cm: four samples
along the way through the beam, not one for each of the sixteen of its light.

**Places.** A window keeps its place in every picture for as long as it is there: 8 across and 8 down, 64 in all. Of a window the game
draws as a coarse or a fine model by distance, the finest one read stands. The game also lets go of a model's buffers and makes them again, and
draws the two faces of some windows by themselves, so one window can be read several times (`MergeRows`): a read that is put aside puts no
other one aside, and one always stands. Before that, three reads of a window could each give way to the next, and the lot's own opening, 0.30 m
wide for a window on a diagonal wall, gave the light from afar.

A window that comes as two meshes side by side is one opening, and what stands beside the one half counts for the other too (`JoinFrames`).

**Bays.** A bay window's glass stands about 0.4 m outside the wall it is set in. The light is cut to the panes where they are, and the walls,
the rooms and the house's own shape are asked in the wall's line instead (`WindowBars::Window::wall`, `Moved`): asked at the glass, the
bay's own box shut the sun out and none came in at all. Between the two the bay is a box with its own meshes for sides, floor and roof. A mesh
that goes through the wall's line is the bay's own, and it casts from 0.1 m inside the glass on, so the ground under a bay stays dark.
What stands within 0.15 m beside the panes, a jamb or a seat, is lit as far in as it reaches (`Edge` in the shaders,
`WindowMask::Frame`).

The glow leaves the bay's box only into the room (`UpdateReach`), and a curtain on the wall behind the bay's seat stops the light.

**Porches.** A roofed porch behind half walls or railings is a room to the game. A window between it and the house would count as one between two
rooms, which gets no light of its own. A roofed room counts as open air when two of its tile sides or more, with no wall 1.5 m high on them, lead to
where there is no roofed room (`SunWindows::AirRooms`), unless that is the upper part of a room two stories high. Its roof and its walls still cast
their shadows.

**Basements.** The lamps' occluders hold the stories from the ground up. Stories -4 to -1 are read into a list only this feature uses
(`RtLampProxy::Lot::basements`, `WithBasements`), with the holes in the ground floor over their stairs, and so are the lamps down there
(`OutdoorDelta::BasementLamps`). The walls and windows down there change no lamp's light, so they are looked at once a second (`BasementKey`).

**A window moved in Build mode.** The lot's copy is made when a room is lit, and a cut that the game closes counts as open for 2 s more
(`CutCloseHold`), because the camera closes windows with the same call as the player. Seen from this feature a moved window therefore
stayed lit in every place it had been in, for up to 4 s. Now the feature has a copy of its own (`g_proxySun`), which follows the
window ([`window_follow.h`](../../features/window_follow.h), `FollowWindows` in `rt_outdoor_lamps.cpp`): from the first post of a cut
until a second after the last, the lot's window lights are read once a frame. They stand where the window is, and the camera takes none away.
At rest they are read ten times a second (0.1 ms each), for a new window in the player's hand that was held at no wall yet.

- A closed cut with no window light in its cell is gone in that frame. A light missing from the lists counts as there for 2 frames, and
  a window that never had a light is left as the game says.
- A bay stands out from its wall, and its light with it (up to 0.9 m): it belongs to the open cut behind it that has no light of its own.
- A window held off the walls lights nothing, whether the lot tells of it or the game draws it. New glass that is no window
  counts once it stood still for 10 s. What was read of a drawn window on its way is let go as soon as it is drawn there no more
  (`WindowBars::LetGoMoved`), so one that is sold in the hand leaves nothing. With two squares and moved by one, a window's old middle is
  still in an opening: its old place goes because the new one overlaps it.
- The walls are read again only when a cut was added or taken away. The lamps' own copy, with every lamp map, and the rooms that are lit
  again for a changed opening wait until the window has not moved for 0.6 s (`WindowDragged`). The shadow pictures of the other
  windows take turns, six a frame.
- The bars of a window that was moved are read in its first frame there (`WindowBars::NextFrame(placing)`), so one picture has the plain glass.

What stands on a hidden story keeps its shadow. That is asked of the floor under it (`WindowReach::OverShown`), not of its height: beside a house on a
foundation, all that stands on the ground reaches over the floor above, and the shadow of a window that was moved away stayed.

**Edges.** Every edge is an S-curve (`SunWindows::Rim`) as wide as *Sunlight softness*, plus the sun's own width over the way from
what casts it. The shadow test looks for something in the way at 12 points, then takes 16 smoothed ones over the width that
distance gives.

**Cost.** Nothing is drawn for a window out of view (`SunWindows::BeamBox`, `GlowBox`). A shadow picture is drawn again only when the sun
turned, the lot changed or something in the window's light moved. Measured in the game (3840 x 2160, a
house with 73 known windows, by day, *Light shafts* and *Dust amount* at their defaults): 0.16 to 0.25 ms of GPU and 0.04 to 0.07 ms of
CPU a frame. With the frame rate at the screen's 165 Hz, on and off gave the same one. By night, with every lamp of that house on, the light
its windows send out took 0.68 to 0.85 ms of GPU and 0.10 to 0.16 ms of CPU a frame. It is drawn only where a window's light can reach.
The dust (3840 x 2160, `sun_rays_test`'s room, default settings, with the unevenness of the haze): 0.01 to 0.03 ms of GPU, of which the
motes 0.007 ms, 0.007 ms of CPU and 19 device calls with two windows in view; 0.11 ms, 0.03 ms and 95 calls with 40. The motes of 40
windows with the finest and the most dust take 0.20 ms. At 0% nothing is made or drawn.
Turned off and on in the game with no limit on the frame rate (the same house by day, about 6.7 ms a frame): *Soft glow* 0.13 ms a frame, *Light
shafts* with the dust 0.12 ms.

**Sun and moon.** Everything comes from the game's sky object, read every frame: the light the scene shaders use (`sky+0x7F0`), the
moon (`+0x6C0`), and whether the light in use is the sun or the moon (`+0x820` against `+0x6B0` and `+0x6C0`). Build mode's day and night,
which leave the clock at noon, are therefore right in the first frame. While no light comes in, what stands round the windows is still
noted one frame in sixteen, so a curtain drawn shut in the evening is known in the morning.

**Colour, weather and season.** The colour and strength are the sun and moon light of the style's own colour curves, already mixed by the
game for the hour, the weather and the season, times the style's sunlight scale (`sky+0x810`). So a style from
[Atmosphere](sky-and-light.md), its edits and an imported style all show in the patches. A style may paint its overcast sky brighter
than its clear one, so the share of direct sun comes from the game's five weather weights as well (`SunWindows::DirectShare`): clear 1,
partly cloudy 0.85, overcast 0.3, stormy 0.1. A style whose night has no moonlight at all keeps a cool blue for *Moonlight through
windows*.

**Camera.** The patches need the plain camera. It is the game's own, read at the first draw of the scene
([camera-and-map-view.md](../engine/camera-and-map-view.md)). Only when that read fails is it looked for in the draws: with water in view
the first of them carry a mirrored copy, so `PostScene::WantRebuiltCamera` looks further for the plain one and rebuilds it from the
mirrored one when it is missing.
The water's height it needs is learnt from the frames that have both.

**Shadow pictures.** 256 x 384 a window in one 2048 x 1920 depth texture (INTZ). Depth is metres along the sun's ray from the glass. The
walls are the lot's occluder triangles, with open tops for rooms open to the story above; those outside the glass lie at the front,
so they shut the window wherever they cover it. Walls nearer than 0.2 m to the glass are the window's own and are left out. Floors count from the
glass on, so no light goes down between a window and the edge of the floor it stands on. Objects count from 2 cm behind the glass on. The window's own meshes are left out: its
frame and bars are in its picture already.

**Roof pictures.** 64 x 96 a window: the game's sun shadow map at nine points along the sun's path. The map is taken from sampler 5 and
its matrix from vertex constants `c0` to `c2` (the one that is half of another, which drew the map). The map covers a square round
the camera, so the picture made when it covered the way best stands until the sun turns, and a new one eases in.

**Furniture and Sims.** The object, plant and skinned vertex shaders put a vertex through one matrix, world x view x projection in four
registers, with the object's own matrix in the three after them. `ObjectVs::Analyse` finds the registers in the shader's own code. The
draw is kept when the game makes it and issued again with the window's matrix in place of the camera's, posed as in this frame.
An object that would be in view and is not drawn any more is dropped. Both readers of the scene's draws run at `Priority::Early`: Night Lighting
draws furniture, curtains and glass itself and ends the chain there. A lamp's own shade does not stop the light it sends outside.

**Stairs and railings.** The game draws their steps and posts as many copies of a mesh in one draw, each copy's place and turn in the second
stream. Each copy is noted by itself (`ObjectShadows::NoteParts`), in one frame of sixteen for each mesh, from the copy of the game's buffer
that Night Lighting keeps (`LotLightBridge::ReadInstances`).

**Stories the game hides.** The light of a hidden story's window falls through a hole in its floor only when that window was drawn once and its
shape is known. What stands in its way there keeps its shadow while the story is hidden.

**Glass shaders.** `GlassForPortals` (6 vertex shaders) draws the glass of windows and doors, `GlassForObjects` (276) the glass of any
object, some doors among them. The ids are in [`features/glass_shaders.inc`](../../features/glass_shaders.inc), which
[`glass_shaders.py`](../../tools/sun_windows_test/glass_shaders.py) writes from the game's shader file. `GlassForPortals` counts anywhere;
an object with other glass, with see-through or painted panes, or with none counts only in an opening of the active lot's walls.

**Objects.** Draws with the same object matrix in one frame are one object. A curtain on the same square of wall, or a chair before it,
has the same matrix, so a mesh belongs to the window only when it reaches the plane of the glass and stays near it, or goes through it.
A mesh that stops being drawn in full view was sold, and the shape is worked out again without it, but only with the camera still or well nearer
than the mesh was drawn from before: from afar the game draws a coarser model of the window, and its shape stays.

**Shapes.** The meshes are drawn from the front into a picture of 512 x 512 samples, kept as 128 x 128 cells that hold the share left
open: one place of a 1024 x 640 texture. The picture covers the open area only. A window on a diagonal wall lies at 45 degrees in its
own model. That picture is a look straight through, but a frame is as deep as the wall, so light at a slant loses a strip along the side
it leans to. How much is read from the same meshes, for each of the four sides, for what stands inside of the glass and for what stands outside, at
five slants (`WindowMask::Result::Loss`, `SunWindows::Through`). It also makes the light the same whichever pane is read: most windows of
the game have two, 0.1 m apart, and only the one on the camera's side is drawn. Without it the patch moved by up to 0.1 m with the
camera, and a strip of light lay past the frame's own shadow. A pane that is drawn as a solid, painted mesh counts as glass when it lies on the object's own glass, or when the object is a window with
no glass at all. A solid door has no way through, and an arch with something solid in it is shut. At most eight meshes are read in
a frame; a shape takes 3 ms, 15 at worst, on a thread of its own.

**Fades.** The patches rise and fall with the sun's height and with the game's own sunrise and sunset, which move with the season
(`SunWindows::DayParts`), so nothing shows at the moment the light turns from the sun to the moon. The shafts of windows on a story the game is hiding are left out.

**Lit rooms.** The lot's lamps that are on (`OutdoorDelta::LotLamps`, `RtOutdoorLamps::OwnLotLaw`) are read every 150 ms. For each window the
lamps in its room and those it sees through arches, by lines tested against the lot's triangles, are taken together
(`SunWindows::LampSum`): the middle of their light, how far apart they are, and their strength in the game's own law. Rooms without a floor
between them, such as a stairwell or a room two stories high, are one. A quarter of the light comes back from the walls, 1.6 m inside
the window, so a window beside or behind the lamps gives light as well. Every change eases in within about 60 ms.

**Lamps' light outside.** `SunWindows::ViewFrom` looks out through the opening from the lamps' place, and `LampPS` finds for each pixel of the
outside where its line to them crosses the opening. The light falls with the square of the distance and with the angle of the surface. Its edges
are as wide as the lamps are apart, times the way behind the edge over the way before it; the window's bars melt into their mean the same way. What
stops it is in the window's shadow picture, drawn from the lamps' place: walls and floors from 0.2 m, things from 2 cm behind the opening on, and
curtains, furniture and Sims up to 0.8 m inside it. Every other opening between a room and the open counts as shut there, so light that has gone out
does not come into the next room. A window shows either the moon's light or its room's, the moon's while more than about half of it is
left. It has one shadow picture for the two, so one fades out before the other comes. The light is added in proportion to the picture
under it, so a dark lawn stays a dark lawn, and light too weak to change it by half a shade is left out. It is drawn once the
sun's patches are gone, and comes in over the first half hour of the night.

## Rejected approaches

- Drawing the patches in the middle of the scene from a private depth copy: the shared depth, the camera and the post-scene chain
  already give what they need.
- The game's sun shadow map for things inside a room: it holds the whole interior as shaded by the walls and the roof, and no furniture.
- Furniture found in the camera's depth picture: a wall or a chair between the camera and the floor counted as standing in the light, so
  the patches vanished from one side of the room and flickered with the camera.
- One shadow map of the lot round the point the camera looks at: its texels move with the camera, and its edges shimmer.
- All the windows in one shader: it does not fit in the registers of `ps_3_0`. Ten unrolled shaft samples took about 9,000
  instructions, more than a Direct3D 9 driver has to accept; a loop takes 740.
- Windows told by the shader of their frame: the game picks one of dozens by the number of lamps near, so a window lost its shape, or all of
  its light, with a lamp more or less in the room.
- A window told by its size and place alone: windows on diagonal walls, bays and wide custom windows were missed, and pictures were taken for one.
- The game's own sunbeam left under the drawn patch: two sun spots from one window, the second blurred and up to half a metre past the frame.
- A glow at the glass at night: it cannot tell a lit room from a dark one.
- A fixed beam out of each window with a lamp within 4.5 m, 25 degrees down and 8 m long: it went through walls, floors and closed foundations,
  windows farther from a lamp had none, and it lay on the ground as a grey veil.
- Light that goes out by one window and in by another: true to life, but a lit room showed patches from outside on its floor and furniture.
- One light a lamp and window: a room with six lamps drew six shapes, and cost six shadow pictures a window.
- An outline that follows the patch as its glow: it reads as a frame.

## See also

- [Validation](../validation/sun-rays.md)
- [Sun Shadows](sun-shadows.md), [Atmosphere](sky-and-light.md)
- [Light objects and rigs](../engine/light-objects-and-rigs.md)
