// Sun Shadows' low-sun floor (features/low_sun.h), offline: the game's held twilight light is raised to 12 degrees with
// its azimuth and w kept, stays unit length, and day above 12 degrees, the moon held at 20 degrees and a game colour of 0
// (the 05:00 / 19:00 flip) are left exactly as they are. The handover (Hand): the light fades to 0 at the game's dawn / dusk
// edges in every season (summer, winter, no Seasons, edges at midnight), full day and full night are exactly the game's
// (share 1, darkMix 0 / 1, the floor weighted by the colour), and odd inputs fail (the floor weighted by the colour, as before).
// The wall widening (soft_disc.h): from the radius actually used, map-view floor and texel cap included, for every Reach,
// side and softness: 1 / 1 at Softness 0, never under the ground's disc nor over 3 times it, about twice the ground's
// where the taps stay close, and taps at most about 4 texels apart over the quad's 36.
// Shadow length (Lengthen): the height's tangent divided by s, azimuth, w and unit length kept, the floor run after it, and
// s <= 1, NaN or a light at or below the horizon left alone.
// Part of Apex Radiance. Credits: @loinyx
#include "low_sun.h"
#include "soft_disc.h"
#include <cmath>
#include <cstdio>
#include <cstring>

int main() {
    int checks = 0, fails = 0;
    const auto check = [&](bool ok, const char* text) {
        ++checks;
        if (!ok) ++fails, std::printf("FAIL: %s\n", text);
    };
    const auto dir = [](float elevDeg, float azDeg, float w, float d[4]) {
        const float e = elevDeg * 0.0174532925f, a = azDeg * 0.0174532925f;
        d[0] = std::cos(e) * std::cos(a), d[1] = std::sin(e), d[2] = std::cos(e) * std::sin(a), d[3] = w;
    };
    float d[4], out[4];
    for (float az = -170.0f; az <= 180.0f; az += 37.0f) {
        dir(0.7f, az, 0.25f, d); // the game's held twilight light
        out[0] = out[1] = out[2] = out[3] = -9.0f;
        check(LowSun::Floor(d, 1.0f, out), "held light is floored");
        check(std::fabs(LowSun::ElevationDeg(out) - LowSun::kFloorDeg) < 1e-3f, "floored to 12 degrees");
        check(std::fabs(std::atan2(out[2], out[0]) - std::atan2(d[2], d[0])) < 1e-4f, "azimuth kept");
        check(out[3] == d[3], "w kept");
        check(std::fabs(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] - 1.0f) < 1e-5f, "unit length");
        // half weight: halfway between the game's height and the floor
        check(LowSun::Floor(d, 0.5f, out) && std::fabs(LowSun::ElevationDeg(out) - (0.7f + 0.5f * (12.0f - 0.7f))) < 1e-3f, "weight blends the height");
    }
    const float untouched[4] = {-9.0f, -9.0f, -9.0f, -9.0f};
    for (float e : {12.0f, 12.5f, 20.0f, 45.0f, 89.0f}) { // day above the floor, LiftMoon's 20 degrees
        dir(e, 33.0f, 0.0f, d);
        for (int i = 0; i < 4; i++) out[i] = untouched[i];
        check(!LowSun::Floor(d, 1.0f, out) && out[0] == -9.0f, "at or above the floor: no change");
    }
    dir(0.7f, 33.0f, 0.0f, d);
    check(!LowSun::Floor(d, LowSun::FloorWeight(0.0f), out), "game colour 0 (flip): the game's direction");
    check(LowSun::FloorWeight(0.025f) == 0.5f && LowSun::FloorWeight(0.2f) == 1.0f && LowSun::FloorWeight(-1.0f) == 0.0f, "weight from colour");
    const float up[4] = {0.0f, 1.0f, 0.0f, 0.0f}, bad[4] = {NAN, 0.01f, 0.5f, 0.0f};
    check(!LowSun::Floor(up, 1.0f, out) && !LowSun::Floor(bad, 1.0f, out), "no horizontal part / NaN: no change");
    // idempotent (a paused frame sees its own floored vector)
    dir(0.7f, 120.0f, 0.0f, d);
    LowSun::Floor(d, 1.0f, out);
    float again[4];
    check(!LowSun::Floor(out, 1.0f, again) || std::fabs(LowSun::ElevationDeg(again) - LowSun::kFloorDeg) < 1e-3f, "floored vector stays");

    // Handover
    using LowSun::Hand, LowSun::Handover;
    const auto share = [&](float hour, float dawn, float dusk) {
        Handover h;
        const bool day = dawn <= hour && hour <= dusk;
        return Hand(hour, dawn, dusk, !day, h) ? h.share : -1.0f;
    };
    const auto mix = [&](float hour, float dawn, float dusk) {
        Handover h;
        const bool day = dawn <= hour && hour <= dusk;
        return Hand(hour, dawn, dusk, !day, h) ? h.darkMix : -1.0f;
    };
    const auto wrap = [](float x) { return x < 0.0f ? x + 24.0f : (x >= 24.0f ? x - 24.0f : x); };
    // no Seasons (sunrise / sunset 0: 05:00 / 19:00), summer, winter, and fades that cross midnight
    const float worlds[][2] = {{5.0f, 19.0f}, {4.25f, 21.5f}, {7.5f, 17.0f}, {0.1f, 13.0f}, {9.0f, 23.9f}};
    for (const auto& w : worlds) {
        const float dawn = w[0], dusk = w[1];
        check(share(dusk, dawn, dusk) == 0.0f && share(dawn, dawn, dusk) == 0.0f, "share 0 at the edges");
        for (float e : {dawn, dusk}) {
            for (float o : {-0.30f, 0.30f}) check(share(wrap(e + o), dawn, dusk) == 1.0f, "share 1 at 18 minutes off an edge");
            check(std::fabs(share(wrap(e - 0.15f), dawn, dusk) - share(wrap(e + 0.15f), dawn, dusk)) < 1e-4f, "symmetric about the edge");
            const bool dusky = e == dusk; // day before dusk, night before dawn
            check(mix(wrap(e - 0.03f), dawn, dusk) == (dusky ? 0.0f : 1.0f) && mix(wrap(e + 0.03f), dawn, dusk) == (dusky ? 1.0f : 0.0f),
                  "darkMix flips inside the zero band");
            check(std::fabs(mix(e, dawn, dusk) - 0.5f) < 1e-6f, "darkMix 0.5 at the edge");
        }
        // every game minute: never a fallback, small steps, and full day / night exactly the game's
        float last = share(0.0f, dawn, dusk);
        for (int m = 0; m <= 24 * 60; m++) {
            const float hour = m / 60.0f, s = share(hour, dawn, dusk), x = mix(hour, dawn, dusk);
            check(s >= 0.0f, "a sane world never falls back");
            check(std::fabs(s - last) <= 0.1f, "at most 0.1 a game minute (smoothstep over 15 minutes peaks at 1.5 / 15)");
            last = s;
            const bool day = dawn <= hour && hour <= dusk;
            const float dist = day ? std::min(hour - dawn, dusk - hour) : std::min(wrap(hour - dusk), wrap(dawn - hour));
            if (dist >= LowSun::kEdgeBand + LowSun::kFadeHours) {
                // byte-identical: colour x 1.0f is the colour; darkMix 0 / 1 is lerp's Darkness / Night shadows; share 1 is the
                // full-night weight of the moon colour (SmoothLevel 1) and the moon height (level >= 1)
                const float c[3] = {0.731f, 0.0123f, 1.7e-5f};
                float k[3];
                for (int i = 0; i < 3; i++) k[i] = c[i] * s;
                check(s == 1.0f && std::memcmp(k, c, sizeof(c)) == 0, "full day / night: colour unchanged");
                check(x == (day ? 0.0f : 1.0f), "full day / night: Darkness or Night shadows exactly");
            }
        }
    }
    check(share(18.85f, 5, 19) == share(19.15f, 5, 19) && share(4.85f, 5, 19) == share(5.15f, 5, 19), "symmetric (spec values)");
    check(share(18.70f, 5, 19) == 1.0f && share(19.30f, 5, 19) == 1.0f && share(4.70f, 5, 19) == 1.0f && share(5.30f, 5, 19) == 1.0f, "1 at 18 minutes");
    check(std::fabs(mix(19.0f, 5, 19) - 0.5f) < 1e-6f && mix(18.97f, 5, 19) == 0.0f && mix(19.03f, 5, 19) == 1.0f, "darkMix at the 19 h edge");
    check(share(23.9f, 5, 19) == 1.0f && share(0.1f, 5, 19) == 1.0f, "midnight is full night");
    {
        Handover h;
        check(Hand(0.1f, 5, 19, true, h) && h.night && Hand(12.0f, 5, 19, false, h) && !h.night, "branch reported");
        check(!Hand(NAN, 5, 19, true, h) && !Hand(3.0f, NAN, 19, true, h) && !Hand(3.0f, 5, INFINITY, true, h), "NaN / inf: fallback");
        check(!Hand(12.0f, 5, 19, true, h), "branch mismatch (the game's stale hour): fallback");
        check(!Hand(12.0f, 12.0f, 12.3f, false, h) && !Hand(12.0f, 0.1f, 23.9f, false, h) && !Hand(3.0f, 19, 5, true, h), "odd day lengths: fallback");
        check(!Hand(-0.5f, 5, 19, true, h) && !Hand(24.5f, 5, 19, true, h), "hour off the clock: fallback");
        // an edge past midnight is never crossed: the game flips at midnight, and so does the fade
        check(Hand(23.99f, 5, 24.3f, false, h) && h.share < 0.05f && Hand(0.01f, 5, 24.3f, true, h) && h.share < 0.05f, "dusk past 24 fades at midnight");
        check(Hand(23.99f, -0.4f, 19, true, h) && h.share < 0.05f && Hand(0.01f, -0.4f, 19, false, h) && h.share < 0.05f, "dawn before 0 fades at midnight");
    }
    // with the handover the floor's weight is the colour's at share 1 (as without it) and whole at the flip
    for (float lum : {0.0f, 0.01f, 0.025f, 0.2f}) check(LowSun::HandWeight(lum, 1.0f) == LowSun::FloorWeight(lum), "share 1: the colour's weight");
    check(LowSun::HandWeight(0.0f, 0.0f) == 1.0f && LowSun::HandWeight(0.0f, 0.4f) == 0.6f && LowSun::HandWeight(0.04f, 0.5f) == LowSun::FloorWeight(0.04f),
          "inside the fade: at least 1 - share");
    // weight 1 (the flip): azimuth and w kept, idempotent
    dir(0.7f, 139.0f, 0.5f, d);
    check(LowSun::Floor(d, 1.0f, out) && std::fabs(std::atan2(out[2], out[0]) - std::atan2(d[2], d[0])) < 1e-4f && out[3] == 0.5f, "weight 1 keeps azimuth and w");
    check(!LowSun::Floor(out, 1.0f, again) || std::fabs(LowSun::ElevationDeg(again) - LowSun::kFloorDeg) < 1e-3f, "weight 1 idempotent");
    // Wall widening
    for (float reach : {1.0f, 2.0f, 3.0f}) {
        const float capScale = reach / (1.0f + (reach - 1.0f) * 0.25f); // sun_shadows.cpp kNearReachShare
        for (float size : {2048.0f, 4096.0f, 8192.0f, 16384.0f})
            for (float side = 40.0f; side <= 300.0f; side += 10.0f)
                for (int i = 0; i <= 20; i++) {
                    const float soft = i / 20.0f, r = SoftDisc::RadiusUv(soft, side, size, capScale), rt = r * size;
                    const SoftDisc::Wall w = SoftDisc::WallWiden(r, size);
                    if (i == 0) {
                        check(r == 0.0f && w.cap == 1.0f && w.g == 1.0f, "Softness 0: the game's edge");
                        continue;
                    }
                    check(w.g >= 1.0f && w.g <= w.cap && w.cap <= 3.0f, "1 <= g <= cap <= 3");
                    // the widest wall disc (cap) keeps its 36 quad taps about 4 texels apart, or is the ground's own
                    check(w.cap == 1.0f || rt * w.cap * std::sqrt(3.14159265f / 36.0f) <= 4.0f, "tap spacing");
                    check(w.g >= std::min(2.0f, SoftDisc::kWallMaxTexels / rt) - 1e-4f, "about twice the ground where the taps allow");
                }
    }
    { // Reach far, softness 0.23, map 8192, side 231 m: the map-view floor sets r (the old cap gave walls 1)
        const float r = SoftDisc::RadiusUv(0.2306f, 231.0f, 8192.0f, 1.6f);
        const SoftDisc::Wall w = SoftDisc::WallWiden(r, 8192.0f);
        check(std::fabs(r * 231.0f - 0.133f) < 0.001f && w.g == 2.0f && w.cap > 2.5f, "floor-set radius: walls twice the ground");
    }
    { // Shadow length (Lengthen): tan(height) / s, azimuth and w kept, unit length; then the floor runs on it
        const auto tanDeg = [](float x) { return std::tan(x * 0.0174532925f); };
        for (float az : {-120.0f, 33.0f, 170.0f}) {
            dir(45.0f, az, 0.0f, d);
            check(LowSun::Lengthen(d, 2.0f, out) && std::fabs(LowSun::ElevationDeg(out) - 26.565f) < 1e-3f, "45 deg at x2: 26.565 deg");
            check(std::fabs(std::atan2(out[2], out[0]) - std::atan2(d[2], d[0])) < 1e-4f && out[3] == d[3], "lengthen keeps azimuth and w");
            check(std::fabs(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] - 1.0f) < 1e-5f, "lengthen: unit length");
        }
        dir(70.0f, 10.0f, 0.0f, d);
        check(LowSun::Lengthen(d, 1.5f, out) && std::fabs(LowSun::ElevationDeg(out) - std::atan(tanDeg(70.0f) / 1.5f) * 57.2957795f) < 1e-3f, "70 deg at x1.5");
        dir(20.0f, 10.0f, 0.0f, d);
        float floored[4];
        check(LowSun::Lengthen(d, 3.0f, out) && std::fabs(LowSun::ElevationDeg(out) - 6.92f) < 0.01f, "20 deg at x3: 6.9 deg");
        check(LowSun::Floor(out, 1.0f, floored) && std::fabs(LowSun::ElevationDeg(floored) - LowSun::kFloorDeg) < 1e-3f, "then the floor: 12 deg");
        check(LowSun::Floor(out, 0.5f, floored) && std::fabs(LowSun::ElevationDeg(floored) - (6.92f + 0.5f * (12.0f - 6.92f))) < 0.01f,
              "half floor blends from the lengthened height");
        const float nan = std::nanf(""), nohoriz[4] = {0.0f, 1.0f, 0.0f, 0.0f};
        float below[4];
        dir(-5.0f, 10.0f, 0.0f, below);
        dir(45.0f, 10.0f, 0.0f, d);
        for (float s : {1.0f, 0.5f, 0.0f, -2.0f, nan}) {
            std::memcpy(out, untouched, sizeof(out));
            check(!LowSun::Lengthen(d, s, out) && std::memcmp(out, untouched, sizeof(out)) == 0, "s <= 1 or NaN: false, out untouched");
        }
        std::memcpy(out, untouched, sizeof(out));
        check(!LowSun::Lengthen(below, 2.0f, out) && !LowSun::Lengthen(nohoriz, 2.0f, out) && std::memcmp(out, untouched, sizeof(out)) == 0,
              "light at or below the horizon, no horizontal part: false, out untouched");
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
