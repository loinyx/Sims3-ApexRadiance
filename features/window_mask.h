#pragma once
// Sun Rays: the real glass and bars of a window, read from the window's own mesh (no game or Direct3D calls: a pure function that
// tools can run on a captured mesh). The window model's vertices are four 16-bit integers (x y z w; the position is xyz / w) at the
// start of each vertex. Seen from the front the mesh covers the frame and the bars and leaves the glass open, so rasterising its
// triangles into a small picture gives the bars directly. Method of the TS3Rays mod (its AutoWindows step); the numbers below are
// that mod's, found on Steam 1.67.2 and unverified elsewhere.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace WindowMask {

constexpr int kW = 64;  // the picture's width (along the window's width) and height (up), in cells
constexpr int kH = 128;

struct Result {
    bool ok = false;
    double mn[3] = {}, mx[3] = {}; // the mesh's box in the model's own units (metres)
    int a = 0, b = 1, t = 2;       // the front's width axis, up axis (the model's y) and the thin axis
    float gx0 = 0, gx1 = 1, gy0 = 0, gy1 = 1; // the glass area as shares of the box, along a and b
    float openShare = 0;                       // the share of the box left open
    std::array<uint8_t, kW * kH> bars{};       // over the glass area, row 0 at the bottom: 255 open glass, 0 a bar or the frame
};

