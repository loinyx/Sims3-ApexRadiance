#pragma once
// Sun Rays: the sun's view of the lot. An orthographic frame looking along the sun's direction over the lot's wall, roof and slab
// triangles (RtLampProxy::Mesh, in world space): a point P maps to (u, v) in 0..1 across the map and z in 0..1 along the sun's ray
// (0 = nearest the sun). A point is in the sun when the nearest triangle on its (u, v) is not closer to the sun than P by more than the
// bias. Pure functions, no game reads (tools/sun_windows_test checks them).
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace SunMap {

struct Frame {
    float r[3][4] = {}; // rows: u = r[0] . (P, 1), v = r[1] . (P, 1), z = r[2] . (P, 1)
    float depthSpan = 1.0f; // metres from z = 0 to z = 1
    bool valid = false;
};

inline void Cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// `verts`: 3 floats per vertex, `count` vertices; L: unit vector toward the sun. False when there is nothing to fit or the sun is level
inline bool Fit(const float* verts, size_t count, const float L[3], float pad, Frame& f) {
    f = Frame{};
    if (!verts || count == 0) return false;
    const float up[3] = {0.0f, 1.0f, 0.0f};
    float right[3];
    Cross(up, L, right);
    const float rl = std::sqrt(Dot(right, right));
    if (!(rl > 1e-4f)) return false; // the sun straight overhead: the frame's sideways axis is undefined
    for (float& x : right) x /= rl;
    float down[3];
    Cross(L, right, down); // the map's vertical axis, upward on the screen of the sun's view (L x right)
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (size_t i = 0; i < count; i++) {
        const float* p = verts + 3 * i;
        const float a = Dot(p, right), b = Dot(p, down), z = -Dot(p, L);
        lo[0] = std::min(lo[0], a), hi[0] = std::max(hi[0], a);
        lo[1] = std::min(lo[1], b), hi[1] = std::max(hi[1], b);
        lo[2] = std::min(lo[2], z), hi[2] = std::max(hi[2], z);
    }
    for (int k = 0; k < 3; k++) lo[k] -= pad, hi[k] += pad;
    const float da = hi[0] - lo[0], db = hi[1] - lo[1], dz = hi[2] - lo[2];
    if (!(da > 1e-3f) || !(db > 1e-3f) || !(dz > 1e-3f)) return false;
    for (int k = 0; k < 3; k++) {
        f.r[0][k] = right[k] / da;
        f.r[1][k] = -down[k] / db; // v grows downward in a texture
        f.r[2][k] = -L[k] / dz;
    }
    f.r[0][3] = -lo[0] / da;
    f.r[1][3] = hi[1] / db;
    f.r[2][3] = -lo[2] / dz;
    f.depthSpan = dz;
    f.valid = true;
    return true;
}

inline void Apply(const Frame& f, const float P[3], float& u, float& v, float& z) {
    u = f.r[0][0] * P[0] + f.r[0][1] * P[1] + f.r[0][2] * P[2] + f.r[0][3];
    v = f.r[1][0] * P[0] + f.r[1][1] * P[1] + f.r[1][2] * P[2] + f.r[1][3];
    z = f.r[2][0] * P[0] + f.r[2][1] * P[1] + f.r[2][2] * P[2] + f.r[2][3];
}

// The share of a bias in map depth for a bias in metres
inline float BiasOf(const Frame& f, float metres) { return metres / f.depthSpan; }

} // namespace SunMap
