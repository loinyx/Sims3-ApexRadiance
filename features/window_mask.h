#pragma once
// Sun Rays: the shape of the light a window, a glass door or an arch lets in, read from the object's own meshes (no game or Direct3D calls: a pure
// function that tools can run on any model). The glass is what the game draws with a glass material; what the object's other meshes cover of it, seen from the
// front, is frame and bars. An object with no glass (an arch, a window that is only a frame) lets the light through where its meshes enclose a gap: an arch's
// gap reaches the floor. A solid door has no gap, its leaf covers it.
//
// Checked on every window, door and arch of the game, the Store and a large set of custom content (tools/sun_windows_test).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace WindowMask {

constexpr int kW = 128, kH = 128; // the picture's width (along the opening) and height (up), in cells
constexpr int kSub = 4;           // samples in a cell, each way: a cell holds the share of it that is open, so a thin bar keeps its real width

constexpr int kLeans = 5;
constexpr float kLean[kLeans] = {0.25f, 0.5f, 1.0f, 2.0f, 4.0f}; // the slants Frame::most is worked out for

struct Part {
    const float* xyz = nullptr; // the vertices in the model's own space (metres, y up)
    size_t numV = 0;
    const uint16_t* idx = nullptr; // three a triangle
    size_t tris = 0;
    bool glass = false;
    bool inner = false; // it does not reach the outside of the wall: the inner half of a frame, or cloth that hangs before it
};

enum class Kind : uint8_t { None, Glass, Gap, Painted }; // read from its glass, from the gap its meshes enclose, or from the panes of a window that has neither

// What stands beside the open area. The picture is what a look straight through sees, but a frame and its sill have depth, and light that comes at a slant loses a
// strip along the side it leans to
constexpr float kBeside = 0.15f; // m past the edge: what is looked at for it
struct Frame {
    float most[4][2][kLeans] = {}; // the strip for each of kLean
    // The strip (m) at a side of the opening, 0 left, 1 right, 2 bottom, 3 top, by what stands on the side cross(u, v) points to (front) or on the other, for light
    // that moves `lean` metres across for each metre straight through
    float Loss(int side, bool front, float lean) const {
        const float* r = most[side][front ? 1 : 0];
        float from = 0.0f, had = 0.0f;
        for (int i = 0; i < kLeans; i++) {
            if (lean <= kLean[i] || i == kLeans - 1) return std::max(0.0f, had + (r[i] - had) * (lean - from) / (kLean[i] - from));
            from = kLean[i], had = r[i];
        }
        return had;
    }
    // How far straight in what takes that strip stands (m)
    float Depth(int side, bool front) const {
        const float* r = most[side][front ? 1 : 0];
        return r[kLeans - 1] > 0.0f ? (r[kLeans - 1] - r[kLeans - 2]) / (kLean[kLeans - 1] - kLean[kLeans - 2]) : 0.0f;
    }
};

struct Result {
    Kind kind = Kind::None;
    float a[3] = {}, u[3] = {}, v[3] = {}; // the open area in the model's space: its bottom corner, its span along the wall and its span up
    float openShare = 0.0f;                // the share of that area left open by the frame and the bars
    std::array<uint8_t, kW * kH> bars{};   // over that area, row 0 at the bottom: 255 open, 0 a bar or the frame
    Frame frame;
    bool ok() const { return kind != Kind::None; }
};

