#pragma once
// Sun Rays: the glazed openings of the active lot as world-space quads, and the CPU reference of where the sun's light
// through one lands (docs/features/sun-rays.md). POD and inline functions only, no game reads: the in-game code
// (patches/sun_rays_patch.cpp) feeds it the occluder lot of Real-time outdoor lamps (RtLampProxy::Lot) and the offline
// harness (tools/sun_windows_test) tests it directly. The pixel shader repeats Hit(); keep them equal.
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>
#include <vector>
#include "rt_lamp_proxy.h"

namespace SunWindows {

constexpr float kMinWidth = 0.15f; // m: narrower openings are slits and are skipped
constexpr float kMinHeight = 0.15f;

// One opening: its bottom corner `a`, the span along its width `u` and the span up its height `v`, world space (metres)
struct Row {
    float a[3] = {}, u[3] = {}, v[3] = {};
};
// Whether p lies inside the row's rectangle (a margin wider) and near its plane
inline bool InRow(const Row& r, const float p[3], float margin) {
    for (int k = 0; k < 3; k++) { // (far off, most of the time)
        const float q = p[k] - r.a[k], most = 1.5f * margin + 0.5f;
        if (q < std::min(r.u[k], 0.0f) + std::min(r.v[k], 0.0f) - most || q > std::max(r.u[k], 0.0f) + std::max(r.v[k], 0.0f) + most) return false;
    }
    const float uu = r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2], vv = r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2];
    if (!(uu > 1e-6f) || !(vv > 1e-6f)) return false;
    const float q[3] = {p[0] - r.a[0], p[1] - r.a[1], p[2] - r.a[2]};
    const float wu = std::sqrt(uu), hv = std::sqrt(vv);
    const float su = (q[0] * r.u[0] + q[1] * r.u[1] + q[2] * r.u[2]) / wu, sv = (q[0] * r.v[0] + q[1] * r.v[1] + q[2] * r.v[2]) / hv;
    const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f)) return false;
    const float dist = std::fabs(q[0] * n[0] + q[1] * n[1] + q[2] * n[2]) / nl;
    return su >= -margin && su <= wu + margin && sv >= -margin && sv <= hv + margin && dist < 0.5f;
}

// The lot's matrix rows hold lot = world x rows (a rotation and a translation). False when the matrix is not one
inline bool LotToWorld(const RtLampProxy::Lot& lot, const float p[3], float out[3], bool direction) {
    const auto& m = lot.worldToLot;
    for (int i = 0; i < 3; i++) {
        double dot = 0.0;
        for (int k = 0; k < 3; k++) dot += double(m[i][k]) * double(p[k] - (direction ? 0.0f : m[3][k]));
        out[i] = static_cast<float>(dot);
    }
    return true;
}

// True when the three rows are orthonormal (so the transpose is the inverse)
inline bool RigidLot(const RtLampProxy::Lot& lot) {
    const auto& m = lot.worldToLot;
    for (int i = 0; i < 3; i++)
        for (int j = i; j < 3; j++) {
            double d = 0.0;
            for (int k = 0; k < 3; k++) d += double(m[i][k]) * double(m[j][k]);
            if (std::fabs(d - (i == j ? 1.0 : 0.0)) > 1e-3) return false;
        }
    return true;
}

// The roofed rooms of a storey that stand open to the air, sorted: a covered porch behind half walls or railings is a room to the game, and its light is the
// day's. Two tile sides or more, with no wall a head high on them, lead from such a room to where there is no roofed room. below, open: the storey under it and
// the rooms open to the one above them, sorted: over such a room is the inside of the house, which a gallery looks onto
inline std::vector<std::pair<int, int>> AirRooms(const RtLampProxy::Story& s, const RtLampProxy::Story* below = nullptr, const std::vector<std::pair<int, int>>& open = {}) {
    std::vector<std::pair<int, int>> out;
    const int w = s.w, h = s.h;
    const size_t tiles = w > 0 && h > 0 ? static_cast<size_t>(w) * h : 0;
    if (!tiles || s.room.size() != 4 * tiles || s.roofed.size() != tiles) return out;
    RtLampProxy::Story tall;
    tall.w = w, tall.h = h;
    for (const RtLampProxy::Edge& e : s.edges) {
        if (std::max({e.topL, e.topM, e.topR}) - e.base < 1.5f) continue;
        const int n = std::clamp(static_cast<int>(std::lround(std::max(std::fabs(e.x1 - e.x0), std::fabs(e.z1 - e.z0)))), 1, 256); // (WallSides takes a tile at a time)
        for (int i = 0; i < n; i++) {
            RtLampProxy::Edge& one = tall.edges.emplace_back();
            const float a = static_cast<float>(i) / n, b = static_cast<float>(i + 1) / n;
            one.x0 = e.x0 + a * (e.x1 - e.x0), one.z0 = e.z0 + a * (e.z1 - e.z0), one.x1 = e.x0 + b * (e.x1 - e.x0), one.z1 = e.z0 + b * (e.z1 - e.z0);
        }
    }
    std::vector<uint8_t> wz, wx, dg;
    RtLampProxy::WallSides(tall, wz, wx, &dg);
    const auto room = [&](int x, int z, int q) {
        const size_t t = static_cast<size_t>(z) * w + x;
        return x >= 0 && z >= 0 && x < w && z < h && ((s.roofed[t] >> q) & 1u) ? std::max(s.room[4 * t + q], 0) : 0;
    };
    const bool under = below && below->w == w && below->h == h && below->room.size() == 4 * tiles && below->roofed.size() == tiles;
    const auto air = [&](int x, int z, int q) {
        if (room(x, z, q) > 0) return false;
        const size_t t = static_cast<size_t>(z) * w + x;
        return !(under && !RtLampProxy::PlacedQ(s, x, z, q) && x >= 0 && z >= 0 && x < w && z < h && ((below->roofed[t] >> q) & 1u) && std::binary_search(open.begin(), open.end(), std::make_pair(below->story, static_cast<int>(below->room[4 * t + q]))));
    };
    std::map<int, int> sides;
    for (int z = 0; z < h; z++)
        for (int x = 0; x < w; x++)
            for (int q = 0; q < 4; q++) { // (quadrants: 0 at the tile's low z, 1 its high x, 2 its high z, 3 its low x)
                const int r = room(x, z, q);
                if (r <= 0) continue;
                const size_t t = static_cast<size_t>(z) * w + x;
                const bool shut = q == 0 ? wz[t] : q == 2 ? wz[t + w] : wx[static_cast<size_t>(z) * (w + 1) + x + (q == 1)];
                if (!shut && air(x + (q == 1) - (q == 3), z + (q == 2) - (q == 0), (q + 2) & 3)) sides[r]++;
                for (const int o : {(q + 1) & 3, (q + 3) & 3}) // (across the tile's own corners, where a wall may run on the diagonal)
                    if (!dg[2 * t + (((o == ((q + 1) & 3) ? q : o) & 1) ? 0 : 1)] && air(x, z, o)) sides[r]++;
            }
    for (const auto& [r, n] : sides)
        if (n >= 2) out.emplace_back(s.story, r);
    return out;
}

