# Skip What's Out of View

Before every picture the game draws a map of the sun's shadows and, near water, the whole world a second time for the
reflection. Both were drawn without asking what the picture shows: the shadows of things that stand behind the camera,
and a reflection for sea that lies under dry land. Skip What's Out of View draws only what can show in the picture.
Nothing on screen changes.

## Status

| | |
|---|---|
| Availability | In development (5.0.0) |
| Default | On |
| Menu | Game > Performance > Game and scripts > *Skip what's out of view* |
| Configuration | `[patches.UnseenDraws]` in `ApexRadiance.toml` |
| Source | [`features/unseen_draws.{h,cpp}`](../../../features/unseen_draws.cpp), [`features/unseen_math.h`](../../../features/unseen_math.h), [`patches/performance_patches.cpp`](../../../patches/performance_patches.cpp) (`UnseenDrawsPatch`) |

## The problem

The frame function 0x006F3F90 (`esi` = the render manager, `[0x011D1860]`) runs these passes before the scene:

| Call | Pass | What it draws |
|---|---|---|
| 0x006F4035 | 0x006EC0C0, the sun's shadow map | Everything inside the map's square, which lies around what the camera looks at |
| 0x006F403C | 0x006EC840, the cover map | (left alone) |
| 0x006F4043 | 0x006F1390, the water's reflection | The world again, upside down, whenever a tile of the sea is in the frame's list |

- The square of the shadow map (30 m a side close up, more from farther away and with a longer Shadow reach) holds much
  that throws its shadow away from the view.
- The sea is made of large tiles that go on under the land. In Sunset Valley a tile is in the list nearly everywhere in
  town, so the reflection was drawn in every frame with no water in sight. The pass takes 0.7 to 1.7 ms.

## How Apex Radiance solves it

**Shadows.** For the length of the shadow pass, the two lists it reads (objects at +0x150 and trees at +0x120 of the
sun's list) are copies without the things whose shadow cannot reach the picture:

1. The view's four sides and near end are taken from the camera's matrix, the light's direction from the shadow map's.
2. The view is pulled out towards the sun without end: its walls are the view's own ones that the light leaves by, and
   between every wall the light leaves by and every one it comes in by, the plane through their edge along the light. A
   shadow only moves along the light, so what is wholly outside one of these walls never throws a shadow into the view.
3. A thing is kept when its ball (radius plus a tenth, plus 0.5 m, plus 2 % of the map's side for the soft edges)
   touches that space. The same is done for the reflection's camera when the reflection is drawn.
4. [Window Sunlight](../sun-rays.md) looks from each window towards the sun or the moon, 12.5 m along: what touches one
   of those ways is kept too, for every window of the lot.
5. Kept without a test: what the game itself never tests (drawable +0x40, bits 0 and 2), and at least four things.

**Reflection.** The pass is left out when the frame's list of water (+0x90) holds no pool and no wet cell of a sea tile
that is in view, waves of 3 m counted in. That is the path the game takes with reflections off in its options.

A frame is drawn as the game does it when it has a mirror in it, is a thumbnail or a photo, or when a field does not
read as expected. If the light's matrix ever changed inside its own pass, the feature stands down for the session.

**The camera.** Other effects took the camera from the draws of the reflection, whose mirrored copy is turned back. With
the reflection gone they read it from the game instead (`[0x011D1860]+0x24`, matrix +0x130, checked against the eye at
+0x60), with this switch on or off ([`post_scene.cpp`](../../../features/post_scene.cpp)).

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Skip what's out of view | `[patches.UnseenDraws] enabled` | bool | on | | Leaves out shadows and reflections that cannot show. A missing key reads as on |

The row is part of Home's Performance switch and of the Performance part of presets.

## Compatibility and interactions

- **Shadows (World > Shadows):** works with every size and reach of the map; the longer the reach, the more is saved.
- **Window Sunlight:** its way to the light is kept as above. A window's first look at the shadow map is repeated in the
  next frame, as the first map may have been drawn before the window was known.
- **The game's `shaders` command line switch:** at `2_a` or `2_0` the pools are in another list and still reflect; the
  reflection is then always drawn (render manager +0x280 = 2).
- **Game build:** both calls and the sea's class are found by signature (group `UnseenDraws`).

## Limitations

- Views from far above, where the picture shows most of the map, save little on shadows.
- The gain depends on the place; see [validation](../../validation/performance-skip-out-of-view.md).

## Technical reference

- Call sites `SunPass` and `WaterPass` of [`call_chain.h`](../../../framework/call_chain.h), layer `UnseenDraws`.
- Render manager: camera +0x24, sun camera +0x2C, reflection camera +0x30 (matrix at +0x130 of each), camera list +0x10,
  sun list +0x14, shadows on +0x28E, reflections +0x294, shader tier +0x280, world pass +0x262, picture +0x194, no world
  +0x270, draw mask +0x2C4 (a thumbnail takes out bit 0x00200000).
- List entries are 8 bytes, the first dword a record `{drawable, sub item, .., +0x10 ball x y z r}`.
- Sea tile (class 0x01073A38): height +0x21C, rectangle +0x220, whole-tile flag +0x240, mesh +0x2EC0 (index count, cells
  at +0x5C, 0x28 bytes each: rectangle, +0x10 end cell, +0x12 dry).
- Log: `[UnseenDraws] On: ...`, and after a minute in a world `[UnseenDraws] The first minute of this world: 271 of 282
  shadow casters drawn a frame, the water's reflection left out in 5042 of 5042 frames`.

## Rejected approaches

- **Keeping the last frame's shadow map:** the map moves with the camera and Sims, trees and cars move in it.
- **Leaving out small things:** a chair leg's shadow is seen from close by.
- **Drawing window pictures only when something changed:** what changes is known only after the draws were looked at.
- **No shadow map at night:** the moon's shadows and the light from windows need it.
- **Comparing the camera with the draws' own:** few shaders of the scene use c40..c43, so most draws carry the matrix some
  earlier pass or frame left there; the comparison gave up the right camera for an old one.

## See also

- [Performance overview](README.md)
- [Validation](../../validation/performance-skip-out-of-view.md)
- [History](../../history/performance-skip-out-of-view.md)