namespace detail {
constexpr int kNx = kW * kSub, kNy = kH * kSub, kWords = kNx / 64;

// A picture of one bit a sample, over the rectangle x0..x1 by y0..y1 (metres along the wall and up)
struct Bits {
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    std::vector<uint64_t> on = std::vector<uint64_t>(static_cast<size_t>(kWords) * kNy, 0);
    uint64_t* row(int y) { return on.data() + static_cast<size_t>(y) * kWords; }
    const uint64_t* row(int y) const { return on.data() + static_cast<size_t>(y) * kWords; }
    bool at(int x, int y) const { return (row(y)[x >> 6] >> (x & 63)) & 1u; }
    void fill(int y, int from, int to) { // the samples from..to of a row, both in it
        uint64_t* r = row(y);
        const int a = from >> 6, b = to >> 6;
        const uint64_t lo = ~0ull << (from & 63), hi = ~0ull >> (63 - (to & 63));
        if (a == b) r[a] |= lo & hi;
        else {
            r[a] |= lo;
            for (int i = a + 1; i < b; i++) r[i] = ~0ull;
            r[b] |= hi;
        }
    }
};

// A part's triangles into the picture, seen along the wall's normal: a sample is on when its middle lies in one
inline bool Draw(Bits& out, const Part& p, const double dir[2]) {
    const double sx = kNx / (out.x1 - out.x0), sy = kNy / (out.y1 - out.y0);
    for (size_t t = 0; t < p.tris; t++) {
        double x[3], y[3];
        for (int k = 0; k < 3; k++) {
            const float* q = p.xyz + p.idx[t * 3 + k] * 3;
            x[k] = (q[0] * dir[0] + q[2] * dir[1] - out.x0) * sx, y[k] = (q[1] - out.y0) * sy;
        }
        const int y0 = std::max(0, static_cast<int>(std::ceil(std::min({y[0], y[1], y[2]}) - 0.5))), y1 = std::min(kNy - 1, static_cast<int>(std::floor(std::max({y[0], y[1], y[2]}) - 0.5)));
        double slope[3], base[3], low[3], high[3];
        for (int k = 0; k < 3; k++) {
            const int n = (k + 1) % 3;
            low[k] = std::min(y[k], y[n]), high[k] = std::max(y[k], y[n]);
            slope[k] = high[k] > low[k] ? (x[n] - x[k]) / (y[n] - y[k]) : 0.0, base[k] = x[k] - slope[k] * y[k];
        }
        for (int r = y0; r <= y1; r++) {
            const double yy = r + 0.5;
            double lo = 1e30, hi = -1e30;
            for (int k = 0; k < 3; k++) {
                if (!(low[k] <= yy && yy < high[k])) continue;
                const double at = base[k] + slope[k] * yy;
                lo = std::min(lo, at), hi = std::max(hi, at);
            }
            if (lo > hi) continue;
            const int a = std::max(0, static_cast<int>(std::ceil(std::max(lo, -1.0) - 0.5))), b = std::min(kNx - 1, static_cast<int>(std::floor(std::min(hi, kNx + 1.0) - 0.5)));
            if (a <= b) out.fill(r, a, b);
        }
    }
    return true;
}

// What is open but reaches the picture's left, right or top edge is beside the object, not in it: taken away (`open` keeps the gaps the object encloses). The
// lower edge counts too, unless the object stands on the floor. Row by row, down and up again until nothing more goes
inline void KeepEnclosed(Bits& open, bool onFloor) {
    std::vector<uint64_t> out(open.on.size(), 0);
    const auto spread = [&](uint64_t* o, const uint64_t* w) { // along the row, over what is open
        uint64_t in = 0;
        for (int i = 0; i < kWords; i++) { // to the right: a carry runs through the ones
            const uint64_t seed = o[i] | (in & w[i]);
            o[i] = seed | (w[i] & ~(w[i] + seed));
            in = o[i] >> 63;
        }
        in = 0;
        for (int i = kWords - 1; i >= 0; i--) { // to the left, twice as far each time
            uint64_t v = o[i] | (in & w[i]), run = w[i];
            for (int k = 1; k < 64; k <<= 1) v |= run & (v >> k), run &= run >> k;
            o[i] = v;
            in = v << 63;
        }
    };
    const auto step = [&](int y, int from) {
        uint64_t* o = out.data() + static_cast<size_t>(y) * kWords;
        const uint64_t* w = open.row(y);
        bool more = false;
        for (int i = 0; i < kWords; i++) {
            uint64_t seed = from >= 0 && from < kNy ? out[static_cast<size_t>(from) * kWords + i] : 0;
            if (y == kNy - 1 || (y == 0 && !onFloor)) seed = ~0ull;
            if (i == 0) seed |= 1u;
            if (i == kWords - 1) seed |= 1ull << 63;
            seed &= w[i] & ~o[i];
            if (seed) o[i] |= seed, more = true;
        }
        if (more) spread(o, w);
        return more;
    };
    for (bool more = true; more;) {
        more = false;
        for (int y = 0; y < kNy; y++) more |= step(y, y - 1);
        for (int y = kNy - 1; y >= 0; y--) more |= step(y, y + 1);
    }
    for (size_t i = 0; i < out.size(); i++) open.on[i] &= ~out[i];
}

inline int CountBits(uint64_t v) {
    v = v - ((v >> 1) & 0x5555555555555555ull);
    v = (v & 0x3333333333333333ull) + ((v >> 2) & 0x3333333333333333ull);
    return static_cast<int>((((v + (v >> 4)) & 0x0F0F0F0F0F0F0F0Full) * 0x0101010101010101ull) >> 56);
}
inline size_t Count(const Bits& b) {
    size_t n = 0;
    for (const uint64_t w : b.on) n += static_cast<size_t>(CountBits(w));
    return n;
}

// The rows and the columns with something open, the specks at the ends left out (under a fiftieth of the longest one: a slit between the glass and its frame)
inline bool Around(const Bits& b, int& x0, int& x1, int& y0, int& y1) {
    std::vector<int> col(kNx, 0), row(kNy, 0);
    for (int y = 0; y < kNy; y++)
        for (int w = 0; w < kWords; w++) {
            uint64_t v = b.row(y)[w];
            row[y] += CountBits(v);
            if (y % kSub == kSub / 2) // (a row in four is enough for the columns)
                for (; v; v &= v - 1) col[w * 64 + CountBits((v & (~v + 1)) - 1)]++;
        }
    const auto ends = [](const std::vector<int>& n, int& from, int& to) {
        const int least = std::max(1, *std::max_element(n.begin(), n.end()) / 50);
        from = 0, to = static_cast<int>(n.size());
        while (from < to && n[from] < least) from++;
        while (to > from && n[to - 1] < least) to--;
        return to > from;
    };
    return ends(col, x0, x1) && ends(row, y0, y1);
}

// Result::frame: at = the open area {left, right, bottom, top} seen along the wall's normal, mid = where its plane lies on that. In each of 16 bands along a side,
// the farthest any solid beside it reaches into the light; the middle one of the 16 counts, so a handle or a hinge takes nothing off the whole side
inline void Reveal(const std::vector<Part>& parts, const double dir[2], double mid, const double at[4], Result& r) {
    constexpr int kBands = 16;
    constexpr double kSlack = 0.012; // m before the edge
    std::vector<float> most(4 * 2 * kLeans * kBands, 0.0f);
    using P = std::array<double, 3>; // past the edge, along the side, through
    std::vector<P> poly, next;
    const auto keep = [&](int axis, double limit, double sign) { // (the part of poly with sign * p[axis] >= sign * limit)
        next.clear();
        for (size_t i = 0; i < poly.size(); i++) {
            const P &a = poly[i], &b = poly[(i + 1) % poly.size()];
            const double da = sign * (a[axis] - limit), db = sign * (b[axis] - limit);
            if (da >= 0.0) next.push_back(a);
            if ((da >= 0.0) != (db >= 0.0)) {
                const double t = da / (da - db);
                next.push_back({a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), a[2] + t * (b[2] - a[2])});
            }
        }
        poly.swap(next);
    };
    for (const Part& p : parts) {
        if (p.glass) continue;
        for (size_t t = 0; t < p.tris; t++) {
            double v[3][3];
            for (int c = 0; c < 3; c++) {
                const float* q = p.xyz + static_cast<size_t>(p.idx[t * 3 + c]) * 3;
                v[c][0] = q[0] * dir[0] + q[2] * dir[1], v[c][1] = q[1], v[c][2] = q[2] * dir[0] - q[0] * dir[1] - mid;
            }
            for (int side = 0; side < 4; side++) {
                const int ax = side / 2, run = 1 - ax;
                const double sign = side & 1 ? 1.0 : -1.0, from = at[run * 2], band = (at[run * 2 + 1] - from) / kBands;
                double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
                P tri[3];
                for (int c = 0; c < 3; c++) {
                    tri[c] = {sign * (v[c][ax] - at[side]), v[c][run], v[c][2]};
                    for (int k = 0; k < 2; k++) lo[k] = std::min(lo[k], tri[c][k]), hi[k] = std::max(hi[k], tri[c][k]);
                }
                if (hi[0] < -kSlack || lo[0] > kBeside) continue;
                const int first = std::max(0, static_cast<int>(std::floor((lo[1] - from) / band))), last = std::min(kBands - 1, static_cast<int>(std::floor((hi[1] - from) / band)));
                for (int b = first; b <= last; b++) {
                    poly.assign(tri, tri + 3);
                    keep(0, -kSlack, 1.0), keep(0, kBeside, -1.0), keep(1, from + b * band, 1.0), keep(1, from + (b + 1) * band, -1.0);
                    for (const P& q : poly)
                        for (int k = 0; k < kLeans; k++) {
                            float& m = most[static_cast<size_t>(((side * 2 + (q[2] > 0.0 ? 1 : 0)) * kLeans + k) * kBands + b)];
                            m = std::max(m, static_cast<float>(kLean[k] * std::fabs(q[2]) - std::max(q[0], 0.0)));
                        }
                }
            }
        }
    }
    for (int i = 0; i < 4 * 2 * kLeans; i++) {
        const auto b = most.begin() + static_cast<ptrdiff_t>(i) * kBands;
        std::nth_element(b, b + kBands / 2, b + kBands);
        r.frame.most[i / (2 * kLeans)][i / kLeans % 2][i % kLeans] = b[kBands / 2];
    }
}