// Every cut in the lot's walls that something stands in, in world space (none for a lot matrix that is not rigid). through: the sun comes in by it whatever
// stands there: a window, a glazed door, an arch. A closed door is given as well, for the glass it may have
struct Cut {
    Row row;
    uint8_t kind = 0; // RtLampProxy::Edge::kind
    bool through = false;
};
inline std::vector<Cut> Cuts(const RtLampProxy::Lot& lot) {
    std::vector<Cut> cuts;
    if (!RigidLot(lot)) return cuts;
    for (const auto& s : lot.stories)
        for (const auto& e : s.edges) {
            Cut c;
            c.kind = e.kind;
            c.through = e.open && (e.glazed || e.kind == RtLampProxy::kArchCut);
            if (!c.through && e.kind != RtLampProxy::kDoorCut) continue;
            const RtLampProxy::Opening o = e.open ? e.o : RtLampProxy::Opening{}; // (a closed door says no shape: a door's usual one)
            const float dx = e.x1 - e.x0, dz = e.z1 - e.z0;
            const float head = *std::max_element(o.head, o.head + RtLampProxy::kProfile);
            const float h = head - o.sill;
            const float w = std::sqrt(dx * dx + dz * dz) * (o.u1 - o.u0);
            if (!(w >= kMinWidth) || !(h >= kMinHeight)) continue;
            const float a[3] = {e.x0 + o.u0 * dx, e.base + o.sill, e.z0 + o.u0 * dz};
            const float u[3] = {(o.u1 - o.u0) * dx, 0.0f, (o.u1 - o.u0) * dz};
            const float v[3] = {0.0f, h, 0.0f};
            LotToWorld(lot, a, c.row.a, false);
            LotToWorld(lot, u, c.row.u, true);
            LotToWorld(lot, v, c.row.v, true);
            cuts.push_back(c);
        }
    return cuts;
}
// The ones the sun comes in by
inline std::vector<Row> Build(const RtLampProxy::Lot& lot) {
    std::vector<Row> rows;
    for (const Cut& c : Cuts(lot))
        if (c.through) rows.push_back(c.row);
    return rows;
}

// Every glass pane of the lot (the game's window lights, RtLampProxy::GlassPane) as a world-space quad. A pane's longer
// vertical axis is its height; skylights (no near-vertical axis) are left out. The two lights of a pane's faces, 0.1 m apart on its
// normal, give one quad (their mean). None for a lot matrix that is not rigid or a lot with no sized pane
inline std::vector<Row> BuildPanes(const RtLampProxy::Lot& lot) {
    std::vector<Row> rows;
    if (!RigidLot(lot)) return rows;
    struct Q {
        float c[3], u[3], v[3];
    };
    std::vector<Q> quads;
    for (const auto& p : lot.panes) {
        const float* up = std::fabs(p.a1[1]) >= std::fabs(p.a2[1]) ? p.a1 : p.a2;
        const float* side = up == p.a1 ? p.a2 : p.a1;
        const float hu = up == p.a1 ? p.h1 : p.h2, hs = up == p.a1 ? p.h2 : p.h1;
        if (std::fabs(up[1]) < 0.7f) continue;
        const float sgn = up[1] < 0.0f ? -1.0f : 1.0f;
        Q q;
        for (int k = 0; k < 3; k++) {
            q.c[k] = p.c[k];
            q.v[k] = up[k] * sgn * 2.0f * hu;
            q.u[k] = side[k] * 2.0f * hs;
        }
        bool merged = false;
        for (Q& o : quads) { // the other face's light: same size, centres within 0.15 m
            const float d[3] = {o.c[0] - q.c[0], o.c[1] - q.c[1], o.c[2] - q.c[2]};
            const bool close = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < 0.15f * 0.15f;
            const float ou = o.u[0] * q.u[0] + o.u[1] * q.u[1] + o.u[2] * q.u[2];
            const float lu = std::sqrt((q.u[0] * q.u[0] + q.u[1] * q.u[1] + q.u[2] * q.u[2]) * (o.u[0] * o.u[0] + o.u[1] * o.u[1] + o.u[2] * o.u[2]));
            const float lenDiff = std::fabs(std::sqrt(o.u[0] * o.u[0] + o.u[1] * o.u[1] + o.u[2] * o.u[2]) - std::sqrt(q.u[0] * q.u[0] + q.u[1] * q.u[1] + q.u[2] * q.u[2]));
            if (close && lu > 0.0f && std::fabs(ou) > 0.98f * lu && lenDiff < 0.05f && std::fabs(o.v[1] - q.v[1]) < 0.05f) {
                for (int k = 0; k < 3; k++) o.c[k] = 0.5f * (o.c[k] + q.c[k]);
                merged = true;
                break;
            }
        }
        if (!merged) quads.push_back(q);
    }
    for (const Q& q : quads) {
        const float w = std::sqrt(q.u[0] * q.u[0] + q.u[1] * q.u[1] + q.u[2] * q.u[2]), h = std::sqrt(q.v[0] * q.v[0] + q.v[1] * q.v[1] + q.v[2] * q.v[2]);
        if (!(w >= kMinWidth) || !(h >= kMinHeight)) continue;
        const float a[3] = {q.c[0] - 0.5f * q.u[0] - 0.5f * q.v[0], q.c[1] - 0.5f * q.u[1] - 0.5f * q.v[1], q.c[2] - 0.5f * q.u[2] - 0.5f * q.v[2]};
        Row& r = rows.emplace_back();
        LotToWorld(lot, a, r.a, false);
        LotToWorld(lot, q.u, r.u, true);
        LotToWorld(lot, q.v, r.v, true);
    }
    return rows;
}

