#pragma once
// Sun Rays: the glazed openings of the active lot as world-space quads, and the CPU reference of where the sun's light
// through one lands (docs/features/sun-rays.md). POD and inline functions only, no game reads: the in-game code
// (patches/sun_rays_patch.cpp) feeds it the occluder lot of Real-time outdoor lamps (RtLampProxy::Lot) and the offline
// harness (tools/sun_windows_test) tests it directly. The pixel shader repeats Hit(); keep them equal.
#include <algorithm>
#include <cmath>
#include <vector>
#include "rt_lamp_proxy.h"

namespace SunWindows {

constexpr int kMaxRows = 48;       // quads sent to the shader (pixel shader constants: 4 registers each)
constexpr float kMinWidth = 0.15f; // m: narrower openings are slits and are skipped
constexpr float kMinHeight = 0.15f;

// One opening: its bottom corner `a`, the span along its width `u` and the span up its height `v`, world space (metres)
struct Row {
    float a[3] = {}, u[3] = {}, v[3] = {};
};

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

// Every glazed opening of the lot, at most `max`, in world space. Returns the count (0 for a lot matrix that is not rigid)
inline int Build(const RtLampProxy::Lot& lot, Row* rows, int max) {
    if (!RigidLot(lot)) return 0;
    int n = 0;
    for (const auto& s : lot.stories)
        for (const auto& e : s.edges) {
            if (n >= max) return n;
            if (!e.open || !e.glazed) continue;
            const float dx = e.x1 - e.x0, dz = e.z1 - e.z0;
            const float head = *std::max_element(e.o.head, e.o.head + RtLampProxy::kProfile);
            const float h = head - e.o.sill;
            const float w = std::sqrt(dx * dx + dz * dz) * (e.o.u1 - e.o.u0);
            if (!(w >= kMinWidth) || !(h >= kMinHeight)) continue;
            const float a[3] = {e.x0 + e.o.u0 * dx, e.base + e.o.sill, e.z0 + e.o.u0 * dz};
            const float u[3] = {(e.o.u1 - e.o.u0) * dx, 0.0f, (e.o.u1 - e.o.u0) * dz};
            const float v[3] = {0.0f, h, 0.0f};
            Row& r = rows[n++];
            LotToWorld(lot, a, r.a, false);
            LotToWorld(lot, u, r.u, true);
            LotToWorld(lot, v, r.v, true);
        }
    return n;
}

// Every glass pane of the lot (the game's window lights, RtLampProxy::GlassPane) as a world-space quad, at most `max`. A pane's longer
// vertical axis is its height; skylights (no near-vertical axis) are left out. The two lights of a pane's faces, 0.1 m apart on its
// normal, give one quad (their mean). Returns the count (0 for a lot matrix that is not rigid or a lot with no sized pane)
inline int BuildPanes(const RtLampProxy::Lot& lot, Row* rows, int max) {
    if (!RigidLot(lot)) return 0;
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
    int n = 0;
    for (const Q& q : quads) {
        if (n >= max) break;
        const float w = std::sqrt(q.u[0] * q.u[0] + q.u[1] * q.u[1] + q.u[2] * q.u[2]), h = std::sqrt(q.v[0] * q.v[0] + q.v[1] * q.v[1] + q.v[2] * q.v[2]);
        if (!(w >= kMinWidth) || !(h >= kMinHeight)) continue;
        const float a[3] = {q.c[0] - 0.5f * q.u[0] - 0.5f * q.v[0], q.c[1] - 0.5f * q.u[1] - 0.5f * q.v[1], q.c[2] - 0.5f * q.u[2] - 0.5f * q.v[2]};
        Row& r = rows[n++];
        LotToWorld(lot, a, r.a, false);
        LotToWorld(lot, q.u, r.u, true);
        LotToWorld(lot, q.v, r.v, true);
    }
    return n;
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
// What the pixel shader does with a Packed row (the CPU reference of the shader; reach: m behind the opening, edge: the soft rim)
inline float HitPacked(const Packed& k, const float p[3], float reach, float edge) {
    const float t = k.N[3] - (k.N[0] * p[0] + k.N[1] * p[1] + k.N[2] * p[2]);
    if (!(t > 0.0f && t < reach)) return 0.0f;
    const float su = p[0] * k.U[0] + p[1] * k.U[1] + p[2] * k.U[2] + k.U[3] + t * k.X[0];
    const float sv = p[0] * k.V[0] + p[1] * k.V[1] + p[2] * k.V[2] + k.V[3] + t * k.X[1];
    const float e = std::max(edge, 1e-4f);
    const auto ramp = [e](float d) { return std::clamp(d / e + 0.5f, 0.0f, 1.0f); };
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
    const auto ramp = [e](float d) { return std::clamp(d / e + 0.5f, 0.0f, 1.0f); };
    return ramp(su) * ramp(wu - su) * ramp(sv) * ramp(hv - sv);
}

// The screen box (pixels) of an opening's beam: its four corners (grow metres further out) and the same swept along the sun for the reach,
// cut at the camera. vp: clip = vp x world, rows. False when no part of the beam is on the screen.
inline bool BeamBox(const float vp[4][4], const Row& r, const float sun[3], float reach, float grow, float W, float H, float box[4]) {
    constexpr float kNear = 0.01f; // m in front of the camera
    const float gu = grow / std::max(std::sqrt(r.u[0] * r.u[0] + r.u[1] * r.u[1] + r.u[2] * r.u[2]), 1e-3f);
    const float gv = grow / std::max(std::sqrt(r.v[0] * r.v[0] + r.v[1] * r.v[1] + r.v[2] * r.v[2]), 1e-3f);
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    const auto add = [&](float x, float y, float w) {
        const float px = (x / w * 0.5f + 0.5f) * W, py = (0.5f - y / w * 0.5f) * H;
        x0 = std::min(x0, px), x1 = std::max(x1, px), y0 = std::min(y0, py), y1 = std::max(y1, py);
    };
    float q[8][3]; // the corners as the screen's x, y and w
    for (int c = 0; c < 8; c++) {
        const float fu = (c & 1) ? 1.0f + gu : -gu, fv = (c & 2) ? 1.0f + gv : -gv, fs = (c & 4) ? reach : 0.0f;
        float p[3];
        for (int k = 0; k < 3; k++) p[k] = r.a[k] + fu * r.u[k] + fv * r.v[k] - fs * sun[k]; // (into the room: away from the sun)
        for (int i = 0; i < 3; i++) {
            const float* row = vp[i < 2 ? i : 3];
            q[c][i] = row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
        }
        if (q[c][2] > kNear) add(q[c][0], q[c][1], q[c][2]);
    }
    for (int c = 0; c < 8; c++) // an edge from in front of the camera to behind it counts up to the camera
        for (int bit = 1; bit < 8; bit <<= 1) {
            const float *a = q[c], *b = q[c ^ bit];
            if (!(a[2] > kNear) || b[2] > kNear) continue;
            const float t = (a[2] - kNear) / (a[2] - b[2]);
            add(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, kNear);
        }
    if (!(x1 >= x0)) return false; // (all behind the camera)
    box[0] = std::clamp(x0 - 6.0f, 0.0f, W), box[1] = std::clamp(y0 - 6.0f, 0.0f, H), box[2] = std::clamp(x1 + 6.0f, 0.0f, W), box[3] = std::clamp(y1 + 6.0f, 0.0f, H);
    return box[2] > box[0] + 1.0f && box[3] > box[1] + 1.0f;
}

} // namespace SunWindows