// The light's way through one object, `glass` and `solid` as they come
inline Result ReadOnce(const std::vector<Part>& parts) {
    Result r;
    bool glass = false;
    for (const Part& p : parts) glass |= p.glass;
    // the way the wall runs: a model lies along its x or its z, or (for a diagonal wall) half way between them; its thin direction is the wall's normal
    constexpr double kD = 0.70710678118654752;
    constexpr double kDirs[4][2] = {{1, 0}, {0, 1}, {kD, -kD}, {kD, kD}};
    double dir[2] = {1, 0}, thin = 1e30, mid = 0.0;
    for (const auto& d : kDirs) {
        double lo = 1e30, hi = -1e30; // across the wall: (-d1, d0)
        for (const Part& p : parts)
            if (p.glass == glass)
                for (size_t v = 0; v < p.numV; v++) {
                    const double t = p.xyz[v * 3 + 2] * d[0] - p.xyz[v * 3] * d[1];
                    lo = std::min(lo, t), hi = std::max(hi, t);
                }
        if (hi - lo < thin - 1e-4) thin = hi - lo, mid = 0.5 * (lo + hi), dir[0] = d[0], dir[1] = d[1];
    }
    const auto box = [&](bool all, double b[4]) {
        b[0] = b[2] = 1e30, b[1] = b[3] = -1e30;
        for (const Part& p : parts)
            if (p.glass || (all && !p.inner))
                for (size_t v = 0; v < p.numV; v++) {
                    const float* q = p.xyz + v * 3;
                    const double x = q[0] * dir[0] + q[2] * dir[1], y = q[1];
                    b[0] = std::min(b[0], x), b[1] = std::max(b[1], x), b[2] = std::min(b[2], y), b[3] = std::max(b[3], y);
                }
        return std::isfinite(b[0] + b[1] + b[2] + b[3]) && b[1] - b[0] >= 0.05 && b[3] - b[2] >= 0.05 && b[1] - b[0] <= 12.0 && b[3] - b[2] <= 12.0;
    };
    const auto draw = [&](Bits& b, bool g) { return std::all_of(parts.begin(), parts.end(), [&](const Part& p) { return p.glass != g || Draw(b, p, dir); }); };
    const auto area = [](const Bits& b, size_t n) { return static_cast<double>(n) / (static_cast<double>(kNx) * kNy) * (b.x1 - b.x0) * (b.y1 - b.y0); };
    double whole[4], at[4];
    if (!box(true, whole) || (glass && !box(false, at))) return r;
    // the gaps its meshes enclose: all of an arch's light, and the passage under one's glazed top
    const bool onFloor = whole[2] < 0.1;
    Bits enclosed;
    bool passage = !glass;
    if (!glass || onFloor) {
        enclosed.x0 = whole[0], enclosed.x1 = whole[1], enclosed.y0 = whole[2], enclosed.y1 = whole[3];
        if (!draw(enclosed, false)) return r;
        for (uint64_t& w : enclosed.on) w = ~w;
        KeepEnclosed(enclosed, onFloor);
        const double gap = area(enclosed, Count(enclosed));
        if (!glass && gap < std::max(0.03, 0.04 * (whole[1] - whole[0]) * (whole[3] - whole[2]))) return r; // (a solid door: the slits round its leaf)
        const uint64_t* low = enclosed.row(kNy / 64);
        if (glass) passage = gap >= 0.5 && std::any_of(low, low + kWords, [](uint64_t w) { return w != 0; });
        if (passage) std::copy(whole, whole + 4, at);
    }
    Bits open, solid;
    size_t n = 0;
    for (int pass = 0; pass < 3; pass++) { // (again over the part that is open, so the picture has no margin)
        for (Bits* b : {&open, &solid}) b->x0 = at[0], b->x1 = at[1], b->y0 = at[2], b->y1 = at[3], std::fill(b->on.begin(), b->on.end(), 0ull);
        if (!draw(open, true) || !draw(solid, false)) return r;
        if (passage) { // the enclosed gaps, as they lie in their own picture
            int ex[kNx];
            for (int x = 0; x < kNx; x++) ex[x] = std::clamp(static_cast<int>((at[0] + (x + 0.5) / kNx * (at[1] - at[0]) - whole[0]) / (whole[1] - whole[0]) * kNx), 0, kNx - 1);
            for (int y = 0; y < kNy; y++) {
                const uint64_t* from = enclosed.row(std::clamp(static_cast<int>((at[2] + (y + 0.5) / kNy * (at[3] - at[2]) - whole[2]) / (whole[3] - whole[2]) * kNy), 0, kNy - 1));
                uint64_t* to = open.row(y);
                for (int x = 0; x < kNx; x++) to[x >> 6] |= ((from[ex[x] >> 6] >> (ex[x] & 63)) & 1u) << (x & 63);
            }
        }
        for (size_t i = 0; i < open.on.size(); i++) open.on[i] &= ~solid.on[i];
        n = Count(open);
        int x0, x1, y0, y1;
        if (!n || !Around(open, x0, x1, y0, y1)) return r;
        if (pass == 2 || (x1 - x0 > kNx - 2 * kSub && y1 - y0 > kNy - 2 * kSub)) break;
        const double w = at[1] - at[0], h = at[3] - at[2], l = at[0], b = at[2];
        at[0] = l + w * x0 / kNx, at[1] = l + w * x1 / kNx, at[2] = b + h * y0 / kNy, at[3] = b + h * y1 / kNy;
    }
    r.openShare = static_cast<float>(static_cast<double>(n) / (static_cast<double>(kNx) * kNy));
    if (area(open, n) < 0.01 || r.openShare < 0.02f) return r;
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++) {
            int on = 0;
            for (int q = 0; q < kSub; q++) on += CountBits((open.row(y * kSub + q)[(x * kSub) >> 6] >> ((x * kSub) & 63)) & ((1ull << kSub) - 1));
            r.bars[static_cast<size_t>(y) * kW + x] = static_cast<uint8_t>((on * 255 + kSub * kSub / 2) / (kSub * kSub));
        }
    r.a[0] = static_cast<float>(at[0] * dir[0] - mid * dir[1]), r.a[1] = static_cast<float>(at[2]), r.a[2] = static_cast<float>(at[0] * dir[1] + mid * dir[0]);
    r.u[0] = static_cast<float>((at[1] - at[0]) * dir[0]), r.u[2] = static_cast<float>((at[1] - at[0]) * dir[1]);
    r.v[1] = static_cast<float>(at[3] - at[2]);
    r.kind = glass ? Kind::Glass : Kind::Gap;
    Reveal(parts, dir, mid, at, r);
    return r;
}

