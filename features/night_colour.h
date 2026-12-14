#pragma once
// Night color (Lighting > Overview): takes the blue out of the game's night light without making it brighter or darker.
// Neutral() pulls a bluish colour toward its own luma (Rec. 709, as unlit_rooms.cpp); warm and neutral colours are never
// touched, and the pull fades in smoothly with how far blue leads (no step at any hue). keep 1 is the game's colour bit
// for bit, 0 is grey of the same luma; w is the night weight (0 by day and in photos).
#include <algorithm>

namespace NightColour {
inline float Luma(const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

inline void Neutral(float* c, float keep, float w) {
    if (!(keep < 1.0f) || !(w > 0.0f) || !(c[2] > 1e-4f) || !(c[0] >= 0.0f) || !(c[1] >= 0.0f)) return; // negative or NaN: left alone
    const float lead = (c[2] - std::max(c[0], c[1])) / c[2]; // how far blue leads, 0..1
    if (!(lead > 0.0f)) return;
    const float t = std::min(lead * 10.0f, 1.0f);             // full pull once blue leads by 10 % (the sea's moon glint 15 %)
    const float blueness = t * t * (3.0f - 2.0f * t);
    const float s = 1.0f - (1.0f - std::max(keep, 0.0f)) * std::min(w, 1.0f) * blueness;
    const float y = Luma(c);
    for (int i = 0; i < 3; i++) c[i] = y + s * (c[i] - y); // alpha untouched
}

// Rooms at Night's Blue tint (0 grey, 1 the game's blue): its own value, or Night color's when the rooms follow it. Tone
// only: the rooms' Brightness stays their own.
inline float RoomBlue(bool followNight, float roomBlue, float nightKeep) {
    return followNight ? std::clamp(nightKeep, 0.0f, 1.0f) : roomBlue; // (off: the value as it was, untouched)
}
} // namespace NightColour

#ifdef NIGHT_COLOUR_SELF_TEST
#include <cassert>
#include <cmath>
#include <cstring>
namespace NightColour {
inline void SelfTest() {
    // the game's full-night colours (Sky_ClearLight.ini, full night) and Apex's moon go grey at the same luma at keep 0
    const float grey[4][4] = {{0.13725f, 0.13725f, 0.41830f, 0.158f}, // SunMoonLight
                              {0.15686f, 0.15686f, 1.17647f, 0.230f}, // AmbientSkyTop
                              {0.19608f, 0.15686f, 0.39216f, 0.182f}, // AmbientSkyBottom
                              {0.15f, 0.18f, 0.26f, 0.1794f}};       // kMoonColour
    for (const auto& v : grey) {
        float c[3] = {v[0], v[1], v[2]};
        Neutral(c, 0.0f, 1.0f);
        assert(std::fabs(Luma(c) - Luma(v)) < 1e-6f);
        assert(std::fabs(c[0] - c[2]) < 1e-6f && std::fabs(c[1] - c[2]) < 1e-6f && std::fabs(c[0] - v[3]) < 1e-3f);
    }
    // warm, neutral, keep 1 and w 0 are the game's bits; any pull keeps the luma
    const float warm[3][3] = {{0.8f, 0.55f, 0.45f}, {0.3f, 0.3f, 0.3f}, {0.29f, 0.1f, 0.0f}};
    for (const auto& v : warm) {
        float c[3] = {v[0], v[1], v[2]};
        Neutral(c, 0.0f, 1.0f);
        assert(std::memcmp(c, v, sizeof(c)) == 0);
    }
    // the sea's moon glint (SunMoonColor (132,132,155) at 23 h) goes fully grey at keep 0, luma kept
    {
        const float v[3] = {132 / 255.0f, 132 / 255.0f, 155 / 255.0f};
        float c[3] = {v[0], v[1], v[2]};
        Neutral(c, 0.0f, 1.0f);
        assert(std::fabs(Luma(c) - Luma(v)) < 1e-6f && std::fabs(c[2] - c[0]) < 1e-6f && std::fabs(c[1] - c[0]) < 1e-6f);
    }
    // no step anywhere: blue rising by 1/1000 moves the result by about as much (dusk fades through every lead)
    float last = -1.0f;
    for (int i = 0; i <= 1000; i++) {
        float c[3] = {0.3f, 0.3f, 0.3f + i * 0.0003f};
        Neutral(c, 0.0f, 1.0f);
        if (last >= 0.0f) assert(std::fabs(c[2] - last) < 0.0006f);
        last = c[2];
    }
    // negative or odd colours (ColorWRTShadow is negative by day) are the game's bits
    const float odd[3][3] = {{-1000.0f, -1000.0f, -1000.0f}, {-1000.0f, -1000.0f, 0.5f}, {NAN, 0.1f, 0.5f}};
    for (const auto& v : odd) {
        float c[3] = {v[0], v[1], v[2]};
        Neutral(c, 0.0f, 1.0f);
        assert(std::memcmp(c, v, sizeof(c)) == 0);
    }
    for (int i = 0; i < 1000; i++) {
        const float v[3] = {(i % 10) * 0.05f, (i / 10 % 10) * 0.05f, (i / 100) * 0.13f};
        float a[3] = {v[0], v[1], v[2]}, b[3] = {v[0], v[1], v[2]}, d[3] = {v[0], v[1], v[2]};
        Neutral(a, 1.0f, 1.0f);
        Neutral(b, 0.0f, 0.0f);
        Neutral(d, (i % 7) / 7.0f, (i % 5) / 4.0f);
        assert(std::memcmp(a, v, sizeof(a)) == 0 && std::memcmp(b, v, sizeof(b)) == 0);
        assert(std::fabs(Luma(d) - Luma(v)) < 1e-6f);
        for (float x : d) assert(x >= -1e-6f);
    }
    // the rooms keep their own Blue tint unless they follow Night color (off by default: today's value bit for bit)
    for (float v : {0.0f, 0.3f, 1.0f}) {
        assert(RoomBlue(false, v, 0.7f) == v);
        assert(RoomBlue(true, 0.2f, v) == v);
    }
    assert(RoomBlue(true, 0.0f, 2.0f) == 1.0f && RoomBlue(true, 0.5f, -1.0f) == 0.0f);
}
} // namespace NightColour
#endif
