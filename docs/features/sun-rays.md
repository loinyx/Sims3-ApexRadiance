# Window Sunlight

By day the sun shines in through windows and glass doors: bright patches with the shape of the panes land on floors, walls,
furniture and Sims, in the sun's own colour, and move as the day goes by. Light shafts in the air, a soft glow, moonlight and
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

By day the game lights a room through a window with a soft light that has no shape: no pane bars, no patch on the floor, no
shadow of a chair or a Sim. It comes from window light objects (types 7 and 8,
[light-objects-and-rigs.md](../engine/light-objects-and-rigs.md)) that follow the sky, not the sun's path into the house. The
game's sun shadow map has no holes at windows, so it cannot show where the sun enters.

## How Apex Radiance solves it

1. **Openings.** The game gives every pane of a window, door or curtain wall a rectangular window light with the pane's size and
   axes. They are read with the lot's walls (`LevelLightShare::ExportLotProxy`) and become quads in the world
   ([`features/sun_windows.h`](../../features/sun_windows.h)). A lot without any sized pane uses the openings of its story grids.
2. **Glass and bars.** Each window's own mesh, read once when the game first draws it, gives the glass and its bars as a small
   picture ([`features/window_bars.h`](../../features/window_bars.h), [`features/window_mask.h`](../../features/window_mask.h)).
   Glass doors and blinds are read the same way.
3. **What stops the sun.** The lot's walls, roofs and floors are drawn as depth from the sun
   ([`features/sun_map.h`](../../features/sun_map.h)), again only when the sun or the lot changes. Roofs and overhangs also use
   the game's own sun shadow map. Furniture and Sims are drawn as depth from the sun in the same frame
   ([`features/object_shadows.h`](../../features/object_shadows.h)), and small things near a surface come from the camera's depth
   picture.
4. **Drawing.** After the scene and before the interface, each pixel's place in the world is rebuilt from the shared depth. Its
   ray toward the sun is tested against each opening, and the picture is multiplied by one plus the patch, so textures and
   colours keep their detail.
5. **Night.** The same pass draws the moon's light in rooms without a lit lamp, and once per lit window a light thrown out onto
   the ground.

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Sunlight brightness | `intensity` | float | 1.2 | 0 to 6 | Brightness of the patches; 1 (100%) is the sun's own light. The colour follows the sun's height |
| Sunlight length | `patchLength` | float | 0 | 0 to 1 | Lowers the sun's angle so the patches reach further across the floor; 0 is the real angle. The moon keeps its own |
| Light shafts | `lightShafts` | float | 0 | 0 to 1 | Light in the air from each window to its patch; 0 is off |
| Soft glow | `softGlow` | float | 0 | 0 to 1 | A glow around the patches; 0 is off |
| Moonlight through windows | `moonlight` | float | 0 | 0 to 1 | The moon's patches in rooms without a lit lamp; 0 is off |
| Lamp light outside | `lampsOutside` | float | 0 | 0 to 1 | Lit rooms throw their windows' shapes on the ground and walls outside; 0 is off |
| Sunlight softness (Advanced) | `softEdge` | float | 0.05 | 0.01 to 0.3 m | Softness of the patches' edges |
| Sunlight reach (Advanced) | `reach` | float | 6 | 1 to 20 m | How far from its window a patch can land |
| Game's window light (Advanced) | `windowGlow` | float | 1 | 0 to 1 | The share of the game's own window light the rooms keep. The rooms are worked out again once the value rests |
| Walls block the sun (Advanced) | `blockByWalls` | bool | true | | Walls, roofs, floors, furniture and Sims stop the sun |
| Dust amount (Advanced) | `dustAmount` | float | 0.8 | 0 to 1 | How much drifting dust thickens and thins the shafts |
| Dust speed (Advanced) | `dustSpeed` | float | 1 | 0 to 4 | How fast the dust drifts |
| Dust fineness (Advanced) | `dustFineness` | float | 1.6 | 0.4 to 4 | How fine the dust is; the menu shows 1.6 as 100% |
| Sway amount (Advanced) | `swayAmount` | float | 1 | 0 to 4 | How far the shafts wander; 0 keeps them still |
| Sway speed (Advanced) | `swaySpeed` | float | 1 | 0 to 4 | How fast they wander |
| Glow width (Advanced) | `glowSoftness` | float | 0.5 | 0 to 1 | From tight around a patch to wide |
| Glow stretch (Advanced) | `glowStretch` | float | 1.5 | 1 to 4 | How long the glow gets along the sun's path; 1 is round |
| Glow warmth (Advanced) | `glowWarmth` | float | 0.6 | 0 to 1 | From the sun's own colour to gold. The moon's glow stays cool |

The settings travel in the Lighting part of a preset. *Light shafts* and *Soft glow* also take the moon's light. The night settings
work with *Sunlight brightness* at 0%.