// How much of the sun's patches and of the moon's shows (0..1). hour: the game's clock; dawn, dusk: the day's edges, where the game changes from one light
// to the other; night: the light it has now; level: its smooth night (0 day .. 1), used when the clock and the edges do not agree with that light
inline void DayParts(float hour, float dawn, float dusk, bool night, float level, float& day, float& dark) {
    constexpr float kSunRamp = 1.25f, kMoonRamp = 0.5f; // game hours
    const auto ramp = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); };
    day = night ? 0.0f : 1.0f - ramp(level), dark = night ? 1.0f : 0.0f;
    if (!std::isfinite(hour) || !std::isfinite(dawn) || !std::isfinite(dusk) || hour < 0.0f || hour > 24.0f || !(dusk - dawn > 1.0f) || !(dusk - dawn < 23.0f)) return;
    if ((hour < dawn || hour > dusk) != night) return;
    const auto wrap = [](float x) { return x < 0.0f ? x + 24.0f : x; };
    if (night) dark = ramp(std::min(wrap(hour - dusk), wrap(dawn - hour)) / kMoonRamp);
    else day = ramp(std::min(hour - dawn, dusk - hour) / kSunRamp);
}

// How much of the light comes straight from the sun. part: how much of each weather there is (clear, partly cloudy, overcast, stormy, the world's own), whole: their sum
inline float DirectShare(const float part[5], float whole) {
    constexpr float kDirect[5] = {1.0f, 0.85f, 0.3f, 0.1f, 1.0f};
    float sum = 0.0f;
    for (int i = 0; i < 5; i++) {
        if (!(part[i] >= 0.0f)) return 1.0f;
        sum += part[i] * kDirect[i];
    }
    return whole > 1e-3f && std::isfinite(sum / whole) ? std::clamp(sum / whole, 0.0f, 1.0f) : 1.0f;
}

// The share of the light at d metres inside a soft edge e metres wide: an S-curve, so neither end of it shows as a line (the shader's Rim)
inline float Rim(float d, float e) {
    const float x = std::clamp(d / e + 0.5f, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

// The shader's form of a row for one sun direction L (unit, toward the sun): everything that does not depend on the pixel is worked
// out here. With P the pixel's world position: t = N.w - dot(N.xyz, P) is the distance along L to the opening's plane (N zero when
// the sun is in the plane); su = dot(P, U.xyz) + U.w + t * X.x and sv = dot(P, V.xyz) + V.w + t * X.y are the hit's metres along the
// width and up; X.z and X.w are the width and the height.
struct Packed {
    float N[4] = {}, U[4] = {}, V[4] = {}, X[4] = {};
};
inline Packed Pack(const Row& r, const float L[3]) {
    Packed k;
    const float wu = std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), hv = std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]);
    if (!(wu > 1e-6f) || !(hv > 1e-6f)) return k;
    float ud[3], vd[3];
    for (int i = 0; i < 3; i++) ud[i] = r.u[i] / wu, vd[i] = r.v[i] / hv;
    float n[3] = {ud[1] * vd[2] - ud[2] * vd[1], ud[2] * vd[0] - ud[0] * vd[2], ud[0] * vd[1] - ud[1] * vd[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-6f)) return k;
    for (float& x : n) x /= nl;
    const float dl = n[0] * L[0] + n[1] * L[1] + n[2] * L[2];
    if (std::fabs(dl) >= 1e-4f) {
        const float inv = 1.0f / dl, na = n[0] * r.a[0] + n[1] * r.a[1] + n[2] * r.a[2];
        for (int i = 0; i < 3; i++) k.N[i] = n[i] * inv;
        k.N[3] = na * inv;
    }
    for (int i = 0; i < 3; i++) k.U[i] = ud[i], k.V[i] = vd[i];
    k.U[3] = -(ud[0] * r.a[0] + ud[1] * r.a[1] + ud[2] * r.a[2]);
    k.V[3] = -(vd[0] * r.a[0] + vd[1] * r.a[1] + vd[2] * r.a[2]);
    k.X[0] = ud[0] * L[0] + ud[1] * L[1] + ud[2] * L[2];
    k.X[1] = vd[0] * L[0] + vd[1] * L[1] + vd[2] * L[2];
    k.X[2] = wu, k.X[3] = hv;
    return k;
}
// An opening's own shadow picture: what the sun sees through it. A world point goes to clip space so that the picture covers the opening exactly
// (across su / width, down sv / height, as the shader reads it) and depth runs from nearT to farT metres along the sun's ray, counted from
// the opening's plane, positive into the room. nearT and farT below 0 give what stands outside. m: clip = m x (P, 1), rows. False when the sun
// lies in the opening's plane.
inline bool PictureMatrix(const Packed& k, float nearT, float farT, int width, int height, double m[16]) {
    if (!(k.X[2] > 0.0f) || !(k.X[3] > 0.0f) || (k.N[0] == 0.0f && k.N[1] == 0.0f && k.N[2] == 0.0f) || nearT == farT) return false;
    const double w = k.X[2], h = k.X[3], span = double(farT) - nearT;
    for (int j = 0; j < 4; j++) {
        const double t = j < 3 ? -double(k.N[j]) : double(k.N[3]);
        m[j] = 2.0 * (k.U[j] + t * k.X[0]) / w;
        m[4 + j] = -2.0 * (k.V[j] + t * k.X[1]) / h;
        m[8 + j] = t / span;
        m[12 + j] = j == 3;
    }
    m[3] -= 1.0 + 1.0 / width; // (half a pixel: Direct3D 9 puts a pixel's centre on the whole number)
    m[7] += 1.0 + 1.0 / height;
    m[11] -= nearT / span;
    return true;
}
// What stands beside an opening read from another plane of the same window (`from`, whose opening is `of`), as it is for `to`'s, added to that one's: the game
// draws the inner and the outer face of some windows as two models, each with its half of the frame
template <class Frame> void JoinFrames(const Row& r, Frame& to, const Row& of, const Frame& from, const float (&lean)[5]) {
    float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]}, d[3], off = 0.0f, past[4] = {};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), wu = std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), hv = std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]);
    if (!(nl > 1e-6f)) return;
    for (int i = 0; i < 3; i++) d[i] = of.a[i] - r.a[i], off += d[i] * n[i] / nl;
    for (int i = 0; i < 3; i++) { // (how far each of its sides lies outside of the other's)
        past[0] -= d[i] * r.u[i] / wu, past[1] += (d[i] + of.u[i]) * r.u[i] / wu;
        past[2] -= d[i] * r.v[i] / hv, past[3] += (d[i] + of.v[i]) * r.v[i] / hv;
    }
    past[1] -= wu, past[3] -= hv;
    for (int side = 0; side < 4; side++)
        for (int front = 0; front < 2; front++)
            for (int k = 0; k < 5; k++)
                if (const float x = from.most[side][front][k]; x > 0.0f) to.most[side][front][k] = std::max(to.most[side][front][k], x + (front ? off : -off) * lean[k] - past[side]);
}
// How long the sun's ray is for one metre straight in from the opening's plane
inline float RayPerMetre(const Packed& k) { return std::sqrt(k.N[0] * k.N[0] + k.N[1] * k.N[1] + k.N[2] * k.N[2]); }
// The part of an opening (out: m across and up, from .. to) that light from L gets through; frame: a WindowMask::Frame. The window's picture is a look straight
// through the opening, and its frame and its sill are as deep as the wall: light that comes at a slant loses a strip at the side it leans to by what stands
// inside of the opening's plane, and one at the other side by what stands outside. deep: how far in the former stands, m along the ray, across and up: it is lit
// itself. With that it is the same light whichever plane is taken: the game draws one
// pane or the other of a window, 0.1 m apart, by the side the camera is on, and the patch moved with it, a strip of it past the frame's own shadow
template <class Frame> void Through(const Row& r, const Packed& k, const float L[3], const Frame& frame, float out[4], float deep[2]) {
    out[0] = out[1] = 0.0f, out[2] = k.X[2], out[3] = k.X[3];
    const float perM = RayPerMetre(k);
    const bool front = (r.u[1] * r.v[2] - r.u[2] * r.v[1]) * L[0] + (r.u[2] * r.v[0] - r.u[0] * r.v[2]) * L[1] + (r.u[0] * r.v[1] - r.u[1] * r.v[0]) * L[2] > 0.0f; // it comes from the side cross(u, v) points to
    for (int ax = 0; ax < 2; ax++) {
        const float across = -k.X[ax] * perM, lean = std::fabs(across); // m, for each metre straight in
        const int to = across > 0.0f ? 1 : 0;                           // the side it leans to
        const float in = frame.Loss(ax * 2 + to, !front, lean), before = frame.Loss(ax * 2 + 1 - to, front, lean);
        out[ax] += to ? before : in, out[ax + 2] -= to ? in : before;
        deep[ax] = perM * frame.Depth(ax * 2 + to, !front);
    }
}