// The panes that are drawn as solid (painted or coloured glass): the wide flat pieces that face along the wall's normal, with all that lies flush with them in
// the same mesh, and what lies flush with the object's own glass. `panes` and `rest` take the triangles of a solid part
struct Plane {
    double n[3], at, tol;
};
inline bool PlaneOf(const Part& p, size_t t, Plane& q, double& wide) { // the plane of an upright triangle, and how wide the triangle is at its narrowest
    const float *a = p.xyz + p.idx[t * 3] * 3, *b = p.xyz + p.idx[t * 3 + 1] * 3, *c = p.xyz + p.idx[t * 3 + 2] * 3;
    const double e[3][3] = {{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - b[0], c[1] - b[1], c[2] - b[2]}, {a[0] - c[0], a[1] - c[1], a[2] - c[2]}};
    double* n = q.n;
    n[0] = e[0][1] * e[1][2] - e[0][2] * e[1][1], n[1] = e[0][2] * e[1][0] - e[0][0] * e[1][2], n[2] = e[0][0] * e[1][1] - e[0][1] * e[1][0];
    const double l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    double longest = 0.0;
    for (const auto& s : e) longest = std::max(longest, std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]));
    if (!(l > 1e-9)) return false;
    const double sign = n[0] < -1e-3 * l || (std::fabs(n[0]) <= 1e-3 * l && n[2] < 0.0) ? -1.0 : 1.0; // (both faces of a sheet count as one)
    for (int k = 0; k < 3; k++) n[k] *= sign / l;
    q.at = n[0] * a[0] + n[1] * a[1] + n[2] * a[2], q.tol = 0.003, wide = l / longest;
    return std::fabs(n[1]) < 0.05;
}
inline void SplitPanes(const Part& p, double least, std::vector<Plane> planes, std::vector<uint16_t>& panes, std::vector<uint16_t>& rest) {
    Plane q{};
    double wide = 0.0;
    const auto known = [&](const Plane& a) {
        return std::any_of(planes.begin(), planes.end(), [&](const Plane& b) { return std::fabs(a.at - b.at) < b.tol && a.n[0] * b.n[0] + a.n[1] * b.n[1] + a.n[2] * b.n[2] > 0.999; });
    };
    for (size_t t = 0; t < p.tris; t++)
        if (PlaneOf(p, t, q, wide) && wide >= least && !known(q)) planes.push_back(q);
    for (size_t t = 0; t < p.tris; t++) {
        std::vector<uint16_t>& to = PlaneOf(p, t, q, wide) && known(q) ? panes : rest;
        to.insert(to.end(), p.idx + t * 3, p.idx + t * 3 + 3);
    }
}
} // namespace detail