## Compatibility and interactions

- Needs [Lighting](night-lighting/README.md) with *Lamp updates* on Instant (GPU): the openings and the walls come from the lot
  geometry it keeps for lamp shadows. The page says what is missing and offers the switch.
- Needs the scene's depth, so the game's own Edge Smoothing must be off.
- Runs after [Ambient Occlusion](ambient-occlusion.md) and before [Edge Smoothing](edge-smoothing.md) and
  [Depth Blur](depth-blur.md) (`PostScene::kSunRays`).
- Off, no hook is registered, the lot is read as before and the rooms keep the game's window light.

## Limitations

- 40 windows at most: the ones drawn lately first, then the nearest to the camera. The walls that stop the sun are the active lot's
  only, so a window of a house next door that takes a place has none.
- 256 windows are remembered. Past that, the ones of other lots not drawn lately leave the list; the active lot's stay.
- A window whose mesh has not been drawn yet, or is not recognised, gives a plain patch without bars.
- Round windows and skylights give no light of their own.
- Ground outside the lot's own walls and floors counts as sunlit; the shadows of trees do not reach the patches.
- *Lamp light outside* is not stopped by objects or walls.
- Small things near a surface shade it only while the camera sees them.
- The shader pairs, sizes and sky fields it reads are known for the Steam 1.67.2 game only.

## Technical reference

**Passes.** One `ps_3_0` patch pass with blend `dst x patch + dst`, then the same patch added at 12 % so a dark floor shows it.
The furniture test against the camera's depth is a pass of its own, written before it. Light shafts are one quad per opening,
ten jittered samples per pixel inside the beam. All device state the passes touch is saved and put back (`SavedState`). The passes
write colour only: the scene's alpha is the game's bloom mask ([shaders.md](../engine/shaders.md)).

**Cost.** A pass covers only the part of the screen its beams can reach (`SunWindows::BeamBox`): nothing is drawn for a window out
of view. The glow spreads past the beams, so with *Soft glow* on the patch pass covers the whole screen. Furniture and Sims are
drawn a second time only while *Walls block the sun* is on and the sun's or the moon's patches are in view, and for up to 60 frames
after (with *Soft glow* on they always count as in view). The GPU time is measured
(`GpuCostMs`); no figure from the game is recorded yet.

**Sun.** The direction is the one the game's scene shaders light with (pixel constant `c1` of the passes that set `c0` as the sun
colour), taken within about 6 degrees of the sky object's bearing (`sky+0x6B0`), which is the fallback, or within about 25 degrees
of the direction already held: at sunset the sky object turns to the moon first. The colour comes from the sun's height. At night the
direction is the sky object's, because the game's own night light stands almost straight overhead.

**Camera.** The patches need the plain camera. With water in view the first draws of the scene carry a mirrored copy, so
`PostScene::WantRebuiltCamera` looks further for the plain one and rebuilds it from the mirrored one when it is missing.
The water's height it needs is learnt from the frames that have both.

**Walls.** A 2048 x 2048 depth map from the sun of the occluder triangles, with open tops for rooms open to the story above. The
game's sun shadow map is taken from sampler 5 and its matrix from vertex constants `c0` to `c2` of the shadow-receiving draws.

**Furniture and Sims.** The draws of the known object, plant and skinned vertex shaders are issued a second time into a
2048 x 2048 depth map, a box 20 m wide and 40 m deep around the point the camera looks at.

**Window meshes.** A window is a thin plate drawn by vertex shader `c3f2eb1c`, with its sill 0.3 to 1.6 m up; its triangles are
drawn into a 64 x 128 picture, one slot of a 512 x 640 texture. At most six meshes are read in a frame.

**Fades.** The patches rise and fall with the sun's height, the clock and the night level. Only the rise is limited per game hour,
because the night level drops within seconds in the morning. The shafts of windows on a story the game is hiding are left out.

**Lit rooms.** An indoor lamp that is on within 4.5 m of a window makes it lit, and the side it stands on is the room's side
(`OutdoorDelta::LotLamps`, `RtOutdoorLamps::OwnLotLaw`, read twice a second).

## Rejected approaches

- Drawing the patches in the middle of the scene from a private depth copy: the shared depth, the camera and the post-scene chain
  already give what they need.
- The game's sun shadow map for things inside a room: it holds the whole interior as shaded by the walls and the roof.
- A glow at the glass at night: it cannot tell a lit room from a dark one.
- An outline that follows the patch as its glow: it reads as a frame.

## See also

- [Validation](../validation/sun-rays.md)
- [Sun Shadows](sun-shadows.md), [Atmosphere](sky-and-light.md)
- [Light objects and rigs](../engine/light-objects-and-rigs.md)
