#pragma once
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
void ForgetGameShadow(); // render thread: the game is about to rebuild its shadow map (SunShadows)

} // namespace SunRays