// The light's way through one object: `parts` are all its meshes of one level of detail, the drop shadow left out. `window`: the object is known to be a window,
// so light comes in even where nothing of it is drawn as glass or left open
inline Result Read(const std::vector<Part>& parts, bool window) {
    using namespace detail;
    bool glass = false;
    double lo[3] = {1e30, 1e30, 1e30}, hi[3] = {-1e30, -1e30, -1e30};
    for (const Part& p : parts) {
        if (!p.xyz || !p.idx || p.numV < 3 || p.tris == 0) return {};
        for (size_t i = 0; i < p.tris * 3; i++)
            if (p.idx[i] >= p.numV) return {}; // an index outside the vertices: not this mesh's
        for (size_t v = 0; v < p.numV; v++)
            for (int k = 0; k < 3; k++) lo[k] = std::min(lo[k], static_cast<double>(p.xyz[v * 3 + k])), hi[k] = std::max(hi[k], static_cast<double>(p.xyz[v * 3 + k]));
        glass |= p.glass;
    }
    if (parts.empty()) return {};
    Result r = ReadOnce(parts);
    if (r.ok() || !(glass || window)) return r;
    // (a door's leaf is as flat and as wide as a pane: in a door only what lies on its own glass counts)
    const double least = !window || glass ? 1e30 : std::min(0.3, 0.22 * std::min(std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[2] - lo[2]) * (hi[2] - lo[2])), hi[1] - lo[1]));
    std::vector<std::vector<uint16_t>> idx;
    idx.reserve(parts.size() * 2);
    std::vector<Part> split;
    std::vector<Plane> own; // its glass
    for (const Part& p : parts)
        for (size_t t = 0; p.glass && t < p.tris && own.size() < 64; t++) {
            Plane q{};
            double wide = 0.0;
            if (PlaneOf(p, t, q, wide) && std::none_of(own.begin(), own.end(), [&](const Plane& b) { return std::fabs(q.at - b.at) < 0.003 && q.n[0] * b.n[0] + q.n[1] * b.n[1] + q.n[2] * b.n[2] > 0.999; })) q.tol = 0.02, own.push_back(q);
        }
    for (const Part& p : parts) {
        if (p.glass) {
            split.push_back(p);
            continue;
        }
        std::vector<uint16_t> panes, rest;
        SplitPanes(p, least, own, panes, rest);
        if (!rest.empty()) idx.push_back(std::move(rest)), split.push_back({p.xyz, p.numV, idx.back().data(), idx.back().size() / 3, false, p.inner});
        if (!glass && !panes.empty()) idx.push_back(std::move(panes)), split.push_back({p.xyz, p.numV, idx.back().data(), idx.back().size() / 3, true});
    }
    r = ReadOnce(split);
    if (r.ok() && !glass) r.kind = Kind::Painted;
    return r;
}

} // namespace WindowMask
