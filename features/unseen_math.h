#pragma once
// The maths of "Skip what is out of view" (features/unseen_draws.h, docs/features/performance/skip-out-of-view.md): what a camera can see, and which
// things the sun's light can still carry a shadow from into that view. No game and no D3D in here: tools/unseen_draws_test checks it.
//
// Everything is one-sided. A test may keep a thing that shows nothing (it is drawn, as before), and never drops one that could show.
#include <algorithm>
#include <cmath>

namespace UnseenMath {

struct Plane { // inside where At >= 0
    double x = 0, y = 0, z = 0, w = 0;
    double At(const float* p) const { return x * p[0] + y * p[1] + z * p[2] + w; }
};

inline bool Unit(Plane& p) {
    const double l = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    if (!(l > 1e-9) || !std::isfinite(l) || !std::isfinite(p.w)) return false;
    p.x /= l, p.y /= l, p.z /= l, p.w /= l;
    return true;
}

// The game's matrices take a row vector: clip = (x, y, z, 1) * m, so a clip axis is a column
inline Plane Column(const float* m, int c) { return {m[c], m[4 + c], m[8 + c], m[12 + c]}; }

// The four sides of a camera's view and its near end. The far end is left out (a thing behind it costs a draw, never a missing shadow)
struct View {
    Plane p[5];
};
inline bool ViewOf(const float* m, View& v) {
    const Plane w = Column(m, 3);
    const double persp = std::sqrt(w.x * w.x + w.y * w.y + w.z * w.z);
    if (!(persp > 0.9 && persp < 1.1)) return false; // not a camera with a perspective: nothing is known about it
    for (int i = 0; i < 4; i++) {
        const Plane a = Column(m, i / 2);
        const double s = i % 2 ? -1.0 : 1.0;
        v.p[i] = {w.x + s * a.x, w.y + s * a.y, w.z + s * a.z, w.w + s * a.w};
    }
    v.p[4] = Column(m, 2);
    for (Plane& p : v.p)
        if (!Unit(p)) return false;
    return true;
}

// The way the light travels (a unit vector, from the sun down) and the side of its square map in metres, from the matrix that draws the shadow map
inline bool LightOf(const float* m, double dir[3], double& side) {
    const Plane w = Column(m, 3);
    if (!(std::fabs(w.x) + std::fabs(w.y) + std::fabs(w.z) < 1e-4) || !(std::fabs(w.w - 1.0) < 1e-3)) return false; // the sun has no perspective
    Plane d = Column(m, 2), a = Column(m, 0);
    const double across = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    if (!Unit(d) || !(across > 1e-6)) return false;
    dir[0] = d.x, dir[1] = d.y, dir[2] = d.z, side = 2.0 / across;
    return true;
}

// Where a thing has to be for its shadow to reach the view: the view itself, pulled out towards the sun without end. Its walls are the view's own
// ones that the light leaves by, and between every wall it leaves by and every one it comes in by the plane through their edge that runs along the
// light. A shadow only ever moves along the light, so what is wholly outside one of these never gets in
struct Reach {
    Plane p[5 + 6];
    int n = 0;
};
inline Reach ReachOf(const View& v, const double l[3]) {
    Reach r;
    double d[5];
    for (int i = 0; i < 5; i++) {
        d[i] = v.p[i].x * l[0] + v.p[i].y * l[1] + v.p[i].z * l[2];
        if (d[i] <= 0.0) r.p[r.n++] = v.p[i];
    }
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 5; j++) {
            if (!(d[i] > 0.0) || !(d[j] < 0.0)) continue;
            const Plane &a = v.p[i], &b = v.p[j];
            Plane m = {d[i] * b.x - d[j] * a.x, d[i] * b.y - d[j] * a.y, d[i] * b.z - d[j] * a.z, d[i] * b.w - d[j] * a.w};
            if (m.x * m.x + m.y * m.y + m.z * m.z > 1e-12 && Unit(m)) r.p[r.n++] = m; // (two walls back to back along the light leave no plane)
        }
    return r;
}

// s: a ball round the thing, x y z radius. margin: metres more (soft edges read a little to the side)
inline double Grown(const float* s, double margin) { return s[3] * 1.1 + margin; }
inline bool Reaches(const Reach& r, const float* s, double margin) {
    if (!(s[3] > 0.0f)) return true; // no size known
    const double g = Grown(s, margin);
    for (int i = 0; i < r.n; i++)
        if (r.p[i].At(s) + g < 0.0) return false;
    return true;
}

