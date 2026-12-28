#pragma once
// The game around the Atmosphere pages (fixture.cpp): the features, their settings and a small fake world in memory
namespace Fixture {
// Creates the features compiled in (Atmosphere, Sun Shadows, Night Lights) and the fake world; false on a failure
bool Start();
// 0 default: every setting at its default, Atmosphere and Night Lights on, a world loaded (14:00, Seasons installed)
// 1 changed: a built-in style with a few edits and Sun Shadows changed from its defaults
// 2 off: as changed, Atmosphere turned off
// 3 no world: as changed, no world loaded (the main menu)
// 4 style: as changed on a style that brings its own lamps, with a single lamp edited before (Lamps only)
// sparse: the water's colour in Clear also edited down to a few points through the day (By hour and weather's few points)
void SetState(int state, bool sparse = false);
}