// ---- a lamp's light out of a window ----
// A lamp stands close to the window, so its light spreads from there: the opening seen from the lamp, and every place past the opening's plane told by where
// its line to the lamp crosses the opening. t = dot(N.xyz, P) + N.w is how far past the plane P lies (m, straight out, on the side away from the lamp), and
// with f = t / (back + t) the line crosses at su = lerp(dot(P, U.xyz) + U.w, X.x, f) along the width and sv = lerp(dot(P, V.xyz) + V.w, X.y, f) up it
struct LampView {
    float N[4] = {}, U[4] = {}, V[4] = {}, X[4] = {}; // X: the lamp's own place along the width and up, then the width and the height
    float back = 0.0f;                                 // m from the lamp to the plane; 0: no view (the lamp in the plane, an opening with no size)
};
inline LampView ViewFrom(const Row& r, const float lamp[3]) {
    LampView k;
    const float wu = std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), hv = std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]);
    if (!(wu > 1e-6f) || !(hv > 1e-6f)) return k;
    float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-8f)) return k;
    float to = 0.0f, su = 0.0f, sv = 0.0f;
    for (int i = 0; i < 3; i++) to += n[i] / nl * (lamp[i] - r.a[i]), su += r.u[i] / wu * (lamp[i] - r.a[i]), sv += r.v[i] / hv * (lamp[i] - r.a[i]);
    if (std::fabs(to) < 1e-3f) return k;
    const float out = to > 0.0f ? -1.0f : 1.0f;
    for (int i = 0; i < 3; i++) k.N[i] = out * n[i] / nl, k.U[i] = r.u[i] / wu, k.V[i] = r.v[i] / hv;
    for (int i = 0; i < 3; i++) k.N[3] -= k.N[i] * r.a[i], k.U[3] -= k.U[i] * r.a[i], k.V[3] -= k.V[i] * r.a[i];
    k.X[0] = su, k.X[1] = sv, k.X[2] = wu, k.X[3] = hv;
    k.back = std::fabs(to);
    return k;
}
// Where the line from p to the lamp crosses the opening: q = su, sv, t (nothing to cross at or behind the lamp: false)
inline bool LampCross(const LampView& k, const float p[3], float q[3]) {
    q[2] = k.N[0] * p[0] + k.N[1] * p[1] + k.N[2] * p[2] + k.N[3];
    const float w = k.back + q[2];
    if (!(w > 1e-4f)) return false;
    const float f = q[2] / w, u = k.U[0] * p[0] + k.U[1] * p[1] + k.U[2] * p[2] + k.U[3], v = k.V[0] * p[0] + k.V[1] * p[1] + k.V[2] * p[2] + k.V[3];
    q[0] = u + (k.X[0] - u) * f, q[1] = v + (k.X[1] - v) * f;
    return true;
}
// Whether a ball round c lies wholly outside of the cone from the lamp through the opening, or not between nearT and farT past its plane
inline bool LampMisses(const LampView& k, const float c[3], float radius, float nearT, float farT) {
    const float t = k.N[0] * c[0] + k.N[1] * c[1] + k.N[2] * c[2] + k.N[3];
    if (t + radius < nearT || t - radius > farT) return true;
    for (int i = 0; i < 2; i++) { // the two sides of the width, then of the height: planes through the lamp and one edge of the opening
        const float* a = i ? k.V : k.U;
        const float x = a[0] * c[0] + a[1] * c[1] + a[2] * c[2] + a[3], at = k.X[i], size = k.X[2 + i];
        if ((x * k.back + at * t) / std::sqrt(k.back * k.back + at * at) < -radius) return true;
        if (((size - x) * k.back + (size - at) * t) / std::sqrt(k.back * k.back + (size - at) * (size - at)) < -radius) return true;
    }
    return false;
}
// All the light a window gets from its room, taken as coming from one place: the middle of the lamps, each counting for what it sends to the window, and as
// wide as they lie apart, so that one lamp throws a clear shape and many a blurred one. Places are counted from the opening's middle; in: unit, into the room
struct LampSum {
    float light[3] = {}, at[3] = {}, square = 0.0f, whole = 0.0f;
    void Add(const float p[3], float size, const float e[3]) { // e: its light on the pane
        const float w = std::max({e[0], e[1], e[2]});
        if (!(w > 0.0f)) return;
        whole += w, square += w * (size * size + p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        for (int i = 0; i < 3; i++) light[i] += e[i], at[i] += w * p[i];
    }
    // power: its light at one metre, facing it. False when there is none
    bool Result(const float in[3], float lamp[3], float& size, float power[3]) const {
        constexpr float kNearest = 0.6f, kFlattest = 0.35f; // (nearer to the pane or flatter along it than that, its light would fan out over the whole wall)
        if (!(whole > 1e-6f)) return false;
        float d2 = 0.0f, back = 0.0f;
        for (int i = 0; i < 3; i++) lamp[i] = at[i] / whole, d2 += lamp[i] * lamp[i], back += lamp[i] * in[i];
        size = std::sqrt(std::max(square / whole - d2, 0.0f));
        const float push = std::max(kNearest - back, 0.0f);
        d2 = 0.0f;
        for (int i = 0; i < 3; i++) lamp[i] += push * in[i], d2 += lamp[i] * lamp[i];
        const float facing = std::max((back + push) / std::sqrt(d2), kFlattest);
        for (int i = 0; i < 3; i++) power[i] = light[i] / facing * d2;
        return true;
    }
};

// The opening's shadow picture from the lamp's place: across su / width, down sv / height (as PictureMatrix), from nearT to farT metres past the plane
// (below 0: on the lamp's side). Its depth is far / (far - near) (1 - near / w), w, near and far counted from the lamp. m: clip = m x (P, 1), rows
inline bool LampPictureMatrix(const LampView& k, float nearT, float farT, int width, int height, double m[16]) {
    const double nw = double(k.back) + nearT, fw = double(k.back) + farT;
    if (!(k.back > 0.0f) || !(nw > 1e-3) || !(fw > nw)) return false;
    for (int j = 0; j < 4; j++) {
        const double t = k.N[j], w = t + (j == 3 ? double(k.back) : 0.0);
        m[j] = 2.0 * (k.U[j] * double(k.back) + k.X[0] * t) / k.X[2] - (1.0 + 1.0 / width) * w; // (half a pixel, as PictureMatrix)
        m[4 + j] = -2.0 * (k.V[j] * double(k.back) + k.X[1] * t) / k.X[3] + (1.0 + 1.0 / height) * w;
        m[8 + j] = fw / (fw - nw) * (w - (j == 3 ? nw : 0.0));
        m[12 + j] = w;
    }
    return true;
}
// That depth at t metres past the plane, in a picture that runs from nearT to farT
inline float LampDepth(const LampView& k, float nearT, float farT, float t) {
    const float nw = k.back + nearT, fw = k.back + farT;
    return fw / (fw - nw) * (1.0f - nw / (k.back + t));
}

// What the pixel shader does with a Packed row (the CPU reference of the shader; reach: m behind the opening, edge: the soft rim)
inline float HitPacked(const Packed& k, const float p[3], float reach, float edge) {
    const float t = k.N[3] - (k.N[0] * p[0] + k.N[1] * p[1] + k.N[2] * p[2]);
    if (!(t > 0.0f && t < reach)) return 0.0f;
    const float su = p[0] * k.U[0] + p[1] * k.U[1] + p[2] * k.U[2] + k.U[3] + t * k.X[0];
    const float sv = p[0] * k.V[0] + p[1] * k.V[1] + p[2] * k.V[2] + k.V[3] + t * k.X[1];
    const float e = std::max(edge, 1e-4f);
    const auto ramp = [e](float d) { return Rim(d, e); };
    return ramp(su) * ramp(k.X[2] - su) * ramp(sv) * ramp(k.X[3] - sv);
}

// The share of the sun through `r` that reaches the world point p: the ray from p toward the sun (unit vector L) must
// cross the opening's rectangle. edge: m, the soft rim at the opening's border. 1 inside, 0 outside, a ramp between.
// (No roof, wall or furniture test: later phases.)
inline float Hit(const Row& r, const float p[3], const float L[3], float edge) {
    const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]};
    const float nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (!(nl > 1e-8f)) return 0.0f;
    const float nn[3] = {n[0] / nl, n[1] / nl, n[2] / nl};
    const float dl = nn[0] * L[0] + nn[1] * L[1] + nn[2] * L[2];
    if (std::fabs(dl) < 1e-4f) return 0.0f; // the sun in the opening's plane
    const float t = (nn[0] * (r.a[0] - p[0]) + nn[1] * (r.a[1] - p[1]) + nn[2] * (r.a[2] - p[2])) / dl;
    if (!(t > 0.0f)) return 0.0f;
    const float q[3] = {p[0] + L[0] * t - r.a[0], p[1] + L[1] * t - r.a[1], p[2] + L[2] * t - r.a[2]};
    const float uu = r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2], vv = r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2];
    const float su = (q[0] * r.u[0] + q[1] * r.u[1] + q[2] * r.u[2]) / std::sqrt(uu); // metres along the width
    const float sv = (q[0] * r.v[0] + q[1] * r.v[1] + q[2] * r.v[2]) / std::sqrt(vv); // metres up
    const float wu = std::sqrt(uu), hv = std::sqrt(vv);
    const float e = std::max(edge, 1e-4f);
    const auto ramp = [e](float d) { return Rim(d, e); };
    return ramp(su) * ramp(wu - su) * ramp(sv) * ramp(hv - sv);
}

