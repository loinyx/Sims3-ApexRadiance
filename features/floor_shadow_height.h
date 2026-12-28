#pragma once
// Game fix: the floors of a lot no longer lose the sun for one frame (docs/features/floor-shadow-height.md).
//
// The vertex shader that draws a floor into the sun's shadow map (technique FloorShadows) adds the parameter
// PlatformOffsetFactor (0x47130404) to its height; no other caster has it. Only a floor's colour draw sets it
// (0x00A9D0D0, Steam 1.67.2): 0.1875 m for the floor of a platform, 0 for any other. The shadow pass 0x006EC0C0 never
// does, so its floors take what the floor drawn last left there. While the game takes a reflection cube, one face a
// frame just before the shadow pass, that can be a platform: every floor then stands 0.1875 m too high in the shadow
// map and shades itself, for that one frame.
//
// The fix puts the parameter to 0, as the game does it, before each sun shadow pass (a layer of call_chain.h, inside
// "Skip what's out of view"). Always on, no menu row. Found by byte patterns; any not found once: off, logged.
namespace FloorShadowHeight {

// After GameAddr::Resolve (game code readable). Once per process; logs the result.
void Install();

} // namespace FloorShadowHeight