// The way from a window to the sun (its roof's shade is read along it, in view or not): what casts onto any part of it is kept
struct Shaft {
    float c[3] = {0, 0, 0}; // the window's middle
    float r = 0.0f;         // its half diagonal
};
inline bool ReachesShaft(const float* s, const Shaft& w, const double toSun[3], double length, const double l[3], double margin) {
    double d[3] = {s[0] - w.c[0], s[1] - w.c[1], s[2] - w.c[2]}, e[3] = {toSun[0] * length, toSun[1] * length, toSun[2] * length};
    const double dl = d[0] * l[0] + d[1] * l[1] + d[2] * l[2], el = e[0] * l[0] + e[1] * l[1] + e[2] * l[2];
    double de = 0, ee = 0;
    for (int k = 0; k < 3; k++) d[k] -= dl * l[k], e[k] -= el * l[k], de += d[k] * e[k], ee += e[k] * e[k]; // both as the sun sees them
    const double t = ee > 1e-12 ? std::clamp(de / ee, 0.0, 1.0) : 0.0;
    double far2 = 0;
    for (int k = 0; k < 3; k++) far2 += (d[k] - t * e[k]) * (d[k] - t * e[k]);
    const double g = Grown(s, margin) + w.r;
    return !(far2 > g * g);
}
// The same test on the plane across the light: what is the same for the whole frame is worked out once
struct Across {
    double u[3] = {0, 0, 0}, v[3] = {0, 0, 0}; // two axes across the light
    double ex = 0, ey = 0, inv = 0;            // the way to the sun on them, 1 / its length squared (0: straight along the light)
};
struct Spot { double x = 0, y = 0, r = 0; };
inline Across AcrossOf(const double l[3], const double toSun[3], double length) { // l: a unit vector
    Across a;
    double h[3] = {0, 0, 0};
    h[std::fabs(l[0]) < 0.6 ? 0 : 1] = 1.0; // an axis well off the light
    a.u[0] = h[1] * l[2] - h[2] * l[1], a.u[1] = h[2] * l[0] - h[0] * l[2], a.u[2] = h[0] * l[1] - h[1] * l[0];
    const double n = std::sqrt(a.u[0] * a.u[0] + a.u[1] * a.u[1] + a.u[2] * a.u[2]);
    for (double& c : a.u) c /= n;
    a.v[0] = l[1] * a.u[2] - l[2] * a.u[1], a.v[1] = l[2] * a.u[0] - l[0] * a.u[2], a.v[2] = l[0] * a.u[1] - l[1] * a.u[0];
    for (int k = 0; k < 3; k++) a.ex += toSun[k] * length * a.u[k], a.ey += toSun[k] * length * a.v[k];
    const double ee = a.ex * a.ex + a.ey * a.ey;
    a.inv = ee > 1e-12 ? 1.0 / ee : 0.0;
    return a;
}
inline Spot SpotOf(const Across& a, const float* p, double r) {
    return {p[0] * a.u[0] + p[1] * a.u[1] + p[2] * a.u[2], p[0] * a.v[0] + p[1] * a.v[1] + p[2] * a.v[2], r};
}
// ball.r: Grown(ball, margin); window.r: the window's half diagonal. Kept when anything is not a number
inline bool Touches(const Across& a, const Spot& ball, const Spot& window) {
    const double dx = ball.x - window.x, dy = ball.y - window.y, t = std::clamp((dx * a.ex + dy * a.ey) * a.inv, 0.0, 1.0);
    const double fx = dx - t * a.ex, fy = dy - t * a.ey, g = ball.r + window.r;
    return !(fx * fx + fy * fy > g * g);
}

// A flat piece of water, x0 z0 x1 z1 at height y: may any of it (waves and all) be in the view?
inline constexpr double kWaves = 3.0;
inline bool SeesRect(const View& v, const float* r, float y) {
    const double x0 = std::min(r[0], r[2]) - kWaves, x1 = std::max(r[0], r[2]) + kWaves, z0 = std::min(r[1], r[3]) - kWaves, z1 = std::max(r[1], r[3]) + kWaves;
    for (const Plane& p : v.p) {
        const double most = p.x * (p.x > 0 ? x1 : x0) + p.z * (p.z > 0 ? z1 : z0) + p.y * (p.y > 0 ? y + kWaves : y - kWaves) + p.w;
        if (most < 0.0) return false;
    }
    return true;
}

} // namespace UnseenMath