// What a volume covers of the screen (pixels): the places its corners come out at, and once closed a convex outline round them, its corners in turn
struct Outline {
    static constexpr int kMost = 48;
    double at[kMost][2];
    int n = 0;
    void Add(double x, double y) {
        if (n < kMost) at[n][0] = x, at[n][1] = y, n++;
    }
    void Close(double grow, double W, double H) { // `grow` pixels further out, and cut to the screen
        Wrap(grow);
        const double c[4][2] = {{0.0, 0.0}, {W, 0.0}, {W, H}, {0.0, H}};
        for (int i = 0; i < 4 && n > 2; i++) Cut(c[i], c[(i + 1) & 3]);
    }
    void Cut(const Outline& by) { // (both closed)
        for (int i = 0; i < by.n && n > 2; i++) Cut(by.at[i], by.at[i + 1 < by.n ? i + 1 : 0]);
    }
    void Cut(const double a[2], const double b[2]) { // what lies on the inner side of the line from a to b stays
        double from[kMost][2], side[kMost];
        bool all = true;
        for (int i = 0; i < n; i++) side[i] = (b[0] - a[0]) * (at[i][1] - a[1]) - (b[1] - a[1]) * (at[i][0] - a[0]), all &= side[i] >= 0.0;
        if (all) return;
        const int had = n;
        std::copy_n(&at[0][0], 2 * had, &from[0][0]);
        n = 0;
        for (int i = 0; i < had; i++) {
            const int j = i + 1 < had ? i + 1 : 0;
            const double *p = from[i], *q = from[j], dp = side[i], dq = side[j];
            if (dp >= 0.0) Add(p[0], p[1]);
            if ((dp > 0.0 && dq < 0.0) || (dp < 0.0 && dq > 0.0)) Add(p[0] + (q[0] - p[0]) * (dp / (dp - dq)), p[1] + (q[1] - p[1]) * (dp / (dp - dq)));
        }
    }
    void Wrap(double grow) {
        double p[kMost][2], hull[2 * kMost + 2][2];
        int in = 0;
        for (int i = 0; i < n; i++) { // (from the left)
            int k = in++;
            for (; k > 0 && (p[k - 1][0] > at[i][0] || (p[k - 1][0] == at[i][0] && p[k - 1][1] > at[i][1])); k--) p[k][0] = p[k - 1][0], p[k][1] = p[k - 1][1];
            p[k][0] = at[i][0], p[k][1] = at[i][1];
        }
        int h = 0;
        const auto add = [&](const double* q, int low) {
            while (h >= low + 2 && (hull[h - 1][0] - hull[h - 2][0]) * (q[1] - hull[h - 2][1]) - (hull[h - 1][1] - hull[h - 2][1]) * (q[0] - hull[h - 2][0]) <= 0.0) h--;
            hull[h][0] = q[0], hull[h][1] = q[1], h++;
        };
        for (int i = 0; i < in; i++) add(p[i], 0);
        const int half = h - 1;
        for (int i = in - 2; i >= 0; i--) add(p[i], half);
        if (h > 1) h--; // (the first one again)
        // each corner moves out by the corners of a square that lie between the ways its two sides face
        const auto faces = [&](int i) { // the square's corner side i faces, counted round
            const double *a = hull[i], *b = hull[i + 1 < h ? i + 1 : 0], x = b[1] - a[1], y = a[0] - b[0];
            return y >= 0.0 ? (x >= 0.0 ? 0 : 1) : (x < 0.0 ? 2 : 3);
        };
        n = 0;
        for (int i = 0, from = h > 1 ? faces(h - 1) : 0; i < h; i++) {
            const int to = h > 1 ? faces(i) : 3;
            for (int f = from;; f = (f + 1) & 3) {
                Add(hull[i][0] + ((f == 0 || f == 3) ? grow : -grow), hull[i][1] + (f < 2 ? grow : -grow));
                if (f == to || grow == 0.0) break;
            }
            from = to;
        }
    }
};

