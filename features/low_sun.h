#pragma once
// Sun Shadows' twilight light (sun_shadows.cpp HoldLowSun; tools/low_sun_test/check.cpp checks it).
// - Floor. Between the game's dawn and dusk edges the game holds its light about 0.7 degrees above the horizon while the sun
//   is down, so N.L on the ground is ~0 and no shadow shows. The light is raised to at least kFloorDeg, its azimuth and w kept.
// - Handover. At each edge the game's sky (0x00C15062) switches from its day branch to its night one: the light's azimuth,
//   the Darkness / Night shadows pair and the moon's colour and height all change at once. Hand gives one envelope from the
//   game's own edges (read every frame, so Seasons' sunrise / sunset move it): the light colour fades to 0 over kFadeHours
//   and is exactly 0 within kEdgeBand of the edge, where everything flips. Full day and full night: share 1, darkMix 0 / 1,
//   and the floor keeps the colour's weight (HandWeight), so they are the floor without the handover.
// - When Hand fails (odd edges, a stale hour, the switch off) the floor is weighted by the game's colour (FloorWeight) as
//   before, so where the colour is ~0 (the flip) the direction is the game's.
// - Lengthen (Shadow length, day branch only). The light's height tangent is divided by s, so ground shadows are s times the
//   game's (or a mod's SkyCommon skew and minimum); the floor then runs on the result.
#include <algorithm>
#include <cmath>

namespace LowSun {

inline constexpr float kFloorDeg = 12.0f;
inline constexpr float kFullLum = 0.05f; // the game's colour luminance from which the floor is whole
inline constexpr float kFadeHours = 0.25f; // the light's fade on each side of an edge
inline constexpr float kEdgeBand = 0.02f;  // the light is 0 this close to an edge (the flip happens inside)

inline float Lum(const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }
inline float FloorWeight(float lum) { return std::clamp(lum / kFullLum, 0.0f, 1.0f); }
// With the handover: the colour's weight where the light is whole (share 1, as without it), whole at the flip (share 0)
inline float HandWeight(float lum, float share) { return std::max(FloorWeight(lum), 1.0f - share); }
inline float ElevationDeg(const float d[3]) { return std::atan2(d[1], std::sqrt(d[0] * d[0] + d[2] * d[2])) * 57.2957795f; }

inline float Smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Handover {
    float share = 1.0f;   // the light colour's factor: 1 away from the edges, 0 at them
    bool night = false;   // the game's branch
    float darkMix = 0.0f; // Darkness (0) to Night shadows (1), 0.5 at the edge
};

// hour: the game's clock (the value its branch test read); dawn / dusk: the edges that test compares it with; nightBranch:
// the branch the game took. False when the inputs are odd or disagree with the branch (the game's stale-hour path).
inline bool Hand(float hour, float dawn, float dusk, bool nightBranch, Handover& o) {
    if (!std::isfinite(hour) || !std::isfinite(dawn) || !std::isfinite(dusk) || hour < 0.0f || hour > 24.0f) return false;
    // an edge outside the clock is never crossed: the game flips at midnight there, the same point as 0 or 24
    dawn = std::clamp(dawn, 0.0f, 24.0f), dusk = std::clamp(dusk, 0.0f, 24.0f);
    constexpr float kMin = 2.0f * (kEdgeBand + kFadeHours);
    if (!(dusk - dawn > kMin && dusk - dawn < 24.0f - kMin)) return false;
    const bool day = dawn <= hour && hour <= dusk;
    if (day == nightBranch) return false;
    const auto wrap = [](float x) { return x < 0.0f ? x + 24.0f : x; }; // x in (-24, 24)
    const float dist = day ? std::min(hour - dawn, dusk - hour) : std::min(wrap(hour - dusk), wrap(dawn - hour));
    o.share = Smooth(kEdgeBand, kEdgeBand + kFadeHours, dist);
    o.night = !day;
    o.darkMix = Smooth(-kEdgeBand, kEdgeBand, day ? -dist : dist);
    return true;
}

// d: the light direction (x, y up, z, w). False (out untouched) when it is already at or above the floor, the weight is 0
// or it has no horizontal part.
inline bool Floor(const float d[4], float weight, float out[4]) {
    if (!std::isfinite(d[0]) || !std::isfinite(d[1]) || !std::isfinite(d[2]) || !(weight > 0.0f)) return false;
    const float h = std::sqrt(d[0] * d[0] + d[2] * d[2]);
    if (!(h > 1e-4f)) return false;
    const float e = std::atan2(d[1], h), f = kFloorDeg * 0.0174532925f;
    if (e >= f) return false;
    const float t = e + std::min(weight, 1.0f) * (f - e), k = std::cos(t) / h;
    out[0] = d[0] * k, out[1] = std::sin(t), out[2] = d[2] * k, out[3] = d[3];
    return true;
}

// Shadow length: the light's height tangent divided by s, so ground shadows are s times the game's; azimuth and w kept,
// unit length. False (out untouched) for s <= 1, odd input, a light at or below the horizon or no horizontal part.
inline bool Lengthen(const float d[4], float s, float out[4]) {
    if (!(s > 1.0f) || !std::isfinite(s) || !std::isfinite(d[0]) || !std::isfinite(d[1]) || !std::isfinite(d[2]) || !(d[1] > 0.0f)) return false;
    const float h = std::sqrt(d[0] * d[0] + d[2] * d[2]);
    if (!(h > 1e-4f)) return false;
    const float y = d[1] / s, n = std::sqrt(h * h + y * y);
    out[0] = d[0] / n, out[1] = y / n, out[2] = d[2] / n, out[3] = d[3];
    return true;
}

} // namespace LowSun
