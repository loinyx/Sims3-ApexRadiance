#pragma once
// Night color (Lighting > Overview): takes the blue out of the game's night light without making it brighter or darker.
// Neutral() pulls a bluish colour toward its own luma (Rec. 709, as unlit_rooms.cpp); warm and neutral colours are never
// touched, and the pull fades in smoothly with how far blue leads (no step at any hue). keep 1 is the game's colour bit
// for bit, 0 is grey of the same luma; w is the night weight (0 by day and in photos).
#include <algorithm>
#include <atomic>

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

// c times f per channel, its luma kept, no channel above top times itself (0: no limit)
inline void Regrade(float* c, const float f[3], float top = 0.0f) {
    const float d[3] = {c[0] * f[0], c[1] * f[1], c[2] * f[2]};
    const float y = Luma(c), y2 = Luma(d);
    if (!(c[0] >= 0.0f && c[1] >= 0.0f && c[2] >= 0.0f) || !(y > 0.0f && y2 > 0.0f)) return;
    const float s = top > 0.0f ? std::min(y / y2, top / std::max({f[0], f[1], f[2]})) : y / y2;
    for (int i = 0; i < 3; i++) c[i] = d[i] * s;
}

// The player's own tint of the night (Atmosphere's Night warmth and Light tint, factors per channel; 1 none): it goes on
// after the pull, else a cool night at Night color 0 % is greyed away and a warm one must first undo the style's blue.
// baked: c holds it already (the sky curves), so it is lifted off for the pull; the moon's own colour does not.
inline std::atomic<float> g_tint[3]{{1.0f}, {1.0f}, {1.0f}}; // (set with the style, on the thread that reads the curves)
inline void SetTint(const float* f) {
    for (int i = 0; i < 3; i++) g_tint[i].store(f ? f[i] : 1.0f, std::memory_order_relaxed);
}
inline bool TintMoved(float seen[3]) { // since seen, which takes it
    bool moved = false;
    for (int i = 0; i < 3; i++)
        if (const float f = g_tint[i].load(std::memory_order_relaxed); f != seen[i]) seen[i] = f, moved = true;
    return moved;
}
inline void NeutralUnder(float* c, float keep, float w, const float f[3], bool baked) {
    const bool tinted = f[0] != 1.0f || f[1] != 1.0f || f[2] != 1.0f, pull = keep < 1.0f && w > 0.0f;
    if (tinted && baked && pull) {
        const float off[3] = {1.0f / std::max(f[0], 1e-3f), 1.0f / std::max(f[1], 1e-3f), 1.0f / std::max(f[2], 1e-3f)};
        Regrade(c, off);
    }
    Neutral(c, keep, w);
    if (tinted && (pull || !baked)) Regrade(c, f, baked ? 0.0f : 2.0f); // (the curves' own ceiling for a saturated tint: a pure blue moon would be x10)
}
inline void NeutralUnderTint(float* c, float keep, float w, bool baked) {
    const float f[3] = {g_tint[0].load(std::memory_order_relaxed), g_tint[1].load(std::memory_order_relaxed), g_tint[2].load(std::memory_order_relaxed)};
    NeutralUnder(c, keep, w, f, baked);
}

