#pragma once
// The colour picker's arithmetic (ApexUi::ColorField, ui/widgets.cpp), without ImGui so tools/sky_light_test checks it.
// A colour is split into a hue (0..1 around the circle), a strength (0 = white, 1 = the pure hue) and its brightest
// channel m: rgb = Chroma(hue, strength) x m. Part of Apex Radiance.
#include <algorithm>
#include <cmath>

namespace ApexUi::ColorMath {

inline float Luma(const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; } // Rec.709, as the engine

// The pure hue h (0..1: red, yellow, green, cyan, blue, magenta, red), brightest channel 1
inline void Hue(float h, float out[3]) {
    h = (h - std::floor(h)) * 6.0f;
    for (int c = 0; c < 3; c++) {
        const float k = std::fmod(5.0f - 2.0f * static_cast<float>(c) + h, 6.0f); // r: 5, g: 3, b: 1 (HSV to RGB)
        out[c] = 1.0f - std::clamp(std::min(k, 4.0f - k), 0.0f, 1.0f);
    }
}

// White mixed toward the hue by s: brightest channel 1, smallest 1 - s
inline void Chroma(float h, float s, float out[3]) {
    Hue(h, out);
    for (int c = 0; c < 3; c++) out[c] = 1.0f - s + s * out[c];
}

// rgb -> hue, strength, brightest channel. Hue stays as given where it has none (grey, black); strength stays where the
// colour is black.
inline void Split(const float rgb[3], float& h, float& s, float& m) {
    m = std::max({rgb[0], rgb[1], rgb[2], 0.0f});
    if (m <= 1e-6f) return;
    const float lo = std::max(std::min({rgb[0], rgb[1], rgb[2]}), 0.0f), d = m - lo;
    s = d / m;
    if (d <= 1e-6f) return;
    float x;
    if (m == rgb[0]) x = std::fmod((rgb[1] - rgb[2]) / d + 6.0f, 6.0f);
    else if (m == rgb[1]) x = (rgb[2] - rgb[0]) / d + 2.0f;
    else x = (rgb[0] - rgb[1]) / d + 4.0f;
    h = x / 6.0f;
}

// Light tint divides the pick by its luma and caps each channel at `cap`: the strongest strength of hue h that stays
// under the cap (luma(Chroma) >= 1 / cap)
inline float TintMaxStrength(float h, float cap) {
    float c[3];
    Hue(h, c);
    const float need = 1.0f - 1.0f / cap, room = 1.0f - Luma(c); // luma(Chroma(h, s)) = 1 - s x room
    return room <= need ? 1.0f : std::clamp(need / room, 0.0f, 1.0f);
}

} // namespace ApexUi::ColorMath
