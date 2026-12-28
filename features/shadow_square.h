#pragma once
// Where the sun's shadow square looks (sun_shadows.cpp LookAtInTexels; tools/shadow_square_test/check.cpp checks it). The
// game moves its centre with the camera, a metre or more at a time, by an amount that is no whole number of the map's
// texels, so every step laid the texels over the world anew and the edges of all shadows changed a little. Here a step
// goes from the last centre used by the nearest whole texels across and up, so the texels stay where they were in the
// world. While the centre asked for stays the same nothing moves: the sun turns the square round it as the game does
// (counting texels from the world's origin instead would shift them with every small turn of the sun).
#include <cmath>
#include <cstring>

namespace ShadowSquare {

inline constexpr float kJump = 100.0f; // m: past this a new centre is taken as it comes (another place)

struct State {
    float asked[3] = {}, used[3] = {};
    bool held = false;
};

// Moves eye and centre together by less than a texel. False: both are left as the game had them
inline bool Place(float* eye, const float* up, float* centre, float texel, State& s) {
    float dir[3], right[3], over[3], a[3], d2 = 0.0f, l2 = 0.0f, far2 = 0.0f;
    for (int i = 0; i < 3; ++i) dir[i] = centre[i] - eye[i], d2 += dir[i] * dir[i], a[i] = centre[i] - s.used[i], far2 += a[i] * a[i];
    const bool finite = std::isfinite(d2) && std::isfinite(far2);
    if (!finite || !(d2 > 1e-6f) || !(texel > 1e-4f) || !(texel < 10.0f)) return s.held = false;
    const float dl = std::sqrt(d2);
    for (float& v : dir) v /= dl;
    for (int i = 0; i < 3; ++i) right[i] = dir[(i + 1) % 3] * up[(i + 2) % 3] - dir[(i + 2) % 3] * up[(i + 1) % 3], l2 += right[i] * right[i];
    if (!(l2 > 1e-6f)) return s.held = false; // the light straight along up: the game picks the axes itself
    const float l = std::sqrt(l2);
    for (float& v : right) v /= l;
    for (int i = 0; i < 3; ++i) over[i] = right[(i + 1) % 3] * dir[(i + 2) % 3] - right[(i + 2) % 3] * dir[(i + 1) % 3];
    if (!s.held || far2 > kJump * kJump) {
        std::memcpy(s.asked, centre, sizeof s.asked), std::memcpy(s.used, centre, sizeof s.used);
        s.held = true;
        return false;
    }
    if (std::memcmp(s.asked, centre, sizeof s.asked) != 0) {
        const auto along = [&](const float* axis) { return a[0] * axis[0] + a[1] * axis[1] + a[2] * axis[2]; };
        const float x = std::round(along(right) / texel) * texel, y = std::round(along(over) / texel) * texel, z = along(dir);
        std::memcpy(s.asked, centre, sizeof s.asked);
        for (int i = 0; i < 3; ++i) s.used[i] += right[i] * x + over[i] * y + dir[i] * z;
    }
    for (int i = 0; i < 3; ++i) eye[i] += s.used[i] - centre[i], centre[i] = s.used[i];
    return true;
}

} // namespace ShadowSquare
