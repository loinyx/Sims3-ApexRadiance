# Floor Shadow Height

A game fix for floors that blinked: for one frame at a time, every floor of a lot that stands above the ground lost its sunlight. With the fix each
floor stands at its own height in the sun's shadow map in every frame. Nothing else in the picture changes.

## Status

| | |
|---|---|
| Availability | Unreleased (5.0.0) |
| Default | Always on; no menu row |
| Menu | None |
| Configuration | None |
| Source | [`features/floor_shadow_height.{h,cpp}`](../../features/floor_shadow_height.cpp) |

## The problem

Addresses are Steam 1.67.2.

- The vertex shader that draws a floor into the sun's shadow map (technique `FloorShadows`) adds the parameter
  `PlatformOffsetFactor` (`0x47130404`) to the floor's height. No other caster in the map has it.
- Only a floor's colour set-up `0x00A9D0D0` sets it: 0.1875 m (`0x01063478`) for the floor of a platform, 0 for any other. The value is
  kept at `0x01182B9C`, its handle at `[0x01182BA0]`, the parameter store at `[0x011D7530]`.
- The sun's shadow pass `0x006EC0C0` (called at `0x006F4035`) never sets it, so its floors take what the floor drawn last left there. After the
  picture itself that is almost always 0.
- While the game takes a room's reflection cube it draws one of its faces a frame, just before the shadow pass (`0x007EBBBD` ->
  `0x006EBB70`). When the last floor of that face is a platform, 0.1875 m is left. Every floor then stands that much too high
  in the shadow map and shades itself, until the next frame puts it right.

A room's cube is taken when the room comes into view, after its lamps or its daylight changed, and every few minutes. So the blinks come more
often at speed 3, but at any speed. The game does the same without Apex Radiance.

## How Apex Radiance solves it

1. At start-up two byte patterns are searched once each in the game executable, both in the floor's colour set-up. They give the store, the
   handle and the value. If one is not found once, the fix stays off and says so in the log.
2. A layer on the shadow pass's call ([`framework/call_chain.h`](../../framework/call_chain.h)) puts the parameter to 0 before each pass, the
   way the game's own set-up does. It is the innermost layer, inside
   [Skip what's out of view](performance/skip-out-of-view.md).

## Settings

None.

## Compatibility and interactions

- [Shadows](sun-shadows.md) changes the size, reach and softness of the same map; the fix does not depend on it.
- [Window Sunlight](sun-rays.md) reads the same map for what stands outside a window.

## Limitations

- In winter the snow along a floor's edge (`0x00A79080`) sets the same parameter. Whether it can do so inside the shadow pass is not known.
- EA app 1.69: patterns not checked yet; a build where one is not found once keeps the fix off and logs it.

## Technical reference

- Log: `[FloorShadowHeight] On: ...`; `[FloorShadowHeight] The floors' shadows were 0.1875 m too high in this frame: put right` (first four).
- Installed in `InitBody` after the floor draw guard (`apex_main.cpp`).

## See also

- [Validation](../validation/floor-shadow-height.md)
- [Floor draw guard](floor-draw-guard.md)