// The screen box (pixels) of a volume with eight corners (two whose numbers differ in one bit share an edge), cut at the camera. shape: what it covers there
// is added to it. vp: clip = vp x world, rows. False when no part of it is on the screen.
constexpr double kBoxGrow = 6.0; // pixels
inline bool HullBox(const float vp[4][4], const float corner[8][3], float W, float H, float box[4], Outline* shape = nullptr) {
    constexpr double kNear = 0.01; // m in front of the camera
    Outline o;
    const auto add = [&](double x, double y, double w) { o.Add((x / w * 0.5 + 0.5) * W, (0.5 - y / w * 0.5) * H); };
    double q[8][3]; // the corners as the screen's x, y and w
    for (int c = 0; c < 8; c++) {
        const float* p = corner[c];
        for (int i = 0; i < 3; i++) {
            const float* row = vp[i < 2 ? i : 3];
            q[c][i] = double(row[0]) * p[0] + double(row[1]) * p[1] + double(row[2]) * p[2] + row[3];
        }
        if (q[c][2] > kNear) add(q[c][0], q[c][1], q[c][2]);
    }
    const int front = o.n;
    for (int c = 0; c < 8 && front && front < 8; c++) // an edge from in front of the camera to behind it counts up to the camera
        for (int bit = 1; bit < 8; bit <<= 1) {
            const double *a = q[c], *b = q[c ^ bit];
            if (!(a[2] > kNear) || b[2] > kNear) continue;
            const double t = (a[2] - kNear) / (a[2] - b[2]);
            add(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, kNear);
        }
    if (!front) return false; // (all behind the camera)
    double x0 = o.at[0][0], y0 = o.at[0][1], x1 = x0, y1 = y0;
    for (int i = 1; i < o.n; i++) x0 = std::min(x0, o.at[i][0]), x1 = std::max(x1, o.at[i][0]), y0 = std::min(y0, o.at[i][1]), y1 = std::max(y1, o.at[i][1]);
    box[0] = static_cast<float>(std::clamp<double>(x0 - kBoxGrow, 0.0, W)), box[1] = static_cast<float>(std::clamp<double>(y0 - kBoxGrow, 0.0, H));
    box[2] = static_cast<float>(std::clamp<double>(x1 + kBoxGrow, 0.0, W)), box[3] = static_cast<float>(std::clamp<double>(y1 + kBoxGrow, 0.0, H));
    if (!(box[2] > box[0] + 1.0f && box[3] > box[1] + 1.0f)) return false;
    for (int i = 0; i < o.n && shape; i++) shape->Add(o.at[i][0], o.at[i][1]);
    return true;
}

// The screen box of an opening's beam: its four corners (grow metres further out) and the same swept along the sun for the reach
inline bool BeamBox(const float vp[4][4], const Row& r, const float sun[3], float reach, float grow, float W, float H, float box[4], Outline* shape = nullptr) {
    const float gu = grow / std::max(std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), 1e-3f);
    const float gv = grow / std::max(std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]), 1e-3f);
    float p[8][3];
    for (int c = 0; c < 8; c++) {
        const float fu = (c & 1) ? 1.0f + gu : -gu, fv = (c & 2) ? 1.0f + gv : -gv, fs = (c & 4) ? reach : 0.0f;
        for (int k = 0; k < 3; k++) p[c][k] = r.a[k] + fu * r.u[k] + fv * r.v[k] - fs * sun[k]; // (into the room: away from the sun)
    }
    return HullBox(vp, p, W, H, box, shape);
}

