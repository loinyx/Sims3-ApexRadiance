#pragma once
// Sun Shadows' soft-edge disc radius and the wall widening (sun_shadows.cpp UploadDisc; tools/low_sun_test/check.cpp checks it).
#include <algorithm>

namespace SoftDisc {

// Softness 1: a disc radius of 0.2 m on the ground (8 texels of a 2048 map over the game's usual 50 m square), at most
// 10 texels of the map, counted on one of 2048 when it is larger: in its own texels an 8192 map ended Softness at 44%
inline constexpr float kMaxRadiusMetres = 0.2f, kMaxRadiusTexels = 10.0f, kCapSize = 2048.0f;
// Map view (a square of about 280 m): 0.2 m is under a texel there, so the radius has a floor of 0.0025 of the square
// (5 texels of a 2048 map, about 2 screen pixels at 1080p); Reach far / very far squares can reach it in live mode too
inline constexpr float kMinRadiusUv = 0.0025f;
// Walls: the ground takes the game's own kernel (2x2 or 7 fetches about a texel apart) and its baked tree shadow on top of
// the disc, single-fetch walls get neither; a wall's disc is at least kWallGround times the ground's (and the kernel's
// texel), its widest kWallMaxTexels: 12 taps per pixel and the 2x2 quad's mean of three pixels (36 turned taps) keep the
// taps about 3.5 texels apart there; never narrower than the ground's disc, never over 3 times it
inline constexpr float kGameKernelTexels = 1.0f, kWallGround = 2.0f, kWallMaxTexels = 12.0f, kWallMaxFactor = 3.0f;

// The disc's radius in uv for a softness, the square's side in metres (0: not read), the map's size in texels and Reach's
// texel cap factor
inline float RadiusUv(float soft, float side, float size, float capScale) {
    float r = side > 1.0f ? soft * kMaxRadiusMetres / side : soft * 8.0f / 2048.0f;
    if (side > 1.0f) r = std::max(r, soft * kMinRadiusUv);
    if (size >= 256.0f) r = std::min(r, kMaxRadiusTexels * capScale / std::min(size, kCapSize));
    return r;
}

// The wall's factors from the radius actually used (c222.x cap, c222.y g; the shader takes min(stretch * g, cap)).
// r = 0 (Softness 0): 1 and 1, the game's edge.
struct Wall { float cap = 1.0f, g = 1.0f; };
inline Wall WallWiden(float r, float size) {
    if (!(r > 0.0f)) return {};
    const float texel = 1.0f / std::max(size, 256.0f);
    Wall w;
    w.cap = std::clamp(kWallMaxTexels * texel / r, 1.0f, kWallMaxFactor);
    w.g = std::min(std::max(kWallGround, (r + kGameKernelTexels * texel) / r), w.cap);
    return w;
}

} // namespace SoftDisc
