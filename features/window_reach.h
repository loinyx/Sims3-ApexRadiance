#pragma once
// Sun Rays, Soft glow: how freely the light of one window reaches the points of its storey. The glow round a patch has to stay in the
// window's room, end at walls without a line on the floor, and go on through a doorway. A grid in front of the window holds, for every cell, how
// much longer the way round the walls is than the straight one: 1 with nothing between, falling off smoothly behind a corner or through a
// door, 0 where no way leads. It depends on the walls only, not on the sun or the camera, so it is made once for each window.
//
// Pure functions, no game reads (tools/sun_windows_test checks them).
#include "rt_lamp_proxy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <queue>
#include <vector>

namespace WindowReach {

constexpr int kW = 64, kH = 32;    // cells along the wall (the window in the middle) and into the room
constexpr float kCell = 0.25f;     // m
constexpr float kSoft = 0.7f;      // m of extra way over which the light falls to about a third

struct Wall {
    float x0, z0, x1, z1; // lot space
};

// The walls of a storey that stop light, less their openings (doors, arches and windows let it through)
inline void WallsOf(const RtLampProxy::Story& s, std::vector<Wall>& out) {
    out.clear();
    for (const RtLampProxy::Edge& e : s.edges) {
        if (std::max({e.topL, e.topM, e.topR}) - e.base < 1.5f) continue; // (a low wall)
        const auto part = [&](float u0, float u1) {
            if (u1 - u0 < 0.02f) return;
            const float dx = e.x1 - e.x0, dz = e.z1 - e.z0;
            out.push_back({e.x0 + u0 * dx, e.z0 + u0 * dz, e.x0 + u1 * dx, e.z0 + u1 * dz});
        };
        const bool through = e.open && *std::max_element(e.o.head, e.o.head + RtLampProxy::kProfile) - e.o.sill > 0.8f;
        if (!through) part(0.0f, 1.0f);
        else part(0.0f, e.o.u0), part(e.o.u1, 1.0f);
    }
}

// The storey a window stands in and the height of its floor (lot space): the nearest wall with that height in it; of walls that stand one over the other (a house
// on its foundation, an arch that begins at the floor upstairs) the highest that does not begin over the window. Null when there is none
inline const RtLampProxy::Story* StoryOf(const RtLampProxy::Lot& lot, const float middle[3], float bottom, float& floorY) {
    const RtLampProxy::Story* best = nullptr;
    float bestD = 0.6f * 0.6f;
    for (const RtLampProxy::Story& s : lot.stories)
        for (const RtLampProxy::Edge& e : s.edges) {
            if (bottom < e.base - 0.3f || bottom > e.base + 3.0f) continue;
            const float dx = e.x1 - e.x0, dz = e.z1 - e.z0, l2 = dx * dx + dz * dz;
            const float u = l2 > 0.0f ? std::clamp(((middle[0] - e.x0) * dx + (middle[2] - e.z0) * dz) / l2, 0.0f, 1.0f) : 0.0f;
            const float px = e.x0 + u * dx - middle[0], pz = e.z0 + u * dz - middle[2], d = px * px + pz * pz;
            const bool closer = d < bestD - 1e-3f, higher = best && d < bestD + 1e-3f && e.base > floorY && e.base < bottom + 0.05f;
            if (closer || higher) bestD = std::min(d, bestD), best = &s, floorY = e.base;
        }
    return best;
}

// Whether a place (lot space) is on a storey over the one the camera shows: by the floor under it, else by the wall it is at. Its height alone does not tell: beside
// a house on a foundation the ground, and all that stands on it, reaches over the floor of the storey above
inline bool OverShown(const RtLampProxy::Lot& lot, int shown, const float p[3]) {
    const int ix = static_cast<int>(std::floor(p[0])), iz = static_cast<int>(std::floor(p[2]));
    const RtLampProxy::Story* on = nullptr;
    float floorY = 0.0f, top = 0.0f;
    for (const RtLampProxy::Story& s : lot.stories) {
        if (ix < 0 || iz < 0 || ix >= s.w || iz >= s.h) continue;
        const size_t t = static_cast<size_t>(iz) * s.w + ix;
        const bool roofed = t < s.floorY.size() && s.floorY[t] < 0.5f * RtLampProxy::kNoFloor;
        if (!roofed && !(t < s.placed.size() && s.placed[t])) continue;
        const float y = RtLampProxy::FloorOf(s, ix, iz);
        if (y > p[1] + 0.05f || (on && y <= floorY)) continue; // (a rug lies on its floor)
        on = &s, floorY = y, top = y + 3.0f;
    }
    if (on) return on->story + std::max(0, static_cast<int>(std::ceil((p[1] - top - 0.05f) / 3.0f))) > shown; // (what stands on a roof is over it)
    float base = 0.0f;
    const RtLampProxy::Story* at = StoryOf(lot, p, p[1], base);
    return (at ? at->story : 0) > shown;
}

// c: the window's middle, along: the unit direction of its width, in: the unit direction into the room (lot space, x and z). width: m
inline void Map(const std::vector<Wall>& walls, const float c[2], const float along[2], const float in[2], float width, uint8_t out[kW * kH]) {
    // (a little off the half metres: a wall runs along whole metres or their diagonals, and no cell may lie on one)
    const auto at = [&](int x, int y, float p[2]) {
        const float s = (static_cast<float>(x) + 0.5f - 0.5f * kW) * kCell + 0.013f, d = (static_cast<float>(y) + 0.5f) * kCell + 0.007f;
        for (int k = 0; k < 2; k++) p[k] = c[k] + s * along[k] + d * in[k];
    };
    constexpr int kDx[4] = {1, 0, 1, -1}, kDy[4] = {0, 1, 1, 1};
    std::vector<uint8_t> shut(static_cast<size_t>(kW) * kH, 0); // bit q: the step (kDx, kDy)[q] from this cell crosses a wall
    const float turned = along[0] * in[1] - along[1] * in[0]; // (1 or -1)
    const auto side = [](float ax, float az, float bx, float bz, float px, float pz) { return (bx - ax) * (pz - az) - (bz - az) * (px - ax); };
    for (const Wall& w : walls) {
        if (!(std::fabs(turned) > 0.5f)) break;
        float x[2], y[2]; // its ends, in cells: only the steps beside it can cross it
        for (int k = 0; k < 2; k++) {
            const float dx = (k ? w.x1 : w.x0) - c[0], dz = (k ? w.z1 : w.z0) - c[1];
            x[k] = std::clamp((dx * in[1] - dz * in[0]) / turned / kCell + 0.5f * kW, -9.0f, kW + 9.0f), y[k] = std::clamp((dz * along[0] - dx * along[1]) / turned / kCell, -9.0f, kH + 9.0f);
        }
        const int x0 = std::max(0, static_cast<int>(std::min(x[0], x[1]) - 2.0f)), x1 = std::min(kW - 1, static_cast<int>(std::max(x[0], x[1]) + 2.0f));
        const int y0 = std::max(0, static_cast<int>(std::min(y[0], y[1]) - 2.0f)), y1 = std::min(kH - 1, static_cast<int>(std::max(y[0], y[1]) + 1.0f));
        for (int j = y0; j <= y1; j++)
            for (int i = x0; i <= x1; i++) {
                float a[2], b[2];
                at(i, j, a);
                const float sa = side(w.x0, w.z0, w.x1, w.z1, a[0], a[1]);
                for (int q = 0; q < 4; q++) {
                    if (i + kDx[q] < 0 || i + kDx[q] >= kW || j + kDy[q] >= kH) continue;
                    at(i + kDx[q], j + kDy[q], b);
                    if (sa * side(w.x0, w.z0, w.x1, w.z1, b[0], b[1]) >= 0.0f || side(a[0], a[1], b[0], b[1], w.x0, w.z0) * side(a[0], a[1], b[0], b[1], w.x1, w.z1) > 0.0f) continue;
                    shut[static_cast<size_t>(j) * kW + i] |= static_cast<uint8_t>(1u << q);
                }
            }
    }
    const auto fill = [&](bool walled, std::vector<float>& d) {
        d.assign(static_cast<size_t>(kW) * kH, 1e9f);
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> todo;
        for (int x = 0; x < kW; x++) {
            if (std::fabs((static_cast<float>(x) + 0.5f - 0.5f * kW) * kCell) > std::max(0.5f * width, kCell)) continue;
            d[x] = 0.0f;
            todo.push({0.0f, x});
        }
        while (!todo.empty()) {
            const auto [dist, i] = todo.top();
            todo.pop();
            if (dist > d[i]) continue;
            const int x = i % kW, y = i / kW;
            for (int q = 0; q < 8; q++) {
                const int sg = q < 4 ? 1 : -1, nx = x + sg * kDx[q & 3], ny = y + sg * kDy[q & 3];
                if (nx < 0 || nx >= kW || ny < 0 || ny >= kH) continue;
                const int j = ny * kW + nx;
                if (walled && ((shut[q < 4 ? i : j] >> (q & 3)) & 1u)) continue;
                const float nd = dist + kCell * ((q & 3) < 2 ? 1.0f : 1.41421356f);
                if (nd < d[j]) d[j] = nd, todo.push({nd, j});
            }
        }
    };
    std::vector<float> round, straight;
    fill(true, round);
    fill(false, straight);
    for (int i = 0; i < kW * kH; i++) out[i] = round[i] > 1e8f ? 0 : static_cast<uint8_t>(255.0f * std::exp(-(round[i] - straight[i]) / kSoft) + 0.5f);
}

} // namespace WindowReach