// m past the opening to where its light, `power` a metre from the lamps (size: how wide they are), still shows, `end` metres at most: the shader's fall and
// fade, and the most its soft edges let through (in the middle of the opening). Keep it equal to LampPS: e and the clip
constexpr float kLampLeast = 0.006f; // (half an 8-bit step on a surface as bright as they are by night)
inline float LampReach(float power, const LampView& k, float size, float end) {
    float t = end;
    for (; t > 1.0f; t -= 0.25f) {
        const float x = std::clamp((t / end - 0.4f) / 0.6f, 0.0f, 1.0f), fade = 1.0f - x * x * (3.0f - 2.0f * x), w = k.back + t;
        if (!(power * fade > kLampLeast * w * w)) continue; // (the soft edges are looked at only where the light would show without them)
        const float e = 0.03f + 2.0f * size * t / w, a = Rim(0.5f * k.X[2], e), b = Rim(0.5f * k.X[3], e);
        if (power * fade * a * a * b * b > kLampLeast * w * w) break;
    }
    return std::min(t + 0.25f, end);
}

// The screen box of a lamp's light past the opening, reach metres out. size: how wide the lamps are. The light's soft edge ends 0.015 + size x t / (back + t) metres
// past the opening's (half the shader's e), which is a straight line out from the glass: the eight corners hold all of it
inline bool LampBox(const float vp[4][4], const Row& r, const LampView& k, const float lamp[3], float reach, float size, float W, float H, float box[4], Outline* shape = nullptr) {
    if (!(k.back > 0.0f)) return false;
    const float out = (k.back + reach) / k.back;
    float p[8][3];
    for (int c = 0; c < 8; c++) {
        const float grow = 0.015f + ((c & 4) ? size * reach / (k.back + reach) : 0.0f), gu = grow / k.X[2], gv = grow / k.X[3];
        const float fu = (c & 1) ? 1.0f + gu : -gu, fv = (c & 2) ? 1.0f + gv : -gv;
        for (int i = 0; i < 3; i++) {
            const float q = r.a[i] + fu * r.u[i] + fv * r.v[i];
            p[c][i] = (c & 4) ? lamp[i] + (q - lamp[i]) * out : q;
        }
    }
    return HullBox(vp, p, W, H, box, shape);
}

// The Soft glow's size: gd = (the way from the middle of the beam, level with the point)^2 / (6.76 sg^2), 0 at gd = 1 (the shader's)
inline float GlowSize(const Row& r, float spread) {
    const float wu = std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), hv = std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]);
    return 0.25f * std::max(wu, hv) + 0.4f * spread;
}
// Where a place is in the glow, for the pixel shader: each a sum over (P, 1). gd = across^2 + along^2; fall: how far past the beam's middle the beam has come
// there, 0 at 0.6 of its reach and 1 at 1.1. Everything is told level with the place: the middle of the beam moves over the floor as the height goes down
struct GlowSums {
    float across[4], along[4], fall[4];
};
inline GlowSums GlowOf(const Row& r, const float sun[3], float reach, float spread, float stretch) {
    const Packed k = Pack(r, sun);
    const double up = std::max(sun[1], 0.05f), flat = std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]), wide = 2.6 * GlowSize(r, spread), len = wide * std::max(stretch, 1.0f);
    const double ax = flat > 0.001 ? sun[0] / flat : 1.0, az = flat > 0.001 ? sun[2] / flat : 0.0; // (as GlowBox has it)
    double mid[3];
    for (int j = 0; j < 3; j++) mid[j] = r.a[j] + 0.5 * (double(r.u[j]) + r.v[j]);
    GlowSums g;
    for (int j = 0; j < 4; j++) {
        const auto axis = [&](int i) { return j == 3 ? -mid[i] : (j == i ? 1.0 : 0.0); };
        const double t = j == 3 ? k.N[3] : -k.N[j], past = t * (1.0 - sun[1] / up) - axis(1) / up; // m along the ray from the window's plane; and past the middle's own
        const double x = axis(0) + sun[0] * past, z = axis(2) + sun[2] * past;
        g.across[j] = static_cast<float>((x * az - z * ax) / wide);
        g.along[j] = static_cast<float>((x * ax + z * az) / len);
        g.fall[j] = static_cast<float>((past / reach - (j == 3 ? 0.6 : 0.0)) / 0.5);
    }
    return g;
}
// Where the glow can be in a window's room: metres along the width from the window's middle, straight in from it, and the floor's height under its bottom edge
struct GlowRoom {
    float s0, s1, in, sill;
};
// The screen box of its glow: a column round the middle of the beam, from where the beam ends up to a storey's height over the window. What is added to `shape` also
// ends where the window's room does (null: not known)
inline bool GlowBox(const float vp[4][4], const Row& r, const float sun[3], float reach, float spread, float stretch, float W, float H, float box[4], Outline* shape = nullptr, const GlowRoom* room = nullptr) {
    const float wide = 2.6f * GlowSize(r, spread), len = wide * std::max(stretch, 1.0f), up = std::max(sun[1], 0.05f), flat = std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]);
    float top = std::min(3.0f, len * up / std::max(flat, 0.01f)), low = -1.1f * reach * up; // (over the middle, the beam's line runs back out of the window)
    const float ax = flat > 0.001f ? sun[0] / flat : 1.0f, az = flat > 0.001f ? sun[2] / flat : 0.0f; // the sun's path across the floor: only that way it is stretched
    if (room && !(r.v[1] > 0.0f && std::fabs(r.v[0]) + std::fabs(r.v[2]) + std::fabs(r.u[1]) < 0.01f)) room = nullptr; // (a window that does not stand upright)
    if (room) top = std::min(top, 2.95f - room->sill - 0.5f * r.v[1]), low = std::max(low, -0.5f - room->sill - 0.5f * r.v[1]);
    if (!(top > low)) return false;
    float p[8][3];
    for (int c = 0; c < 8; c++) {
        const float y = (c & 4) ? top : low, a = (c & 1) ? len : -len, b = (c & 2) ? wide : -wide;
        for (int k = 0; k < 3; k++) p[c][k] = r.a[k] + 0.5f * (r.u[k] + r.v[k]) + (k == 1 ? y : sun[k] / up * y);
        p[c][0] += a * ax - b * az;
        p[c][2] += a * az + b * ax;
    }
    Outline column, in;
    if (!HullBox(vp, p, W, H, box, shape ? &column : nullptr)) return false;
    if (!shape) return true;
    if (room) {
        const float wu = std::sqrt(r.u[0] * r.u[0] + r.u[2] * r.u[2]), ux = r.u[0] / wu, uz = r.u[2] / wu, side = uz * sun[0] - ux * sun[2] > 0.0f ? -1.0f : 1.0f; // (into the room: away from the sun)
        for (int c = 0; c < 8; c++) {
            const float s = (c & 1) ? room->s1 : room->s0, d = side * ((c & 2) ? room->in : 0.0f);
            p[c][0] = r.a[0] + 0.5f * r.u[0] + s * ux + d * uz;
            p[c][1] = r.a[1] + 0.5f * r.v[1] + ((c & 4) ? top : low);
            p[c][2] = r.a[2] + 0.5f * r.u[2] + s * uz - d * ux;
        }
        if (!HullBox(vp, p, W, H, box, &in)) return false;
        column.Wrap(0.0), in.Wrap(0.0);
        column.Cut(in);
        if (column.n < 3) return false;
    }
    for (int i = 0; i < column.n; i++) shape->Add(column.at[i][0], column.at[i][1]);
    return true;
}

