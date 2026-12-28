// The sun's shadow square moving in whole texels (features/shadow_square.h), offline: a step of the centre leaves the
// texels where they were in the world and the square within a texel of where the game wanted it; the same centre asked
// again moves nothing, also while the sun turns; a jump, a light along up and bad numbers leave the game's own.
// Part of Apex Radiance. Credits: @loinyx
#include "shadow_square.h"
#include <cstdio>
#include <random>

int main() {
    using namespace ShadowSquare;
    int checks = 0, fails = 0;
    const auto check = [&](bool ok, const char* text) {
        ++checks;
        if (!ok) ++fails, std::printf("FAIL: %s\n", text);
    };
    constexpr float up[4] = {0.0f, 1.0f, 0.0f, 0.0f};
    std::mt19937 rng(7);
    const auto in = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    double worstPhase = 0.0, worstShift = 0.0;
    for (int run = 0; run < 200; ++run) {
        const float side = 5.0f * std::round(in(3.0f, 40.0f)), texel = side / (run % 2 ? 4096.0f : 1024.0f), high = in(0.15f, 1.4f), turn = in(-3.1f, 3.1f);
        const float to[3] = {std::cos(high) * std::cos(turn), std::sin(high), std::cos(high) * std::sin(turn)};
        const double n = std::sqrt(double(to[0]) * to[0] + double(to[2]) * to[2]);
        const double right[3] = {to[2] / n, 0.0, -to[0] / n}, over[3] = {-to[1] * to[0] / n, n, -to[1] * to[2] / n};
        State s;
        float at[3] = {in(500.0f, 1500.0f), in(20.0f, 90.0f), in(500.0f, 1500.0f)};
        double first[3] = {};
        for (int step = 0; step < 60; ++step) {
            if (step) at[0] += in(-3.0f, 3.0f), at[1] += in(-0.5f, 0.5f), at[2] += in(-3.0f, 3.0f);
            float eye[4], c[4] = {at[0], at[1], at[2], 0.0f};
            for (int i = 0; i < 3; ++i) eye[i] = at[i] + to[i] * 300.0f;
            const bool put = Place(eye, up, c, texel, s);
            check(put == (step > 0), "every step after the first is placed");
            if (!step) { for (int i = 0; i < 3; ++i) first[i] = c[i]; continue; }
            double x = 0.0, y = 0.0, off = 0.0, ray = 0.0;
            for (int i = 0; i < 3; ++i) {
                x += (c[i] - first[i]) * right[i], y += (c[i] - first[i]) * over[i];
                off += (double(c[i]) - at[i]) * (double(c[i]) - at[i]);
                ray = std::fmax(ray, std::fabs((double(eye[i]) - c[i]) - to[i] * 300.0));
            }
            worstPhase = std::fmax(worstPhase, std::fmax(std::fabs(x / texel - std::round(x / texel)), std::fabs(y / texel - std::round(y / texel))));
            worstShift = std::fmax(worstShift, std::sqrt(off) / texel);
            check(ray < 0.001, "the light's direction stays");
        }
    }
    // (a world coordinate of 1500 m in a float is good to 0.0001 m, a hundredth of the smallest texel here)
    check(worstPhase < 0.1, "the texels stay where they were in the world");
    check(worstShift < 0.8, "the square stays within a texel of the game's");
    std::printf("worst phase %.4f, worst shift %.3f texels\n", worstPhase, worstShift);
    {
        State s;
        float used[3] = {}, eye[4], c[4];
        for (int turn = 0; turn < 400; ++turn) { // the sun turning over a centre that stays, after one step
            const float at[3] = {turn ? 861.3f : 860.0f, 61.0f, 1240.0f}, a = 0.4f + 0.0007f * turn;
            for (int i = 0; i < 3; ++i) c[i] = at[i];
            eye[0] = at[0] + 200.0f * std::cos(a), eye[1] = at[1] + 150.0f, eye[2] = at[2] + 200.0f * std::sin(a);
            Place(eye, up, c, 0.025f, s);
            if (turn == 1) for (int i = 0; i < 3; ++i) used[i] = c[i];
            if (turn > 1) check(c[0] == used[0] && c[1] == used[1] && c[2] == used[2], "the same centre moves nothing while the sun turns");
        }
        float far1[4] = {2000.0f, 61.0f, 400.0f}, farEye[4] = {2100.0f, 200.0f, 400.0f};
        check(!Place(farEye, up, far1, 0.025f, s) && far1[0] == 2000.0f && farEye[0] == 2100.0f, "a jump takes the game's centre");
        float c2[4] = {2001.0f, 61.0f, 400.0f}, e2[4] = {2001.0f, 300.0f, 400.0f};
        check(!Place(e2, up, c2, 0.025f, s) && !s.held && c2[0] == 2001.0f, "a light along up is left alone");
        float c3[4] = {2001.0f, 61.0f, 400.0f}, e3[4] = {NAN, 300.0f, 400.0f};
        check(!Place(e3, up, c3, 0.025f, s) && c3[0] == 2001.0f, "a number that is none is left alone");
        float c4[4] = {2001.0f, 61.0f, 400.0f}, e4[4] = {2101.0f, 200.0f, 400.0f};
        check(!Place(e4, up, c4, 0.0f, s) && c4[0] == 2001.0f, "an unread size is left alone");
    }
    std::printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