// How much of the blue Night color takes out now (0 by day and while Night Lighting is off), for the moon's light drawn
// apart from the game's own (Window Sunlight)
inline std::atomic<float> g_pull{0.0f};
inline void SetPull(float keep, float w) { g_pull.store((1.0f - std::clamp(keep, 0.0f, 1.0f)) * std::clamp(w, 0.0f, 1.0f), std::memory_order_relaxed); }
// The moon's hue through a window (its strongest channel 1): the light the game has now, own where that is about none (its
// Moonlight at 0) as grey and as warm as the night outside; the one fades into the other
inline void MoonHue(const float light[3], const float own[3], float out[3]) {
    for (int i = 0; i < 3; i++) out[i] = own[i];
    NeutralUnderTint(out, 1.0f - g_pull.load(std::memory_order_relaxed), 1.0f, false);
    const float top = std::max({out[0], out[1], out[2], 1e-3f}), most = std::max({light[0], light[1], light[2]});
    const float x = std::clamp((most - 0.01f) / 0.03f, 0.0f, 1.0f), t = x * x * (3.0f - 2.0f * x);
    for (int i = 0; i < 3; i++) {
        out[i] /= top;
        if (t > 0.0f) out[i] += t * (light[i] / most - out[i]);
    }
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
    // the player's tint survives the pull: at keep 0 a cool one is cool and a warm one warm by the same factors, luma kept;
    // no tint, keep 1 and day are Neutral's bits; the moon's own colour takes it at any keep
    {
        const float style[3] = {0.124f, 0.135f, 0.235f}, none[3] = {1.0f, 1.0f, 1.0f};
        const float tints[3][3] = {{0.85f, 0.97f, 1.30f}, {1.25f, 1.0f, 0.72f}, {1.03f, 1.0f, 0.97f}};
        for (const auto& f : tints) {
            float c[3] = {style[0], style[1], style[2]}, plain[3];
            Regrade(c, f);
            std::memcpy(plain, c, sizeof(c));
            NeutralUnder(c, 0.0f, 1.0f, f, true);
            assert(std::fabs(Luma(c) - Luma(style)) < 1e-6f);
            assert(std::fabs(c[2] / c[0] - f[2] / f[0]) < 1e-4f && std::fabs(c[1] / c[0] - f[1] / f[0]) < 1e-4f);
            float same[3] = {plain[0], plain[1], plain[2]}, day[3] = {plain[0], plain[1], plain[2]};
            NeutralUnder(same, 1.0f, 1.0f, f, true);
            NeutralUnder(day, 0.0f, 0.0f, f, true);
            assert(std::memcmp(same, plain, sizeof(same)) == 0 && std::memcmp(day, plain, sizeof(day)) == 0);
            float moon[3] = {style[0], style[1], style[2]};
            NeutralUnder(moon, 1.0f, 1.0f, f, false);
            assert(std::fabs(moon[2] - plain[2]) < 1e-6f);
            float before = -1.0f; // no step as the night comes in
            for (int i = 0; i <= 1000; i++) {
                float d[3] = {plain[0], plain[1], plain[2]};
                NeutralUnder(d, 0.0f, i / 1000.0f, f, true);
                if (before >= 0.0f) assert(std::fabs(d[2] - before) < 0.001f);
                before = d[2];
            }
        }
        // a saturated Light tint (blue, red, magenta) never lifts a channel of the moon above twice its own, as in the curves
        const float moon[3] = {0.15f, 0.18f, 0.26f};
        const float pure[4][3] = {{0.0f, 0.0f, 2.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 2.0f}, {0.0f, 0.0f, 2.6f}};
        for (const auto& f : pure)
            for (float keep : {0.0f, 0.5f, 1.0f}) {
                float pulled[3] = {moon[0], moon[1], moon[2]}, c[3] = {moon[0], moon[1], moon[2]};
                Neutral(pulled, keep, 1.0f);
                NeutralUnder(c, keep, 1.0f, f, false);
                for (int i = 0; i < 3; i++) assert(c[i] <= pulled[i] * 2.0f + 1e-6f && c[i] >= 0.0f);
            }
        for (int i = 0; i < 1000; i++) {
            const float v[3] = {(i % 10) * 0.05f, (i / 10 % 10) * 0.05f, (i / 100) * 0.13f};
            float a[3] = {v[0], v[1], v[2]}, b[3] = {v[0], v[1], v[2]};
            Neutral(a, (i % 7) / 7.0f, (i % 5) / 4.0f);
            NeutralUnder(b, (i % 7) / 7.0f, (i % 5) / 4.0f, none, i & 1);
            assert(std::memcmp(a, b, sizeof(a)) == 0);
        }
    }
    // the moon through a window: its own cool colour at Night color 100 % where the game's light is none, grey at 0 %, the
    // game's hue once there is light, no step between them
    {
        const float own[3] = {0.42f, 0.58f, 1.0f}, none[3] = {}, lit[3] = {0.082f, 0.082f, 0.082f};
        float o[3];
        SetPull(1.0f, 1.0f), MoonHue(none, own, o);
        assert(std::memcmp(o, own, sizeof(o)) == 0);
        MoonHue(lit, own, o);
        assert(o[0] == 1.0f && o[2] == 1.0f);
        SetPull(0.0f, 1.0f), MoonHue(none, own, o);
        assert(std::fabs(o[0] - 1.0f) < 1e-6f && std::fabs(o[2] - 1.0f) < 1e-6f);
        SetPull(1.0f, 1.0f);
        float before = -1.0f;
        for (int i = 0; i <= 1000; i++) {
            const float v[3] = {i * 5e-5f, i * 4e-5f, i * 3e-5f};
            MoonHue(v, own, o);
            if (before >= 0.0f) assert(std::fabs(o[0] - before) < 0.004f);
            before = o[0];
        }
        SetPull(1.0f, 0.0f);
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
