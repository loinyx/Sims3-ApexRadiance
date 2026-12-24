#pragma once
// Skip what is out of view (Apex Radiance, feature "UnseenDraws"; Performance page; docs/features/performance/skip-out-of-view.md).
//
// Two of the passes the game draws before every picture work for places the picture does not show:
//   - the sun's shadow map (0x006EC0C0, called at 0x006F4035 of the frame function 0x006F3F90) draws everything inside the map's square, also what
//     stands behind the camera and throws its shadow away from the view;
//   - the water's reflection (0x006F1390, called at 0x006F4043) draws the world a second time, upside down, as soon as a tile of the sea is in the list
//     of the frame, also when that tile lies wholly under dry land.
// Both calls go through this module. For the shadow map the two lists the pass reads (objects and trees) are swapped, for the length of the call, for
// copies without the things whose shadow cannot reach the view, a window's way to the sun or the reflection's own view. The reflection is left out only
// when no drawn cell of the sea and no pool is in view. Whatever cannot be read, and any frame with a mirror or a thumbnail in it, is drawn as the game does.
#include <string>

namespace UnseenDraws {

bool Start(std::string* error);
void Stop();
bool Running();
std::string StatusText();

} // namespace UnseenDraws