// `verts`: numV vertices of `stride` bytes; `idx`: tris * 3 indices into them (already relative to the first vertex)
// `lenient` (glass doors): a door can be mostly solid with one small pane, so the open share may be small and, when the columns-and-rows search
// finds nothing, the pane is the open area enclosed by the door's own frame (not touching the box's edge)
inline Result Analyse(const unsigned char* verts, size_t stride, size_t numV, const uint16_t* idx, size_t tris, double lowestY = 0.3, bool lenient = false) {
    Result r;
    if (!verts || !idx || stride < 8 || numV < 3 || numV > 4096 || tris == 0 || tris > 4000) return r;
    std::vector<double> p(numV * 3);
    bool any = false;
    for (size_t i = 0; i < numV; i++) {
        const int16_t* sp = reinterpret_cast<const int16_t*>(verts + i * stride);
        const double w = sp[3] == 0 ? 1.0 : static_cast<double>(sp[3]);
        for (int k = 0; k < 3; k++) {
            const double c = static_cast<double>(sp[k]) / w;
            p[i * 3 + k] = c;
            r.mn[k] = !any || c < r.mn[k] ? c : r.mn[k];
            r.mx[k] = !any || c > r.mx[k] ? c : r.mx[k];
        }
        any = true;
    }
    double d[3];
    for (int k = 0; k < 3; k++) d[k] = r.mx[k] - r.mn[k];
    int t = 0;
    for (int k = 1; k < 3; k++)
        if (d[k] < d[t]) t = k;
    int a = (t + 1) % 3, b = (t + 2) % 3;
    if (a == 1) std::swap(a, b);
    r.t = t, r.a = a, r.b = b;
    // a window: a thin plate, standing on the floor at the height of a sill, a person's width or more, the model's y up
    if (!(b == 1 && d[t] <= 0.35 && r.mn[1] >= lowestY && r.mn[1] <= 1.6 && d[1] >= 0.4 && d[1] <= 3.2 && d[a] >= 0.3 && d[a] <= 3.5)) return r;

    static thread_local uint8_t cov[kH][kW];
    for (auto& row : cov)
        for (auto& c : row) c = 0;
    std::vector<float> lu(numV), lv(numV);
    for (size_t i = 0; i < numV; i++) {
        lu[i] = static_cast<float>((p[i * 3 + a] - r.mn[a]) / (d[a] + 1e-9)) * kW;
        lv[i] = static_cast<float>((p[i * 3 + b] - r.mn[b]) / (d[b] + 1e-9)) * kH;
    }
    size_t drawn = 0;
    for (size_t i = 0; i < tris; i++) {
        const size_t i0 = idx[i * 3], i1 = idx[i * 3 + 1], i2 = idx[i * 3 + 2];
        if (i0 >= numV || i1 >= numV || i2 >= numV) return r; // an index outside the vertices: not this mesh's
        const float x0 = lu[i0], y0 = lv[i0], x1 = lu[i1], y1 = lv[i1], x2 = lu[i2], y2 = lv[i2];
        const float det = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (det > -1e-6f && det < 1e-6f) continue;
        const int bx0 = std::max(0, static_cast<int>(std::min({x0, x1, x2}))), bx1 = std::min(kW - 1, static_cast<int>(std::max({x0, x1, x2})));
        const int by0 = std::max(0, static_cast<int>(std::min({y0, y1, y2}))), by1 = std::min(kH - 1, static_cast<int>(std::max({y0, y1, y2})));
        for (int cy = by0; cy <= by1; cy++)
            for (int cx = bx0; cx <= bx1; cx++) {
                if (cov[cy][cx]) continue;
                for (int ay = 0; ay < 3 && !cov[cy][cx]; ay++)
                    for (int ax = 0; ax < 3; ax++) { // three by three samples in the cell: any one inside marks it covered
                        const float px = cx + (ax + 0.5f) / 3.0f, py = cy + (ay + 0.5f) / 3.0f;
                        const float e0 = (x1 - x0) * (py - y0) - (y1 - y0) * (px - x0);
                        const float e1 = (x2 - x1) * (py - y1) - (y2 - y1) * (px - x1);
                        const float e2 = (x0 - x2) * (py - y2) - (y0 - y2) * (px - x2);
                        if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0)) {
                            cov[cy][cx] = 1;
                            break;
                        }
                    }
            }
        drawn++;
    }
    if (!drawn) return r;
    int covered = 0;
    for (auto& row : cov)
        for (auto c : row) covered += c;
    r.openShare = 1.0f - static_cast<float>(covered) / static_cast<float>(kW * kH);
    if (r.openShare < (lenient ? 0.02f : 0.18f) || r.openShare > 0.97f) return r; // no glass to speak of, or no frame

    // the glass area: the columns that are mostly open over the rows that are mostly open, and the rows over those columns, three times
    bool rOk[kH], cOk[kW];
    for (bool& v : rOk) v = true;
    for (bool& v : cOk) v = true;
    for (int it = 0; it < 3; it++) {
        for (int x = 0; x < kW; x++) {
            int o = 0, n = 0;
            for (int y = 0; y < kH; y++)
                if (rOk[y]) n++, o += cov[y][x] ? 0 : 1;
            cOk[x] = n && static_cast<float>(o) / static_cast<float>(n) >= 0.5f;
        }
        for (int y = 0; y < kH; y++) {
            int o = 0, n = 0;
            for (int x = 0; x < kW; x++)
                if (cOk[x]) n++, o += cov[y][x] ? 0 : 1;
            rOk[y] = n && static_cast<float>(o) / static_cast<float>(n) >= 0.5f;
        }
    }
    // a thin open strip at an outer end, cut off from the panes by a bar, is a gap beside the frame and not a pane: leave it out
    const auto trimEnds = [](bool* ok, int n) {
        int a[kH + 1], b[kH + 1], runs = 0, widest = 0;
        for (int i = 0; i < n; i++)
            if (ok[i] && (i == 0 || !ok[i - 1])) a[runs] = i, b[runs++] = i + 1;
            else if (ok[i]) b[runs - 1] = i + 1;
        for (int k = 0; k < runs; k++) widest = std::max(widest, b[k] - a[k]);
        if (runs < 2) return;
        // a strip under 0.35 of the widest pane goes; one up to 0.6 of it goes too when the bar between it and the panes is as wide as the strip
        // itself (a window's jamb, not a pane's thin bar)
        const float wide = static_cast<float>(widest);
        const auto thin = [&](int k) {
            const float w = static_cast<float>(b[k] - a[k]);
            const float gap = static_cast<float>(k == 0 ? a[1] - b[0] : a[k] - b[k - 1]);
            return w < 0.35f * wide || (w < 0.6f * wide && gap >= w);
        };
        const bool dropFirst = thin(0), dropLast = thin(runs - 1);
        if (dropFirst)
            for (int i = a[0]; i < b[0]; i++) ok[i] = false;
        if (dropLast)
            for (int i = a[runs - 1]; i < b[runs - 1]; i++) ok[i] = false;
    };
    trimEnds(cOk, kW);
    trimEnds(rOk, kH);
    int x0 = -1, x1 = -1, y0 = -1, y1 = -1;
    for (int x = 0; x < kW; x++)
        if (cOk[x]) x0 = x0 < 0 ? x : x0, x1 = x + 1;
    for (int y = 0; y < kH; y++)
        if (rOk[y]) y0 = y0 < 0 ? y : y0, y1 = y + 1;
    if (lenient && (x0 < 0 || y0 < 0 || x1 - x0 < 6 || y1 - y0 < 6)) {
        // the open cells that do not reach the box's edge, grouped; the panes are the groups of a size near the largest one
        static thread_local int lab[kH][kW];
        std::vector<int> area;
        std::vector<char> edge;
        for (auto& row : lab)
            for (int& c : row) c = -1;
        std::vector<std::pair<int, int>> stack;
        for (int sy = 0; sy < kH; sy++)
            for (int sx = 0; sx < kW; sx++) {
                if (cov[sy][sx] || lab[sy][sx] >= 0) continue;
                const int id = static_cast<int>(area.size());
                area.push_back(0);
                edge.push_back(0);
                lab[sy][sx] = id;
                stack.assign(1, {sx, sy});
                while (!stack.empty()) {
                    const auto [cx, cy] = stack.back();
                    stack.pop_back();
                    area[id]++;
                    if (cx == 0 || cy == 0 || cx == kW - 1 || cy == kH - 1) edge[id] = 1;
                    const int nx[4] = {cx - 1, cx + 1, cx, cx}, ny[4] = {cy, cy, cy - 1, cy + 1};
                    for (int k = 0; k < 4; k++)
                        if (nx[k] >= 0 && ny[k] >= 0 && nx[k] < kW && ny[k] < kH && !cov[ny[k]][nx[k]] && lab[ny[k]][nx[k]] < 0) lab[ny[k]][nx[k]] = id, stack.push_back({nx[k], ny[k]});
                }
            }
        int biggest = 0;
        for (size_t i = 0; i < area.size(); i++)
            if (!edge[i]) biggest = std::max(biggest, area[i]);
        if (biggest < kW * kH / 64) return r; // (under 1.5% of the box: a keyhole or a slot, not a pane)
        x0 = kW, x1 = 0, y0 = kH, y1 = 0;
        for (int y = 0; y < kH; y++)
            for (int x = 0; x < kW; x++) {
                const int id = lab[y][x];
                if (id < 0 || edge[id] || area[id] * 12 < biggest) continue; // (a pane cut by bars is several groups: keep those of a size near the largest)
                x0 = std::min(x0, x), x1 = std::max(x1, x + 1), y0 = std::min(y0, y), y1 = std::max(y1, y + 1);
            }
    }
    if (x0 < 0 || y0 < 0 || x1 - x0 < 6 || y1 - y0 < 6) return r;
    r.gx0 = static_cast<float>(x0) / kW, r.gx1 = static_cast<float>(x1) / kW;
    r.gy0 = static_cast<float>(y0) / kH, r.gy1 = static_cast<float>(y1) / kH;

    // over the glass area, as a picture of its own (bilinear, so a bar's edge is smooth)
    const auto open = [&](int x, int y) { return cov[std::clamp(y, y0, y1 - 1)][std::clamp(x, x0, x1 - 1)] ? 0.0f : 1.0f; };
    for (int j = 0; j < kH; j++)
        for (int i = 0; i < kW; i++) {
            const float sx = x0 + (i + 0.5f) / kW * (x1 - x0) - 0.5f, sy = y0 + (j + 0.5f) / kH * (y1 - y0) - 0.5f;
            const int ix = static_cast<int>(std::floor(sx)), iy = static_cast<int>(std::floor(sy));
            const float fx = sx - ix, fy = sy - iy;
            const float v = (open(ix, iy) * (1 - fx) + open(ix + 1, iy) * fx) * (1 - fy) + (open(ix, iy + 1) * (1 - fx) + open(ix + 1, iy + 1) * fx) * fy;
            r.bars[static_cast<size_t>(j) * kW + i] = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    r.ok = true;
    return r;
}

} // namespace WindowMask
