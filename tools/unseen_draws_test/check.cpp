// Skip what is out of view (features/unseen_math.h), offline, against the slow and plain way: random cameras, suns, casters, windows and water. A caster
// is needed when some point of its ball, carried along the light, comes into the view; a needed one that the test drops is a failure, one kept for
// nothing only costs a draw and is counted. Part of Apex Radiance. Credits: @loinyx
#include "unseen_math.h"
#include <cstdio>
#include <limits>
#include <random>

using namespace UnseenMath;

namespace {
std::mt19937 rng(20261223);
double U(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }
struct V3 { double x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 Unit3(V3 a) { return a * (1.0 / std::sqrt(Dot(a, a))); }
V3 InBall() {
    V3 p;
    do p = {U(-1, 1), U(-1, 1), U(-1, 1)};
    while (Dot(p, p) > 1.0);
    return p;
}

// clip = (x y z 1) * m, D3D depth 0..1
void Camera(V3 eye, V3 at, double fovY, double aspect, double zn, double zf, float* m) {
    const V3 z = Unit3(at + eye * -1.0), x = Unit3(Cross({0, 1, 0}, z)), y = Cross(z, x);
    const double h = 1.0 / std::tan(fovY / 2), w = h / aspect, q = zf / (zf - zn);
    const V3 c[4] = {x * w, y * h, z * q, z};
    const double t[4] = {-Dot(x, eye) * w, -Dot(y, eye) * h, -Dot(z, eye) * q - zn * q, -Dot(z, eye)};
    for (int k = 0; k < 4; k++) m[k] = static_cast<float>(c[k].x), m[4 + k] = static_cast<float>(c[k].y), m[8 + k] = static_cast<float>(c[k].z), m[12 + k] = static_cast<float>(t[k]);
}
void SunMap(V3 dir, V3 mid, double side, float* m) {
    const V3 x = Unit3(Cross(std::fabs(dir.y) > 0.99 ? V3{0, 0, 1} : V3{0, 1, 0}, dir)), y = Cross(dir, x);
    const V3 c[3] = {x * (2 / side), y * (2 / side), dir * (1.0 / 1000.0)};
    for (int k = 0; k < 3; k++)
        m[k] = static_cast<float>(c[k].x), m[4 + k] = static_cast<float>(c[k].y), m[8 + k] = static_cast<float>(c[k].z), m[12 + k] = static_cast<float>(-Dot(c[k], mid) + (k == 2 ? 0.5 : 0.0));
    m[3] = m[7] = m[11] = 0.0f, m[15] = 1.0f;
}
bool Inside(const float* m, V3 p) {
    double c[4];
    for (int k = 0; k < 4; k++) c[k] = m[k] * p.x + m[4 + k] * p.y + m[8 + k] * p.z + m[12 + k];
    return c[3] > 0 && std::fabs(c[0]) < c[3] && std::fabs(c[1]) < c[3] && c[2] > 0;
}
} // namespace

int main() {
    long checks = 0, fails = 0, balls = 0, kept = 0, needed = 0;
    const auto check = [&](bool ok, const char* text) {
        ++checks;
        if (!ok && ++fails < 20) std::printf("FAIL: %s\n", text);
    };
    for (int scene = 0; scene < 400; scene++) {
        const V3 eye = {U(-500, 500), U(2, 200), U(-500, 500)}, look = Unit3({U(-1, 1), U(-0.95, 0.3), U(-1, 1)});
        float cam[16], sun[16];
        Camera(eye, eye + look, U(0.3, 1.4), U(1.0, 2.4), U(0.05, 1.0), 4000, cam);
        const V3 dir = Unit3({U(-1, 1), U(-1.5, -0.05), U(-1, 1)});
        const double side = U(40, 600);
        SunMap(dir, eye, side, sun);
        View v;
        double l[3], s = 0;
        check(ViewOf(cam, v), "a camera is one");
        check(LightOf(sun, l, s), "a sun is one");
        check(std::fabs(l[0] * dir.x + l[1] * dir.y + l[2] * dir.z - 1) < 1e-5 && std::fabs(s - side) < 1e-2 * side, "the light's way and the map's side");
        check(!ViewOf(sun, v) && !LightOf(cam, l, s), "the sun is no camera, a camera no sun");
        ViewOf(cam, v), LightOf(sun, l, s);
        const Reach r = ReachOf(v, l);
        for (int i = 0; i < 300; i++) {
            const V3 c = eye + V3{U(-1, 1), U(-0.4, 0.4), U(-1, 1)} * U(5, 400);
            const double rad = std::exp(U(-2, 3));
            const float ball[4] = {static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z), static_cast<float>(rad / 1.1)}; // (the test's own tenth taken off: it stands on the exact ball)
            bool need = false;
            for (int k = 0; k < 60 && !need; k++) {
                const V3 p = c + InBall() * rad;
                for (int q = 0; q < 40 && !need; q++) need = Inside(cam, p + dir * (q ? U(0, 600) * U(0, 1) : 0.0));
            }
            const bool keep = Reaches(r, ball, 0.001);
            balls++, kept += keep, needed += need;
            if (need) check(keep, "a caster whose shadow gets into the view is kept");
        }
        // windows: any point of the way from the glass to the light, and a caster between that point and the sun
        const V3 to = Unit3(dir * -1.0 + V3{U(-0.3, 0.3), U(-0.3, 0.3), U(-0.3, 0.3)});
        const double toSun[3] = {to.x, to.y, to.z};
        for (int i = 0; i < 100; i++) {
            const V3 w = eye + V3{U(-1, 1), U(-0.3, 0.3), U(-1, 1)} * 40.0;
            Shaft h;
            h.c[0] = static_cast<float>(w.x), h.c[1] = static_cast<float>(w.y), h.c[2] = static_cast<float>(w.z), h.r = static_cast<float>(U(0.2, 3));
            const double rad = std::exp(U(-2, 2));
            const V3 seen = w + InBall() * h.r + to * U(0, 12.5), c = seen + dir * -U(0, 80) + InBall() * rad;
            const float ball[4] = {static_cast<float>(c.x), static_cast<float>(c.y), static_cast<float>(c.z), static_cast<float>(rad / 1.1)};
            check(ReachesShaft(ball, h, toSun, 12.5, l, 0.001), "what shades a window's way to the sun is kept");
            const V3 off = Unit3(Cross(dir, to)), away = seen + off * (h.r + rad + 1.0) + off * U(h.r + 0.5, 50); // sideways, further than both reach
            const float other[4] = {static_cast<float>(away.x), static_cast<float>(away.y), static_cast<float>(away.z), static_cast<float>(rad / 1.1)};
            check(!ReachesShaft(other, h, toSun, 12.5, l, 0.001), "what stands beside it is not");
            const Across flat = AcrossOf(l, toSun, 12.5);
            const auto same = [&](const float* q) { // (where a millimetre of margin changes the answer it may go either way)
                const bool now = Touches(flat, SpotOf(flat, q, Grown(q, 0.01)), SpotOf(flat, h.c, h.r));
                return now == ReachesShaft(q, h, toSun, 12.5, l, 0.01) || ReachesShaft(q, h, toSun, 12.5, l, 0.011) != ReachesShaft(q, h, toSun, 12.5, l, 0.009);
            };
            check(same(ball) && same(other), "the test on the light's plane gives the same answer");
        }
        for (int i = 0; i < 100; i++) {
            const double x = eye.x + U(-800, 800), z = eye.z + U(-800, 800), y = eye.y - U(1, 60), a = U(4, 600), b = U(4, 600);
            const float rect[4] = {static_cast<float>(x), static_cast<float>(z), static_cast<float>(x + a), static_cast<float>(z + b)};
            bool seen = false;
            for (int k = 0; k < 200 && !seen; k++) seen = Inside(cam, {x + U(0, a), y + U(-2, 2), z + U(0, b)});
            if (seen) check(SeesRect(v, rect, static_cast<float>(y)), "water in the view is seen");
        }
    }
    float bad[16] = {};
    View v;
    double l[3], s;
    check(!ViewOf(bad, v) && !LightOf(bad, l, s), "nothing is no matrix");
    for (float& f : bad) f = std::numeric_limits<float>::quiet_NaN();
    check(!ViewOf(bad, v) && !LightOf(bad, l, s), "nor is what is not a number");
    float cam[16];
    Camera({0, 10, 0}, {0, 9, 10}, 0.8, 1.7, 0.1, 1000, cam);
    ViewOf(cam, v);
    const double down[3] = {0, -1, 0};
    const Reach r = ReachOf(v, down);
    const float nan = std::numeric_limits<float>::quiet_NaN(), lost[4] = {nan, nan, nan, 1}, flat[4] = {0, 0, -900, 0}, behind[4] = {0, 60, -20, 3}, above[4] = {0, 500, 40, 3}, below[4] = {0, -300, 40, 3};
    check(Reaches(r, lost, 0.5) && Reaches(r, flat, 0.5), "a caster of unknown place or size is kept");
    check(!Reaches(r, behind, 0.5) && Reaches(r, above, 0.5) && !Reaches(r, below, 0.5), "noon: behind and below are dropped, high above is kept");
    check(balls > 0 && kept < needed * 2, "most of what is kept is needed");
    std::printf("%ld checks, %ld failed (%ld casters: %ld needed, %ld kept)\n", checks, fails, balls, needed, kept);
    return fails ? 1 : 0;
}