// Whether a good part of one lies over the other, in one wall: a window two squares wide and the place it had before it was moved by one
inline bool Overlap(const Row& a, const Row& b) {
    const float uu = a.u[0] * a.u[0] + a.u[1] * a.u[1] + a.u[2] * a.u[2], vv = a.v[0] * a.v[0] + a.v[1] * a.v[1] + a.v[2] * a.v[2];
    const float bu = b.u[0] * b.u[0] + b.u[1] * b.u[1] + b.u[2] * b.u[2], along = a.u[0] * b.u[0] + a.u[1] * b.u[1] + a.u[2] * b.u[2];
    if (!(uu > 1e-6f) || !(vv > 1e-6f) || along * along < 0.9f * uu * bu) return false;
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f}, away = 0.0f; // (in a's own widths and heights)
    const float n[3] = {a.u[1] * a.v[2] - a.u[2] * a.v[1], a.u[2] * a.v[0] - a.u[0] * a.v[2], a.u[0] * a.v[1] - a.u[1] * a.v[0]};
    for (int k = 0; k < 4; k++) {
        float q[3];
        for (int j = 0; j < 3; j++) q[j] = b.a[j] + (k & 1 ? b.u[j] : 0.0f) + (k & 2 ? b.v[j] : 0.0f) - a.a[j];
        const float at[2] = {(q[0] * a.u[0] + q[1] * a.u[1] + q[2] * a.u[2]) / uu, (q[0] * a.v[0] + q[1] * a.v[1] + q[2] * a.v[2]) / vv};
        for (int j = 0; j < 2; j++) lo[j] = std::min(lo[j], at[j]), hi[j] = std::max(hi[j], at[j]);
        away += 0.25f * (q[0] * n[0] + q[1] * n[1] + q[2] * n[2]);
    }
    return std::min(hi[0], 1.0f) - std::max(lo[0], 0.0f) > 0.2f && std::min(hi[1], 1.0f) - std::max(lo[1], 0.0f) > 0.2f && std::fabs(away) < 0.5f * std::sqrt(uu * vv);
}

// Whether two openings are the same glass, read twice (a window's own mesh, the light its pane has in the game, the hole in the wall): half of one lies in the
// other grown by 0.15 m, near its plane. Two panes side by side are two, whatever little stands between them
inline bool SameGlass(const Row& a, const Row& b) {
    const auto half = [](const Row& in, const Row& of) { // half of `in` lies in `of`
        const float uu = of.u[0] * of.u[0] + of.u[1] * of.u[1] + of.u[2] * of.u[2], vv = of.v[0] * of.v[0] + of.v[1] * of.v[1] + of.v[2] * of.v[2];
        if (!(uu > 1e-6f) || !(vv > 1e-6f)) return false;
        const float wu = std::sqrt(uu), hv = std::sqrt(vv);
        const float n[3] = {(of.u[1] * of.v[2] - of.u[2] * of.v[1]) / (wu * hv), (of.u[2] * of.v[0] - of.u[0] * of.v[2]) / (wu * hv), (of.u[0] * of.v[1] - of.u[1] * of.v[0]) / (wu * hv)};
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f}, away = 0.0f;
        for (int k = 0; k < 4; k++) {
            float q[3];
            for (int j = 0; j < 3; j++) q[j] = in.a[j] + (k & 1 ? in.u[j] : 0.0f) + (k & 2 ? in.v[j] : 0.0f) - of.a[j];
            const float at[2] = {(q[0] * of.u[0] + q[1] * of.u[1] + q[2] * of.u[2]) / wu, (q[0] * of.v[0] + q[1] * of.v[1] + q[2] * of.v[2]) / hv};
            for (int j = 0; j < 2; j++) lo[j] = std::min(lo[j], at[j]), hi[j] = std::max(hi[j], at[j]);
            away += 0.25f * (q[0] * n[0] + q[1] * n[1] + q[2] * n[2]);
        }
        const float w = std::min(hi[0], wu + 0.15f) - std::max(lo[0], -0.15f), h = std::min(hi[1], hv + 0.15f) - std::max(lo[1], -0.15f);
        return std::fabs(away) < 0.5f && w > 0.0f && h > 0.0f && w * h >= 0.5f * (hi[0] - lo[0]) * (hi[1] - lo[1]);
    };
    return half(a, b) || half(b, a);
}

// An opening moved `by` metres to the side cross(u, v) points to
inline Row Moved(Row r, float by) {
    const float n[3] = {r.u[1] * r.v[2] - r.u[2] * r.v[1], r.u[2] * r.v[0] - r.u[0] * r.v[2], r.u[0] * r.v[1] - r.u[1] * r.v[0]}, nl = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int k = 0; k < 3 && nl > 1e-6f; k++) r.a[k] += by * n[k] / nl;
    return r;
}
// How far b's plane lies from a's middle, to the side a's cross(u, v) points to; more than any window's own when they do not run the same way
inline float Between(const Row& a, const Row& b) {
    const auto normal = [](const Row& r, float n[3]) {
        n[0] = r.u[1] * r.v[2] - r.u[2] * r.v[1], n[1] = r.u[2] * r.v[0] - r.u[0] * r.v[2], n[2] = r.u[0] * r.v[1] - r.u[1] * r.v[0];
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (int k = 0; k < 3; k++) n[k] /= std::max(l, 1e-6f);
    };
    float na[3], nb[3], d = 0.0f;
    normal(a, na), normal(b, nb);
    const float same = na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2];
    if (std::fabs(same) < 0.95f) return 1e3f;
    for (int k = 0; k < 3; k++) d += (b.a[k] - a.a[k] - 0.5f * (a.u[k] + a.v[k])) * nb[k];
    return d / same;
}

} // namespace SunWindows
