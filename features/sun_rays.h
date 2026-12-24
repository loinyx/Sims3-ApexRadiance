#pragma once
#include "unseen_math.h"
#include <string>
// Sun Rays, "Window Sunlight" in the menu: the sun, the moon and the lamps through windows and glass doors
// (patches/sun_rays_patch.cpp, docs/features/sun-rays.md).

namespace SunRays {

inline constexpr const char* kName = "SunRays";

// What the last frame of the game's world gave, for the menu
enum class State {
    Waiting,   // off, in a menu, or the lot's walls are not read yet
    NoSky,     // the game's sun could not be read
    NoWindows, // the lot has no window or glass door
    Failed,    // the graphics card did not take the shader
    Night,     // nothing to show until dawn (moonlight and lamp light at 0%)
    Shown,
};
State Now();
void DrawGroup(int group); // the rows of one card of the page: 0 by day, 1 at night, 2 the light shafts and the glow
// What Window Sunlight reads of the game's shadow map beside the picture: each window's way to its light (its roof picture), in view or not. UnseenDraws
// keeps what casts there. Render thread
struct ShadowNeeds {
    static constexpr int kMost = 256;
    UnseenMath::Shaft windows[kMost];
    int count = 0;                 // 0: none, nothing is read outside the picture
    UnseenMath::Shaft all;         // a ball round every one of them
    double toSun[3] = {0, 0, 0};   // 0: not drawn yet
    double length = 0;             // m along it
};
void WindowsNeed(ShadowNeeds& out);
void ForgetGameShadow(); // render thread: the game is about to rebuild its shadow map (SunShadows)

// The Lighting snapshot's section: the light the windows take now, and every window with where it was read, its size and its slot. Render thread.
std::string DiagText();
} // namespace SunRays
