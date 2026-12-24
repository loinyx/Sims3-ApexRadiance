#pragma once
// What the rooms keep of the game's own window light once Window Sunlight draws the sun through the window itself.
// The game's window light is two lights: the sky's, soft and strongest near the window, and a sunbeam of its own, blurred over a metre
// and a half. That beam under the drawn sunlight was a second sun patch round the first, so it goes. What it fell on gave light back to
// the room, and that part stays: the sky's light grows by a share of the sun's.
#include <algorithm>

namespace WindowLight {

// The share of the sun on the glass that comes back into the room. In the game, a small room with one window: at 0 the room is as light
// as the game has it with the patch in it, at 1 the floor beside the patch is brighter than the ground in the sun outside
constexpr float kBounce = 0.35f;

// What comes back, as a share of the sun's colour. gone: how much of the game's beam is out (0 to 1); facing: the cosine between the sun
// and the window's own direction (the game's beam fades out from a third down to none at a grazing sun, and so does this)
inline float Back(float gone, float facing) { return kBounce * gone * facing * std::clamp(3.0f * facing - 1.0f, 0.0f, 1.0f); }

// One channel of the sky's light: how many times over it is for that
inline float Grow(float back, float sun, float sky) { return 1.0f + (sky > 0.01f ? back * std::max(sun, 0.0f) / sky : 0.0f); }

} // namespace WindowLight
